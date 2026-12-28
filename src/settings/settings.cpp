#include "settings/settings.h"

#include "files/files.h"
#include "logging/logging.h"
#include "lua.h"
#include "luacode.h"
#include "lualib.h"
#include "timing/timing.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <map>
#include <memory>
#include <system_error>
#include <variant>

namespace settings {

constinit const File kSettings(
    "The game's settings. The game reads this file when it starts, and again whenever the\n"
    "file changes; settings marked (at start) only change at the next start. A line that\n"
    "starts with -- shows a setting's default: remove the -- to change it. The game\n"
    "rewrites this file each time it starts. It keeps the values set here, but not other\n"
    "comments.");

// Has access to the declarations in a file.
struct Reader {
    static std::vector<const Section*> get_sections(const File& file) {
        std::vector<const Section*> list;
        for (const Section* section = file.first_section_; section != nullptr;
             section = section->get_next()) {
            list.push_back(section);
        }
        return list;
    }

    static std::vector<const Setting*> get_settings(const File& file) {
        std::vector<const Setting*> list;
        for (const Setting* setting = file.first_setting_; setting != nullptr;
             setting = setting->get_next()) {
            list.push_back(setting);
        }
        return list;
    }
};

namespace {

const logging::Tag kLog("settings");

bool is_plain_name(const char* name) {
    if (name == nullptr || *name < 'a' || *name > 'z') {
        return false;
    }
    for (const char* c = name; *c != '\0'; ++c) {
        if ((*c < 'a' || *c > 'z') && (*c < '0' || *c > '9') && *c != '_') {
            return false;
        }
    }
    return true;
}

void require_plain_name(const char* what, const char* name) noexcept {
    if (!is_plain_name(name)) {
        logging::log_error(kLog,
                           "the {} \"{}\" must start with a letter and have only a-z, 0-9 and _",
                           what, name);
        std::abort();
    }
}

// By name, because the order of declarations depends on the linker.
std::vector<const Section*> sort_sections(const File& file) {
    std::vector<const Section*> list = Reader::get_sections(file);
    std::ranges::sort(list, [](const Section* a, const Section* b) {
        return std::strcmp(a->get_name(), b->get_name()) < 0;
    });
    return list;
}

std::vector<const Setting*> get_settings(const Section& section) {
    std::vector<const Setting*> list;
    for (const Setting* setting : Reader::get_settings(section.get_file())) {
        if (&setting->get_section() == &section) {
            list.push_back(setting);
        }
    }
    return list;
}

const Section* find_section(const File& file, const std::string& name) {
    for (const Section* section : Reader::get_sections(file)) {
        if (name == section->get_name()) {
            return section;
        }
    }
    return nullptr;
}

const Setting* find_setting(const Section& section, const std::string& key) {
    for (const Setting* setting : Reader::get_settings(section.get_file())) {
        if (&setting->get_section() == &section && key == setting->get_key()) {
            return setting;
        }
    }
    return nullptr;
}

std::string write_quoted(const std::string& text) {
    std::string out = "\"";
    for (const char c : text) {
        if (c == '"' || c == '\\') {
            out += '\\';
        }
        if (c == '\n') {
            out += "\\n";
        } else {
            out += c;
        }
    }
    return out + "\"";
}

struct ValueWriter {
    std::optional<std::string> operator()(double number) const {
        if (!std::isfinite(number)) {
            return std::nullopt;
        }
        std::array<char, 32> text{};
        const auto [end, failed] = std::to_chars(text.data(), text.data() + text.size(), number);
        if (failed != std::errc()) {
            return std::nullopt;
        }
        return std::string(text.data(), end);
    }
    std::optional<std::string> operator()(bool boolean) const {
        return boolean ? "true" : "false";
    }
    std::optional<std::string> operator()(const std::string& text) const {
        return write_quoted(text);
    }
    std::optional<std::string> operator()(const Value::Texts& texts) const {
        std::string out;
        for (const std::string& text : texts) {
            out += out.empty() ? "{ " : ", ";
            out += write_quoted(text);
        }
        return out.empty() ? "{}" : out + " }";
    }
    std::optional<std::string> operator()(const Value::Other& /*other*/) const {
        return std::nullopt;
    }
};

// As Luau source. Returns nothing if that is impossible.
std::optional<std::string> write_value(const Value& value) {
    return std::visit(ValueWriter(), value.content);
}

std::string describe_value(const Value& value) {
    if (const Value::Other* other = std::get_if<Value::Other>(&value.content)) {
        return "a " + other->kind;
    }
    return write_value(value).value_or("?");
}

// Adds a * if it is not the default.
std::string describe_marked_value(const Setting& setting, const Value& value) {
    return describe_value(value) + (value == setting.get_default() ? "" : "*");
}

void report(const std::string& where, const std::string& why) {
    logging::log_warning(kLog, "{} ignored: {}", where, why);
}

// The values in a file, by section and setting.
using Document = std::map<std::string, std::map<std::string, Value>>;

constexpr auto kMaxRunTime = std::chrono::milliseconds(250);

// Luau calls this regularly while a script runs.
void check_deadline(lua_State* state, int /*gc*/) {
    const auto* deadline = static_cast<const timing::Deadline*>(lua_callbacks(state)->userdata);
    if (deadline != nullptr && deadline->has_passed()) {
        lua_callbacks(state)->userdata = nullptr;
        luaL_error(state, "took longer than %d ms", static_cast<int>(kMaxRunTime.count()));
    }
}

// Reads a list of texts. Other tables become Value::Other.
Value read_table(lua_State* state, int index) {
    const int count = lua_objlen(state, index);
    Value::Texts texts;
    for (int i = 1; i <= count; ++i) {
        lua_rawgeti(state, index, i);
        if (lua_type(state, -1) == LUA_TSTRING) {
            texts.emplace_back(lua_tostring(state, -1));
        }
        lua_pop(state, 1);
    }
    std::size_t entries = 0;
    lua_pushnil(state);
    while (lua_next(state, index) != 0) {
        entries += 1;
        lua_pop(state, 1);
    }
    if (texts.size() != entries) {
        return {Value::Other{"table that is not a list of strings"}};
    }
    return {std::move(texts)};
}

Value read_value(lua_State* state, int index) {
    switch (lua_type(state, index)) {
    case LUA_TNUMBER:
        return {lua_tonumber(state, index)};
    case LUA_TBOOLEAN:
        return {lua_toboolean(state, index) != 0};
    case LUA_TSTRING: {
        std::size_t length = 0;
        const char* text = lua_tolstring(state, index, &length);
        return {std::string(text, length)};
    }
    case LUA_TTABLE:
        return read_table(state, lua_absindex(state, index));
    default:
        return {Value::Other{luaL_typename(state, index)}};
    }
}

// Returns the values or an error message.
std::variant<Document, std::string> run_script(const std::string& name, const std::string& source) {
    std::size_t size = 0;
    const std::unique_ptr<char, decltype(&std::free)> bytecode(
        luau_compile(source.data(), source.size(), nullptr, &size), &std::free);
    if (bytecode == nullptr) {
        return std::string("could not be compiled");
    }
    const std::unique_ptr<lua_State, decltype(&lua_close)> owned(luaL_newstate(), &lua_close);
    lua_State* state = owned.get();
    const std::string chunk = "=" + name;
    if (luau_load(state, chunk.c_str(), bytecode.get(), size, 0) != 0) {
        return std::string(lua_tostring(state, -1));
    }
    const timing::Deadline deadline(kMaxRunTime);
    lua_callbacks(state)->userdata = const_cast<timing::Deadline*>(&deadline);
    lua_callbacks(state)->interrupt = check_deadline;
    if (lua_pcall(state, 0, 1, 0) != 0) {
        return std::string(lua_tostring(state, -1));
    }
    lua_callbacks(state)->interrupt = nullptr;
    lua_callbacks(state)->userdata = nullptr;
    if (!lua_istable(state, -1)) {
        return std::string("the file returned a ") + luaL_typename(state, -1) + ", not a table";
    }
    // From the last time the script worked.
    Document document;
    lua_pushnil(state);
    while (lua_next(state, -2) != 0) {
        if (lua_type(state, -2) != LUA_TSTRING) {
            report(std::string("a ") + luaL_typename(state, -2),
                   "the name of a section must be a string");
        } else if (!lua_istable(state, -1)) {
            report(lua_tostring(state, -2),
                   std::string("a ") + luaL_typename(state, -1) + ", not a table of settings");
        } else {
            std::map<std::string, Value>& section = document[lua_tostring(state, -2)];
            lua_pushnil(state);
            while (lua_next(state, -2) != 0) {
                if (lua_type(state, -2) == LUA_TSTRING) {
                    section[lua_tostring(state, -2)] = read_value(state, -1);
                } else {
                    report(std::string("a ") + luaL_typename(state, -2) + " in " +
                               lua_tostring(state, -4),
                           "the name of a setting must be a string");
                }
                lua_pop(state, 1);
            }
        }
        lua_pop(state, 1);
    }
    return document;
}

// For noticing changes to the file.
struct Stamp {
    bool present = false;
    std::filesystem::file_time_type time;
    std::uintmax_t size = 0;

