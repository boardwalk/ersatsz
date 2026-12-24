#include "interface/host.h"

#include "files/files.h"
#include "interface/settings_script.h"
#include "logging/logging.h"
#include "record/fields.h"
#include "record/value.h"

#include "text/layout.h"

#include "lua.h"
#include "luacode.h"
#include "lualib.h"
#include "timing/timing.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <optional>
#include <ranges>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>

namespace interface {

namespace {

const logging::Tag kLog("interface");
const logging::Tag kScriptLog("interface.script");

int print(lua_State* L) {
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        std::size_t size = 0;
        const char* text = luaL_tolstring(L, i, &size);
        line.append(i > 1 ? "\t" : "").append(text, size);
        lua_pop(L, 1);
    }
    logging::log_info(kScriptLog, "{}", line);
    return 0;
}

// Generous limits, only to stop endless loops.
constexpr auto kMaxStartTime = std::chrono::milliseconds(500);
constexpr auto kMaxFrameTime = std::chrono::milliseconds(100);

constexpr auto kCheckInterval = std::chrono::milliseconds(500);

// In pixels per em.
constexpr float kMinTextSize = 1.0F;
constexpr float kMaxTextSize = 512.0F;

// Names in Luau's registry, for the results of scripts, and for the scripts
// that are running, to detect loops.
constexpr const char* kModules = "interface.modules";
constexpr const char* kRunningScripts = "interface.running";

constexpr float kErrorSize = 14.0F;
constexpr std::size_t kMaxErrorLines = 12;

// The name, time and size of each file.
using Stamp = std::vector<std::tuple<std::string, std::filesystem::file_time_type, std::uintmax_t>>;

Stamp get_stamp(const std::filesystem::path& folder) {
    Stamp stamp;
    std::error_code failed;
    for (const auto& entry : std::filesystem::directory_iterator(folder, failed)) {
        if (entry.path().extension() != ".luau") {
            continue;
        }
        std::error_code missing;
        stamp.emplace_back(entry.path().filename().string(), entry.last_write_time(missing),
                           entry.file_size(missing));
    }
    std::ranges::sort(stamp);
    return stamp;
}

// Keeps scripts from loading files outside the folder.
bool is_plain_name(std::string_view name) {
    if (name.empty() || name.front() < 'a' || name.front() > 'z') {
        return false;
    }
    return std::ranges::all_of(
        name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find('\n', start);
        lines.push_back(
            text.substr(start, end == std::string::npos ? std::string::npos : end - start));
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return lines;
}

struct Box {
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;
};

std::string get_error_text(lua_State* L) {
    if (const char* message = lua_tostring(L, -1); message != nullptr) {
        return message;
    }
    return std::string("a script raised a ") + luaL_typename(L, -1) + " instead of a message";
}

// A copy of the text that is drawn under it.
struct Effect {
    render::Rgba color;
    float weight = 0.0F;
    float softness = 0.0F;
    float x = 0.0F;
    float y = 0.0F;
};

// The fields that scripts get for each kind of event.
enum EventField : std::uint8_t {
    kName = 1U << 0U,
    kText = 1U << 1U,
    kPosition = 1U << 2U, // x and y
    kValue = 1U << 3U,
    kKeys = 1U << 4U, // repeated, shift, ctrl and alt
};
struct EventKind {
    std::string_view kind;
    std::string_view type;
    unsigned fields;
};
constexpr std::array kEventKinds{
    EventKind{.kind = "mouse_move", .type = "MouseMove", .fields = kPosition},
    EventKind{.kind = "mouse_down", .type = "MouseDown", .fields = kName | kPosition},
    EventKind{.kind = "mouse_up", .type = "MouseUp", .fields = kName | kPosition},
    EventKind{.kind = "wheel", .type = "Wheel", .fields = kPosition},
    EventKind{.kind = "key_down", .type = "KeyDown", .fields = kName | kKeys},
    EventKind{.kind = "key_up", .type = "KeyUp", .fields = kName | kKeys},
    EventKind{.kind = "pad_down", .type = "PadDown", .fields = kName},
    EventKind{.kind = "pad_up", .type = "PadUp", .fields = kName},
    EventKind{.kind = "pad_axis", .type = "PadAxis", .fields = kName | kValue},
    EventKind{.kind = "action", .type = "Action", .fields = kName},
    EventKind{.kind = "text", .type = "Text", .fields = kText},
};

const EventKind* find_event_kind(std::string_view kind) {
    const auto* found = std::ranges::find(kEventKinds, kind, &EventKind::kind);
    return found == kEventKinds.end() ? nullptr : found;
}

// Empty fields are left out.
// NOLINTNEXTLINE(misc-no-recursion): a value is made of values.
void push_value(lua_State* L, const record::Value& value) {
    luaL_checkstack(L, 4, "a value is nested too deeply to pass to a script");
    if (const bool* boolean = value.get_if<bool>()) {
        lua_pushboolean(L, *boolean ? 1 : 0);
    } else if (const auto* unsigned_number = value.get_if<std::uint64_t>()) {
        lua_pushnumber(L, static_cast<double>(*unsigned_number));
    } else if (const auto* signed_number = value.get_if<std::int64_t>()) {
        lua_pushnumber(L, static_cast<double>(*signed_number));
    } else if (const auto* float_number = value.get_if<float>()) {
        lua_pushnumber(L, static_cast<double>(*float_number));
    } else if (const auto* double_number = value.get_if<double>()) {
        lua_pushnumber(L, *double_number);
    } else if (const auto* text = value.get_if<std::string>()) {
        lua_pushlstring(L, text->data(), text->size());
    } else if (const auto* bytes = value.get_if<record::Bytes>()) {
        lua_pushlstring(L, bytes->bytes.data(), bytes->bytes.size());
    } else if (const auto* list = value.get_if<record::List>()) {
        lua_createtable(L, static_cast<int>(list->items.size()), 0);
        for (const auto& [index, item] : std::views::enumerate(list->items)) {
            push_value(L, item);
            lua_rawseti(L, -2, static_cast<int>(index) + 1);
        }
    } else if (const auto* map = value.get_if<record::Map>()) {
        lua_createtable(L, 0, static_cast<int>(map->get_fields().size()));
        for (const auto& [name, field] : map->get_fields()) {
            if (field.get_if<record::Null>() == nullptr) {
                push_value(L, field);
                lua_setfield(L, -2, name.c_str());
            }
        }
    } else {
        lua_pushnil(L);
    }
}

// A table with a first item becomes a list, and any other table a map.
// NOLINTNEXTLINE(misc-no-recursion): a value is made of values.
record::Value read_value(lua_State* L, int index, int depth = 0) {
    constexpr int kDeepest = 8;
    constexpr double kMostWhole = 9007199254740992.0;
    const int absolute = lua_absindex(L, index);
    switch (lua_type(L, absolute)) {
    case LUA_TBOOLEAN:
        return record::Value(lua_toboolean(L, absolute) != 0);
    case LUA_TNUMBER: {
        const double number = lua_tonumber(L, absolute);
        if (number != std::floor(number) || std::abs(number) > kMostWhole) {
            return record::Value(number);
        }
        return number < 0.0 ? record::Value(static_cast<std::int64_t>(number))
                            : record::Value(static_cast<std::uint64_t>(number));
    }
    case LUA_TSTRING: {
        std::size_t size = 0;
        const char* text = lua_tolstring(L, absolute, &size);
        return record::Value(std::string(text, size));
    }
    case LUA_TTABLE:
        break;
    default:
        return {};
    }
    if (depth >= kDeepest) {
        return {};
    }
    luaL_checkstack(L, 4, "a value from a script is nested too deeply");
    if (const int count = lua_objlen(L, absolute); count > 0) {
        record::List list;
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, absolute, i);
            list.items.push_back(read_value(L, -1, depth + 1));
            lua_pop(L, 1);
        }
        return record::Value(std::move(list));
    }
    record::Map map;
    lua_pushnil(L);
    while (lua_next(L, absolute) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            map.set(lua_tostring(L, -2), read_value(L, -1, depth + 1));
        }
        lua_pop(L, 1);
    }
    return record::Value(std::move(map));
}

