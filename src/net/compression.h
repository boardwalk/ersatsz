#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace net {

// Compresses packets one at a time, with Zstandard. Both ends need the same
// dictionary, which can be any bytes that are likely in packets.
class Compressor {
public:
    explicit Compressor(std::string_view dictionary);
    ~Compressor();
    Compressor(const Compressor&) = delete;
    Compressor& operator=(const Compressor&) = delete;
    Compressor(Compressor&&) = delete;
    Compressor& operator=(Compressor&&) = delete;

    // Returns nothing if that would not make it shorter.
    [[nodiscard]] std::optional<std::string> compress(std::string_view plain);
    // Returns nothing if it is invalid, or longer than `max_size`.
    [[nodiscard]] std::optional<std::string> decompress(std::string_view compressed,
                                                        std::size_t max_size);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace net
