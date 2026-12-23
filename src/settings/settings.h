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

// The client's settings, read from settings.luau. Declare a Section, and then
// a Number, Boolean or Choice in it, where the setting is used. Changes to the
// file apply while the game runs. Never use a setting in the simulation, which
// must be the same on every machine. docs/settings.md explains the file.
namespace settings {

// AtStart settings ignore changes until the client starts again.
enum class Reload : std::uint8_t { Live, AtStart };

// Settings have no locks.
inline void require_main_thread() {
    ERSATSZ_ASSERT(fault::is_on_main_thread(), "settings can only be read on the main thread");
}

class Section;
class Setting;

// Declare as constinit, because its sections register themselves before
// main(). `about` is the comment at the top.
class File {
public:
    explicit constexpr File(const char* about) noexcept : about_(about) {}
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    File(File&&) = delete;
    File& operator=(File&&) = delete;
    ~File() = default;

    [[nodiscard]] const char* get_about() const {
        return about_;
    }

private:
    friend class Section;
    friend class Setting;
    friend struct Reader;

    const char* about_;
    mutable const Section* first_section_ = nullptr;
    mutable const Section* last_section_ = nullptr;
    mutable const Setting* first_setting_ = nullptr;
    mutable const Setting* last_setting_ = nullptr;
};

extern const File kSettings;

// Names are in lower case with underscores. `help` becomes a comment.
class Section {
public:
    Section(const char* name, const char* help) noexcept : Section(kSettings, name, help) {}
    Section(const File& file, const char* name, const char* help) noexcept;
    Section(const Section&) = delete;
    Section& operator=(const Section&) = delete;
    Section(Section&&) = delete;
    Section& operator=(Section&&) = delete;
    ~Section() = default;

    [[nodiscard]] const File& get_file() const {
        return file_;
    }
    [[nodiscard]] const char* get_name() const {
        return name_;
    }
    [[nodiscard]] const char* get_help() const {
        return help_;
    }

    // Lets code notice changes and update what it computed from the settings.
    [[nodiscard]] std::uint32_t count_changes() const {
        return changes_;
    }

