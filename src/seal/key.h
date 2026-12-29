#pragma once

#include <array>
#include <cstdint>

// The key for the files the game downloads. Every copy of the game has it, so
// it only keeps others from using the files. If this repository becomes
// public, make a new key, delete the published files, which are not sealed again
// otherwise, and run build.py publish. Older builds then cannot download any more.
namespace seal {

inline constexpr std::array<std::uint8_t, 32> kKey = {
    0x19, 0xdc, 0x79, 0x31, 0x58, 0xfc, 0x77, 0xfd, 0x4f, 0x76, 0x18, 0x23, 0xb9, 0xfc, 0xbd, 0xfb,
    0xd6, 0xe7, 0xd7, 0xe2, 0xde, 0xf9, 0xe8, 0xb1, 0xd6, 0xb0, 0x67, 0x08, 0x19, 0x05, 0x91, 0x49,
};

} // namespace seal