// Sets `request` if the name and the fields match this type.
template <typename One>
void try_request(std::string_view name, const record::Value& fields,
                 std::optional<Request>& request) {
    One item;
    if (!request && name == One::kWhat && record::read_value(fields, item)) {
        request = std::move(item);
    }
}
template <typename... Each>
std::optional<Request> parse_request(const std::variant<Each...>* /*which*/, std::string_view name,
                                     const record::Value& fields) {
    std::optional<Request> request;
    (try_request<Each>(name, fields, request), ...);
    return request;
}

// Writes Luau types for structs with a describe() function.
class Types {
public:
    template <typename T> [[nodiscard]] std::string get_type() {
        if constexpr (std::same_as<T, bool>) {
            return "boolean";
        } else if constexpr (std::is_arithmetic_v<T>) {
            return "number";
        } else if constexpr (std::same_as<T, std::string>) {
            return "string";
        } else if constexpr (record::detail::IsVector<T>::value) {
            return "{ " + get_type<typename T::value_type>() + " }";
        } else if constexpr (record::detail::IsOptional<T>::value) {
            return get_type<typename T::value_type>() + "?";
        } else {
            const std::string name(T::kType);
            if (std::ranges::find(named_, name) == named_.end()) {
                named_.push_back(name);
                std::string declaration = "export type " + name + " = {\n";
                for (const auto& [field, type] : get_fields<T>()) {
                    declaration += "    ";
                    declaration += field;
                    declaration += ": ";
                    declaration += type;
                    declaration += ",\n";
                }
                declarations_ += declaration;
                declarations_ += "}\n";
            }
            return name;
        }
    }

