// Seals a file the game fetches rather than carries (src/seal), for
// build.py publish: into FOLDER, named by the hash of what is in it, unless
// it is there already. Says the hash and the size, which the manifest
// lists (assets/fetched.txt), and whether it was sealed now.
//
//     ersatsz-seal FILE FOLDER

#include "files/files.h"
#include "seal/seal.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

namespace {

int run(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: ersatsz-seal FILE FOLDER\n");
        return 2;
    }
    const std::filesystem::path file = argv[1];
    const std::filesystem::path folder = argv[2];
    const std::optional<std::string> plain = files::read(file);
    if (!plain) {
        std::fprintf(stderr, "ersatsz-seal: %s cannot be read\n", file.string().c_str());
        return 1;
    }
    const std::string hash = seal::compute_hash(*plain);
    std::error_code error;
    if (std::filesystem::exists(folder / hash, error)) {
        std::printf("%s %zu there\n", hash.c_str(), plain->size());
        return 0;
    }
    const std::string sealed = seal::seal(*plain);
    // Opened again before it is put where it is fetched from.
    if (sealed.empty() || seal::unseal(sealed) != plain) {
        std::fprintf(stderr, "ersatsz-seal: %s did not open as it was sealed\n",
                     file.string().c_str());
        return 1;
    }
    if (!files::write(folder / hash, sealed)) {
        std::fprintf(stderr, "ersatsz-seal: %s cannot be written\n",
                     (folder / hash).string().c_str());
        return 1;
    }
    std::printf("%s %zu sealed\n", hash.c_str(), plain->size());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz-seal: %s\n", error.what());
        return 1;
    }
}
