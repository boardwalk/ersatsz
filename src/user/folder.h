#pragma once

#include <filesystem>
#include <optional>

// The files that the game keeps for the person who uses it, apart from worlds. The programs
// of this repository that act for that person share them.
namespace user {

// Creates the folder if needed. On Linux it is ~/.local/share/ersatsz.
[[nodiscard]] std::optional<std::filesystem::path> get_user_folder();

} // namespace user