    template <typename T>
    [[nodiscard]] std::vector<std::pair<std::string, std::string>> get_fields() {
        FieldCollector collector{.types = *this, .fields = {}};
        T thing{};
        describe(collector, thing);
        return collector.fields;
    }

    [[nodiscard]] const std::string& get_declarations() const {
        return declarations_;
    }

private:
    struct FieldCollector {
        Types& types;
        std::vector<std::pair<std::string, std::string>> fields;

        template <typename T> void operator()(std::string_view name, T& /*field*/) {
            fields.emplace_back(std::string(name), types.get_type<T>());
        }
    };

    std::vector<std::string> named_;
    std::string declarations_;
};

template <typename... Each>
std::string write_request_type(Types& types, const std::variant<Each...>* /*which*/) {
    std::string text;
    const auto add = [&](std::string_view name,
                         const std::vector<std::pair<std::string, std::string>>& fields) {
        text += "    | { what: \"" + std::string(name) + "\"";
        for (const auto& [field, type] : fields) {
            text += ", ";
            text += field;
            text += ": ";
            text += type;
        }
        text += " }\n";
    };
    (add(Each::kWhat, types.get_fields<Each>()), ...);
    return text;
}

} // namespace

float convert_to_linear(float encoded) {
    return encoded <= 0.04045F ? encoded / 12.92F : std::pow((encoded + 0.055F) / 1.055F, 2.4F);
}

void add_text(const text::Line& line, render::Rgba color, std::vector<render::Quad>& overlay) {
    for (const text::PlacedGlyph& glyph : line.glyphs) {
        overlay.push_back({
            .kind = render::Quad::Kind::Glyph,
            .left = glyph.left,
            .top = glyph.top,
            .right = glyph.right,
            .bottom = glyph.bottom,
            .color = color,
            .page = glyph.page,
            .u0 = glyph.u0,
            .v0 = glyph.v0,
            .u1 = glyph.u1,
            .v1 = glyph.v1,
            .weight = line.weight,
        });
    }
}

// The state of the scripts.
struct Host::Scripts {
    std::filesystem::path folder;
    std::string entry;
    text::Fonts& fonts;
    text::FaceId face;

    std::unique_ptr<lua_State, decltype(&lua_close)> state{nullptr, &lua_close};
    int entry_ref = LUA_NOREF;
    // Only set while a script runs.
    std::optional<timing::Deadline> deadline;
    std::vector<render::Quad> quads;
    float scale = 1.0F;
    std::vector<Box> clips;
    bool wants_text = false;
    std::vector<Request> requests;
    const ObjectReader* object_reader = nullptr; // only set in a frame

    Stamp stamp;
    timing::Deadline next_check;
    std::string error;
    std::string reported;

    Scripts(std::filesystem::path folder_, std::string entry_, text::Fonts& fonts_,
            text::FaceId face_)
        : folder(std::move(folder_)), entry(std::move(entry_)), fonts(fonts_), face(face_) {}

    static Scripts& get_scripts(lua_State* state) {
        return *static_cast<Scripts*>(lua_callbacks(state)->userdata);
    }

    // Logs each error only once.
    void fail(std::string why) {
        error = std::move(why);
        if (error != reported) {
            logging::log_error(kLog, "{}", error);
            reported = error;
        }
    }

    void start() {
        state.reset();
        entry_ref = LUA_NOREF;
        wants_text = false;
        stamp = get_stamp(folder);
        error.clear();
        state.reset(luaL_newstate());
        lua_State* L = state.get();
        lua_callbacks(L)->userdata = this;
        lua_callbacks(L)->interrupt = stop_if_late;
        luaL_openlibs(L);
        // It can read the clock.
        lua_pushnil(L);
        lua_setglobal(L, "os");
        lua_newtable(L);
        lua_setfield(L, LUA_REGISTRYINDEX, kModules);
        lua_newtable(L);
        lua_setfield(L, LUA_REGISTRYINDEX, kRunningScripts);
        add_modules(L);
        lua_pushcfunction(L, require, "require");
        lua_setglobal(L, "require");
        lua_pushcfunction(L, print, "print");
        lua_setglobal(L, "print");
        luaL_sandbox(L);

        deadline.emplace(kMaxStartTime);
        lua_pushcfunction(L, require, "require");
        const std::string path = "./" + entry;
        lua_pushlstring(L, path.data(), path.size());
        const int status = lua_pcall(L, 1, 1, 0);
        deadline.reset();
        if (status != LUA_OK) {
            fail(get_error_text(L));
            state.reset();
            return;
        }
        if (!lua_istable(L, -1)) {
            fail(entry + ".luau returned a " + luaL_typename(L, -1) + ", not a table");
            state.reset();
            return;
        }
        lua_getfield(L, -1, "frame");
        const bool has_frame = lua_isfunction(L, -1);
        lua_pop(L, 1);
        if (!has_frame) {
            fail(entry + ".luau returned a table without a frame function");
            state.reset();
            return;
        }
        entry_ref = lua_ref(L, -1);
        lua_pop(L, 1);
        reported.clear();
        logging::log_info(kLog, "started from {}", (folder / (entry + ".luau")).string());
    }

