#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

// The compiled shaders. build.py compiles src/render/NAME.slang to
// render/NAME.spv before the C++ code, and #embed finds it there.
namespace shaders {

namespace detail {

template <std::size_t Size>
consteval std::array<std::uint32_t, Size / 4>
convert_to_words(const unsigned char (&bytes)[Size]) { // NOLINT(modernize-avoid-c-arrays)
    static_assert(Size % 4 == 0, "the size of a SPIR-V module must be a multiple of 4");
    static_assert(std::endian::native == std::endian::little,
                  "SPIR-V is stored in little-endian order");
    return std::bit_cast<std::array<std::uint32_t, Size / 4>>(bytes);
}

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc23-extensions"
// NOLINTBEGIN(modernize-avoid-c-arrays)
inline constexpr unsigned char kMesh[] = {
#embed "render/mesh.spv"
};
inline constexpr unsigned char kOverlay[] = {
#embed "render/overlay.spv"
};
inline constexpr unsigned char kPresent[] = {
#embed "render/present.spv"
};
inline constexpr unsigned char kFsr3[] = {
#embed "render/fsr3.spv"
};
inline constexpr unsigned char kCull[] = {
#embed "render/cull.spv"
};
// NOLINTEND(modernize-avoid-c-arrays)
#pragma clang diagnostic pop

} // namespace detail

inline constexpr auto kMesh = detail::convert_to_words(detail::kMesh);
inline constexpr auto kOverlay = detail::convert_to_words(detail::kOverlay);
inline constexpr auto kPresent = detail::convert_to_words(detail::kPresent);
inline constexpr auto kFsr3 = detail::convert_to_words(detail::kFsr3);
inline constexpr auto kCull = detail::convert_to_words(detail::kCull);

static_assert(kMesh[0] == 0x07230203 && kOverlay[0] == 0x07230203 && kPresent[0] == 0x07230203 &&
                  kFsr3[0] == 0x07230203,
              "not SPIR-V");

} // namespace shaders
