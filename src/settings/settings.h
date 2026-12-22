#pragma once

#include "fault/fault.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

// Settings: the client's own tuning, changed while the game runs.
//
// A file of them, settings.luau, is a Luau script that gives back a table with a
// table in it for each section, and the settings in those:
//
//     return {
//         camera = {
//             stick_speed = 3,
//         },
//     }
//
// It is read when the client starts and again whenever it changes. The script
// is run with nothing to call and a quarter of a second to finish in.
//
// Every setting is declared once, where it is used, with its section, its
// name, its default, what it may be and what it does:
//
//     const settings::Section kSection("camera", "How the camera moves.");
//     const settings::Number kStickSpeed(kSection, "stick_speed", 2.5F, 0.1F, 10.0F,
//                                        "radians a second the right stick turns it");
//     ... kStickSpeed.get() ...
//
// This file does the rest, the same way for all of them:
//
//   - at start the file is written afresh from the declarations, every
//     section and setting described: one the file sets to other than its
//     default keeps the value it was given, with its default beside it, and
//     any other is left commented out at its default, so that a change of
//     default reaches whoever had not changed it. What is not a setting goes,
//     and so do other comments, and anything worked out in the script is
//     written as the value it came to. A file that is there but cannot be
//     run is left as it is;
//   - a value of the wrong kind, or out of range, is reported and the one in
//     force kept; a section or setting that is not one is reported;
//   - read again (reread), only what changed is reported. A setting declared
//     Reload::AtStart keeps the value the client started with, and a change
//     to it is reported as waiting for the next start. Something that keeps
//     a value worked out from a section's settings works it out again when
//     the section's count of changes moves.
//
// There can be other files, each a File with sections of its own, handled the
// same way: what the player's devices do is in one (src/bindings/bindings.h).
//
// Nothing that changes how the simulation goes may be a setting: every
// machine has to step the world the same.
namespace settings {

// Whether a setting follows the file while the client runs, or keeps the
// value it started with.
enum class Reload : std::uint8_t { Live, AtStart };

// Sections and settings are declared as constants where they are used, and
// the reader changes what is in force in them: that state is mutable, and
// only the reader changes it. They are listed by a link from each to the
// next, so that declaring one takes no memory and cannot fail.
//
// Nothing guards them, so they are the main thread's alone, to read as well:
// what is worked out on another is given the values it needs. A debug build
// holds to that.

inline void main_thread_only() {
    ERSATSZ_ASSERT(fault::on_main_thread(), "the settings are the main thread's alone");
}

class Section;
class Setting;

// A file of settings, declared as its sections are. `about` is written at its
// top, over as many lines as it has.
class File {
public:
    explicit constexpr File(const char* about) noexcept : about_(about) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&&) = delete;
    File& operator=(File&&) = delete;
    ~File() = default;

    [[nodiscard]] const char* about() const {
        return about_;
    }

private:
    friend class Section;
    friend class Setting;
    friend struct Reader;

    const char* about_;
    // The first section and setting declared, and the last: each links to the
    // next. A file is made before any declaration runs, in whatever order the
    // program's files are started in, if it is declared constinit.
    mutable const Section* first_section_ = nullptr;
    mutable const Section* last_section_ = nullptr;
    mutable const Setting* first_setting_ = nullptr;
    mutable const Setting* last_setting_ = nullptr;
};

// settings.luau, the one meant wherever no other is said.
extern const File kSettings;

// A section of a file. `help` may run to several lines, split at '\n'; it
// is written as a comment above the section. A section's name, like a
// setting's, is a lower-case word or words joined by '_'.
class Section {
public:
    Section(const char* name, const char* help) noexcept : Section(kSettings, name, help) {}
    Section(const File& file, const char* name, const char* help) noexcept;
    Section(const Section&) = delete;
    Section& operator=(const Section&) = delete;
    Section(Section&&) = delete;
    Section& operator=(Section&&) = delete;
    ~Section() = default;

    [[nodiscard]] const File& file() const {
        return file_;
    }
    [[nodiscard]] const char* name() const {
        return name_;
    }
    [[nodiscard]] const char* help() const {
        return help_;
    }

    // Goes up each time a reading of the file changes the value of one of the
    // section's settings.
    [[nodiscard]] std::uint32_t changes() const {
        return changes_;
    }

    // For the reader.
    void changed() const {
        changes_ += 1;
    }
    [[nodiscard]] const Section* next() const {
        return next_;
    }

private:
    friend class Setting;

    const File& file_;
    const char* name_;
    const char* help_;
    mutable std::uint32_t changes_ = 0;
    mutable const Section* next_ = nullptr;
};

