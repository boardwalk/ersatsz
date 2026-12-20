#include "interface/host.h"

#include "interface/settings_script.h"
#include "logging/logging.h"
#include "record/fields.h"
#include "record/value.h"

#include "text/layout.h"

#include "lua.h"
#include "luacode.h"
#include "lualib.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <optional>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <variant>

namespace interface {

namespace {

const logging::Tag kLog("interface");
const logging::Tag kScriptLog("interface.script");

// What a script prints: a line of the log, what it was given with tabs
// between.
int print(lua_State* L) {
    std::string line;
    const int count = lua_gettop(L);
    for (int i = 1; i <= count; ++i) {
        std::size_t size = 0;
        const char* text = luaL_tolstring(L, i, &size);
        line.append(i > 1 ? "\t" : "").append(text, size);
        lua_pop(L, 1);
    }
    logging::info(kScriptLog, "{}", line);
    return 0;
}

using Clock = std::chrono::steady_clock;

// How long the scripts may run for when they are started, and in a frame.
// Far longer than they should ever take, even in a build with every check
// on: it only stops one that will not stop.
constexpr auto kStartFor = std::chrono::milliseconds(500);
constexpr auto kFrameFor = std::chrono::milliseconds(100);

// How often the folder is looked at for changes.
constexpr auto kLookEvery = std::chrono::milliseconds(500);

// The sizes text may be drawn at, in pixels to the em.
constexpr float kSmallestText = 1.0F;
constexpr float kLargestText = 512.0F;

// Where in the registry the scripts already run keep what they gave back,
// by name; and the mark a script carries while it runs, so that a script
// that requires itself, or one that requires it, is caught.
constexpr const char* kModules = "interface.modules";
constexpr const char* kRunning = "interface.running";

// How an error is shown over the picture: its size, its colours, and how
// much of it.
constexpr float kErrorSize = 14.0F;
constexpr std::size_t kErrorLines = 12;

// What each file of the folder was when it was last looked at.
using Stamp = std::vector<std::tuple<std::string, std::filesystem::file_time_type, std::uintmax_t>>;

Stamp stamp_of(const std::filesystem::path& folder) {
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

std::optional<std::string> contents(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (in.bad()) {
        return std::nullopt;
    }
    return text;
}

// Whether a script's name is one require takes: a lower-case word or words
// joined by '_', so that it can only name a file in the folder.
bool plain_name(std::string_view name) {
    if (name.empty() || name.front() < 'a' || name.front() > 'z') {
        return false;
    }
    return std::ranges::all_of(
        name, [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}

std::vector<std::string> lines_of(const std::string& text) {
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

// A box on the picture, in its pixels.
struct Box {
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;
};

// What a script's error on the top of the stack says: its message, or, for
// an error that is not one (error(), error({...})), what it is.
std::string error_text(lua_State* L) {
    if (const char* message = lua_tostring(L, -1); message != nullptr) {
        return message;
    }
    return std::string("an error that is a ") + luaL_typename(L, -1) + ", not a message";
}

// Something drawn under a line of text: its glyphs again in a colour,
// heavier and softer (render::Quad), moved by x and y pixels.
struct Effect {
    render::Rgba color;
    float weight = 0.0F;
    float softness = 0.0F;
    float x = 0.0F;
    float y = 0.0F;
};

// What the scripts are given of an event of each kind besides its kind (see
// Event), and the Luau type that says so.
enum EventField : std::uint8_t {
    kName = 1U << 0U,
    kText = 1U << 1U,
    kAt = 1U << 2U, // x and y
    kValue = 1U << 3U,
    kKeys = 1U << 4U, // repeated, shift, ctrl and alt
};
struct EventKind {
    std::string_view kind;
    std::string_view type;
    unsigned fields;
};
constexpr std::array kEventKinds{
    EventKind{.kind = "mouse_move", .type = "MouseMove", .fields = kAt},
    EventKind{.kind = "mouse_down", .type = "MouseDown", .fields = kName | kAt},
    EventKind{.kind = "mouse_up", .type = "MouseUp", .fields = kName | kAt},
    EventKind{.kind = "wheel", .type = "Wheel", .fields = kAt},
    EventKind{.kind = "key_down", .type = "KeyDown", .fields = kName | kKeys},
    EventKind{.kind = "key_up", .type = "KeyUp", .fields = kName | kKeys},
    EventKind{.kind = "pad_down", .type = "PadDown", .fields = kName},
    EventKind{.kind = "pad_up", .type = "PadUp", .fields = kName},
    EventKind{.kind = "pad_axis", .type = "PadAxis", .fields = kName | kValue},
    EventKind{.kind = "text", .type = "Text", .fields = kText},
};

const EventKind* event_kind(std::string_view kind) {
    const auto* found = std::ranges::find(kEventKinds, kind, &EventKind::kind);
    return found == kEventKinds.end() ? nullptr : found;
}

// A value as the scripts have it, left on the stack: a map as a table of
// its fields by name, without those that hold nothing; a list as an array;
// and any number as a number.
// NOLINTNEXTLINE(misc-no-recursion): a value is made of values.
void push_value(lua_State* L, const record::Value& value) {
    luaL_checkstack(L, 4, "a value too deep to give the scripts");
    if (const bool* truth = value.as<bool>()) {
        lua_pushboolean(L, *truth ? 1 : 0);
    } else if (const auto* whole = value.as<std::uint64_t>()) {
        lua_pushnumber(L, static_cast<double>(*whole));
    } else if (const auto* below = value.as<std::int64_t>()) {
        lua_pushnumber(L, static_cast<double>(*below));
    } else if (const auto* real = value.as<float>()) {
        lua_pushnumber(L, static_cast<double>(*real));
    } else if (const auto* wide = value.as<double>()) {
        lua_pushnumber(L, *wide);
    } else if (const auto* text = value.as<std::string>()) {
        lua_pushlstring(L, text->data(), text->size());
    } else if (const auto* bytes = value.as<record::Bytes>()) {
        lua_pushlstring(L, bytes->bytes.data(), bytes->bytes.size());
    } else if (const auto* list = value.as<record::List>()) {
        lua_createtable(L, static_cast<int>(list->items.size()), 0);
        for (std::size_t i = 0; i < list->items.size(); ++i) {
            push_value(L, list->items[i]);
            lua_rawseti(L, -2, static_cast<int>(i) + 1);
        }
    } else if (const auto* map = value.as<record::Map>()) {
        lua_createtable(L, 0, static_cast<int>(map->fields().size()));
        for (const auto& [name, field] : map->fields()) {
            if (field.as<record::Nothing>() == nullptr) {
                push_value(L, field);
                lua_setfield(L, -2, name.c_str());
            }
        }
    } else {
        lua_pushnil(L);
    }
}

// What the scripts gave at a place on the stack, as a value: a table with
// anything at 1 as a list and any other as a map of what it has by name; a
// number that is whole as a whole number; and what is none of these as
// nothing.
// NOLINTNEXTLINE(misc-no-recursion): a value is made of values.
record::Value value_at(lua_State* L, int index, int deep = 0) {
    constexpr int kDeepest = 8;
    constexpr double kMostWhole = 9007199254740992.0;
    const int at = lua_absindex(L, index);
    switch (lua_type(L, at)) {
    case LUA_TBOOLEAN:
        return record::Value(lua_toboolean(L, at) != 0);
    case LUA_TNUMBER: {
        const double number = lua_tonumber(L, at);
        if (number != std::floor(number) || std::abs(number) > kMostWhole) {
            return record::Value(number);
        }
        return number < 0.0 ? record::Value(static_cast<std::int64_t>(number))
                            : record::Value(static_cast<std::uint64_t>(number));
    }
    case LUA_TSTRING: {
        std::size_t size = 0;
        const char* text = lua_tolstring(L, at, &size);
        return record::Value(std::string(text, size));
    }
    case LUA_TTABLE:
        break;
    default:
        return {};
    }
    if (deep >= kDeepest) {
        return {};
    }
    luaL_checkstack(L, 4, "a value too deep to take from the scripts");
    if (const int count = lua_objlen(L, at); count > 0) {
        record::List list;
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, at, i);
            list.items.push_back(value_at(L, -1, deep + 1));
            lua_pop(L, 1);
        }
        return record::Value(std::move(list));
    }
    record::Map map;
    lua_pushnil(L);
    while (lua_next(L, at) != 0) {
        if (lua_type(L, -2) == LUA_TSTRING) {
            map.set(lua_tostring(L, -2), value_at(L, -1, deep + 1));
        }
        lua_pop(L, 1);
    }
    return record::Value(std::move(map));
}

// What is asked by a name, with what goes with it, if it is one of the
// things there are to ask and what goes with it is of the right kinds.
template <typename One>
void ask_one(std::string_view what, const record::Value& with, std::optional<Request>& asked) {
    One one;
    if (!asked && what == One::kWhat && record::read(with, one)) {
        asked = std::move(one);
    }
}
template <typename... Each>
std::optional<Request> asked_of(const std::variant<Each...>* /*which*/, std::string_view what,
                                const record::Value& with) {
    std::optional<Request> asked;
    (ask_one<Each>(what, with, asked), ...);
    return asked;
}

// The Luau types of things that say what their fields are: each is
// declared once, under its own name, before whatever it is a field of.
class Types {
public:
    // The type of a T, as a script writes it.
    template <typename T> [[nodiscard]] std::string of() {
        if constexpr (std::same_as<T, bool>) {
            return "boolean";
        } else if constexpr (std::is_arithmetic_v<T>) {
            return "number";
        } else if constexpr (std::same_as<T, std::string>) {
            return "string";
        } else if constexpr (record::detail::IsVector<T>::value) {
            return "{ " + of<typename T::value_type>() + " }";
        } else if constexpr (record::detail::IsOptional<T>::value) {
            return of<typename T::value_type>() + "?";
        } else {
            const std::string name(T::kType);
            if (std::ranges::find(named_, name) == named_.end()) {
                named_.push_back(name);
                std::string declared = "export type " + name + " = {\n";
                for (const auto& [field, type] : fields<T>()) {
                    declared += "    ";
                    declared += field;
                    declared += ": ";
                    declared += type;
                    declared += ",\n";
                }
                declared_ += declared;
                declared_ += "}\n";
            }
            return name;
        }
    }

    // The fields of a T, each with its type.
    template <typename T> [[nodiscard]] std::vector<std::pair<std::string, std::string>> fields() {
        Fielding fielding{.types = *this, .fields = {}};
        T thing{};
        describe(fielding, thing);
        return fielding.fields;
    }

    // Every type that has been named, declared.
    [[nodiscard]] const std::string& declared() const {
        return declared_;
    }

private:
    // What describe is given to say each field's type.
    struct Fielding {
        Types& types;
        std::vector<std::pair<std::string, std::string>> fields;

        template <typename T> void operator()(std::string_view name, T& /*field*/) {
            fields.emplace_back(std::string(name), types.of<T>());
        }
    };

    std::vector<std::string> named_;
    std::string declared_;
};

// What a script may ask, as a Luau type: a table for each thing there is
// to ask, with its name and what goes with it.
template <typename... Each>
std::string request_type(Types& types, const std::variant<Each...>* /*which*/) {
    std::string type;
    const auto one = [&](std::string_view what,
                         const std::vector<std::pair<std::string, std::string>>& fields) {
        type += "    | { what: \"" + std::string(what) + "\"";
        for (const auto& [field, of] : fields) {
            type += ", ";
            type += field;
            type += ": ";
            type += of;
        }
        type += " }\n";
    };
    (one(Each::kWhat, types.fields<Each>()), ...);
    return type;
}

} // namespace

float linear(float encoded) {
    return encoded <= 0.04045F ? encoded / 12.92F : std::pow((encoded + 0.055F) / 1.055F, 2.4F);
}

void add_text(const text::Line& line, render::Rgba color, std::vector<render::Quad>& overlay) {
    for (const text::Placed& glyph : line.glyphs) {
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

struct Host::Running {
    std::filesystem::path folder;
    std::string entry;
    text::Fonts& fonts;
    text::FaceId face;

    // The scripts' state, and in its registry the table the entry gave back:
    // none while they cannot run.
    std::unique_ptr<lua_State, decltype(&lua_close)> state{nullptr, &lua_close};
    int entry_ref = LUA_NOREF;
    // When the scripts must stop by, if they are running.
    std::optional<Clock::time_point> deadline;
    // What the frame being drawn has drawn so far, and how many of the
    // picture's pixels the scripts' one is.
    std::vector<render::Quad> drawn;
    float scale = 1.0F;
    // The boxes what is drawn is cut to, in the picture's pixels, each
    // within the one before: see host.clip.
    std::vector<Box> clips;
    // Whether the scripts want text typed: see host.text_input.
    bool wants_text = false;
    // What the scripts have asked of the game and the client has not taken
    // yet: see host.request.
    std::vector<Request> requests;

    Stamp stamp;
    Clock::time_point next_look;
    std::string error;
    std::string reported;

    Running(std::filesystem::path folder_, std::string entry_, text::Fonts& fonts_,
            text::FaceId face_)
        : folder(std::move(folder_)), entry(std::move(entry_)), fonts(fonts_), face(face_) {}

    static Running& of(lua_State* state) {
        return *static_cast<Running*>(lua_callbacks(state)->userdata);
    }

    // Says why the scripts cannot draw, if that is not what was said last.
    void fail(std::string why) {
        error = std::move(why);
        if (error != reported) {
            logging::error(kLog, "{}", error);
            reported = error;
        }
    }

    // Starts the scripts afresh from the entry.
    void start() {
        state.reset();
        entry_ref = LUA_NOREF;
        wants_text = false;
        stamp = stamp_of(folder);
        error.clear();
        state.reset(luaL_newstate());
        lua_State* L = state.get();
        lua_callbacks(L)->userdata = this;
        lua_callbacks(L)->interrupt = interrupt;
        luaL_openlibs(L);
        lua_newtable(L);
        lua_setfield(L, LUA_REGISTRYINDEX, kModules);
        lua_newtable(L);
        lua_setfield(L, LUA_REGISTRYINDEX, kRunning);
        register_host(L);
        lua_pushcfunction(L, require, "require");
        lua_setglobal(L, "require");
        lua_pushcfunction(L, print, "print");
        lua_setglobal(L, "print");
        luaL_sandbox(L);

        deadline = Clock::now() + kStartFor;
        lua_pushcfunction(L, require, "require");
        const std::string path = "./" + entry;
        lua_pushlstring(L, path.data(), path.size());
        const int status = lua_pcall(L, 1, 1, 0);
        deadline.reset();
        if (status != LUA_OK) {
            fail(error_text(L));
            state.reset();
            return;
        }
        if (!lua_istable(L, -1)) {
            fail(entry + ".luau gives back " + luaL_typename(L, -1) + ", not a table");
            state.reset();
            return;
        }
        lua_getfield(L, -1, "frame");
        const bool drawable = lua_isfunction(L, -1);
        lua_pop(L, 1);
        if (!drawable) {
            fail(entry + ".luau gives back no frame function");
            state.reset();
            return;
        }
        entry_ref = lua_ref(L, -1);
        lua_pop(L, 1);
        reported.clear();
        logging::info(kLog, "started from {}", (folder / (entry + ".luau")).string());
    }

    void frame(const Facts& facts, float width, float height, float scale_,
               std::vector<render::Quad>& overlay) {
        drawn.clear();
        clips.clear();
        scale = scale_;
        if (lua_State* L = state.get(); L != nullptr) {
            lua_getref(L, entry_ref);
            lua_getfield(L, -1, "frame");
            lua_remove(L, -2);
            push_value(L, record::value_of(facts));
            lua_pushnumber(L, static_cast<double>(width / scale));
            lua_pushnumber(L, static_cast<double>(height / scale));
            deadline = Clock::now() + kFrameFor;
            const int status = lua_pcall(L, 3, 0, 0);
            deadline.reset();
            if (status == LUA_OK) {
                error.clear();
                overlay.insert(overlay.end(), drawn.begin(), drawn.end());
                return;
            }
            fail(error_text(L));
            lua_pop(L, 1);
        }
        show_error(overlay);
    }

    // Whether the entry takes an event: see Host::event.
    bool event(const Event& given) {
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
        push_event(L, given);
        deadline = Clock::now() + kFrameFor;
        const int status = lua_pcall(L, 1, 1, 0);
        deadline.reset();
        if (status != LUA_OK) {
            fail(error_text(L));
            lua_pop(L, 1);
            return false;
        }
        const bool taken = lua_toboolean(L, -1) != 0;
        lua_pop(L, 1);
        return taken;
    }

    // The event as the scripts are given it: its kind, and the fields of its
    // kind (kEventKinds). The client makes no other kinds.
    static void push_event(lua_State* L, const Event& event) {
        const EventKind* kind = event_kind(event.kind);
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
        const auto truth = [&](const char* key, bool value) {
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
        if ((fields & kAt) != 0U) {
            number("x", event.x);
            number("y", event.y);
        }
        if ((fields & kValue) != 0U) {
            number("value", event.value);
        }
        if ((fields & kKeys) != 0U) {
            truth("repeated", event.repeated);
            truth("shift", event.shift);
            truth("ctrl", event.ctrl);
            truth("alt", event.alt);
        }
    }

    // The error, over the top left of the picture.
    void show_error(std::vector<render::Quad>& overlay) {
        std::vector<std::string> lines = lines_of(error);
        if (lines.size() > kErrorLines) {
            lines.resize(kErrorLines);
            lines.back() = "...";
        }
        const text::Face& shape = fonts.face(face);
        const float size = kErrorSize * scale;
        const float spacing = std::round(size * 1.3F);
        float widest = 0.0F;
        for (const std::string& line : lines) {
            widest = std::max(widest, text::width_of(shape, line, size));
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
        float baseline = kMargin + (shape.ascent() * size);
        for (const std::string& line : lines) {
            add_text(text::lay_out(fonts, face, line, size, kMargin, baseline),
                     {.r = 1.0F, .g = 0.35F, .b = 0.3F, .a = 1.0F}, overlay);
            baseline += spacing;
        }
    }

    // Stops a script that has run past the time it was given; never while
    // memory is being collected, when it may not. The deadline stays until
    // the host's call returns, so that a script that catches the error is
    // stopped again, and again, until it has nothing left to run.
    static void interrupt(lua_State* L, int gc) {
        if (gc >= 0) {
            return;
        }
        const Running& running = of(L);
        if (running.deadline && Clock::now() > *running.deadline) {
            luaL_error(L, "a script ran too long, and was stopped");
        }
    }

    // require("./name"): what the folder's name.luau gave back, run the
    // first time it is asked for, in a thread of its own with its own
    // globals. require("@host") and require("@settings"): what the game
    // gives the scripts.
    static int require(lua_State* L) {
        std::size_t length = 0;
        const char* given = luaL_checklstring(L, 1, &length);
        const std::string_view path(given, length);
        lua_getfield(L, LUA_REGISTRYINDEX, kModules);
        if (path.starts_with('@')) {
            lua_getfield(L, -1, std::string(path).c_str());
            if (lua_isnil(L, -1)) {
                luaL_error(L, "require: there is no %s; the game gives @host and @settings",
                           std::string(path).c_str());
            }
            return 1;
        }
        if (!path.starts_with("./") || !plain_name(path.substr(2))) {
            luaL_error(L,
                       "require: \"%s\" is not ./NAME, for NAME.luau beside the script, nor "
                       "@host or @settings",
                       std::string(path).c_str());
        }
        const std::string name(path.substr(2));
        lua_getfield(L, -1, name.c_str());
        if (!lua_isnil(L, -1)) {
            return 1;
        }
        lua_pop(L, 1);
        if (running_now(L, name)) {
            luaL_error(L, "require: %s.luau requires itself", name.c_str());
        }

        const Running& running = of(L);
        const std::string file = name + ".luau";
        const std::optional<std::string> source = contents(running.folder / file);
        if (!source) {
            luaL_error(L, "require: there is no %s in %s", file.c_str(),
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
        mark_running(L, name, true);
        const int status = lua_pcall(thread, 0, 1, 0);
        mark_running(L, name, false);
        lua_xmove(thread, L, 1);
        if (status != LUA_OK) {
            lua_error(L);
        }
        // Nothing given back is kept as true, as Luau's own require keeps it,
        // so that the script is not run again.
        if (lua_isnil(L, -1)) {
            lua_pop(L, 1);
            lua_pushboolean(L, 1);
        }
        // The modules' table is under the thread and what it gave back.
        lua_pushvalue(L, -1);
        lua_setfield(L, -4, name.c_str());
        return 1;
    }

    static bool running_now(lua_State* L, const std::string& name) {
        lua_getfield(L, LUA_REGISTRYINDEX, kRunning);
        lua_getfield(L, -1, name.c_str());
        const bool marked = !lua_isnil(L, -1);
        lua_pop(L, 2);
        return marked;
    }

    static void mark_running(lua_State* L, const std::string& name, bool marked) {
        lua_getfield(L, LUA_REGISTRYINDEX, kRunning);
        if (marked) {
            lua_pushboolean(L, 1);
        } else {
            lua_pushnil(L);
        }
        lua_setfield(L, -2, name.c_str());
        lua_pop(L, 1);
    }

    static float number_at(lua_State* L, int index) {
        return static_cast<float>(luaL_checknumber(L, index));
    }

    static float size_at(lua_State* L, int index) {
        return std::clamp(number_at(L, index), kSmallestText, kLargestText);
    }

    // A colour given as {r, g, b, a}, gamma-encoded, in linear light.
    static render::Rgba color_at(lua_State* L, int index) {
        index = lua_absindex(L, index);
        luaL_checktype(L, index, LUA_TTABLE);
        std::array<float, 4> parts{1.0F, 1.0F, 1.0F, 1.0F};
        for (int i = 0; i < 4; ++i) {
            lua_rawgeti(L, index, i + 1);
            if (lua_isnumber(L, -1) != 0) {
                parts.at(static_cast<std::size_t>(i)) =
                    std::clamp(static_cast<float>(lua_tonumber(L, -1)), 0.0F, 1.0F);
            } else if (!lua_isnil(L, -1) || i < 3) {
                luaL_error(L, "a colour is {r, g, b, a}, each a number from 0 to 1");
            }
            lua_pop(L, 1);
        }
        return {
            .r = linear(parts[0]),
            .g = linear(parts[1]),
            .b = linear(parts[2]),
            .a = parts[3],
        };
    }

    static std::string_view words_at(lua_State* L, int index) {
        std::size_t length = 0;
        const char* words = luaL_checklstring(L, index, &length);
        return {words, length};
    }

    // host.fill(left, top, right, bottom, color): its edges on the picture's
    // pixels, so that it is sharp, and two that meet meet there.
    static int fill(lua_State* L) {
        Running& running = of(L);
        const auto edge = [&](int index) {
            return std::round(number_at(L, index) * running.scale);
        };
        running.put({
            .kind = render::Quad::Kind::Fill,
            .left = edge(1),
            .top = edge(2),
            .right = edge(3),
            .bottom = edge(4),
            .color = color_at(L, 5),
            .page = 0,
            .u0 = 0.0F,
            .v0 = 0.0F,
            .u1 = 0.0F,
            .v1 = 0.0F,
            .weight = 0.0F,
        });
        return 0;
    }

    // Adds a quad to what is drawn, cut to the clip box if there is one: a
    // glyph's field cut with it, in step.
    void put(render::Quad quad) {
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
        drawn.push_back(quad);
    }

    // host.clip(left, top, right, bottom): what is drawn from now on is cut
    // to that box, and to the clip box before it, until host.unclip().
    static int clip(lua_State* L) {
        Running& running = of(L);
        const auto edge = [&](int index) {
            return std::round(number_at(L, index) * running.scale);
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

    // host.unclip(): what is drawn is cut as it was before the last clip.
    static int unclip(lua_State* L) {
        Running& running = of(L);
        if (running.clips.empty()) {
            luaL_error(L, "host.unclip: nothing is clipped");
        }
        running.clips.pop_back();
        return 0;
    }

    // host.text_input(wanted): whether the scripts want text typed, as a
    // field with the focus does.
    static int text_input(lua_State* L) {
        of(L).wants_text = lua_toboolean(L, 1) != 0;
        return 0;
    }

    // host.request({ what = NAME, ... }): asks the game for something.
    static int request(lua_State* L) {
        luaL_checktype(L, 1, LUA_TTABLE);
        const record::Value with = value_at(L, 1);
        const auto* map = with.as<record::Map>();
        const record::Value* named = map != nullptr ? map->find("what") : nullptr;
        const std::string* what = named != nullptr ? named->as<std::string>() : nullptr;
        std::optional<Request> asked =
            what != nullptr ? asked_of(static_cast<const Request*>(nullptr), *what, with)
                            : std::nullopt;
        if (!asked) {
            luaL_error(L, "host.request: that is nothing there is to ask, or not all that goes "
                          "with it: see interface/requests.h");
        }
        of(L).requests.push_back(std::move(*asked));
        return 0;
    }

    // The colour of the effect at `index`: its color field.
    static render::Rgba effect_color(lua_State* L, int index) {
        lua_getfield(L, index, "color");
        if (lua_isnil(L, -1)) {
            luaL_error(L, "an effect has a color");
        }
        const render::Rgba color = color_at(L, -1);
        lua_pop(L, 1);
        return color;
    }

    // A number of points from a field of the table at `index`, or `otherwise`
    // if it has none, made pixels.
    static float field_at(lua_State* L, int index, const char* name, float otherwise, float scale) {
        lua_getfield(L, index, name);
        float value = otherwise * scale;
        if (lua_isnumber(L, -1) != 0) {
            value = static_cast<float>(lua_tonumber(L, -1)) * scale;
        } else if (!lua_isnil(L, -1)) {
            luaL_error(L, "an effect's %s is a number", name);
        }
        lua_pop(L, 1);
        return value;
    }

    // The effects host.text is given at `index` (see host.h), in the order
    // they are drawn: a glow, a shadow, an outline. Each is the line's glyphs
    // again, heavier, softer, moved; the shadow and the glow are of the
    // outlined glyphs. Their weight and softness are kept within what the
    // fields reach, past which a glyph's whole box would be covered.
    static std::vector<Effect> effects_at(lua_State* L, int index, const text::Line& line,
                                          float scale) {
        std::vector<Effect> effects;
        if (lua_isnoneornil(L, index)) {
            return effects;
        }
        luaL_checktype(L, index, LUA_TTABLE);
        const auto kept = [&](Effect effect) {
            effect.weight = std::min(effect.weight, line.reach - 0.5F);
            effect.softness =
                std::clamp(effect.softness, 0.0F,
                           std::max(0.0F, (2.0F * (line.reach - effect.weight)) - 1.0F));
            return effect;
        };
        float outline = 0.0F;
        lua_getfield(L, index, "outline");
        if (!lua_isnil(L, -1)) {
            outline = std::max(0.0F, field_at(L, -1, "width", 1.0F, scale));
        }
        lua_pop(L, 1);
        const float under = line.weight + outline;
        lua_getfield(L, index, "glow");
        if (!lua_isnil(L, -1)) {
            const float width = std::max(0.0F, field_at(L, -1, "width", 4.0F, scale));
            effects.push_back(kept({
                .color = effect_color(L, -1),
                .weight = under + (width / 2.0F),
                .softness = width,
                .x = 0.0F,
                .y = 0.0F,
            }));
        }
        lua_pop(L, 1);
        lua_getfield(L, index, "shadow");
        if (!lua_isnil(L, -1)) {
            effects.push_back(kept({
                .color = effect_color(L, -1),
                .weight = under,
                .softness = std::max(0.0F, field_at(L, -1, "softness", 0.0F, scale)),
                .x = field_at(L, -1, "x", 1.0F, scale),
                .y = field_at(L, -1, "y", 1.0F, scale),
            }));
        }
        lua_pop(L, 1);
        if (outline > 0.0F) {
            lua_getfield(L, index, "outline");
            effects.push_back(kept({
                .color = effect_color(L, -1),
                .weight = under,
                .softness = 0.0F,
                .x = 0.0F,
                .y = 0.0F,
            }));
            lua_pop(L, 1);
        }
        return effects;
    }

    // host.text(x, baseline, words, size, color, effects): how wide it is.
    static int draw_text(lua_State* L) {
        Running& running = of(L);
        const float scale = running.scale;
        const text::Line line =
            text::lay_out(running.fonts, running.face, words_at(L, 3), size_at(L, 4) * scale,
                          number_at(L, 1) * scale, number_at(L, 2) * scale);
        const render::Rgba color = color_at(L, 5);
        std::vector<render::Quad> glyphs;
        for (const Effect& effect : effects_at(L, 6, line, scale)) {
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
            running.put(glyph);
        }
        lua_pushnumber(L, static_cast<double>(line.width / scale));
        return 1;
    }

    // host.measure(words, size): how wide a line would be.
    static int measure(lua_State* L) {
        const Running& running = of(L);
        const float scale = running.scale;
        lua_pushnumber(L,
                       static_cast<double>(text::width_of(running.fonts.face(running.face),
                                                          words_at(L, 1), size_at(L, 2) * scale) /
                                           scale));
        return 1;
    }

    // host.metrics(size): ascent, descent and gap, in pixels, each a distance.
    static int metrics(lua_State* L) {
        const Running& running = of(L);
        const text::Face& shape = running.fonts.face(running.face);
        const float size = size_at(L, 1);
        lua_pushnumber(L, static_cast<double>(shape.ascent() * size));
        lua_pushnumber(L, static_cast<double>(-shape.descent() * size));
        lua_pushnumber(L, static_cast<double>(shape.line_gap() * size));
        return 3;
    }

    // The host's table, kept as "@host" for require to give, and the
    // settings' as "@settings".
    static void register_host(lua_State* L) {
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

    // A function the host gives the scripts, and its type, as Luau writes it.
    struct HostFunction {
        const char* name;
        lua_CFunction function;
        const char* type;
    };
    static constexpr std::array<HostFunction, 8> kFunctions = {
        HostFunction{
            .name = "fill",
            .function = fill,
            .type =
                "(left: number, top: number, right: number, bottom: number, color: Color) -> ()",
        },
        HostFunction{
            .name = "text",
            .function = draw_text,
            .type = "(x: number, baseline: number, words: string, size: number, color: Color, "
                    "effects: Effects?) -> number",
        },
        HostFunction{
            .name = "measure",
            .function = measure,
            .type = "(words: string, size: number) -> number",
        },
        HostFunction{
            .name = "metrics",
            .function = metrics,
            .type = "(size: number) -> (number, number, number)",
        },
        HostFunction{
            .name = "clip",
            .function = clip,
            .type = "(left: number, top: number, right: number, bottom: number) -> ()",
        },
        HostFunction{.name = "unclip", .function = unclip, .type = "() -> ()"},
        HostFunction{
            .name = "text_input",
            .function = text_input,
            .type = "(wanted: boolean) -> ()",
        },
        HostFunction{
            .name = "request",
            .function = request,
            .type = "(asked: Request) -> ()",
        },
    };
};

std::string host_types() {
    std::string types = R"(--!strict
-- What require("@host") gives the interface's scripts, for the type checker
-- and for editors. Written by `ersatsz-luaucheck --write` from
-- src/interface/host.cpp and host.h: change it there.

-- A colour as it is picked, {r, g, b, a}, each from 0 to 1; a is 1 if it is
-- left out.
export type Color = { number }
-- What host.text may draw under a line of text, with sizes in points.
export type Outline = { color: Color, width: number? }
export type Shadow = { color: Color, x: number?, y: number?, softness: number? }
export type Glow = { color: Color, width: number? }
export type Effects = { outline: Outline?, shadow: Shadow?, glow: Glow? }

-- What the client says of how things stand: Facts, and what it is made of
-- (src/interface/facts.h, which says what each is).
)";
    Types written;
    static_cast<void>(written.of<Facts>());
    types += written.declared();
    types += R"(
-- What a script may ask of the game, with host.request
-- (src/interface/requests.h, which says what each is).
export type Request =
)";
    types += request_type(written, static_cast<const Request*>(nullptr));
    types += R"(
-- An event from the player's devices, a type for each kind, with only the
-- fields of that kind: see interface::Event.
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
        field(kAt, ", x: number, y: number");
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
-- What an entry gives back.
export type Entry = {
    frame: (facts: Facts, width: number, height: number) -> (),
    event: ((event: Event) -> boolean)?,
}

export type Host = {
)";
    for (const Host::Running::HostFunction& function : Host::Running::kFunctions) {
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
    : running_(std::make_unique<Running>(std::move(folder), std::move(entry), fonts, face)) {
    running_->start();
    running_->next_look = Clock::now() + kLookEvery;
}

Host::~Host() = default;

void Host::poll() {
    if (Clock::now() < running_->next_look) {
        return;
    }
    running_->next_look = Clock::now() + kLookEvery;
    look();
}

void Host::look() {
    if (stamp_of(running_->folder) != running_->stamp) {
        running_->start();
    }
}

void Host::frame(const Facts& facts, float width, float height, float scale,
                 std::vector<render::Quad>& overlay) {
    running_->frame(facts, width, height, std::max(scale, 0.01F), overlay);
}

bool Host::event(const Event& event) {
    return running_->event(event);
}

bool Host::wants_text() const {
    return running_->state != nullptr && running_->wants_text;
}

std::vector<Request> Host::take_requests() {
    return std::exchange(running_->requests, {});
}

const std::string& Host::error() const {
    return running_->error;
}

} // namespace interface
