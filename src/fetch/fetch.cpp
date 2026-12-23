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

const logging::Tag& get_log_tag() {
    static const logging::Tag tag("fetch");
    return tag;
}

bool initialize_curl() {
    static const bool initialized = [] {
        if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
            logging::log_error(get_log_tag(), "could not initialize libcurl");
            return false;
        }
        return true;
    }();
    return initialized;
}

struct Download {
    std::string bytes;
    std::string_view name;
    std::uint64_t logged_steps = 0;
};

// A CURLOPT_WRITEFUNCTION callback.
std::size_t append_to_download(char* data, std::size_t size, std::size_t count, void* user) {
    auto& download = *static_cast<Download*>(user);
    download.bytes.append(data, size * count);
    constexpr std::uint64_t kLogEveryBytes = 10ULL << 20U;
    if (download.bytes.size() / kLogEveryBytes > download.logged_steps) {
        download.logged_steps = download.bytes.size() / kLogEveryBytes;
        logging::log_info(get_log_tag(), "{}: {} MB downloaded", download.name,
                          download.bytes.size() >> 20U);
    }
    return size * count;
}

std::optional<std::string> download_file(const std::string& url, const assets::FetchedFile& file) {
    CURL* easy = curl_easy_init();
    if (easy == nullptr) {
        logging::log_error(get_log_tag(), "could not create a libcurl handle");
        return std::nullopt;
    }
    Download download;
    download.name = file.name;
    curl_easy_setopt(easy, CURLOPT_URL, url.c_str());
    curl_easy_setopt(easy, CURLOPT_PROTOCOLS_STR, "http,file");
    curl_easy_setopt(easy, CURLOPT_REDIR_PROTOCOLS_STR, "http");
    curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(easy, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(easy, CURLOPT_USERAGENT, "ersatsz");
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT, 20L);
    // Give up after 30 s below 1 kB/s.
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(easy, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, &append_to_download);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, &download);
    const CURLcode result = curl_easy_perform(easy);
    long status = 0;
    curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(easy);
    if (result == CURLE_HTTP_RETURNED_ERROR) {
        logging::log_error(get_log_tag(), "could not download {} from {}: HTTP status {}",
                           file.name, url, status);
        return std::nullopt;
    }
    if (result != CURLE_OK) {
        logging::log_error(get_log_tag(), "could not download {} from {}: {}", file.name, url,
                           curl_easy_strerror(result));
        return std::nullopt;
    }
    return std::move(download.bytes);
}

// Removes files left by older releases and interrupted downloads.
void remove_unlisted_files(const std::filesystem::path& cache,
                           const std::set<std::string>& listed) {
    std::error_code error;
    for (std::filesystem::directory_iterator entry(cache, error), end; !error && entry != end;
         entry.increment(error)) {
        const std::filesystem::path path = entry->path();
        if (!listed.contains(path.filename().string())) {
            std::error_code ignored;
            std::filesystem::remove_all(path, ignored);
            logging::log_info(get_log_tag(), "removed {} from the cache", path.filename().string());
        }
    }
}

// Checks only the size: the hash was verified when the file was downloaded.
bool is_cached(const std::filesystem::path& cache, const assets::FetchedFile& file) {
    std::error_code error;
    return std::filesystem::file_size(cache / file.hash, error) == file.size && !error;
}

bool download_to_cache(const std::string& url, const std::filesystem::path& cache,
                       const assets::FetchedFile& file) {
    const auto started = std::chrono::steady_clock::now();
    logging::log_info(get_log_tag(), "downloading {} ({} MB)", file.name, file.size >> 20U);
    const std::optional<std::string> sealed = download_file(url + file.hash, file);
    if (!sealed) {
        return false;
    }
    const std::optional<std::string> opened = seal::unseal(*sealed);
    if (!opened || opened->size() != file.size || seal::compute_hash(*opened) != file.hash) {
        logging::log_error(get_log_tag(), "the downloaded {} does not match the manifest",
                           file.name);
        return false;
    }
    if (!files::write(cache / file.hash, *opened)) {
        logging::log_error(get_log_tag(), "could not write {} to {}", file.name, cache.string());
        return false;
    }
    const std::chrono::duration<double> elapsed = std::chrono::steady_clock::now() - started;
    logging::log_info(get_log_tag(), "downloaded {} in {:.1f} s", file.name, elapsed.count());
    return true;
}

} // namespace

bool update_cache(const assets::Manifest& manifest, const std::filesystem::path& cache,
                  const IsShipped& is_shipped) {
    std::set<std::string> listed;
    bool all_shipped = true;
    for (const assets::FetchedFile& file : manifest.files) {
        listed.insert(file.hash);
        all_shipped = all_shipped && is_shipped(file.name);
    }
    // The repository has every file, so running from it leaves the cache alone.
    if (all_shipped) {
        return true;
    }
    remove_unlisted_files(cache, listed);
    return std::ranges::all_of(manifest.files, [&](const assets::FetchedFile& file) {
        if (is_shipped(file.name) || is_cached(cache, file)) {
            return true;
        }
        return initialize_curl() && download_to_cache(manifest.base_url, cache, file);
    });
}

bool update_cache() {
    const std::optional<assets::Manifest> manifest = assets::load_manifest();
    if (!manifest) {
        return true;
    }
    return update_cache(*manifest, assets::get_cache_folder(), [](std::string_view name) {
        return assets::find_bundled(name).has_value();
    });
}

} // namespace fetch
