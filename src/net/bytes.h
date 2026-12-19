#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace net {

// Whole numbers and bytes put one after another, lowest byte of a number
// first: how a packet is written.
class Writer {
public:
    void u8(std::uint8_t value) {
        bytes_.push_back(static_cast<char>(value));
    }
    void u16(std::uint16_t value) {
        whole(value, 2);
    }
    void u32(std::uint32_t value) {
        whole(value, 4);
    }
    void u64(std::uint64_t value) {
        whole(value, 8);
    }
    void bytes(std::string_view value) {
        bytes_.append(value);
    }

    [[nodiscard]] std::size_t size() const {
        return bytes_.size();
    }
    [[nodiscard]] std::string take() {
        return std::move(bytes_);
    }

private:
    void whole(std::uint64_t value, int width) {
        for (int at = 0; at < width; ++at) {
            bytes_.push_back(
                static_cast<char>((value >> (8U * static_cast<unsigned>(at))) & 0xFFU));
        }
    }

    std::string bytes_;
};

// The same read back. Reading past the end gives noughts and no bytes, and
// is remembered: whoever reads asks once, at the end, whether all of it
// was there.
class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}

    [[nodiscard]] std::uint8_t u8() {
        return static_cast<std::uint8_t>(whole(1));
    }
    [[nodiscard]] std::uint16_t u16() {
        return static_cast<std::uint16_t>(whole(2));
    }
    [[nodiscard]] std::uint32_t u32() {
        return static_cast<std::uint32_t>(whole(4));
    }
    [[nodiscard]] std::uint64_t u64() {
        return whole(8);
    }
    [[nodiscard]] std::string_view bytes(std::size_t count) {
        if (count > left()) {
            short_ = true;
            at_ = bytes_.size();
            return {};
        }
        const std::string_view read = bytes_.substr(at_, count);
        at_ += count;
        return read;
    }

    [[nodiscard]] std::size_t left() const {
        return bytes_.size() - at_;
    }
    // Whether everything read was there.
    [[nodiscard]] bool good() const {
        return !short_;
    }

private:
    [[nodiscard]] std::uint64_t whole(std::size_t width) {
        const std::string_view read = bytes(width);
        std::uint64_t value = 0;
        for (std::size_t at = 0; at < read.size(); ++at) {
            value |= std::uint64_t{static_cast<std::uint8_t>(read[at])} << (8U * at);
        }
        return value;
    }

    std::string_view bytes_;
    std::size_t at_ = 0;
    bool short_ = false;
};

} // namespace net
