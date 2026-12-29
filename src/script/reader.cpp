#include "script/reader.h"

#include "script/compiled_scripts.h"

#include <format>

namespace script {

void Reader::stop(std::string_view what) const {
    std::string field;
    for (const Step& step : steps_) {
        if (const auto* name = std::get_if<const char*>(&step)) {
            field += std::format("{}{}", field.empty() ? "" : ".", *name);
        } else {
            field += std::format("[{}]", std::get<int>(step));
        }
    }
    machine_.stop(std::format("{}: what {} returned {}{}{}", get_file_name(std::string(path_)),
                              function_, field.empty() ? "" : "is wrong: ", field,
                              field.empty() ? what : std::format(" {}", what)));
}

void Reader::check_type(int type) const {
    if (lua_type(L, -1) != type) {
        stop(std::format("is a {}, not a {}", lua_typename(L, lua_type(L, -1)),
                         lua_typename(L, type)));
    }
}

bool Reader::read_boolean() const {
    check_type(LUA_TBOOLEAN);
    return lua_toboolean(L, -1) != 0;
}

double Reader::read_number() const {
    check_type(LUA_TNUMBER);
    return lua_tonumber(L, -1);
}

std::string Reader::read_text() const {
    check_type(LUA_TSTRING);
    return lua_tostring(L, -1);
}

std::array<float, 3> Reader::read_parts() const {
    check_type(LUA_TVECTOR);
    const float* parts = lua_tovector(L, -1);
    return {parts[0], parts[1], parts[2]}; // NOLINT(*-pointer-arithmetic)
}

} // namespace script
