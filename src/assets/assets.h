// Where the game's own files are: the map, the scripts of the interface
// and of the kinds of thing, and whatever else it is made with.
#pragma once

#include <filesystem>
#include <string_view>

namespace assets {

// Where `name` is, a file or a folder under assets/ ("world.map", "kinds"):
// in the first folder called assets that has it, beside the program or
// beside a folder it is in. A package has them beside the program. A
// build's program is in build/<config>/bin: what the build makes is in
// build/<config>/assets, nearer, and what is written is in the
// repository's assets. None of it hangs on where the program is run from.
// If none has it, where it would be beside the program, to say where it
// was looked for.
[[nodiscard]] std::filesystem::path find(std::string_view name);

} // namespace assets