    bool operator==(const Stamp&) const = default;
};

Stamp get_stamp(const std::filesystem::path& path) {
    Stamp stamp;
    std::error_code failed;
    stamp.time = std::filesystem::last_write_time(path, failed);
    if (failed) {
        return stamp;
    }
    stamp.size = std::filesystem::file_size(path, failed);
    stamp.present = !failed;
    return stamp;
}

struct FileState {
    std::optional<std::filesystem::path> path;
    Stamp stamp;
    timing::Deadline next_check;
    Document document;
    // False if the script failed, because writing would lose what is in it.
    bool can_write = false;
    // The expected values, for a note in the file.
    std::map<const Setting*, std::string> refused;
    // Changes that were already logged but need a restart.
    std::map<const Setting*, std::string> waiting;
};

FileState& get_state(const File& file) {
    static std::map<const File*, FileState> readings;
    return readings[&file];
}

// Sets `missing` if there is no file.
std::optional<Document> read_document(const std::filesystem::path& path, bool& missing) {
    std::error_code failed;
    missing = !std::filesystem::exists(path, failed);
    if (missing) {
        return std::nullopt;
    }
    const std::optional<std::string> source = files::read(path);
    if (!source) {
        report(path.string(), "the file could not be read");
        return std::nullopt;
    }
    std::variant<Document, std::string> result = run_script(path.filename().string(), *source);
    if (const std::string* why = std::get_if<std::string>(&result)) {
        report(path.string(), *why);
        return std::nullopt;
    }
    logging::log_info(kLog, "read from {}", path.string());
    return std::get<Document>(std::move(result));
}

// Uses the default for missing values, and the current value for invalid ones.
void prepare_settings(const File& file, const Document* document) {
    std::map<const Setting*, std::string>& refused = get_state(file).refused;
    refused.clear();
    for (const Setting* setting : Reader::get_settings(file)) {
        setting->prepare_default();
    }
    if (document == nullptr) {
        return;
    }
    for (const auto& [name, body] : *document) {
        const Section* section = find_section(file, name);
        if (section == nullptr) {
            report(name, "unknown section");
            continue;
        }
        for (const auto& [key, value] : body) {
            const Setting* setting = find_setting(*section, key);
            std::string where = name;
            where += '.';
            where += key;
            if (setting == nullptr) {
                report(where, "unknown setting");
                continue;
            }
            if (!setting->prepare(value)) {
                std::string why = describe_value(value);
                why += " is not ";
                why += setting->describe_expected();
                report(where, why);
                refused[setting] = setting->describe_expected();
                setting->prepare_current();
            }
        }
    }
}

void write_comment(std::string& out, const char* indent, const std::string& text) {
    std::size_t start = 0;
    for (;;) {
        const std::size_t end = text.find('\n', start);
        out += indent;
        out += end == start ? "--" : "-- ";
        out += text.substr(start, end == std::string::npos ? std::string::npos : end - start);
        out += '\n';
        if (end == std::string::npos) {
            return;
        }
        start = end + 1;
    }
}

// Settings at their default are commented out. `body` has the values of the
// section.
void write_setting(std::string& out, const Setting& setting,
                   const std::map<std::string, Value>* body) {
    std::string help = setting.get_help();
    if (setting.get_reload() == Reload::AtStart) {
        help += " (at start)";
    }
    write_comment(out, "        ", help);
    const std::string default_value = write_value(setting.get_default()).value_or("?");
    const auto& refused = get_state(setting.get_section().get_file()).refused;
    const auto why = refused.find(&setting);
    const bool at_default = why == refused.end() && setting.get_prepared() == setting.get_default();
    std::optional<std::string> value_text;
    if (body != nullptr) {
        if (const auto found = body->find(setting.get_key()); found != body->end()) {
            value_text = write_value(found->second);
        }
    }
    out += "        ";
    if (!value_text || at_default) {
        out += "-- ";
    }
    out += setting.get_key();
    out += " = ";
    if (!value_text || at_default) {
        out += default_value;
        out += ",\n";
        return;
    }
    out += *value_text;
    out += ", -- default ";
    out += default_value;
    if (why != refused.end()) {
        out += "; ignored: must be ";
        out += why->second;
    }
    out += '\n';
}

std::string make_file_text(const File& file, const Document* document) {
    std::string out;
    write_comment(out, "", file.get_about());
    out += "return {\n";
    for (const Section* section : sort_sections(file)) {
        const std::map<std::string, Value>* body = nullptr;
        if (document != nullptr) {
            if (const auto found = document->find(section->get_name()); found != document->end()) {
                body = &found->second;
            }
        }
        out += '\n';
        write_comment(out, "    ", section->get_help());
        out += "    ";
        out += section->get_name();
        out += " = {\n";
        for (const Setting* setting : get_settings(*section)) {
            write_setting(out, *setting, body);
        }
        out += "    },\n";
    }
    out += "}\n";
    return out;
}

// Keeps a file that could not be read.
void update_file(const File& file, const std::filesystem::path& path, const Document* document,
                 bool missing) {
    if (document == nullptr && !missing) {
        return;
    }
    const std::string text = make_file_text(file, document);
    if (!missing && files::read(path) == text) {
        return;
    }
    if (!files::write(path, text)) {
        logging::log_error(kLog, "could not write {}", path.string());
        return;
    }
    logging::log_info(kLog, "wrote {}", path.string());
}

void log_changed_settings(const File& file) {
    for (const Section* section : sort_sections(file)) {
        std::string line;
        for (const Setting* setting : get_settings(*section)) {
            if (!(setting->get_current() == setting->get_default())) {
                line += (line.empty() ? "" : " ") + std::string(setting->get_key()) + "=" +
                        describe_marked_value(*setting, setting->get_current());
            }
        }
        if (!line.empty()) {
            logging::log_info(kLog, "{}: {}", section->get_name(), line);
        }
    }
}

void apply_file(const File& file, const std::filesystem::path& path) {
    bool missing = false;
    std::optional<Document> document = read_document(path, missing);
    FileState& reading = get_state(file);
    reading.can_write = document.has_value() || missing;
    if (!document) {
        return;
    }
    reading.document = *std::move(document);
    prepare_settings(file, &reading.document);
    std::map<const Setting*, std::string>& waiting = reading.waiting;
    for (const Setting* setting : Reader::get_settings(file)) {
        if (!setting->has_change()) {
            waiting.erase(setting);
            continue;
        }
        const std::string where =
            std::string(setting->get_section().get_name()) + "." + setting->get_key();
        const std::string from = describe_marked_value(*setting, setting->get_current());
        const std::string to = describe_marked_value(*setting, setting->get_prepared());
        if (setting->get_reload() == Reload::AtStart) {
            if (waiting[setting] != to) {
                waiting[setting] = to;
                logging::log_info(kLog, "{}: {} -> {} at the next start", where, from, to);
            }
            continue;
        }
        logging::log_info(kLog, "{}: {} -> {}", where, from, to);
        setting->commit();
        setting->get_section().add_change();
    }
}

} // namespace

Section::Section(const File& file, const char* name, const char* help) noexcept
    : file_(file), name_(name), help_(help) {
    require_plain_name("section", name);
    if (file.last_section_ == nullptr) {
        file.first_section_ = this;
    } else {
        file.last_section_->next_ = this;
    }
    file.last_section_ = this;
}

Setting::Setting(const Section& section, const char* key, const char* help, Reload reload) noexcept
    : section_(section), key_(key), help_(help), reload_(reload) {
    require_plain_name("setting", key);
    const File& file = section.get_file();
    if (file.last_setting_ == nullptr) {
        file.first_setting_ = this;
    } else {
        file.last_setting_->next_ = this;
    }
    file.last_setting_ = this;
}

std::string NamedSetting::describe_expected() const {
    std::string list;
    for (std::size_t i = 0; i < count_; ++i) {
        if (i > 0) {
            list += i + 1 == count_ ? " or " : ", ";
        }
        list += '"';
        list += names_.at(i);
        list += '"';
    }
    return list;
}

bool NamedSetting::prepare(const Value& value) const {
    const std::string* text = std::get_if<std::string>(&value.content);
    for (std::size_t i = 0; text != nullptr && i < count_; ++i) {
        if (*text == names_.at(i)) {
            prepared_ = i;
            return true;
        }
    }
    return false;
}

Description NamedSetting::describe() const {
    Description description{
        .kind = Description::Kind::Choice,
        .min = 0.0F,
        .max = 0.0F,
        .names = {},
    };
    for (std::size_t i = 0; i < count_; ++i) {
        description.names.emplace_back(names_.at(i));
    }
    return description;
}

void NamedSetting::add_name(const char* name, bool is_default) noexcept {
    if (count_ == kMaxNames) {
        logging::log_error(kLog, "the setting \"{}\" has too many choices", get_key());
        std::abort();
    }
    names_[count_] = name;
    if (is_default) {
        default_ = count_;
        value_ = count_;
        prepared_ = count_;
    }
    count_ += 1;
}

Number::Number(const Section& section, const char* key, float default_value, float min, float max,
               const char* help, Reload reload, Digits digits) noexcept
    : Setting(section, key, help, reload), default_(default_value), min_(min), max_(max),
      digits_(digits), value_(default_value), prepared_(default_value) {}

Value Number::convert_to_value(float value) {
    std::array<char, 32> text{};
    const char* const end = std::to_chars(text.data(), text.data() + text.size(), value).ptr;
    double read = 0.0;
    std::from_chars(text.data(), end, read);
    return {read};
}

std::string Number::describe_expected() const {
    std::array<char, 64> text{};
    std::snprintf(text.data(), text.size(), "a number from %g to %g", static_cast<double>(min_),
                  static_cast<double>(max_));
    return text.data();
}

bool Number::prepare(const Value& value) const {
    const double* number = std::get_if<double>(&value.content);
    if (number == nullptr || !std::isfinite(*number)) {
        return false;
    }
    const auto rounded =
        static_cast<float>(digits_ == Digits::Whole ? std::round(*number) : *number);
    if (rounded < min_ || rounded > max_) {
        return false;
    }
    prepared_ = rounded;
    return true;
}

Boolean::Boolean(const Section& section, const char* key, bool default_value, const char* help,
                 Reload reload) noexcept
    : Setting(section, key, help, reload), default_(default_value), value_(default_value),
      prepared_(default_value) {}

bool Boolean::prepare(const Value& value) const {
    const bool* boolean = std::get_if<bool>(&value.content);
    if (boolean == nullptr) {
        return false;
    }
    prepared_ = *boolean;
    return true;
}

void load(const std::optional<std::filesystem::path>& path, const File& file) {
    require_main_thread();
    // Starts from the defaults, which then replace invalid values.
    const auto commit = [&] {
        for (const Setting* setting : Reader::get_settings(file)) {
            if (setting->has_change()) {
                setting->commit();
                setting->get_section().add_change();
            }
        }
    };
    prepare_settings(file, nullptr);
    commit();
    std::optional<Document> document;
    bool missing = false;
    if (path) {
        document = read_document(*path, missing);
    }
    prepare_settings(file, document ? &*document : nullptr);
    commit();
    FileState& reading = get_state(file);
    reading.path = path;
    reading.waiting.clear();
    if (path) {
        update_file(file, *path, document ? &*document : nullptr, missing);
        reading.stamp = get_stamp(*path);
        reading.next_check = {};
        reading.can_write = document.has_value() || missing;
        reading.document = std::move(document).value_or(Document());
    }
    log_changed_settings(file);
}

void poll(const File& file) {
    require_main_thread();
    FileState& reading = get_state(file);
    if (!reading.path || !reading.next_check.has_passed()) {
        return;
    }
    reading.next_check = timing::Deadline(std::chrono::milliseconds(500));
    reload(file);
}

void reload(const File& file) {
    require_main_thread();
    FileState& reading = get_state(file);
    if (!reading.path) {
        return;
    }
    const Stamp stamp = get_stamp(*reading.path);
    if (stamp == reading.stamp) {
        return;
    }
    reading.stamp = stamp;
    // If the file was deleted, the settings stay.
    if (stamp.present) {
        apply_file(file, *reading.path);
    }
}

std::vector<std::pair<const Section*, std::vector<const Setting*>>>
collect_settings(const File& file) {
    require_main_thread();
    std::vector<std::pair<const Section*, std::vector<const Setting*>>> list;
    for (const Section* section : sort_sections(file)) {
        list.emplace_back(section, get_settings(*section));
    }
    return list;
}

std::optional<std::string> set(const Setting& setting, const Value& value, bool keep) {
    require_main_thread();
    if (!setting.prepare(value)) {
        return describe_value(value) + " is not " + setting.describe_expected();
    }
    if (setting.get_reload() == Reload::Live && setting.has_change()) {
        setting.commit();
        setting.get_section().add_change();
    }
    const File& file = setting.get_section().get_file();
    FileState& reading = get_state(file);
    if (!keep || !reading.path) {
        return std::nullopt;
    }
    if (!reading.can_write) {
        return "changed for now, but not saved: the settings file has an error";
    }
    if (get_stamp(*reading.path) != reading.stamp) {
        return "changed for now, but not saved: the settings file has changed since it was last "
               "read";
    }
    reading.document[setting.get_section().get_name()][setting.get_key()] = value;
    // Writing uses the prepared values. The new stamp keeps it from being read
    // again.
    prepare_settings(file, &reading.document);
    update_file(file, *reading.path, &reading.document, false);
    reading.stamp = get_stamp(*reading.path);
    return std::nullopt;
}

std::uint32_t count_changes(const File& file) {
    require_main_thread();
    std::uint32_t total = 0;
    for (const Section* section : Reader::get_sections(file)) {
        total += section->count_changes();
    }
    return total;
}

} // namespace settings
