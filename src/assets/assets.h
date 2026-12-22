// Where the game's own files are: the map, the scripts of the interface
// and of the kinds of thing, and whatever else it is made with. Most are
// carried with it; the big ones are fetched (src/fetch) into a cache of
// the user's, named by the hash of what is in them, as the manifest the
// game carries says.
#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace assets {

// The folder the program is in, or the Resources of the app it is in on a
// Mac; the one it is run from if that cannot be told.
[[nodiscard]] std::filesystem::path program_folder();

// Where `name` is, a file or a folder under assets/ ("world.map", "kinds"),
// if it is carried: in the first folder called assets that has it, beside
// the program or beside a folder it is in. A package has them beside the
// program, or on a Mac in the app's Resources. A build's program is in build/<config>/bin: what the
// build makes is in build/<config>/assets, nearer, and what is written is in the repository's
// assets. None of it hangs on where the program is run from.
[[nodiscard]] std::optional<std::filesystem::path> carried(std::string_view name);

// Where `name` is: carried, or else fetched into the cache, if the
// manifest names it. If neither, where it would be beside the program, to
// say where it was looked for.
[[nodiscard]] std::filesystem::path find(std::string_view name);

// A file the game fetches rather than carries.
struct Fetched {
    std::string name; // under assets/, as find is asked for it
    std::uint64_t size = 0;
    std::string hash; // seal::hash_of what is in it, and the name it is fetched by
};

// What the game fetches, and from where: assets/fetched.txt, written by
// build.py publish. Lines of `from URL`, and of `NAME SIZE HASH` for each
// file; # begins a note.
struct Manifest {
    std::string from; // ends in /
    std::vector<Fetched> files;
};

// The text of a manifest, read; nothing if it is not one.
[[nodiscard]] std::optional<Manifest> manifest_of(std::string_view text);

// The game's own manifest, carried; nothing if it carries none.
[[nodiscard]] std::optional<Manifest> manifest();

// The folder fetched files are kept in, each named by its hash: in the
// user's cache, $XDG_CACHE_HOME/ersatsz/assets or ~/.cache/ersatsz/assets
// (~/Library/Caches/ersatsz/assets on macOS, %LOCALAPPDATA%\ersatsz\assets
// on Windows).
[[nodiscard]] std::filesystem::path cache();

} // namespace assets
