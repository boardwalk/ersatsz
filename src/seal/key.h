// The key the game's fetched files are locked with, which every copy of the
// game has: so that they are of no use to whoever finds them on the server
// without the game, and nothing more. It is in the repository because the
// repository is not public; if it ever is, make a new one and publish again
// (build.py publish), since every file sealed with this one is then open.
#pragma once

#include <array>
#include <cstdint>

namespace seal {

inline constexpr std::array<std::uint8_t, 32> kKey = {
    0x19, 0xdc, 0x79, 0x31, 0x58, 0xfc, 0x77, 0xfd, 0x4f, 0x76, 0x18, 0x23, 0xb9, 0xfc, 0xbd, 0xfb,
    0xd6, 0xe7, 0xd7, 0xe2, 0xde, 0xf9, 0xe8, 0xb1, 0xd6, 0xb0, 0x67, 0x08, 0x19, 0x05, 0x91, 0x49,
};

} // namespace seal
