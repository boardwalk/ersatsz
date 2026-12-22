#include "settings/settings.h"

#include "files/files.h"
#include "logging/logging.h"
#include "lua.h"
#include "luacode.h"
#include "lualib.h"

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

namespace settings {

constinit const File kSettings(
    "The client's own tuning. Read when the client starts, and again whenever this file\n"
    "changes; a setting marked (at start) keeps the value the client started with. A\n"
    "setting commented out is at its default, which it shows: take the -- away to set it.\n"
    "The client writes this file afresh each time it starts, with every setting it has\n"
    "and what each does, keeping the values set here; other comments are not kept.");

// What the functions below see of a file's declarations.
struct Reader {
    static std::vector<const Section*> sections(const File& file) {
        std::vector<const Section*> list;
        for (const Section* section = file.first_section_; section != nullptr;
             section = section->next()) {
            list.push_back(section);
        }
        return list;
    }

    static std::vector<const Setting*> settings(const File& file) {
        std::vector<const Setting*> list;
        for (const Setting* setting = file.first_setting_; setting != nullptr;
             setting = setting->next()) {
            list.push_back(setting);
        }
        return list;
    }
};

namespace {

const logging::Tag kLog("settings");

// Whether a name can be written in the file as it is: a lower-case word or
// words joined by '_'.
bool plain_name(const char* name) {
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

void require_plain(const char* what, const char* name) noexcept {
    if (!plain_name(name)) {
        logging::error(kLog, "the {} \"{}\" is not a plain name", what, name);
        std::abort();
    }
}

// Sections in the order of their names, so that the file and what is
// reported come out the same whatever order the program was linked in.
std::vector<const Section*> sorted_sections(const File& file) {
    std::vector<const Section*> list = Reader::sections(file);
    std::ranges::sort(list, [](const Section* a, const Section* b) {
        return std::strcmp(a->name(), b->name()) < 0;
    });
    return list;
}

// A section's settings in the order they were declared.
std::vector<const Setting*> settings_of(const Section& section) {
    std::vector<const Setting*> list;
    for (const Setting* setting : Reader::settings(section.file())) {
        if (&setting->section() == &section) {
            list.push_back(setting);
        }
    }
    return list;
}

const Section* find_section(const File& file, const std::string& name) {
    for (const Section* section : Reader::sections(file)) {
        if (name == section->name()) {
            return section;
        }
    }
    return nullptr;
}

const Setting* find_setting(const Section& section, const std::string& key) {
    for (const Setting* setting : Reader::settings(section.file())) {
        if (&setting->section() == &section && key == setting->key()) {
            return setting;
        }
    }
    return nullptr;
}

// A piece of text as Luau would write it.
std::string quoted(const std::string& text) {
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

// A value as Luau would write it, or nothing if it cannot be written.
std::optional<std::string> written(const Given& given) {
    if (const double* number = std::get_if<double>(&given.value)) {
        if (!std::isfinite(*number)) {
            return std::nullopt;
        }
        // The shortest text that reads back as the same number.
        std::array<char, 32> text{};
        const auto [end, failed] = std::to_chars(text.data(), text.data() + text.size(), *number);
        if (failed != std::errc()) {
            return std::nullopt;
        }
        return std::string(text.data(), end);
    }
    if (const bool* truth = std::get_if<bool>(&given.value)) {
        return *truth ? "true" : "false";
    }
    if (const std::string* text = std::get_if<std::string>(&given.value)) {
        return quoted(*text);
    }
    if (const Given::Texts* texts = std::get_if<Given::Texts>(&given.value)) {
        std::string out;
        for (const std::string& text : *texts) {
            out += out.empty() ? "{ " : ", ";
            out += quoted(text);
        }
        return out.empty() ? "{}" : out + " }";
    }
    return std::nullopt;
}

// A value as it is reported.
std::string shown(const Given& given) {
    if (const Given::Other* other = std::get_if<Given::Other>(&given.value)) {
        return "a " + other->kind;
    }
    return written(given).value_or("?");
}

// A value as it is reported, marked with a * when it is not the setting's
// default.
std::string marked(const Setting& setting, const Given& given) {
    return shown(given) + (given == setting.fallback() ? "" : "*");
}

void report(const std::string& where, const std::string& why) {
    logging::warn(kLog, "{} ignored: {}", where, why);
}

// What a file gives: each section's settings, by name, as it gives them.
using Document = std::map<std::string, std::map<std::string, Given>>;

// How long the file's script may run for.
constexpr auto kRunFor = std::chrono::milliseconds(250);

using Clock = std::chrono::steady_clock;

// Stops a script that has run past the time it was given.
void interrupt(lua_State* state, int /*gc*/) {
    const auto* deadline = static_cast<const Clock::time_point*>(lua_callbacks(state)->userdata);
    if (deadline != nullptr && Clock::now() > *deadline) {
        lua_callbacks(state)->userdata = nullptr;
        luaL_error(state, "took longer than %d ms", static_cast<int>(kRunFor.count()));
    }
}

// A table in a section, as a value the file gives: a list of pieces of text,
// if that is all it is.
Given table_at(lua_State* state, int index) {
    const int count = lua_objlen(state, index);
    Given::Texts texts;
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
        return {Given::Other{"table that is not a list of texts"}};
    }
    return {std::move(texts)};
}

// What a table's entry is, as a value the file gives.
Given given_at(lua_State* state, int index) {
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
        return table_at(state, lua_absindex(state, index));
    default:
        return {Given::Other{luaL_typename(state, index)}};
    }
}

// The document a script gives, or why there is none.
std::variant<Document, std::string> run(const std::string& name, const std::string& source) {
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
    const Clock::time_point deadline = Clock::now() + kRunFor;
    lua_callbacks(state)->userdata = const_cast<Clock::time_point*>(&deadline);
    lua_callbacks(state)->interrupt = interrupt;
    if (lua_pcall(state, 0, 1, 0) != 0) {
        return std::string(lua_tostring(state, -1));
    }
    lua_callbacks(state)->interrupt = nullptr;
    lua_callbacks(state)->userdata = nullptr;
    if (!lua_istable(state, -1)) {
        return std::string("it gives back ") + luaL_typename(state, -1) + ", not a table";
    }
    Document document;
    lua_pushnil(state);
    while (lua_next(state, -2) != 0) {
        // The section's name at -2 and its table at -1.
        if (lua_type(state, -2) != LUA_TSTRING) {
            report(std::string("a ") + luaL_typename(state, -2), "not the name of a section");
        } else if (!lua_istable(state, -1)) {
            report(lua_tostring(state, -2),
                   std::string("a ") + luaL_typename(state, -1) + ", not a table of settings");
        } else {
            std::map<std::string, Given>& section = document[lua_tostring(state, -2)];
            lua_pushnil(state);
            while (lua_next(state, -2) != 0) {
                if (lua_type(state, -2) == LUA_TSTRING) {
                    section[lua_tostring(state, -2)] = given_at(state, -1);
                } else {
                    report(std::string("a ") + luaL_typename(state, -2) + " in " +
                               lua_tostring(state, -4),
                           "not the name of a setting");
                }
                lua_pop(state, 1);
            }
        }
        lua_pop(state, 1);
    }
    return document;
}

// The file, and when it was last seen.
struct Stamp {
    bool present = false;
    std::filesystem::file_time_type time;
    std::uintmax_t size = 0;