    void draw(const Facts& facts, const ObjectReader& read_object, float width, float height,
              float scale_, std::vector<render::Quad>& overlay) {
        quads.clear();
        clips.clear();
        scale = scale_;
        if (lua_State* L = state.get(); L != nullptr) {
            lua_getref(L, entry_ref);
            lua_getfield(L, -1, "frame");
            lua_remove(L, -2);
            push_value(L, record::make_value(facts));
            lua_pushnumber(L, static_cast<double>(width / scale));
            lua_pushnumber(L, static_cast<double>(height / scale));
            deadline.emplace(kMaxFrameTime);
            object_reader = &read_object;
            const int status = lua_pcall(L, 3, 0, 0);
            object_reader = nullptr;
            deadline.reset();
            if (status == LUA_OK) {
                error.clear();
                overlay.insert(overlay.end(), quads.begin(), quads.end());
                return;
            }
            fail(get_error_text(L));
            lua_pop(L, 1);
        }
        draw_error(overlay);
    }

    bool handle_event(const Event& event) {
        lua_State* L = state.get();
        if (L == nullptr) {
            return false;
        }
        lua_getref(L, entry_ref);
        lua_getfield(L, -1, "event");
        lua_remove(L, -2);
        if (!lua_isfunction(L, -1)) {
            lua_pop(L, 1);
            return false;
        }
        push_event(L, event);
        deadline.emplace(kMaxFrameTime);
        const int status = lua_pcall(L, 1, 1, 0);
        deadline.reset();
        if (status != LUA_OK) {
            fail(get_error_text(L));
            lua_pop(L, 1);
            return false;
        }
        const bool is_taken = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        return is_taken;
    }

    static void push_event(lua_State* L, const Event& event) {
        const EventKind* kind = find_event_kind(event.kind);
        const unsigned fields = kind == nullptr ? 0U : kind->fields;
        lua_createtable(L, 0, 5);
        const auto text = [&](const char* key, const std::string& value) {
            lua_pushlstring(L, value.data(), value.size());
            lua_setfield(L, -2, key);
        };
        const auto number = [&](const char* key, float value) {
            lua_pushnumber(L, static_cast<double>(value));
            lua_setfield(L, -2, key);
        };
        const auto boolean = [&](const char* key, bool value) {
            lua_pushboolean(L, value ? 1 : 0);
            lua_setfield(L, -2, key);
        };
        text("kind", event.kind);
        if ((fields & kName) != 0U) {
            text("name", event.name);
        }
        if ((fields & kText) != 0U) {
            text("text", event.text);
        }
        if ((fields & kPosition) != 0U) {
            number("x", event.x);
            number("y", event.y);
        }
        if ((fields & kValue) != 0U) {
            number("value", event.value);
        }
        if ((fields & kKeys) != 0U) {
            boolean("repeated", event.repeated);
            boolean("shift", event.shift);
            boolean("ctrl", event.ctrl);
            boolean("alt", event.alt);
        }
    }

    void draw_error(std::vector<render::Quad>& overlay) {
        std::vector<std::string> lines = split_lines(error);
        if (lines.size() > kMaxErrorLines) {
            lines.resize(kMaxErrorLines);
            lines.back() = "...";
        }
        const text::Face& shape = fonts.get_face(face);
        const float size = kErrorSize * scale;
        const float spacing = std::round(size * 1.3F);
        float widest = 0.0F;
        for (const std::string& line : lines) {
            widest = std::max(widest, text::measure_width(shape, line, size));
        }
        const float kMargin = std::round(6.0F * scale);
        overlay.push_back({
            .kind = render::Quad::Kind::Fill,
            .left = 0.0F,
            .top = 0.0F,
            .right = widest + (2.0F * kMargin),
            .bottom = (spacing * static_cast<float>(lines.size())) + (2.0F * kMargin),
            .color = {.r = 0.02F, .g = 0.0F, .b = 0.0F, .a = 0.85F},
            .page = 0,
            .u0 = 0.0F,
            .v0 = 0.0F,
            .u1 = 0.0F,
            .v1 = 0.0F,
            .weight = 0.0F,
        });
        float baseline = kMargin + (shape.get_ascent() * size);
        for (const std::string& line : lines) {
            add_text(text::make_line(fonts, face, line, size, kMargin, baseline),
                     {.r = 1.0F, .g = 0.35F, .b = 0.3F, .a = 1.0F}, overlay);
            baseline += spacing;
        }
    }

