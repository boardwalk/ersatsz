#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace net {

// Writes packets. Integers have their lowest byte first.
class Writer {
public:
    void write_u8(std::uint8_t value) {
        bytes_.push_back(static_cast<char>(value));
    }
    void write_u16(std::uint16_t value) {
        write_integer(value, 2);
    }
    void write_u32(std::uint32_t value) {
        write_integer(value, 4);
    }
    void write_u64(std::uint64_t value) {
        write_integer(value, 8);
    }
    void write_bytes(std::string_view value) {
        bytes_.append(value);
    }

    // Writes their count first, for `read_counted`.
    void write_counted(std::string_view value) {
        write_u32(static_cast<std::uint32_t>(value.size()));
        write_bytes(value);
    }

    [[nodiscard]] std::size_t get_size() const {
        return bytes_.size();
    }
    [[nodiscard]] std::string take() {
        return std::move(bytes_);
    }

private:
    void write_integer(std::uint64_t value, int width) {
        for (int at = 0; at < width; ++at) {
            bytes_.push_back(
                static_cast<char>((value >> (8U * static_cast<unsigned>(at))) & 0xFFU));
        }
    }

    std::string bytes_;
};

// Reading past the end returns zeros and no bytes. Check is_valid() once at
// the end.
class Reader {
public:
    explicit Reader(std::string_view bytes) : bytes_(bytes) {}

    [[nodiscard]] std::uint8_t read_u8() {
        return static_cast<std::uint8_t>(read_integer(1));
    }
    [[nodiscard]] std::uint16_t read_u16() {
        return static_cast<std::uint16_t>(read_integer(2));
    }
    [[nodiscard]] std::uint32_t read_u32() {
        return static_cast<std::uint32_t>(read_integer(4));
    }
    [[nodiscard]] std::uint64_t read_u64() {
        return read_integer(8);
    }
    [[nodiscard]] std::string_view read_bytes(std::size_t count) {
        if (count > count_remaining()) {
            truncated_ = true;
            position_ = bytes_.size();
            return {};
        }
        const std::string_view read = bytes_.substr(position_, count);
        position_ += count;
        return read;
    }

    [[nodiscard]] std::string_view read_counted() {
        return read_bytes(read_u32());
    }

    [[nodiscard]] std::size_t count_remaining() const {
        return bytes_.size() - position_;
    }
    [[nodiscard]] bool is_valid() const {
        return !truncated_;
    }

private:
    [[nodiscard]] std::uint64_t read_integer(std::size_t width) {
        const std::string_view read = read_bytes(width);
        std::uint64_t value = 0;
        for (std::size_t at = 0; at < read.size(); ++at) {
            value |= std::uint64_t{static_cast<std::uint8_t>(read[at])} << (8U * at);
        }
        return value;
    }

    std::string_view bytes_;
    std::size_t position_ = 0;
    bool truncated_ = false;
};

} // namespace net
