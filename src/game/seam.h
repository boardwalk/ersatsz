#pragma once

#include "game/follower_world.h"
#include "game/messages.h"
#include "game/simulation_types.h"
#include "land/map_land.h"
#include "places/places.h"
#include "session/messages.h"

#include <memory>
#include <string>
#include <variant>

// The only part of the game that the session code may use, with
// simulation_types.h and encoding.h. `build.py lint` checks this. The session
// code steps the simulation, keeps clients in sync and carries messages
// without knowing what they mean, so new messages and changes can be added
// without touching it.
namespace session {

using ClientMessage = std::variant<Input, LookUpdate, Follow, FollowProgress, game::ListCharacters,
                                   game::Join, game::Leave, game::SetMode, game::MoveCharacter,
                                   game::AskCharacter, game::Login, game::Command>;
using HostMessage =
    std::variant<FollowStarted, TickUpdate, FollowStopped, SeatAssigned, SeatCleared,
                 game::WorldInfo, game::AccountsInfo, game::LoginAccepted, game::LoginDenied,
                 game::CharacterList, game::Welcome, game::JoinRefused, game::PlaceShown,
                 game::PlaceHidden, game::ScriptsComing, game::CommandAnswer>;

} // namespace session

namespace game {

// Returns nothing unless `message` is a WorldInfo.
[[nodiscard]] std::unique_ptr<FollowerWorld>
create_follower_world(const session::HostMessage& message);

// Gives the follower what a later change needs, such as scripts. Ignores all other
// messages.
void prepare_follower_world(FollowerWorld& world, const session::HostMessage& message);

// False for a level that has no recipe.
[[nodiscard]] bool can_encode(const session::HostMessage& message);

// Rebuilds the levels that arrive as recipes, and checks places.
class MessageRestorer {
public:
    explicit MessageRestorer(std::string map_path);

    // Returns false if it cannot be rebuilt.
    [[nodiscard]] bool restore(session::HostMessage& message);

private:
    std::string map_path_;
    // Read by the level's land.
    std::shared_ptr<const land::MapLand> map_;
};

} // namespace game