    // Keeps the deadline, so that a script cannot continue by catching the
    // error. Errors are not allowed during garbage collection (gc >= 0).
    static void stop_if_late(lua_State* L, int gc) {
        if (gc >= 0) {
            return;
        }
        const Scripts& running = get_scripts(L);
        if (running.deadline && running.deadline->has_passed()) {
            luaL_error(L, "the script ran too long and was stopped");
        }
    }

    // Runs each script once, with its own globals.
    static int require(lua_State* L) {
        std::size_t length = 0;
        const char* event = luaL_checklstring(L, 1, &length);
        const std::string_view path(event, length);
        lua_getfield(L, LUA_REGISTRYINDEX, kModules);
        if (path.starts_with('@')) {
            lua_getfield(L, -1, std::string(path).c_str());
            if (lua_isnil(L, -1)) {
                luaL_error(L, "require: %s does not exist; use @host or @settings",
                           std::string(path).c_str());
            }
            return 1;
        }
        if (!path.starts_with("./") || !is_plain_name(path.substr(2))) {
            luaL_error(L,
                       "require: \"%s\" must be ./NAME for a script in the same folder, @host or "
                       "@settings",
                       std::string(path).c_str());
        }
        const std::string name(path.substr(2));
        lua_getfield(L, -1, name.c_str());
        if (!lua_isnil(L, -1)) {
            return 1;
        }
        lua_pop(L, 1);
        if (is_running(L, name)) {
            luaL_error(L, "require: %s.luau requires itself", name.c_str());
        }

        const Scripts& running = get_scripts(L);
        const std::string file = name + ".luau";
        const std::optional<std::string> source = files::read(running.folder / file);
        if (!source) {
            luaL_error(L, "require: %s does not exist in %s", file.c_str(),
                       running.folder.string().c_str());
        }
        std::size_t size = 0;
        const std::unique_ptr<char, decltype(&std::free)> bytecode(
            luau_compile(source->data(), source->size(), nullptr, &size), &std::free);
        if (bytecode == nullptr) {
            luaL_error(L, "require: %s could not be compiled", file.c_str());
        }
        lua_State* thread = lua_newthread(L);
        luaL_sandboxthread(thread);
        const std::string chunk = "=" + file;
        if (luau_load(thread, chunk.c_str(), bytecode.get(), size, 0) != 0) {
            lua_xmove(thread, L, 1);
            lua_error(L);
        }
        set_running(L, name, true);
        const int status = lua_pcall(thread, 0, 1, 0);
        set_running(L, name, false);
        lua_xmove(thread, L, 1);
        if (status != LUA_OK) {
            lua_error(L);
        }
        if (lua_isnil(L, -1)) {
            lua_pop(L, 1);
            lua_pushboolean(L, 1);
        }
        lua_pushvalue(L, -1);
        lua_setfield(L, -4, name.c_str());
        return 1;
    }

    static bool is_running(lua_State* L, const std::string& name) {
        lua_getfield(L, LUA_REGISTRYINDEX, kRunningScripts);
        lua_getfield(L, -1, name.c_str());
        const bool is_running = !lua_isnil(L, -1);
        lua_pop(L, 2);
        return is_running;
    }

    static void set_running(lua_State* L, const std::string& name, bool is_running) {
        lua_getfield(L, LUA_REGISTRYINDEX, kRunningScripts);
        if (is_running) {
            lua_pushboolean(L, 1);
        } else {
            lua_pushnil(L);
        }
        lua_setfield(L, -2, name.c_str());
        lua_pop(L, 1);
    }

    static float read_number(lua_State* L, int index) {
        return static_cast<float>(luaL_checknumber(L, index));
    }

    static float read_size(lua_State* L, int index) {
        return std::clamp(read_number(L, index), kMinTextSize, kMaxTextSize);
    }

