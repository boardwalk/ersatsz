#pragma once

#include <cstdint>
#include <span>

// Noto Sans, which build.py downloads.
namespace fonts {

namespace detail {

// #embed is from C23. Clang allows it in C++.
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
