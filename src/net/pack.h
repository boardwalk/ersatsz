#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace net {

// Makes what a packet carries smaller, and what was made smaller whole
// again: Zstandard, with a dictionary of what is likely to be said.
//
// A packet is a hundred bytes or two, which is too little for anything to
// be found twice in it: nearly all that can be saved is what it has in
// common with every other packet, and that is what the dictionary is.
// Both ends have the same one. It is only bytes that are likely to come
// up, in any order: whoever knows what is said makes it, and what is not
// in it still goes, a little less small.
//
// Each packet is packed by itself, so that any may be lost or come out of
// order.
class Packer {
public:
    explicit Packer(std::string_view dictionary);
    ~Packer();
    Packer(const Packer&) = delete;
    Packer& operator=(const Packer&) = delete;
    Packer(Packer&&) = delete;
    Packer& operator=(Packer&&) = delete;

    // Some bytes packed, if that is shorter than they are: nothing if it
    // is not.
    [[nodiscard]] std::optional<std::string> pack(std::string_view plain);
    // What was packed: nothing if it is not something packed, or comes to
    // more than `most` bytes, which whoever packed it is not to be
    // trusted about.
    [[nodiscard]] std::optional<std::string> unpack(std::string_view packed, std::size_t most);

private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace net