    // Converts from sRGB.
    static render::Rgba read_color(lua_State* L, int index) {
        index = lua_absindex(L, index);
        luaL_checktype(L, index, LUA_TTABLE);
        std::array<float, 4> parts{1.0F, 1.0F, 1.0F, 1.0F};
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, index, i + 1);
            if (lua_isnumber(L, -1) != 0) {
                parts.at(static_cast<std::size_t>(i)) =
                    std::clamp(static_cast<float>(lua_tonumber(L, -1)), 0.0F, 1.0F);
            } else if (!lua_isnil(L, -1) || i < 3) {
                luaL_error(L, "a colour must be {r, g, b, a}, with numbers from 0 to 1");
            }
            lua_pop(L, 1);
        }
        return {
            .r = convert_to_linear(parts[0]),
            .g = convert_to_linear(parts[1]),
            .b = convert_to_linear(parts[2]),
            .a = parts[3],
        };
    }

    static std::string_view read_text(lua_State* L, int index) {
        std::size_t length = 0;
        const char* words = luaL_checklstring(L, index, &length);
        return {words, length};
    }

    // Rounds to whole pixels, for sharp edges.
    static int fill(lua_State* L) {
        Scripts& running = get_scripts(L);
        const auto edge = [&](int index) {
            return std::round(read_number(L, index) * running.scale);
        };
        running.add_quad({
            .kind = render::Quad::Kind::Fill,
            .left = edge(1),
            .top = edge(2),
            .right = edge(3),
            .bottom = edge(4),
            .color = read_color(L, 5),
            .page = 0,
            .u0 = 0.0F,
            .v0 = 0.0F,
            .u1 = 0.0F,
            .v1 = 0.0F,
            .weight = 0.0F,
        });
        return 0;
    }

    // Cuts it to the clip box.
    void add_quad(render::Quad quad) {
        if (!clips.empty()) {
            const Box& clip = clips.back();
            const float left = std::max(quad.left, clip.left);
            const float top = std::max(quad.top, clip.top);
            const float right = std::min(quad.right, clip.right);
            const float bottom = std::min(quad.bottom, clip.bottom);
            if (left >= right || top >= bottom) {
                return;
            }
            const float across = (quad.u1 - quad.u0) / std::max(quad.right - quad.left, 1e-6F);
            const float down = (quad.v1 - quad.v0) / std::max(quad.bottom - quad.top, 1e-6F);
            quad.u0 += (left - quad.left) * across;
            quad.u1 -= (quad.right - right) * across;
            quad.v0 += (top - quad.top) * down;
            quad.v1 -= (quad.bottom - bottom) * down;
            quad.left = left;
            quad.top = top;
            quad.right = right;
            quad.bottom = bottom;
        }
        quads.push_back(quad);
    }

    static int push_clip(lua_State* L) {
        Scripts& running = get_scripts(L);
        const auto edge = [&](int index) {
            return std::round(read_number(L, index) * running.scale);
        };
        Box box{.left = edge(1), .top = edge(2), .right = edge(3), .bottom = edge(4)};
        if (!running.clips.empty()) {
            const Box& outer = running.clips.back();
            box.left = std::max(box.left, outer.left);
            box.top = std::max(box.top, outer.top);
            box.right = std::min(box.right, outer.right);
            box.bottom = std::min(box.bottom, outer.bottom);
        }
        running.clips.push_back(box);
        return 0;
    }

    static int pop_clip(lua_State* L) {
        Scripts& running = get_scripts(L);
        if (running.clips.empty()) {
            luaL_error(L, "host.unclip: there is no clip to remove");
        }
        running.clips.pop_back();
        return 0;
    }

    static int set_text_input(lua_State* L) {
        get_scripts(L).wants_text = lua_toboolean(L, 1) != 0;
        return 0;
    }

    static int add_request(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        const record::Value fields = read_value(L, 1);
        const auto* map = fields.get_if<record::Map>();
        const record::Value* named = map != nullptr ? map->find("what") : nullptr;
        const std::string* name = named != nullptr ? named->get_if<std::string>() : nullptr;
        std::optional<Request> request =
            name != nullptr ? parse_request(static_cast<const Request*>(nullptr), *name, fields)
                            : std::nullopt;
        if (!request) {
            luaL_error(L, "host.request: unknown request, or a field is missing or wrong: see "
                          "interface/requests.h");
        }
        get_scripts(L).requests.push_back(std::move(*request));
        return 0;
    }

    static render::Rgba read_effect_color(lua_State* L, int index) {
        lua_getfield(L, index, "color");
        if (lua_isnil(L, -1)) {
            luaL_error(L, "an effect needs a color");
        }
        const render::Rgba color = read_color(L, -1);
        lua_pop(L, 1);
        return color;
    }

    // Converts from points to pixels.
    static float read_field(lua_State* L, int index, const char* name, float default_value,
                            float scale) {
        lua_getfield(L, index, name);
        float value = default_value * scale;
        if (lua_isnumber(L, -1) != 0) {
            value = static_cast<float>(lua_tonumber(L, -1)) * scale;
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "an effect's %s must be a number", name);
        }
        lua_pop(L, 1);
        return value;
    }

    // In drawing order: glow, shadow, outline. Limits them to the reach of the
    // distance fields.
    static std::vector<Effect> read_effects(lua_State* L, int index, const text::Line& line,
                                            float scale) {
        std::vector<Effect> effects;
        if (lua_isnoneornil(L, index)) {
            return effects;
        }
        luaL_checktype(L, index, LUA_TTABLE);
        const auto limit = [&](Effect effect) {
            effect.weight = std::min(effect.weight, line.reach - 0.5F);
            effect.softness =
                std::clamp(effect.softness, 0.0F,
                           std::max(0.0F, (2.0F * (line.reach - effect.weight)) - 1.0F));
            return effect;
        };
        float outline = 0.0F;
        lua_getfield(L, index, "outline");
        if (!lua_isnil(L, -1)) {
            outline = std::max(0.0F, read_field(L, -1, "width", 1.0F, scale));
        }
        lua_pop(L, 1);
        const float text_weight = line.weight + outline;
        lua_getfield(L, index, "glow");
        if (!lua_isnil(L, -1)) {
            const float width = std::max(0.0F, read_field(L, -1, "width", 4.0F, scale));
            effects.push_back(limit({
                .color = read_effect_color(L, -1),
                .weight = text_weight + (width / 2.0F),
                .softness = width,
                .x = 0.0F,
                .y = 0.0F,
            }));
        }
        lua_pop(L, 1);
        lua_getfield(L, index, "shadow");
        if (!lua_isnil(L, -1)) {
            effects.push_back(limit({
                .color = read_effect_color(L, -1),
                .weight = text_weight,
                .softness = std::max(0.0F, read_field(L, -1, "softness", 0.0F, scale)),
                .x = read_field(L, -1, "x", 1.0F, scale),
                .y = read_field(L, -1, "y", 1.0F, scale),
            }));
        }
        lua_pop(L, 1);
        if (outline > 0.0F) {
            lua_getfield(L, index, "outline");
            effects.push_back(limit({
                .color = read_effect_color(L, -1),
                .weight = text_weight,
                .softness = 0.0F,
                .x = 0.0F,
                .y = 0.0F,
            }));
            lua_pop(L, 1);
        }
        return effects;
    }

    static int draw_text(lua_State* L) {
        Scripts& running = get_scripts(L);
        const float scale = running.scale;
        const text::Line line =
            text::make_line(running.fonts, running.face, read_text(L, 3), read_size(L, 4) * scale,
                            read_number(L, 1) * scale, read_number(L, 2) * scale);
        const render::Rgba color = read_color(L, 5);
        std::vector<render::Quad> glyphs;
        for (const Effect& effect : read_effects(L, 6, line, scale)) {
            const std::size_t from = glyphs.size();
            add_text(line, effect.color, glyphs);
            for (std::size_t i = from; i < glyphs.size(); ++i) {
                render::Quad& glyph = glyphs[i];
                glyph.left += effect.x;
                glyph.right += effect.x;
                glyph.top += effect.y;
                glyph.bottom += effect.y;
                glyph.weight = effect.weight;
                glyph.softness = effect.softness;
            }
        }
        add_text(line, color, glyphs);
        for (const render::Quad& glyph : glyphs) {
            running.add_quad(glyph);
        }
        lua_pushnumber(L, static_cast<double>(line.width / scale));
        return 1;
    }

    static int measure_text(lua_State* L) {
        const Scripts& running = get_scripts(L);
        const float scale = running.scale;
        lua_pushnumber(
            L, static_cast<double>(text::measure_width(running.fonts.get_face(running.face),
                                                       read_text(L, 1), read_size(L, 2) * scale) /
                                   scale));
        return 1;
    }

    static int get_metrics(lua_State* L) {
        const Scripts& running = get_scripts(L);
        const text::Face& shape = running.fonts.get_face(running.face);
        const float size = read_size(L, 1);
        lua_pushnumber(L, static_cast<double>(shape.get_ascent() * size));
        lua_pushnumber(L, static_cast<double>(-shape.get_descent() * size));
        lua_pushnumber(L, static_cast<double>(shape.get_line_gap() * size));
        return 3;
    }

    static int get_value(lua_State* L) {
        const ObjectReader* reader = get_scripts(L).object_reader;
        if (reader == nullptr) {
            luaL_error(L, "get_value only works in the frame function");
        }
        const auto object = static_cast<std::uint64_t>(luaL_checknumber(L, 1));
        push_value(L, (*reader)(object, read_text(L, 2)));
        return 1;
    }

    static void add_modules(lua_State* L) {
        lua_getfield(L, LUA_REGISTRYINDEX, kModules);
        lua_newtable(L);
        for (const HostFunction& function : kFunctions) {
            lua_pushcfunction(L, function.function, function.name);
            lua_setfield(L, -2, function.name);
        }
        lua_setreadonly(L, -1, 1);
        lua_setfield(L, -2, "@host");
        push_settings(L);
        lua_setfield(L, -2, "@settings");
        lua_pop(L, 1);
    }

    // `type` is the Luau type.
    struct HostFunction {
        const char* name;
        lua_CFunction function;
        const char* type;
    };
    static constexpr std::array<HostFunction, 9> kFunctions = {
        HostFunction{
            .name = "fill",
            .function = fill,
            .type =
                "(left: number, top: number, right: number, bottom: number, color: Color) -> ()",
        },
        HostFunction{
            .name = "draw_text",
            .function = draw_text,
            .type = "(x: number, baseline: number, words: string, size: number, color: Color, "
                    "effects: Effects?) -> number",
        },
        HostFunction{
            .name = "measure",
            .function = measure_text,
            .type = "(words: string, size: number) -> number",
        },
        HostFunction{
            .name = "get_metrics",
            .function = get_metrics,
            .type = "(size: number) -> (number, number, number)",
        },
        HostFunction{
            .name = "clip",
            .function = push_clip,
            .type = "(left: number, top: number, right: number, bottom: number) -> ()",
        },
        HostFunction{.name = "unclip", .function = pop_clip, .type = "() -> ()"},
        HostFunction{
            .name = "set_text_input",
            .function = set_text_input,
            .type = "(wanted: boolean) -> ()",
        },
        HostFunction{
            .name = "get_value",
            .function = get_value,
            .type = "(object: number, name: string) -> any",
        },
        HostFunction{
            .name = "request",
            .function = add_request,
            .type = "(asked: Request) -> ()",
        },
    };
};

