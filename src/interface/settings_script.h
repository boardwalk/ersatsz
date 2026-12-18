#pragma once

#include <string>

struct lua_State;

namespace interface {

// Pushes the table the interface's scripts are given as require("@settings"),
// to show the client's settings (settings/settings.h) and change them:
//
//   settings.list()      every section, in order: {name, help, settings},
//                        each setting {key, help, kind, value, default,
//                        at_start}, a kind being "number" (with min and
//                        max), "truth" or "choice" (with names)
//   settings.set(section, key, value, keep)
//                        sets one, in force at once (at the next start for
//                        one at_start), and with keep writes the settings
//                        file so; gives back true, or false and why not
//   settings.changes()   a count that goes up whenever a setting in force
//                        changes, by the file or by set
void push_settings(lua_State* L);

// The Luau types of that table and of what it gives, as a Luau module: what
// the type checker and editors are given for "@settings".
std::string settings_types();

} // namespace interface
