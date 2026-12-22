#include "fetch/fetch.h"

#include "files/files.h"
#include "logging/logging.h"
#include "seal/seal.h"

#include <curl/curl.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <optional>
#include <set>
#include <string>
#include <system_error>

namespace fetch {
namespace {

const logging::Tag& tag() {
    static const logging::Tag made("fetch");
    return made;
}

// Whether libcurl has been begun, which it is when first wanted. It is built
// into the program, with HTTP and file:// alone: what is fetched is checked
// against the manifest the game carries, so it needs no TLS.
bool curl_begun() {
    static const bool begun = [] {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            logging::error(tag(), "libcurl could not be begun");
            return false;
        }
        return true;
    }();
    return begun;
}

// What is downloaded, and how far it has come, for saying so.
struct Download {
    std::string bytes;
    std::string_view name;
    std::uint64_t told = 0;
};

std::size_t take(char* data, std::size_t size, std::size_t count, void* into) {
    auto& download = *static_cast<Download*>(into);
    download.bytes.append(data, size * count);
    // Said every 10 MB that come: enough to see it is moving.
    constexpr std::uint64_t kStep = 10ULL << 20U;
    if (download.bytes.size() / kStep > download.told) {
        download.told = download.bytes.size() / kStep;
        logging::info(tag(), "{}: {} MB come", download.name, download.bytes.size() >> 20U);
    }
    return size * count;
}

// The sealed file at `url`; nothing, having said why, if it could not be had.
std::optional<std::string> download(const std::string& url, const assets::Fetched& file) {
    CURL* easy = curl_easy_init();
    if (easy == nullptr) {
        logging::error(tag(), "libcurl could not begin a download");
        return std::nullopt;
    }
    Download into;
    into.name = file.name;
    curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,file");
    curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http");
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(easy, CURLOPT_USERAGENT, "ersatsz");
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 20L);
    // Given up if under a kilobyte a second comes for half a minute.
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &take);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &into);
    const CURLcode result = curl_easy_perform(easy);
    long status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(easy);
    if (result == CURLE_HTTP_RETURNED_ERROR) {
        logging::error(tag(), "{} could not be fetched from {}: the server said {}", file.name, url,
                       status);
        return std::nullopt;
    }
    if (result != CURLE_OK) {
        logging::error(tag(), "{} could not be fetched from {}: {}", file.name, url,
                       curl_easy_strerror(result));
        return std::nullopt;
    }
    return std::move(into.bytes);
}

// Takes away from the cache what the manifest does not name: files of
// older releases, and what a fetch stopped part way left.
void tidy(const std::filesystem::path& cache, const std::set<std::string>& named) {
    std::error_code error;
    for (std::filesystem::directory_iterator at(cache, error), end; !error && at != end;
         at.increment(error)) {
        const std::filesystem::path path = at->path();
        if (!named.contains(path.filename().string())) {
            std::error_code removing;
            std::filesystem::remove_all(path, removing);
            logging::info(tag(), "{} taken away from the cache", path.filename().string());
        }
    }
}

// Whether the cache has `file` as the manifest says. Its contents were
// checked when it was fetched, and it was written whole, under its hash.
bool has(const std::filesystem::path& cache, const assets::Fetched& file) {
    std::error_code error;
    return std::filesystem::file_size(cache / file.hash, error) == file.size && !error;
}

bool fetch_one(const std::string& from, const std::filesystem::path& cache,
               const assets::Fetched& file) {
    const auto began = std::chrono::steady_clock::now();
    logging::info(tag(), "fetching {} ({} MB)", file.name, file.size >> 20U);
    const std::optional<std::string> sealed = download(from + file.hash, file);
    if (!sealed) {
        return false;
    }
    const std::optional<std::string> opened = seal::opened(*sealed);
    if (!opened || opened->size() != file.size || seal::hash_of(*opened) != file.hash) {
        logging::error(tag(), "{} as fetched is not what the game was made with", file.name);
        return false;
    }
    if (!files::write(cache / file.hash, *opened)) {
        logging::error(tag(), "{} could not be kept in {}", file.name, cache.string());
        return false;
    }
    const std::chrono::duration<double> took = std::chrono::steady_clock::now() - began;
    logging::info(tag(), "{} fetched in {:.1f} s", file.name, took.count());
    return true;
}

} // namespace

bool bring_up_to_date(const assets::Manifest& manifest, const std::filesystem::path& cache,
                      const Carried& carried) {
    std::set<std::string> named;
    bool all_carried = true;
    for (const assets::Fetched& file : manifest.files) {
        named.insert(file.hash);
        all_carried = all_carried && carried(file.name);
    }
    if (all_carried) {
        return true;
    }
    tidy(cache, named);
    return std::ranges::all_of(manifest.files, [&](const assets::Fetched& file) {
        if (carried(file.name) || has(cache, file)) {
            return true;
        }
        return curl_begun() && fetch_one(manifest.from, cache, file);
    });
}

bool bring_up_to_date() {
    const std::optional<assets::Manifest> manifest = assets::manifest();
    if (!manifest) {
        return true;
    }
    return bring_up_to_date(*manifest, assets::cache(), [](std::string_view name) {
        return assets::carried(name).has_value();
    });
}

} // namespace fetch