std::string write_host_types() {
    std::string types = R"(--!strict
-- The types of require("@host"), for the type checker and for editors.
-- `ersatsz-luaucheck --write` generates this file from src/interface.
-- docs/interface.md explains the functions.

-- {r, g, b, a} from 0 to 1, in sRGB. `a` is 1 if it is left out.
export type Color = { number }
-- Effects under text. Sizes are in points.
export type Outline = { color: Color, width: number? }
export type Shadow = { color: Color, x: number?, y: number?, softness: number? }
export type Glow = { color: Color, width: number? }
export type Effects = { outline: Outline?, shadow: Shadow?, glow: Glow? }

-- Information from the game: see src/interface/facts.h.
)";
    Types written;
    static_cast<void>(written.get_type<Facts>());
    types += written.get_declarations();
    types += R"(
-- Requests to the game: see src/interface/requests.h.
export type Request =
)";
    types += write_request_type(written, static_cast<const Request*>(nullptr));
    types += R"(
-- Events from the player's devices.
)";
    for (const EventKind& kind : kEventKinds) {
        types += "export type ";
        types += kind.type;
        types += " = { kind: \"";
        types += kind.kind;
        types += '"';
        const auto field = [&](unsigned which, std::string_view text) {
            if ((kind.fields & which) != 0U) {
                types += text;
            }
        };
        field(kName, ", name: string");
        field(kText, ", text: string");
        field(kPosition, ", x: number, y: number");
        field(kValue, ", value: number");
        field(kKeys, ", repeated: boolean, shift: boolean, ctrl: boolean, alt: boolean");
        types += " }\n";
    }
    types += "export type Event =\n";
    for (const EventKind& kind : kEventKinds) {
        types += &kind == kEventKinds.data() ? "    " : "    | ";
        types += kind.type;
        types += '\n';
    }
    types += R"(
