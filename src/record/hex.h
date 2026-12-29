#pragma once

#include <cstdint>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>

// Bytes as two hexadecimal digits each, in lower case.
namespace record {

template <std::ranges::range Bytes> [[nodiscard]] std::string write_hex(const Bytes& bytes) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    std::string text;
    for (const auto each : bytes) {
        const auto byte = static_cast<std::uint8_t>(each);
        text.push_back(kDigits[byte >> 4U]);
        text.push_back(kDigits[byte & 0xFU]);
    }
    return text;
}

// Returns nothing if there is anything else in the text.
[[nodiscard]] inline std::optional<std::string> read_hex(std::string_view text) {
    constexpr std::string_view kDigits = "0123456789abcdef";
    if (text.size() % 2 != 0) {
        return std::nullopt;
    }
    std::string bytes;
    for (std::size_t at = 0; at < text.size(); at += 2) {
        const std::size_t high = kDigits.find(text[at]);
        const std::size_t low = kDigits.find(text[at + 1]);
        if (high == std::string_view::npos || low == std::string_view::npos) {
            return std::nullopt;
        }
        bytes.push_back(static_cast<char>((high * 16) + low));
    }
    return bytes;
}

} // namespace record
