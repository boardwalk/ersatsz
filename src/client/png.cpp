#include "client/png.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <span>
#include <vector>

namespace client {

namespace {

void append_u32(std::vector<std::uint8_t>& out, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        out.push_back(static_cast<std::uint8_t>(value >> static_cast<unsigned>(shift)));
    }
}

// The checksum PNG puts after every chunk.
std::uint32_t crc32(std::span<const std::uint8_t> bytes) {
    std::uint32_t crc = 0xffffffffU;
    for (const std::uint8_t byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1U) ^ ((crc & 1U) != 0 ? 0xedb88320U : 0U);
        }
    }
    return ~crc;
}

// A chunk is its length, a four-letter type, its data, and a checksum of the
// type and data.
void append_chunk(std::vector<std::uint8_t>& out, const char* type,
                  std::span<const std::uint8_t> data) {
    append_u32(out, static_cast<std::uint32_t>(data.size()));
    const std::size_t start = out.size();
    out.insert(out.end(), type, type + 4);
    out.insert(out.end(), data.begin(), data.end());
    append_u32(out, crc32(std::span(out).subspan(start)));
}

// Wraps bytes in the zlib format without compressing them: blocks of at most
// 65535 bytes, each with its length, then a checksum of everything.
std::vector<std::uint8_t> zlib_stored(std::span<const std::uint8_t> bytes) {
    constexpr std::size_t kBlock = 65535;
    std::vector<std::uint8_t> out = {0x78, 0x01};
    std::uint32_t low = 1;
    std::uint32_t high = 0;
    std::size_t offset = 0;
    do {
        const std::size_t size = std::min(kBlock, bytes.size() - offset);
        const bool last = offset + size == bytes.size();
        const auto length = static_cast<std::uint16_t>(size);
        const auto inverse = static_cast<std::uint16_t>(~length);
        out.insert(out.end(), {
                                  static_cast<std::uint8_t>(last ? 1 : 0),
                                  static_cast<std::uint8_t>(length & 0xffU),
                                  static_cast<std::uint8_t>(length >> 8U),
                                  static_cast<std::uint8_t>(inverse & 0xffU),
                                  static_cast<std::uint8_t>(inverse >> 8U),
                              });
        for (const std::uint8_t byte : bytes.subspan(offset, size)) {
            out.push_back(byte);
            low = (low + byte) % 65521U;
            high = (high + low) % 65521U;
        }
        offset += size;
    } while (offset < bytes.size());
    append_u32(out, (high << 16U) | low);
    return out;
}

} // namespace

bool save_png(const render::Image& image, const char* path) {
    const std::size_t width = image.size.width;
    const std::size_t height = image.size.height;
    if (width == 0 || height == 0 || image.rgba.size() != width * height * 4) {
        return false;
    }

    // Red, green and blue for each pixel; every row starts with a zero that
    // says the row is stored as it is.
    std::vector<std::uint8_t> rows;
    rows.reserve(height * ((width * 3) + 1));
    for (std::size_t y = 0; y < height; ++y) {
        rows.push_back(0);
        for (std::size_t x = 0; x < width; ++x) {
            const std::size_t pixel = ((y * width) + x) * 4;
            rows.insert(rows.end(),
                        {image.rgba[pixel], image.rgba[pixel + 1], image.rgba[pixel + 2]});
        }
    }

    std::vector<std::uint8_t> file = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    std::vector<std::uint8_t> header;
    append_u32(header, image.size.width);
    append_u32(header, image.size.height);
    // Eight bits a channel, colour type 2 (red, green, blue), and the only
    // compression, filter and interlace methods PNG defines.
    header.insert(header.end(), {8, 2, 0, 0, 0});
    append_chunk(file, "IHDR", header);
    append_chunk(file, "IDAT", zlib_stored(rows));
    append_chunk(file, "IEND", {});

    std::FILE* out = std::fopen(path, "wb");
    if (out == nullptr) {
        return false;
    }
    const bool written = std::fwrite(file.data(), 1, file.size(), out) == file.size();
    return std::fclose(out) == 0 && written;
}

} // namespace client
