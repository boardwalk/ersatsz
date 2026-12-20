#pragma once

#include "game/carried.h"
#include "game/following.h"
#include "game/locks.h"
#include "game/said.h"
#include "session/said.h"
#include "world/map_land.h"
#include "world/places.h"

#include <memory>
#include <string>
#include <variant>

// Where the machinery of a session and the game meet: the one thing of the
// game's that the machinery reads (src/session).
//
// The machinery steps a simulation, takes what players ask in time, keeps
// clients' simulations in step with the host's, looks ahead and goes back,
// and carries what is said between machines. It does that knowing only
// what game/carried.h says it carries, and what is here: every kind of
// thing there is to say over a link, of which it names only its own
// (session/said.h) and passes the rest on; and the few things it has to
// ask the game about them.
//
// So a kind of thing the game says, or does to its simulation, is added
// here and in the game, and the machinery is not touched.
namespace session {

// What a client asks, and what it is told: the machinery's own, and then
// the game's.
using Asked = std::variant<Input, Looked, Follow, Reached, game::List, game::Join, game::Leave,
                           game::Mode, game::Place, game::Login>;
using Told = std::variant<Began, Ticked, Dropped, Seated, Unseated, game::World, game::Accounts,
                          game::LoggedIn, game::Denied, game::Characters, game::Welcome,
                          game::Refused, game::Placed, game::Unplaced, game::Going>;

} // namespace session

namespace game {

// The world as one that follows begins with it, if something told is what
// a world begins from: nothing if it is not. With the rules of the kinds
// of thing there are, which are the host's: the game's own, which are read
// only when a world does begin, or those given.
[[nodiscard]] std::unique_ptr<Following> begins(const session::Told& told);
[[nodiscard]] std::unique_ptr<Following> begins(const session::Told& told, sim::Kinds kinds);

// Whether something told can go as bytes: not a level that nothing makes
// again from a recipe.
[[nodiscard]] bool goes_as_bytes(const session::Told& told);

// Makes whole again what was told, as it arrives as bytes: two things do
// not go as they are, since either end can make them. A level goes as its
// recipe, and is made here with the map of the world read from where this
// is given; a site as how it was placed, and they have to come in the
// number it has.
class Arrival {
public:
    explicit Arrival(std::string map_path);

    // False if what was told cannot be made whole.
    [[nodiscard]] bool arrived(session::Told& told);

private:
    std::string map_path_;
    // The land of the map the level is made from, if it is made from one,
    // kept for as long as this is.
    std::shared_ptr<const world::MapLand> map_;
};

} // namespace game