// A value as the file gives it: a number, true or false, a piece of text, a
// list of pieces of text, or something else, named by its kind.
struct Given {
    struct Other {
        std::string kind;

        bool operator==(const Other&) const = default;
    };
    using Texts = std::vector<std::string>;
    std::variant<double, bool, std::string, Texts, Other> value;

    bool operator==(const Given&) const = default;
};

// What can be shown of a setting, to change it: its kind, and the range of
// a number or the names of a choice. A list of texts is what an action is
// done by, which no setting of settings.luau is.
struct Description {
    enum class Kind : std::uint8_t { Number, Truth, Choice, Texts };
    Kind kind = Kind::Number;
    float least = 0.0F;
    float most = 0.0F;
    std::vector<std::string> names;
};

// What the reader needs of a setting of any kind. A setting is used through
// one of the kinds below.
class Setting {
public:
    Setting(const Section& section, const char* key, const char* help, Reload reload) noexcept;
    Setting(const Setting&) = delete;
    Setting& operator=(const Setting&) = delete;
    Setting(Setting&&) = delete;
    Setting& operator=(Setting&&) = delete;

    [[nodiscard]] const Section& section() const {
        return section_;
    }
    [[nodiscard]] const char* key() const {
        return key_;
    }
    [[nodiscard]] const char* help() const {
        return help_;
    }
    [[nodiscard]] Reload reload() const {
        return reload_;
    }
    [[nodiscard]] const Setting* next() const {
        return next_;
    }

    // What a value must be, for the report when it is not.
    [[nodiscard]] virtual std::string expected() const = 0;
    // The value the file gives, made ready to be put in force: false if it is
    // not one this setting can be.
    virtual bool stage(const Given& given) const = 0;
    // The default, made ready to be put in force.
    virtual void stage_default() const = 0;
    // The value in force, kept.
    virtual void stage_current() const = 0;
    // Whether the value made ready is not the one in force.
    [[nodiscard]] virtual bool staged_differs() const = 0;
    // Puts in force the value made ready.
    virtual void commit() const = 0;
    // The value in force, its default and the value made ready, as the file
    // would give them.
    [[nodiscard]] virtual Given current() const = 0;
    [[nodiscard]] virtual Given fallback() const = 0;
    [[nodiscard]] virtual Given staged() const = 0;
    // What can be shown of it, to change it.
    [[nodiscard]] virtual Description describe() const = 0;

protected:
    ~Setting() = default;

private:
    const Section& section_;
    const char* key_;
    const char* help_;
    Reload reload_;
    mutable const Setting* next_ = nullptr;
};

// A number from `least` to `most`, both included.
class Number final : public Setting {
public:
    Number(const Section& section, const char* key, float fallback, float least, float most,
           const char* help, Reload reload = Reload::Live) noexcept;

    [[nodiscard]] float get() const {
        main_thread_only();
        return value_;
    }

    [[nodiscard]] std::string expected() const override;
    bool stage(const Given& given) const override;
    void stage_default() const override {
        staged_ = fallback_;
    }
    void stage_current() const override {
        staged_ = value_;
    }
    [[nodiscard]] bool staged_differs() const override {
        return staged_ != value_;
    }
    void commit() const override {
        value_ = staged_;
    }
    [[nodiscard]] Given current() const override {
        return given(value_);
    }
    [[nodiscard]] Given fallback() const override {
        return given(fallback_);
    }
    [[nodiscard]] Given staged() const override {
        return given(staged_);
    }
    [[nodiscard]] Description describe() const override {
        return {.kind = Description::Kind::Number, .least = least_, .most = most_, .names = {}};
    }

private:
    // As the file would give it: the number its shortest text reads as, 0.15
    // and not the float nearest to it, 0.15000000596...
    [[nodiscard]] static Given given(float value);

    float fallback_;
    float least_;
    float most_;
    mutable float value_;
    mutable float staged_;
};

// True or false.
class Truth final : public Setting {
public:
    Truth(const Section& section, const char* key, bool fallback, const char* help,
          Reload reload = Reload::Live) noexcept;

    [[nodiscard]] bool get() const {
        main_thread_only();
        return value_;
    }

