#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string_view>
#include <type_traits>

// The hash that machines compare to check that their simulations match.
namespace sim {

// XXH3, which is the same on every machine. It uses the processor's vector
// instructions, so it is much faster on one large block than on many small.
[[nodiscard]] std::uint64_t hash_block(std::uint64_t seed, std::string_view bytes);

// Collects small values into blocks and hashes those.
class Hasher {
public:
    void add_bytes(std::string_view bytes) {
        if (bytes.size() > buffer_.size() - used_) {
            hash_ = get_hash();
            used_ = 0;
            if (bytes.size() > buffer_.size()) {
                hash_ = hash_block(hash_, bytes);
                return;
            }
        }
        char* to = buffer_.data() + used_;
        used_ += bytes.size();
        // Nearly all are one of these sizes, which copy faster when known.
        switch (bytes.size()) {
        case 1:
            *to = bytes.front();
            break;
        case 4:
            std::memcpy(to, bytes.data(), 4);
            break;
        case 8:
            std::memcpy(to, bytes.data(), 8);
            break;
        case 12:
            std::memcpy(to, bytes.data(), 12);
            break;
        default:
            std::ranges::copy(bytes, to);
        }
    }

    // For numbers of a fixed size, bit by bit: 0.0 and -0.0 are different.
    template <typename T>
        requires std::is_arithmetic_v<T>
    void add_number(T number) {
        std::array<char, sizeof(T)> bytes;
        std::memcpy(bytes.data(), &number, sizeof(T));
        add_bytes({bytes.data(), bytes.size()});
    }

    [[nodiscard]] std::uint64_t get_hash() const {
        return hash_block(hash_, {buffer_.data(), used_});
    }

private:
    std::uint64_t hash_ = 0;
    std::size_t used_ = 0;
    std::array<char, 1024> buffer_{};
};

} // namespace sim
