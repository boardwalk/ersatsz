#pragma once

#include <cstdint>
#include <span>

// Noto Sans, the interface's typeface, as the file's bytes. build.py fetches
// it into vendor/fonts (see FONTS there), which it gives the compiler as a
// folder to #embed from.
namespace fonts {

namespace detail {

// #embed is C23's, which Clang allows in C++ as an extension.
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
// NOLINTBEGIN(modernize-avoid-c-arrays)
inline constexpr std::uint8_t kNotoSans[] = {
#embed "NotoSans-Regular.ttf"
};
// NOLINTEND(modernize-avoid-c-arrays)
#pragma clang diagnostic pop

} // namespace detail

inline constexpr std::span<const std::uint8_t> kNotoSans(detail::kNotoSans);

} // namespace fonts
