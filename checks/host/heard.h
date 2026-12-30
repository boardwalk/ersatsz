#pragma once

#include "follower.h"
#include "game/messages.h"
#include "session/server.h"

#include <cstddef>
#include <deque>
#include <map>
#include <variant>
#include <vector>

// The host's answers on its own link.
namespace hostcheck {

[[nodiscard]] inline std::ptrdiff_t count_balls(const std::vector<sim::ObjectInfo>& objects) {
    return std::ranges::count(objects, "ball", &sim::ObjectInfo::kind);
}

// The host's messages since the last look, sorted by type.
struct Heard {
    std::vector<game::Welcome> welcomes;
    std::vector<game::JoinRefused> refused;
    std::vector<game::CharacterList> lists;
    std::size_t placed = 0;
    // The places shown and hidden.
    std::vector<sim::ObjectId> places;
    std::vector<sim::ObjectId> gone;
    Placements told_places;
    // True for a place that was last shown whole.
    std::map<sim::ObjectId, bool> whole;
    std::size_t worlds = 0;
    int logged_in = 0;
    std::vector<session::SeatCleared> left;
};

[[nodiscard]] inline Heard receive_all(session::Server& host) {
    host.receive_messages();
    Heard all;
    std::deque<session::HostMessage>& told = sort_messages(host.get_link()).said;
    for (; !told.empty(); told.pop_front()) {
        const session::HostMessage& each = told.front();
        if (const auto* welcome = std::get_if<game::Welcome>(&each)) {
            all.welcomes.push_back(*welcome);
        } else if (const auto* no = std::get_if<game::JoinRefused>(&each)) {
            all.refused.push_back(*no);
        } else if (const auto* list = std::get_if<game::CharacterList>(&each)) {
            all.lists.push_back(*list);
        } else if (const auto* placed = std::get_if<game::PlaceShown>(&each)) {
            all.placed += 1;
            all.places.push_back(placed->id);
            all.told_places[placed->id] = placed->placement;
            all.whole[placed->id] = placed->is_complete;
        } else if (const auto* unplaced = std::get_if<game::PlaceHidden>(&each)) {
            all.gone.push_back(unplaced->id);
        } else if (std::holds_alternative<game::WorldInfo>(each)) {
            all.worlds += 1;
        } else if (const auto* gone = std::get_if<session::SeatCleared>(&each)) {
            all.left.push_back(*gone);
        } else if (std::holds_alternative<game::LoginAccepted>(each)) {
            all.logged_in += 1;
        }
    }
    return all;
}

[[nodiscard]] inline Heard send_request(session::Server& host, const session::ClientMessage& what) {
    host.get_link()->to_host.push_back(what);
    return receive_all(host);
}

// For a seat of the host's own client.
[[nodiscard]] inline std::vector<game::CharacterInfo> request_characters(session::Server& host,
                                                                         session::Seat seat) {
    const Heard all = send_request(host, game::ListCharacters{.seat = seat});
    return all.lists.size() == 1 ? all.lists.front().characters
                                 : std::vector<game::CharacterInfo>();
}

// The host only compares proofs, so any will do here.
[[nodiscard]] inline bool log_in(session::Server& host, session::Seat seat, const char* name) {
    return send_request(host,
                        game::Login{.seat = seat, .name = name, .proof = {1, 2, 3}, .create = true})
               .logged_in == 1;
}

// Makes an account for a client on another machine, as only the host's own player can.
inline void create_account(session::Server& host, const char* name,
                           const account::Proof& proof = {1, 2, 3}) {
    constexpr session::Seat kSpare{99};
    host.get_link()->to_host.emplace_back(
        game::Login{.seat = kSpare, .name = name, .proof = proof, .create = true});
    host.get_link()->to_host.emplace_back(game::Leave{.seat = kSpare});
    host.receive_messages();
}

} // namespace hostcheck
