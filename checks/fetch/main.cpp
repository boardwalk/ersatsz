// Checks the files the game fetches rather than carries. That a file
// sealed opens into what it was, and nothing else does: not one changed,
// cut short or sealed by another key; that hashes are BLAKE2b's, by which
// published files are named. That a manifest is read, and one that is not
// one is not. And that fetching, from a folder by a file:// URL in place of
// the server, leaves the cache with what the manifest names and nothing
// else, fetches only what it lacks, and keeps nothing that is not what the
// manifest says. Works in a folder of its own under the system's temporary
// folder, which it takes away after; touches no network.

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

void checks_sealing() {
    expect(seal::hash_of("") ==
                   "0e5751c026e543b2e8ab2eb06099daa1d1e5df47778f7787faab45cdf12fe3a8" &&
               seal::hash_of("abc") ==
                   "bddd813c634239723171ef3fee98579b94964e3bb1cb3e427262c8c068d52319",
           "a hash is BLAKE2b's, of 32 bytes");

    std::string plain;
    for (int line = 0; line < 2000; ++line) {
        plain += "line " + std::to_string(line % 37) + " of the world\n";
    }
    const std::string once = seal::sealed(plain);
    const std::string twice = seal::sealed(plain);
    expect(seal::opened(once) == plain && seal::opened(twice) == plain,
           "what is sealed opens into what it was");
    expect(once != twice && once.size() < plain.size() / 4,
           "each sealing is its own, and compressed");
    expect(seal::opened(seal::sealed("")) == std::string(), "and so is nothing");

    std::string changed = once;
    changed[changed.size() / 2] = static_cast<char>(changed[changed.size() / 2] + 1);
    expect(!seal::opened(changed), "one changed does not open");
    expect(!seal::opened(once.substr(0, once.size() - 1)) && !seal::opened("short"),
           "nor one cut short");
    expect(!seal::opened(std::string(once.size(), 'x')), "nor one not sealed by the key");
}

void checks_manifest() {
    const std::string hash(64, 'a');
    const std::optional<assets::Manifest> read = assets::manifest_of(
        "# a note\nfrom https://example.com/x\n\nworld.map 12 " + hash + " # and another\n");
    expect(read && read->from == "https://example.com/x/" && read->files.size() == 1 &&
               read->files[0].name == "world.map" && read->files[0].size == 12 &&
               read->files[0].hash == hash,
           "a manifest is read, its from ending in /");
    expect(!assets::manifest_of("from x\nworld.map 12 ABC\n") &&
               !assets::manifest_of("world.map 12 " + hash + "\n") &&
               !assets::manifest_of("from x\nworld.map 12 " + hash + " more\n"),
           "and what is not one is not");
}

// What is in a folder, by name.
std::set<std::string> in(const std::filesystem::path& folder) {
    std::set<std::string> names;
    std::error_code error;
    for (std::filesystem::directory_iterator at(folder, error), end; !error && at != end;
         at.increment(error)) {
        names.insert(at->path().filename().string());
    }
    return names;
}

void checks_fetching(const check::Folder& folder) {
    const std::filesystem::path server = folder / "server";
    const std::filesystem::path cache = folder / "cache";
    const std::string far = "what is fetched, " + std::string(5000, 'f');
    const std::string near = "what is carried";
    const std::string far_hash = seal::hash_of(far);
    expect(files::write(server / far_hash, seal::sealed(far)) &&
               files::write(cache / "of-an-older-release", "old") &&
               files::write(cache / (far_hash + ".new"), "stopped part way"),
           "the server and the cache are made");

    assets::Manifest manifest;
    manifest.from = "file://" + server.string() + "/";
    manifest.files.push_back({.name = "far", .size = far.size(), .hash = far_hash});
    manifest.files.push_back({.name = "near", .size = near.size(), .hash = seal::hash_of(near)});
    const fetch::Carried only_near = [](std::string_view name) { return name == "near"; };

    expect(fetch::bring_up_to_date(manifest, cache, only_near) &&
               in(cache) == std::set<std::string>{far_hash} && files::read(cache / far_hash) == far,
           "what is not carried is fetched, opened and kept by its hash; nothing else is kept");

    std::filesystem::remove(server / far_hash);
    expect(fetch::bring_up_to_date(manifest, cache, only_near),
           "what is kept already is not fetched again");

    const fetch::Carried all = [](std::string_view) { return true; };
    expect(files::write(cache / "stray", "x") && fetch::bring_up_to_date(manifest, cache, all) &&
               in(cache).contains("stray"),
           "when everything is carried, the cache is not looked at");

    // One changed on the server, one missing from it, and one that opens
    // into something else than the manifest says.
    const std::string other = "something else";
    std::string changed = seal::sealed(other);
    changed[changed.size() / 2] = static_cast<char>(changed[changed.size() / 2] + 1);
    const std::string changed_hash = seal::hash_of(other);
    const std::string missing_hash = seal::hash_of("never published");
    const std::string lying_hash = seal::hash_of("what the manifest says");
    expect(files::write(server / changed_hash, changed) &&
               files::write(server / lying_hash, seal::sealed(other)),
           "the wrong files are on the server");
    for (const auto& [hash, what] : {
             std::pair{changed_hash, "one changed on the server"},
             std::pair{missing_hash, "one not on the server"},
             std::pair{lying_hash, "one that is not what the manifest says"},
         }) {
        assets::Manifest wrong = manifest;
        wrong.files.push_back({.name = "wrong", .size = other.size(), .hash = hash});
        expect(!fetch::bring_up_to_date(wrong, cache, only_near) &&
                   !std::filesystem::exists(cache / hash),
               std::string(what) + " is not had, nor kept");
    }
}

int run() {
    const check::Folder folder("fetchcheck");
    checks_sealing();
    checks_manifest();
    checks_fetching(folder);
    return check::summary("ersatsz-fetchcheck");
}

} // namespace

int main() {
    return check::guarded(run);
}
