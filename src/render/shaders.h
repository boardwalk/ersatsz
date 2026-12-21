#pragma once

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>

// The renderer's shaders, as SPIR-V words, which is how Vulkan takes them.
// build.py compiles each src/<module>/<name>.slang to <module>/<name>.spv
// under the build's obj folder, which it gives the compiler as a folder to
// #embed from, and builds them before any C++.
namespace shaders {

namespace detail {

// The words of a SPIR-V module embedded as bytes, checked as SPIR-V.
template <std::size_t Size>
consteval std::array<std::uint32_t, Size / 4>
words(const unsigned char (&bytes)[Size]) { // NOLINT(modernize-avoid-c-arrays)
    static_assert(Size % 4 == 0, "a SPIR-V module is whole words");
    static_assert(std::endian::native == std::endian::little,
                  "SPIR-V is stored little-endian, as these words are read");
    return std::bit_cast<std::array<std::uint32_t, Size / 4>>(bytes);
}

// #embed is C23's, which Clang allows in C++ as an extension.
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

inline constexpr auto kMesh = detail::words(detail::kMesh);
inline constexpr auto kOverlay = detail::words(detail::kOverlay);
inline constexpr auto kPresent = detail::words(detail::kPresent);
inline constexpr auto kFsr3 = detail::words(detail::kFsr3);
inline constexpr auto kCull = detail::words(detail::kCull);

static_assert(kMesh[0] == 0x07230203 && kOverlay[0] == 0x07230203 && kPresent[0] == 0x07230203 &&
                  kFsr3[0] == 0x07230203,
              "not SPIR-V");

} // namespace shaders
