// Seals a file for the game to download, for `build.py publish`. The sealed
// file is named after the hash of its contents. Prints the hash and size for
// assets/fetched.txt, and whether the file was already there.

#include "files/files.h"
#include "seal/seal.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <optional>
#include <print>
#include <string>
#include <system_error>

namespace {

int run(int argc, char** argv) {
    if (argc != 3) {
        std::println(stderr, "usage: ersatsz-seal FILE FOLDER");
        return 2;
    }
    const std::filesystem::path file = argv[1];
    const std::filesystem::path folder = argv[2];
    const std::optional<std::string> plain = files::read(file);
    if (!plain) {
        std::println(stderr, "ersatsz-seal: could not read {}", file.string());
        return 1;
    }
    const std::string hash = seal::compute_hash(*plain);
    std::error_code error;
    if (std::filesystem::exists(folder / hash, error)) {
        std::println("{} {} already there", hash, plain->size());
        return 0;
    }
    const std::string sealed = seal::seal(*plain);
    // Makes sure that it opens again.
    if (sealed.empty() || seal::unseal(sealed, plain->size()) != plain) {
        std::println(stderr, "ersatsz-seal: {} does not open again after sealing", file.string());
        return 1;
    }
    if (!files::write(folder / hash, sealed)) {
        std::println(stderr, "ersatsz-seal: could not write {}", (folder / hash).string());
        return 1;
    }
    std::println("{} {} sealed", hash, plain->size());
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        return run(argc, argv);
    } catch (const std::exception& error) {
        // std::println could throw.
        std::fputs("ersatsz-seal: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
}
