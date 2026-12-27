#pragma once

#include "session/link.h"

#include <optional>
#include <string>
#include <string_view>

// Messages as bytes: their name and fields as CBOR. Both ends must be the same
// build.
namespace session {

[[nodiscard]] std::string encode_message(const ClientMessage& message);
[[nodiscard]] std::optional<ClientMessage> decode_client_message(std::string_view wire);

// Returns an empty string if the game cannot send it.
[[nodiscard]] std::string encode_message(const HostMessage& message);

// For compressing packets (net/compression.h). It has every name that messages use,
// and is the same in every copy of a build.
[[nodiscard]] std::string build_wire_dictionary();

// Decodes what a host sends to one client, which must be read in order.
class MessageReader {
public:
    // Levels may need the map at this path.
    explicit MessageReader(std::string map_path);

    // Returns nothing if it is not a valid message, or its level or place
    // cannot be rebuilt.
    [[nodiscard]] std::optional<HostMessage> decode(std::string_view wire);

private:
    game::MessageRestorer restorer_;
};

} // namespace session
