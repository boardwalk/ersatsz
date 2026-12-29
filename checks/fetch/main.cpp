// Checks the files the game downloads. A sealed file must open to its original,
// and a changed, shortened or wrongly keyed one must not open. Fetching, from a
// file:// URL in place of the server, must leave exactly the manifest's files
// in the cache and fetch only what is missing.

#include "assets/assets.h"
#include "common/check.h"
#include "fetch/fetch.h"
#include "files/files.h"
#include "seal/seal.h"

#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <system_error>

namespace {

using check::expect;

void check_sealing() {
    expect(seal::compute_hash("") ==
                   "0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8" &&
               seal::compute_hash("abc") ==
                   "bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319",
           "a hash is a 32-byte BLAKE2b hash");

    std::string plain;
    for (int line = 0; line < 2000; ++line) {
        plain += "line " + std::to_string(line % 37) + " of the world\n";
    }
    const std::string once = seal::seal(plain);
    const std::string twice = seal::seal(plain);
    expect(seal::unseal(once, plain.size()) == plain && seal::unseal(twice, plain.size()) == plain,
           "sealed data opens to the original");
    expect(once != twice && once.size() < plain.size() / 4,
           "sealing twice gives different data, and both are compressed");
    expect(seal::unseal(seal::seal(""), 0) == std::string(), "empty data can be sealed and opened");

    std::string changed = once;
    changed[changed.size() / 2] = static_cast<char>(changed[changed.size() / 2] + 1);
    expect(!seal::unseal(changed, plain.size()), "changed data does not open");
    expect(!seal::unseal(once.substr(0, once.size() - 1), plain.size()) &&
               !seal::unseal("short", 5),
           "shortened data does not open");
    expect(!seal::unseal(std::string(once.size(), 'x'), plain.size()) &&
               !seal::unseal(once, plain.size() - 1),
           "data that was not sealed with the key, or has another size, does not open");
}

void check_manifest() {
    const std::string hash(64, 'a');
    const std::optional<assets::Manifest> read = assets::parse_manifest(
        "# a note\nfrom https://example.com/x\n\nworld.map 12 " + hash + " # and another\n");
    expect(read && read->base_url == "https://example.com/x/" && read->files.size() == 1 &&
               read->files[0].name == "world.map" && read->files[0].size == 12 &&
               read->files[0].hash == hash,
           "a manifest is read, and its address ends in a slash");
    expect(!assets::parse_manifest("from x\nworld.map 12 ABC\n") &&
               !assets::parse_manifest("world.map 12 " + hash + "\n") &&
               !assets::parse_manifest("from x\nworld.map 12 " + hash + " more\n"),
           "a malformed manifest is refused");
}

std::set<std::string> get_file_names(const std::filesystem::path& folder) {
    std::set<std::string> names;
    std::error_code error;
    for (std::filesystem::directory_iterator at(folder, error), end; !error && at != end;
         at.increment(error)) {
        names.insert(at->path().filename().string());
    }
    return names;
}

void check_fetching(const check::Folder& folder) {
    const std::filesystem::path server = folder / "server";
    const std::filesystem::path cache = folder / "cache";
    const std::string far = "what is fetched, " + std::string(5000, 'f');
    const std::string near = "what is carried";
    const std::string far_hash = seal::compute_hash(far);
    expect(files::write(server / far_hash, seal::seal(far)) &&
               files::write(cache / "of-an-older-release", "old") &&
               files::write(cache / (far_hash + ".new"), "stopped part way"),
           "the server and the cache are created");

    assets::Manifest manifest;
    manifest.base_url = "file://" + server.string() + "/";
    manifest.files.push_back({.name = "far", .size = far.size(), .hash = far_hash});
    manifest.files.push_back(
        {.name = "near", .size = near.size(), .hash = seal::compute_hash(near)});
    const fetch::IsShipped only_near = [](std::string_view name) { return name == "near"; };

    expect(fetch::update_cache(manifest, cache, only_near) &&
               get_file_names(cache) == std::set<std::string>{far_hash} &&
               files::read(cache / far_hash) == far,
           "files that are not shipped are fetched, opened and kept by hash, and nothing else is "
           "kept");

    std::filesystem::remove(server / far_hash);
    expect(fetch::update_cache(manifest, cache, only_near),
           "files already in the cache are not fetched again");

    const fetch::IsShipped all = [](std::string_view) { return true; };
    expect(files::write(cache / "stray", "x") && fetch::update_cache(manifest, cache, all) &&
               get_file_names(cache).contains("stray"),
           "the cache is left alone when every file is shipped");

    // One file changed on the server, one missing, and one with contents that
    // do not match the manifest.
    const std::string other = "something else";
    std::string changed = seal::seal(other);
    changed[changed.size() / 2] = static_cast<char>(changed[changed.size() / 2] + 1);
    const std::string changed_hash = seal::compute_hash(other);
    const std::string missing_hash = seal::compute_hash("never published");
    const std::string lying_hash = seal::compute_hash("what the manifest says");
    const std::string endless_hash = seal::compute_hash("much less than there is");
    expect(files::write(server / changed_hash, changed) &&
               files::write(server / lying_hash, seal::seal(other)) &&
               files::write(server / endless_hash, std::string(1'000'000, 'x')),
           "the wrong files are put on the server");
    for (const auto& [hash, what] : {
             std::pair{changed_hash, "a file changed on the server"},
             std::pair{missing_hash, "a file missing from the server"},
             std::pair{lying_hash, "a file that does not match the manifest"},
             std::pair{endless_hash, "a file much larger than in the manifest"},
         }) {
        assets::Manifest wrong = manifest;
        wrong.files.push_back({.name = "wrong", .size = other.size(), .hash = hash});
        expect(!fetch::update_cache(wrong, cache, only_near) &&
                   !std::filesystem::exists(cache / hash),
               std::string(what) + " is neither used nor kept");
    }
}

int run() {
    const check::Folder folder("fetchcheck");
    check_sealing();
    check_manifest();
    check_fetching(folder);
    return check::print_summary("ersatsz-fetchcheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