    [[nodiscard]] std::string expected() const override {
        return "true or false";
    }
    bool stage(const Given& given) const override;
    void stage_default() const override {
        staged_ = fallback_;
    }
    void stage_current() const override {
        staged_ = value_;
    }
    [[nodiscard]] bool staged_differs() const override {
        return staged_ != value_;
    }
    void commit() const override {
        value_ = staged_;
    }
    [[nodiscard]] Given current() const override {
        return {value_};
    }
    [[nodiscard]] Given fallback() const override {
        return {fallback_};
    }
    [[nodiscard]] Given staged() const override {
        return {staged_};
    }
    [[nodiscard]] Description describe() const override {
        return {.kind = Description::Kind::Truth, .least = 0.0F, .most = 0.0F, .names = {}};
    }

private:
    bool fallback_;
    mutable bool value_;
    mutable bool staged_;
};

// Stops the program: a choice was declared with more names than it can hold.
[[noreturn]] void too_many_names(const char* key) noexcept;

// One of a fixed set of names, at most kMostNames, each standing for a value
// of `E`.
template <class E> class Choice final : public Setting {
public:
    static constexpr std::size_t kMostNames = 8;

    Choice(const Section& section, const char* key, E fallback,
           std::initializer_list<std::pair<const char*, E>> names, const char* help,
           Reload reload = Reload::Live) noexcept
        : Setting(section, key, help, reload), fallback_(fallback), value_(fallback),
          staged_(fallback) {
        if (names.size() > kMostNames) {
            too_many_names(key);
        }
        for (const auto& name : names) {
            names_[count_] = name;
            count_ += 1;
        }
    }

    [[nodiscard]] E get() const {
        main_thread_only();
        return value_;
    }

    [[nodiscard]] std::string expected() const override {
        std::string list;
        for (std::size_t i = 0; i < count_; ++i) {
            if (i > 0) {
                list += i + 1 == count_ ? " or " : ", ";
            }
            list += '"';
            list += names_.at(i).first;
            list += '"';
        }
        return list;
    }
    bool stage(const Given& given) const override {
        const std::string* text = std::get_if<std::string>(&given.value);
        if (text == nullptr) {
            return false;
        }
        for (std::size_t i = 0; i < count_; ++i) {
            if (*text == names_.at(i).first) {
                staged_ = names_.at(i).second;
                return true;
            }
        }
        return false;
    }
    void stage_default() const override {
        staged_ = fallback_;
    }
    void stage_current() const override {
        staged_ = value_;
    }
    [[nodiscard]] bool staged_differs() const override {
        return staged_ != value_;
    }
    void commit() const override {
        value_ = staged_;
    }
    [[nodiscard]] Given current() const override {
        return {name_of(value_)};
    }
    [[nodiscard]] Given fallback() const override {
        return {name_of(fallback_)};
    }
    [[nodiscard]] Given staged() const override {
        return {name_of(staged_)};
    }
    [[nodiscard]] Description describe() const override {
        Description description{
            .kind = Description::Kind::Choice,
            .least = 0.0F,
            .most = 0.0F,
            .names = {},
        };
        for (std::size_t i = 0; i < count_; ++i) {
            description.names.emplace_back(names_.at(i).first);
        }
        return description;
    }

private:
    [[nodiscard]] std::string name_of(E value) const {
        for (std::size_t i = 0; i < count_; ++i) {
            if (names_.at(i).second == value) {
                return names_.at(i).first;
            }
        }
        return {};
    }

    std::array<std::pair<const char*, E>, kMostNames> names_{};
    std::size_t count_ = 0;
    E fallback_;
    mutable E value_;
    mutable E staged_;
};

// Reads a file of settings from `path`, if there is one, puts its settings in force, and writes it
// afresh as the top of this file says. With no file, every setting is at its
// default and nothing is read or written. Again, and it starts over with
// another file.
void load(const std::optional<std::filesystem::path>& path, const File& file = kSettings);

// Reads the file again if it has changed since it was last read. Cheap enough
// to call every frame: it looks at most twice a second.
void poll(const File& file = kSettings);

// The same, looking now.
void reread(const File& file = kSettings);

// Every section of a file, in the order the file has them, with its settings in the
// order they were declared: to show them, for them to be changed while the
// client runs.
std::vector<std::pair<const Section*, std::vector<const Setting*>>>
listing(const File& file = kSettings);

// Sets a setting as if the file had changed to give it `given`: in force at
// once, or for a setting read only at start, at the next start. With
// `keep`, the file is written so too, if there is one, with every other
// setting as the file last gave it. Gives why not, with nothing changed, if
// `given` is not a value the setting can be; and why the file was not
// written, with the setting in force, if the file could not be run when it
// was last read, or has changed since: what is in it is not lost.
std::optional<std::string> set(const Setting& setting, const Given& given, bool keep);

// Goes up whenever the value in force of one of a file's settings changes, by
// the file or set.
std::uint32_t changes(const File& file = kSettings);

} // namespace settings