-- The table that the entry script returns.
export type Entry = {
    frame: (facts: Facts, width: number, height: number) -> (),
    event: ((event: Event) -> boolean)?,
}

export type Host = {
)";
    for (const Host::Scripts::HostFunction& function : Host::Scripts::kFunctions) {
        types += "    ";
        types += function.name;
        types += ": ";
        types += function.type;
        types += ",\n";
    }
    types += "}\n\nreturn (nil :: any) :: Host\n";
    return types;
}

Host::Host(std::filesystem::path folder, std::string entry, text::Fonts& fonts, text::FaceId face)
    : scripts_(std::make_unique<Scripts>(std::move(folder), std::move(entry), fonts, face)) {
    scripts_->start();
    scripts_->next_check = timing::Deadline(kCheckInterval);
}

Host::~Host() = default;

void Host::poll() {
    if (!scripts_->next_check.has_passed()) {
        return;
    }
    scripts_->next_check = timing::Deadline(kCheckInterval);
    reload_if_changed();
}

void Host::reload_if_changed() {
    if (get_stamp(scripts_->folder) != scripts_->stamp) {
        scripts_->start();
    }
}

void Host::draw(const Facts& facts, const ObjectReader& read_object, float width, float height,
                float scale, std::vector<render::Quad>& overlay) {
    scripts_->draw(facts, read_object, width, height, std::max(scale, 0.01F), overlay);
}

bool Host::handle_event(const Event& event) {
    return scripts_->handle_event(event);
}

bool Host::is_text_wanted() const {
    return scripts_->state != nullptr && scripts_->wants_text;
}

std::vector<Request> Host::take_requests() {
    return std::exchange(scripts_->requests, {});
}

const std::string& Host::get_error() const {
    return scripts_->error;
}

} // namespace interface
