#pragma once

#include "account/account.h"
#include "game/level.h"
#include "game/place_maker.h"
#include "game/simulation_types.h"
#include "places/places.h"
#include "record/value.h"
#include "script/scripts.h"
#include "session/messages.h"
#include "world/level.h"
#include "world/position.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The game's own messages between client and host (session/messages.h has the
// rest). kName is part of the format. A host with a saved world has accounts:
// a seat logs in, then joins as one of its account's characters. On other
// hosts, characters are new and have no names.
namespace game {

using session::Seat;

// Messages from the client.

struct ListCharacters {
    static constexpr std::string_view kName = "list_characters";
    Seat seat;
};

// Joins as an existing character, or as a new one called `name`.
struct Join {
    static constexpr std::string_view kName = "join";
    Seat seat;
    std::optional<sim::CharacterId> character;
    std::string name;
};

// Also logs the seat out.
struct Leave {
    static constexpr std::string_view kName = "leave";
    Seat seat;
};

// Turns a mode such as sim::kFlying on or off. The host may ignore it.
struct SetMode {
    static constexpr std::string_view kName = "set_mode";
    Seat seat;
    std::uint8_t mode = 0;
    bool on = false;
};

// The host may ignore this too.
struct MoveCharacter {
    static constexpr std::string_view kName = "move_character";
    Seat seat;
    world::Position feet;
};

// A choice that a player made in a panel, such as "use" or "drop" with an
// `object`. The host ignores it unless the character's script declares it.
struct AskCharacter {
    static constexpr std::string_view kName = "ask_character";
    Seat seat;
    std::string name;
    sim::Values values;
};

// Logs a seat in.
struct Login {
    static constexpr std::string_view kName = "login";
    Seat seat;
    std::string name;
    account::Proof proof{};
    // Makes the account if there is none. Only the host's own player may do this.
    bool create = false;
};

// Only for accounts with a flag that allows it. The value is one of game/commands.h, and the answer
// has the same number.
struct Command {
    static constexpr std::string_view kName = "command";
    Seat seat;
    std::uint32_t number = 0;
    record::Value value;
};

// Messages from the host.

// Always the first message. The level is not sent to other machines, which make it from
// the recipe. `scripts` has only those that clients run.
struct WorldInfo {
    static constexpr std::string_view kName = "world_info";
    Recipe recipe;
    world::Level level;
    script::SharedScripts scripts;
    script::Version scripts_version;
    // Not sent. The simulation and the view both take their places from here.
    std::shared_ptr<SharedPlaces> places;
};

// The scripts that a ScriptsSwitched will soon change to.
struct ScriptsComing {
    static constexpr std::string_view kName = "scripts_coming";
    script::Version version;
    script::SharedScripts scripts = std::make_shared<const script::Scripts>();
};

// Always the second message.
struct AccountsInfo {
    static constexpr std::string_view kName = "accounts_info";
    bool enabled = false;
    account::Realm realm{};
};

// `flags` are the account's special permissions.
struct LoginAccepted {
    static constexpr std::string_view kName = "login_accepted";
    Seat seat;
    std::string name;
    std::vector<std::string> flags;
};
struct LoginDenied {
    static constexpr std::string_view kName = "login_denied";
    Seat seat;
    // The name or the password is wrong.
    static constexpr std::string_view kWrong = "wrong";
    // These two say nothing about the proof, which was not looked at: others gave wrong
    // ones for this account lately, or this connection gave too many.
    static constexpr std::string_view kWait = "wait";
    static constexpr std::string_view kTooMany = "too_many";
    // There is no such account. Only the host's own player is told.
    static constexpr std::string_view kUnknown = "unknown";
    std::string reason;
};

// Only one of `error` and `value` is set.
struct CommandAnswer {
    static constexpr std::string_view kName = "command_answer";
    Seat seat;
    std::uint32_t number = 0;
    std::string error;
    record::Value value;
};

struct CharacterInfo {
    sim::CharacterId number;
    std::string name;
    std::size_t places_finished = 0;
    std::uint32_t seconds_played = 0;
    bool in_use = false;
};

struct CharacterList {
    static constexpr std::string_view kName = "character_list";
    Seat seat;
    std::vector<CharacterInfo> characters;
};

struct Welcome {
    static constexpr std::string_view kName = "welcome";
    Seat seat;
    sim::CharacterId number;
    std::string name;
    Entity character;
    world::Position start;
    world::Position feet;
};

// `reason` is one of the words below, or empty for anything else.
struct JoinRefused {
    static constexpr std::string_view kName = "join_refused";
    Seat seat;
    std::string reason;

    static constexpr std::string_view kPlaying = "in_use";
    static constexpr std::string_view kNoName = "no_name";
    static constexpr std::string_view kNameTaken = "name_taken";
};

// A place for the client to make and draw. Far ones have no insides, and are
// sent again when a player gets closer.
struct PlaceShown {
    static constexpr std::string_view kName = "place_shown";
    sim::ObjectId id;
    places::Placement placement;
    bool is_complete = true;
};
struct PlaceHidden {
    static constexpr std::string_view kName = "place_hidden";
    sim::ObjectId id;
};

} // namespace game
