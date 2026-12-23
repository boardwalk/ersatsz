#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Finds the game's files. Most are bundled with it. The big ones are
// downloaded into a cache, following a manifest.
namespace assets {

// On a Mac, the app's Resources folder.
[[nodiscard]] std::filesystem::path get_program_folder();

// `name` is under assets/. Looks beside the program and then in the folders
// above it, so a build finds both its own assets and the repository's.
[[nodiscard]] std::optional<std::filesystem::path> find_bundled(std::string_view name);

// Bundled or downloaded. If it is neither, returns the path it should have,
// for messages.
[[nodiscard]] std::filesystem::path find(std::string_view name);

// Also the format of assets/fetched.txt, which build.py publish writes: a line
// `from URL`, and `NAME SIZE HASH` for each file.
struct FetchedFile {
    std::string name; // under assets/, as find is asked for it
    std::uint64_t size = 0;
    // From seal::compute_hash(). Also its name on the server and in the cache.
    std::string hash; // seal::hash_of what is in it, and the name it is fetched by
};

struct Manifest {
    std::string base_url; // ends in /
    std::vector<FetchedFile> files;
};

[[nodiscard]] std::optional<Manifest> parse_manifest(std::string_view text);

[[nodiscard]] std::optional<Manifest> load_manifest();

[[nodiscard]] std::filesystem::path get_cache_folder();

} // namespace assets