    bool operator==(const Stamp&) const = default;
};

Stamp stamp_of(const std::filesystem::path& path) {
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

// How a file of settings was last read.
struct Reading {
    // Where it is, if there is one to read.
    std::optional<std::filesystem::path> path;
    Stamp stamp;
    Clock::time_point next_look;
    // What it last gave, when it could be run; and whether it could be the
    // last time it was read, or was missing. If not, it is not written while
    // the client runs: what is in it would be lost.
    Document document;
    bool readable = false;
    // Why each setting whose value the file gave was refused, for the file to
    // say beside it.
    std::map<const Setting*, std::string> refused;
    // What each setting that waits for the next start was last said to be
    // waiting to become, so that saving again says nothing more.
    std::map<const Setting*, std::string> waiting;
};

Reading& reading_of(const File& file) {
    static std::map<const File*, Reading> readings;
    return readings[&file];
}

// The file's document, or nothing if there is none to use; `missing` says
// whether it is not there at all.
std::optional<Document> read(const std::filesystem::path& path, bool& missing) {
    std::error_code failed;
    missing = !std::filesystem::exists(path, failed);
    if (missing) {
        return std::nullopt;
    }
    const std::optional<std::string> source = files::read(path);
    if (!source) {
        report(path.string(), "it could not be read");
        return std::nullopt;
    }
    std::variant<Document, std::string> result = run(path.filename().string(), *source);
    if (const std::string* why = std::get_if<std::string>(&result)) {
        report(path.string(), *why);
        return std::nullopt;
    }
    logging::info(kLog, "read from {}", path.string());
    return std::get<Document>(std::move(result));
}

// Every setting's next value: the document's, the default for one it does not
// give, and the value in force for one it gives wrongly.
void stage(const File& file, const Document* document) {
    std::map<const Setting*, std::string>& refused = reading_of(file).refused;
    refused.clear();
    for (const Setting* setting : Reader::settings(file)) {
        setting->stage_default();
    }
    if (document == nullptr) {
        return;
    }
    for (const auto& [name, body] : *document) {
        const Section* section = find_section(file, name);
        if (section == nullptr) {
            report(name, "not a section");
            continue;
        }
        for (const auto& [key, given] : body) {
            const Setting* setting = find_setting(*section, key);
            std::string where = name;
            where += '.';
            where += key;
            if (setting == nullptr) {
                report(where, "not a setting");
                continue;
            }
            if (!setting->stage(given)) {
                std::string why = shown(given);
                why += " is not ";
                why += setting->expected();
                report(where, why);
                refused[setting] = setting->expected();
                setting->stage_current();
            }
        }
    }
}

// `text` as comment lines, one for each line of it.
void comment(std::string& out, const char* indent, const std::string& text) {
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

// A setting as it is written in the file, under its description: as `body`,
// what the document gave its section, gives it, if that is not its default,
// and otherwise commented out at its default.
void write_setting(std::string& out, const Setting& setting,
                   const std::map<std::string, Given>* body) {
    std::string help = setting.help();
    if (setting.reload() == Reload::AtStart) {
        help += " (at start)";
    }
    comment(out, "        ", help);
    const std::string fallback = written(setting.fallback()).value_or("?");
    const auto& refused = reading_of(setting.section().file()).refused;
    const auto why = refused.find(&setting);
    const bool at_default = why == refused.end() && setting.staged() == setting.fallback();
    std::optional<std::string> given;
    if (body != nullptr) {
        if (const auto found = body->find(setting.key()); found != body->end()) {
            given = written(found->second);
        }
    }
    out += "        ";
    if (!given || at_default) {
        out += "-- ";
    }
    out += setting.key();
    out += " = ";
    if (!given || at_default) {
        out += fallback;
        out += ",\n";
        return;
    }
    out += *given;
    out += ", -- default ";
    out += fallback;
    if (why != refused.end()) {
        out += "; not used, not ";
        out += why->second;
    }
    out += '\n';
}

// The file as it is written at start, from the declarations and what the
// document gave (none: a new file), as the top of settings.h says.
std::string file_text(const File& file, const Document* document) {
    std::string out;
    comment(out, "", file.about());
    out += "return {\n";
    for (const Section* section : sorted_sections(file)) {
        const std::map<std::string, Given>* body = nullptr;
        if (document != nullptr) {
            if (const auto found = document->find(section->name()); found != document->end()) {
                body = &found->second;
            }
        }
        out += '\n';
        comment(out, "    ", section->help());
        out += "    ";
        out += section->name();
        out += " = {\n";
        for (const Setting* setting : settings_of(*section)) {
            write_setting(out, *setting, body);
        }
        out += "    },\n";
    }
    out += "}\n";
    return out;
}

// At start: the file written afresh, if that changes it. Not a file that is
// there and could not be used, whose text would be lost. Written beside it
// and moved over it, so that nothing ever reads half of it.
void rewrite(const File& file, const std::filesystem::path& path, const Document* document,
             bool missing) {
    if (document == nullptr && !missing) {
        return;
    }
    const std::string text = file_text(file, document);
    if (!missing && files::read(path) == text) {
        return;
    }
    if (!files::write(path, text)) {
        logging::error(kLog, "could not be written to {}", path.string());
        return;
    }
    logging::info(kLog, "written to {}", path.string());
}

// Every setting that is not at its default, a section to a line.
void report_values(const File& file) {
    for (const Section* section : sorted_sections(file)) {
        std::string line;
        for (const Setting* setting : settings_of(*section)) {
            if (!(setting->current() == setting->fallback())) {
                line += (line.empty() ? "" : " ") + std::string(setting->key()) + "=" +
                        marked(*setting, setting->current());
            }
        }
        if (!line.empty()) {
            logging::info(kLog, "{}: {}", section->name(), line);
        }
    }
}

// The file has changed: what it now says put in force, setting by setting,
// and what moved reported.
void reload(const File& file, const std::filesystem::path& path) {
    bool missing = false;
    std::optional<Document> document = read(path, missing);
    Reading& reading = reading_of(file);
    reading.readable = document.has_value() || missing;
    if (!document) {
        return;
    }
    reading.document = *std::move(document);
    stage(file, &reading.document);
    std::map<const Setting*, std::string>& waiting = reading.waiting;
    for (const Setting* setting : Reader::settings(file)) {
        if (!setting->staged_differs()) {
            waiting.erase(setting);
            continue;
        }
        const std::string where = std::string(setting->section().name()) + "." + setting->key();
        const std::string from = marked(*setting, setting->current());
        const std::string to = marked(*setting, setting->staged());
        if (setting->reload() == Reload::AtStart) {
            if (waiting[setting] != to) {
                waiting[setting] = to;
                logging::info(kLog, "{}: {} -> {} at the next start", where, from, to);
            }
            continue;
        }
        logging::info(kLog, "{}: {} -> {}", where, from, to);
        setting->commit();
        setting->section().changed();
    }
}

} // namespace

Section::Section(const File& file, const char* name, const char* help) noexcept
    : file_(file), name_(name), help_(help) {
    require_plain("section", name);
    if (file.last_section_ == nullptr) {
        file.first_section_ = this;
    } else {
        file.last_section_->next_ = this;
    }
    file.last_section_ = this;
}

Setting::Setting(const Section& section, const char* key, const char* help, Reload reload) noexcept
    : section_(section), key_(key), help_(help), reload_(reload) {
    require_plain("setting", key);
    const File& file = section.file();
    if (file.last_setting_ == nullptr) {
        file.first_setting_ = this;
    } else {
        file.last_setting_->next_ = this;
    }
    file.last_setting_ = this;
}

void too_many_names(const char* key) noexcept {
    logging::error(kLog, "the setting \"{}\" has more names than a choice can hold", key);
    std::abort();
}

Number::Number(const Section& section, const char* key, float fallback, float least, float most,
               const char* help, Reload reload) noexcept
    : Setting(section, key, help, reload), fallback_(fallback), least_(least), most_(most),
      value_(fallback), staged_(fallback) {}

Given Number::given(float value) {
    std::array<char, 32> text{};
    const char* const end = std::to_chars(text.data(), text.data() + text.size(), value).ptr;
    double read = 0.0;
    std::from_chars(text.data(), end, read);
    return {read};
}

std::string Number::expected() const {
    std::array<char, 64> text{};
    std::snprintf(text.data(), text.size(), "a number from %g to %g", static_cast<double>(least_),
                  static_cast<double>(most_));
    return text.data();
}

bool Number::stage(const Given& given) const {
    const double* number = std::get_if<double>(&given.value);
    // Compared as the float it is kept as: 0.33 in the file is a little under
    // the float 0.33 a bound is kept as.
    if (number == nullptr || !std::isfinite(*number)) {
        return false;
    }
    const auto value = static_cast<float>(*number);
    if (value < least_ || value > most_) {
        return false;
    }
    staged_ = value;
    return true;
}

Truth::Truth(const Section& section, const char* key, bool fallback, const char* help,
             Reload reload) noexcept
    : Setting(section, key, help, reload), fallback_(fallback), value_(fallback),
      staged_(fallback) {}

bool Truth::stage(const Given& given) const {
    const bool* truth = std::get_if<bool>(&given.value);
    if (truth == nullptr) {
        return false;
    }
    staged_ = *truth;
    return true;
}

void load(const std::optional<std::filesystem::path>& path, const File& file) {
    main_thread_only();
    // Starting over: what is in force is the defaults, which a wrong value in
    // the file keeps.
    const auto commit = [&] {
        for (const Setting* setting : Reader::settings(file)) {
            if (setting->staged_differs()) {
                setting->commit();
                setting->section().changed();
            }
        }
    };
    stage(file, nullptr);
    commit();
    std::optional<Document> document;
    bool missing = false;
    if (path) {
        document = read(*path, missing);
    }
    stage(file, document ? &*document : nullptr);
    commit();
    Reading& reading = reading_of(file);
    reading.path = path;
    reading.waiting.clear();
    if (path) {
        rewrite(file, *path, document ? &*document : nullptr, missing);
        reading.stamp = stamp_of(*path);
        reading.next_look = {};
        reading.readable = document.has_value() || missing;
        reading.document = std::move(document).value_or(Document());
    }
    report_values(file);
}

void poll(const File& file) {
    main_thread_only();
    Reading& reading = reading_of(file);
    if (!reading.path || Clock::now() < reading.next_look) {
        return;
    }
    reading.next_look = Clock::now() + std::chrono::milliseconds(500);
    reread(file);
}

void reread(const File& file) {
    main_thread_only();
    Reading& reading = reading_of(file);
    if (!reading.path) {
        return;
    }
    const Stamp stamp = stamp_of(*reading.path);
    if (stamp == reading.stamp) {
        return;
    }
    reading.stamp = stamp;
    // Taken away: the settings in force stay, and the file is written only at
    // start.
    if (stamp.present) {
        reload(file, *reading.path);
    }
}

std::vector<std::pair<const Section*, std::vector<const Setting*>>> listing(const File& file) {
    main_thread_only();
    std::vector<std::pair<const Section*, std::vector<const Setting*>>> list;
    for (const Section* section : sorted_sections(file)) {
        list.emplace_back(section, settings_of(*section));
    }
    return list;
}

std::optional<std::string> set(const Setting& setting, const Given& given, bool keep) {
    main_thread_only();
    if (!setting.stage(given)) {
        return shown(given) + " is not " + setting.expected();
    }
    if (setting.reload() == Reload::Live && setting.staged_differs()) {
        setting.commit();
        setting.section().changed();
    }
    const File& file = setting.section().file();
    Reading& reading = reading_of(file);
    if (!keep || !reading.path) {
        return std::nullopt;
    }
    if (!reading.readable) {
        return "in force, but not kept: the settings file could not be run when it was last "
               "read, so it is left as it is";
    }
    if (stamp_of(*reading.path) != reading.stamp) {
        return "in force, but not kept: the settings file has changed since it was last read";
    }
    reading.document[setting.section().name()][setting.key()] = given;
    // Written as at start, from the file's values made ready; and seen, so
    // that it is not read again as a change.
    stage(file, &reading.document);
    rewrite(file, *reading.path, &reading.document, false);
    reading.stamp = stamp_of(*reading.path);
    return std::nullopt;
}

std::uint32_t changes(const File& file) {
    main_thread_only();
    std::uint32_t total = 0;
    for (const Section* section : Reader::sections(file)) {
        total += section->changes();
    }
    return total;
}

} // namespace settings