    void add_change() const {
        changes_ += 1;
    }
    [[nodiscard]] const Section* get_next() const {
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

// A value from the file.
struct Value {
    // Any other type, by name.
    struct Other {
        std::string kind;

        bool operator==(const Other&) const = default;
    };
    using Texts = std::vector<std::string>;
    std::variant<double, bool, std::string, Texts, Other> content;

    bool operator==(const Value&) const = default;
};

// For showing a setting in the interface.
struct Description {
    enum class Kind : std::uint8_t { Number, Boolean, Choice, Texts };
    Kind kind = Kind::Number;
    float min = 0.0F;
    float max = 0.0F;
    std::vector<std::string> names;
};

// New values are prepared first, and then committed.
class Setting {
public:
    Setting(const Section& section, const char* key, const char* help, Reload reload) noexcept;
    Setting(const Setting&) = delete;
    Setting& operator=(const Setting&) = delete;
    Setting(Setting&&) = delete;
    Setting& operator=(Setting&&) = delete;

    [[nodiscard]] const Section& get_section() const {
        return section_;
    }
    [[nodiscard]] const char* get_key() const {
        return key_;
    }
    [[nodiscard]] const char* get_help() const {
        return help_;
    }
    [[nodiscard]] Reload get_reload() const {
        return reload_;
    }
    [[nodiscard]] const Setting* get_next() const {
        return next_;
    }

    // Completes the message "... is not ...".
    [[nodiscard]] virtual std::string describe_expected() const = 0;
    // Returns false if the value is not allowed.
    virtual bool prepare(const Value& value) const = 0;
    virtual void prepare_default() const = 0;
    // Prepares the value in use, so nothing changes.
    virtual void prepare_current() const = 0;
    [[nodiscard]] virtual bool has_change() const = 0;
    virtual void commit() const = 0;
    [[nodiscard]] virtual Value get_current() const = 0;
    [[nodiscard]] virtual Value get_default() const = 0;
    [[nodiscard]] virtual Value get_prepared() const = 0;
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

class Number final : public Setting {
public:
    Number(const Section& section, const char* key, float default_value, float min, float max,
           const char* help, Reload reload = Reload::Live) noexcept;

    [[nodiscard]] float get() const {
        require_main_thread();
        return value_;
    }

    [[nodiscard]] std::string describe_expected() const override;
    bool prepare(const Value& value) const override;
    void prepare_default() const override {
        prepared_ = default_;
    }
    void prepare_current() const override {
        prepared_ = value_;
    }
    [[nodiscard]] bool has_change() const override {
        return prepared_ != value_;
    }
    void commit() const override {
        value_ = prepared_;
    }
    [[nodiscard]] Value get_current() const override {
        return convert_to_value(value_);
    }
    [[nodiscard]] Value get_default() const override {
        return convert_to_value(default_);
    }
    [[nodiscard]] Value get_prepared() const override {
        return convert_to_value(prepared_);
    }
    [[nodiscard]] Description describe() const override {
        return {.kind = Description::Kind::Number, .min = min_, .max = max_, .names = {}};
    }

private:
    // Rounds to the shortest text, such as 0.15 instead of 0.15000000596.
    [[nodiscard]] static Value convert_to_value(float value);

    float default_;
    float min_;
    float max_;
    mutable float value_;
    mutable float prepared_;
};

class Boolean final : public Setting {
public:
    Boolean(const Section& section, const char* key, bool default_value, const char* help,
            Reload reload = Reload::Live) noexcept;

    [[nodiscard]] bool get() const {
        require_main_thread();
        return value_;
    }

    [[nodiscard]] std::string describe_expected() const override {
        return "true or false";
    }
    bool prepare(const Value& value) const override;
    void prepare_default() const override {
        prepared_ = default_;
    }
    void prepare_current() const override {
        prepared_ = value_;
    }
    [[nodiscard]] bool has_change() const override {
        return prepared_ != value_;
    }
    void commit() const override {
        value_ = prepared_;
    }
    [[nodiscard]] Value get_current() const override {
        return {value_};
    }
    [[nodiscard]] Value get_default() const override {
        return {default_};
    }
    [[nodiscard]] Value get_prepared() const override {
        return {prepared_};
    }
    [[nodiscard]] Description describe() const override {
        return {.kind = Description::Kind::Boolean, .min = 0.0F, .max = 0.0F, .names = {}};
    }

private:
    bool default_;
    mutable bool value_;
    mutable bool prepared_;
};

[[noreturn]] void fail_too_many_names(const char* key) noexcept;

// One of a few names, each for a value of `E`.
template <class E> class Choice final : public Setting {
public:
    static constexpr std::size_t kMaxNames = 8;

    Choice(const Section& section, const char* key, E default_value,
           std::initializer_list<std::pair<const char*, E>> names, const char* help,
           Reload reload = Reload::Live) noexcept
        : Setting(section, key, help, reload), default_(default_value), value_(default_value),
          prepared_(default_value) {
        if (names.size() > kMaxNames) {
            fail_too_many_names(key);
        }
        for (const auto& name : names) {
            names_[count_] = name;
            count_ += 1;
        }
    }

    [[nodiscard]] E get() const {
        require_main_thread();
        return value_;
    }

    [[nodiscard]] std::string describe_expected() const override {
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
    bool prepare(const Value& value) const override {
        const std::string* text = std::get_if<std::string>(&value.content);
        if (text == nullptr) {
            return false;
        }
        for (std::size_t i = 0; i < count_; ++i) {
            if (*text == names_.at(i).first) {
                prepared_ = names_.at(i).second;
                return true;
            }
        }
        return false;
    }
    void prepare_default() const override {
        prepared_ = default_;
    }
    void prepare_current() const override {
        prepared_ = value_;
    }
    [[nodiscard]] bool has_change() const override {
        return prepared_ != value_;
    }
    void commit() const override {
        value_ = prepared_;
    }
    [[nodiscard]] Value get_current() const override {
        return {get_name(value_)};
    }
    [[nodiscard]] Value get_default() const override {
        return {get_name(default_)};
    }
    [[nodiscard]] Value get_prepared() const override {
        return {get_name(prepared_)};
    }
    [[nodiscard]] Description describe() const override {
        Description description{
            .kind = Description::Kind::Choice,
            .min = 0.0F,
            .max = 0.0F,
            .names = {},
        };
        for (std::size_t i = 0; i < count_; ++i) {
            description.names.emplace_back(names_.at(i).first);
        }
        return description;
    }

private:
    [[nodiscard]] std::string get_name(E value) const {
        for (std::size_t i = 0; i < count_; ++i) {
            if (names_.at(i).second == value) {
                return names_.at(i).first;
            }
        }
        return {};
    }

    std::array<std::pair<const char*, E>, kMaxNames> names_{};
    std::size_t count_ = 0;
    E default_;
    mutable E value_;
    mutable E prepared_;
};

// Reads the file, and writes it again with all settings and their
// descriptions. Without a path, uses the defaults.
void load(const std::optional<std::filesystem::path>& path, const File& file = kSettings);

// Call every frame. Checks for changes twice a second.
void poll(const File& file = kSettings);

void reload(const File& file = kSettings);

std::vector<std::pair<const Section*, std::vector<const Setting*>>>
// In the order of the file.
collect_settings(const File& file = kSettings);

// Also writes the file if `keep` is set. Returns a message if something went
// wrong.
std::optional<std::string> set(const Setting& setting, const Value& value, bool keep);

std::uint32_t count_changes(const File& file = kSettings);

} // namespace settings
