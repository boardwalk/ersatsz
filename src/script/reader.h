#pragma once

#include "script/machine.h"

#include "lua.h"

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <variant>
#include <vector>

namespace script {

// Reads what a function of a script returned: the value on top of the stack, which it leaves
// there. If that is wrong, the program stops, and the message says which field it was.
class Reader {
public:
    // Both must outlive the reader. `path` is the script's, such as "kinds/door".
    Reader(const Machine& machine, std::string_view path, const char* function)
        : machine_(machine), path_(path), function_(function), L(machine.get_state()) {}

    // `what` is said of the value being read, as in "is too long".
    [[noreturn]] void stop(std::string_view what) const;

    [[nodiscard]] bool is_nil() const {
        return lua_isnil(L, -1);
    }
    void check_type(int type) const;
    [[nodiscard]] bool read_boolean() const;
    [[nodiscard]] double read_number() const;
    [[nodiscard]] std::string read_text() const;
    [[nodiscard]] std::array<float, 3> read_parts() const; // of a vector

    // `read` takes no arguments, and reads the value on top of the stack.
    template <typename Read>
    [[nodiscard]] std::invoke_result_t<Read> read_field(const char* name, const Read& read) const {
        check_type(LUA_TTABLE);
        lua_getfield(L, -1, name);
        return finish_step(name, read);
    }

    template <typename Read>
    [[nodiscard]] std::vector<std::invoke_result_t<Read>> read_list(const Read& read) const {
        check_type(LUA_TTABLE);
        std::vector<std::invoke_result_t<Read>> list;
        const int count = lua_objlen(L, -1);
        list.reserve(static_cast<std::size_t>(count));
        for (int i = 1; i <= count; ++i) {
            lua_rawgeti(L, -1, i);
            list.push_back(finish_step(i, read));
        }
        return list;
    }

    // Returns nothing for nil.
    template <typename Read>
    [[nodiscard]] std::optional<std::invoke_result_t<Read>>
    read_optional_field(const char* name, const Read& read) const {
        return read_field(name, [&] {
            return is_nil() ? std::nullopt : std::optional<std::invoke_result_t<Read>>(read());
        });
    }

private:
    // The name of a field, or the place in a list.
    using Step = std::variant<const char*, int>;

    // Takes the value off the stack at the end.
    class Field {
    public:
        Field(const Reader& reader, Step step) : reader_(reader) {
            reader_.steps_.push_back(step);
        }
        ~Field() {
            reader_.steps_.pop_back();
            lua_pop(reader_.L, 1);
        }
        Field(const Field&) = delete;
        Field& operator=(const Field&) = delete;
        Field(Field&&) = delete;
        Field& operator=(Field&&) = delete;

    private:
        const Reader& reader_;
    };

    template <typename Read>
    [[nodiscard]] std::invoke_result_t<Read> finish_step(Step step, const Read& read) const {
        const Field field(*this, step);
        return read();
    }

    const Machine& machine_;
    std::string_view path_;
    const char* function_;
    lua_State* L;
    // From what the function returned to the value being read.
    mutable std::vector<Step> steps_;
};

} // namespace script
