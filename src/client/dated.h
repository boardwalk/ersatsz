// Files kept a few at a time, the newest: recordings and logs.
#pragma once

#include <cstddef>
#include <filesystem>
#include <string_view>

namespace client {

// Where the next file with this extension (as ".rec") goes in `folder`,
// named by when it is: the oldest such files there are deleted so that
// there are no more than `kept` with the new one.
std::filesystem::path next_dated(const std::filesystem::path& folder, std::string_view extension,
                                 std::size_t kept);

} // namespace client
