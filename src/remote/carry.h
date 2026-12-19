#pragma once

#include "host/host.h"
#include "host/link.h"
#include "host/wire.h"
#include "net/peer.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>

namespace remote {

// What a build of the game is known by to another over the transport: only
// two of the same play together. It goes up whenever what goes between a
// host and a client means something else, or the simulation steps
// otherwise. Nothing checks that it has gone up when it should have.
constexpr std::uint64_t kBuild = 2;

// The port a host is found on unless another is asked for.
constexpr std::uint16_t kPort = 24642;

// A host's end of the transport: each client that finds the host over it is
// a client of the host like any other, with a link of its own. What comes
// from a client is what it asks, and what the host tells it goes back:
// what is asked of a character, how far a client has got and what is told
// of a tick go loose, and everything else in order. A client that goes has
// its players leave.
class Hosting {
public:
    // `own` is the host's own keys, which it keeps: a client knows it is
    // the same host by them.
    Hosting(host::Host& host, std::unique_ptr<net::Datagrams> datagrams, std::uint64_t seed,
            const net::KeyPair& own);

    // A tick of the host goes between these two: before it, what has come
    // from the clients is given to the host to hear; after it, what the
    // host has told goes to them.
    void receive();
    void send();

    // How many clients there are.
    [[nodiscard]] std::size_t clients() const {
        return links_.size();
    }

private:
    host::Host& host_;
    net::Server server_;
    // Each client's link to the host, by the number of its connection.
    std::map<std::uint64_t, std::shared_ptr<host::Link>> links_;
};

// A client's end of the transport: a link, as the client has to a host in
// its own program, whose other end is a host found over the transport. The
// level and the sites are made here from what the host says of them.
class Joining {
public:
    // `map_path` is where the map of the world is read from, for a level
    // made from it. `own` is the client's own keys, by which the host
    // knows it; `expected` is the key the host is to have, if the client
    // has met it before.
    Joining(std::unique_ptr<net::Datagrams> datagrams, const net::Address& host,
            std::string map_path, std::uint64_t seed, const net::KeyPair& own,
            std::optional<net::Key> expected = std::nullopt);

    // The client's end.
    [[nodiscard]] const std::shared_ptr<host::Link>& link() const {
        return link_;
    }

    // A tick of the client's goes between these two: before it, what the
    // host has told is put on the link; after it, what the client has
    // asked goes to the host.
    void receive();
    void send();

    // Whether the host has answered; why it did not let the client in, if
    // it did not; whether it has not answered or has not been heard from
    // for too long; and how many things that came could not be read.
    [[nodiscard]] bool joined() {
        return client_.connection() != nullptr;
    }
    [[nodiscard]] net::Refusal refused() const {
        return client_.refused();
    }
    [[nodiscard]] bool gone() const {
        return client_.gone();
    }
    [[nodiscard]] std::uint64_t garbled() const {
        return garbled_;
    }
    // The host's key, once it has answered.
    [[nodiscard]] const std::optional<net::Key>& host_key() const {
        return client_.host_key();
    }

private:
    net::Client client_;
    host::Reading reading_;
    std::shared_ptr<host::Link> link_;
    std::uint64_t garbled_ = 0;
};

} // namespace remote
