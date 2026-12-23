#pragma once

#include <cstddef>
#include <filesystem>
#include <string_view>

namespace client {

// Returns a path in `folder` named by the current time. Deletes the oldest
// files with this extension so that `kept` remain, counting the new one.
std::filesystem::path prepare_dated_path(const std::filesystem::path& folder,
                                         std::string_view extension, std::size_t kept);

} // namespace client
