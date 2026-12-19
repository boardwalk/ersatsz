#include "host/host.h"

#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "world/kept.h"
#include "world/map.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <exception>
#include <format>
#include <iterator>
#include <random>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

namespace host {

namespace {

// The keys the world is kept under, in its store. A number in a key is
// written with ten digits, so that keys are in the order of their numbers.
//
//   world/format     which way of keeping the world this is: kFormat
//   world/realm      the world's own number, for its accounts' passwords
//   account/NAME     an account: account::Account
//   world/unlocked   the keys taken and the doors opened: world::Unlocked
//   site/N           site N as it was placed: world::Placement
//   player/N         player N: world::Player
//
// The way of keeping the world. It goes up when what is kept can no longer
// be read as it is, and then a world kept the old way is left where it is
// and a new one begun; adding a field to what is kept does not need that
// (see record/fields.h).
constexpr std::uint64_t kFormat = 3;
constexpr const char* kWorldFolder = "world";
constexpr std::string_view kFormatKey = "world/format";
constexpr std::string_view kUnlockedKey = "world/unlocked";
constexpr std::string_view kSites = "site/";
constexpr std::string_view kPlayers = "player/";

// The highest number anything is kept under: all that ten digits hold. And
// the most players one client has.
constexpr std::uint64_t kMostNumber = 9'999'999'999;
constexpr std::size_t kMostSeats = 8;

// Whether a place is somewhere in the world: all of it a number, within a
// sector or so of the sector it is measured from, and that within the
// world. What comes from another machine is not taken on trust.
bool somewhere(const world::Position& at) {
    constexpr float kFurthest = 2.0F * static_cast<float>(world::kSectorCells) * world::kCellSize;
    constexpr std::int32_t kHalf = world::kWorldSectors / 2;
    const auto near = [](float part) { return std::isfinite(part) && std::abs(part) <= kFurthest; };
    const auto within = [](std::int32_t part) { return part >= -kHalf && part <= kHalf; };
    return near(at.offset.x) && near(at.offset.y) && near(at.offset.z) && within(at.sector.x) &&
           within(at.sector.y) && within(at.sector.z);
}

std::string numbered(std::string_view kind, std::uint64_t number) {
    return std::format("{}{:010}", kind, number);
}

template <typename T> std::string record_of(const T& thing) {
    return record::cbor_of(record::value_of(thing));
}

// Makes a thing what a record kept in the store says it is. False if it is
// not such a record.
template <typename T> bool read_record(std::string_view bytes, T& thing) {
    const std::optional<record::Value> value = record::value_of_cbor(bytes);
    return value && record::read(*value, thing);
}

// Opens the store a world is kept in, in the folder called world of the
// folder things are kept in. One kept another way than this is moved aside,
// and a new one begun. Nothing, and says why, if it cannot be opened.
std::unique_ptr<store::Store> open_store(const std::filesystem::path& keep) {
    const std::filesystem::path folder = keep / kWorldFolder;
    std::string why;
    std::unique_ptr<store::Store> store = store::Store::open(folder, &why);
    std::uint64_t format = kFormat;
    if (store) {
        bool empty = true;
        store->scan("", [&](std::string_view, std::string_view) {
            empty = false;
            return false;
        });
        const std::optional<std::string> kept = store->get(kFormatKey);
        if (!empty && !(kept && read_record(*kept, format))) {
            format = 0;
        }
    }
    if (store && format != kFormat) {
        store.reset();
        const std::filesystem::path aside = keep / std::format("world-format-{}", format);
        std::error_code error;
        std::filesystem::remove_all(aside, error);
        std::filesystem::rename(folder, aside, error);
        std::printf("ersatsz: the world in %s is kept another way than this program keeps one, "
                    "and has been moved to %s; a new world is begun\n",
                    folder.string().c_str(), aside.string().c_str());
        store = error ? nullptr : store::Store::open(folder, &why);
    }
    if (!store) {
        std::fprintf(stderr, "ersatsz: the world kept in %s cannot be opened: %s\n",
                     folder.string().c_str(), why.c_str());
    }
    return store;
}

// Reads what has been placed and unlocked in the world from where it is
// kept, if anything has been. False, and says why, if it cannot be read.
bool read_world(WorldState& state) {
    bool good = true;
    state.store->scan(kSites, [&](std::string_view key, std::string_view bytes) {
        world::Placement placement;
        // The sites have to come as they were placed, none missing.
        good = read_record(bytes, placement) &&
               key == numbered(kSites, state.places->sites().size() + 1);
        try {
            if (good) {
                state.places->add(placement);
            }
        } catch (const std::exception&) {
            // A site its dungeon cannot be made in, as a newer rule has it.
            good = false;
        }
        return good;
    });
    if (const std::optional<std::string> bytes = state.store->get(kUnlockedKey)) {
        good = good && read_record(*bytes, state.unlocked);
    }
    // The world's own number: made now, if this is the world's beginning.
    const std::optional<std::string> realm = state.store->get(account::kRealmKey);
    record::Bytes kept_realm;
    const std::optional<account::Realm> read =
        realm && read_record(*realm, kept_realm) ? account::realm_of(kept_realm) : std::nullopt;
    if (read) {
        state.realm = *read;
    } else {
        state.realm = account::new_realm();
        store::Batch batch;
        batch.put(std::string(account::kRealmKey), record_of(account::bytes_of(state.realm)));
        state.store->write(std::move(batch));
    }
    if (!good) {
        std::fprintf(stderr, "ersatsz: what is kept of the world cannot be read\n");
    }
    state.kept_sites = state.places->sites().size();
    state.opened_sites = state.kept_sites;
    return good;
}

// The player kept as `number`, if there is one. False, and says why, if
// they cannot be read.
bool read_player(const WorldState& state, std::uint64_t number,
                 std::optional<world::Player>& kept) {
    const std::optional<std::string> bytes = state.store->get(numbered(kPlayers, number));
    if (!bytes) {
        return true;
    }
    world::Player player;
    if (!read_record(*bytes, player) || !world::sound(player) ||
        std::ranges::any_of(player.sites, [&](std::uint32_t site) {
            return site > state.places->sites().size();
        })) {
        std::fprintf(stderr, "ersatsz: what is kept of player %llu cannot be read\n",
                     static_cast<unsigned long long>(number));
        return false;
    }
    kept = std::move(player);
    return true;
}

// The trails of every other player that is kept: those that can be read.
std::vector<world::Trail> others_trails(store::Store& store, std::uint64_t number) {
    std::vector<world::Trail> trails;
    store.scan(kPlayers, [&](std::string_view key, std::string_view bytes) {
        world::Player other;
        if (key != numbered(kPlayers, number) && read_record(bytes, other)) {
            trails.push_back(std::move(other.trail));
        }
        return true;
    });
    return trails;
}

// How many places a new player is tried at before there is given up on
// them, when nobody said where they come in.
constexpr int kStartTries = 8;

// Where a new player comes into the world, when nobody says where: the
// first at the usual start of the world scene, and every other somewhere
// dry chosen by chance from their number, anywhere in the world; and at
// each try after the first, somewhere else.
world::Cell new_start(const world::MapLand& map, std::uint64_t number, int attempt) {
    if (number == 1 && attempt == 0) {
        return kWorldStart;
    }
    std::mt19937_64 chance(world::scrambled((number << 8U) + static_cast<std::uint64_t>(attempt)));
    constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
    std::uniform_int_distribution<std::int32_t> anywhere(-kHalfWorld, kHalfWorld - 1);
    // Land that stands this far out of the sea, in steps: ten metres.
    constexpr std::int32_t kDry = 10 * world::kStepsPerMetre;
    world::Cell cell(anywhere(chance), 0, anywhere(chance));
    for (int tries = 0; tries < 200 && map.height(cell.x, cell.z, 1024) < kDry; ++tries) {
        cell = world::Cell(anywhere(chance), 0, anywhere(chance));
    }
    return cell;
}

} // namespace

sim::Nearby placed_near(const world::Places& places) {
    return [&places](world::Cell low, world::Cell high) {
        const world::PlacedNear near = places.near(low, high);
        sim::Placed placed;
        for (const world::PlacedSite::Group* group : near.groups) {
            placed.groups.push_back({.id = group->id, .pieces = group->pieces});
        }
        placed.portals = near.portals;
        placed.locks = near.locks;
        return placed;
    };
}

sim::Ground land_ground_of(const world::Land& land) {
    return [&land](world::Cell chunk) {
        return sim::ChunkGround{
            .pieces =
                world::land_ground(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
            .faces =
                world::land_faces(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
        };
    };
}

std::optional<Opened> open_world(const world::MapLand& map, const WorldSetup& setup) {
    WorldState state;
    state.places = std::make_unique<world::Places>();
    state.start = setup.start;
    if (setup.keep) {
        state.store = open_store(*setup.keep);
        if (!state.store || !read_world(state)) {
            return std::nullopt;
        }
    }
    world::Dungeon level = world::mapped_land(map, setup.start.value_or(kWorldStart), kLandReach,
                                              setup.block, setup.levels);
    if (!level.land) {
        return std::nullopt;
    }
    return Opened{.state = std::move(state), .level = std::move(level)};
}

Host::Host(world::Dungeon level, std::optional<WorldState> world,
           std::shared_ptr<const world::MapLand> map, bool bot, Recipe made_from)
    : map_(std::move(map)), level_(std::move(level)), made_from_(std::move(made_from)),
      world_(std::move(world)), bot_(bot) {
    static_cast<void>(connect(true));
    hole_new_sites();
    // The ground of a land is made where a character is, chunk by chunk.
    const sim::Ground ground =
        level_.land && level_.land->levels >= 2 ? land_ground_of(*level_.land) : sim::Ground();
    simulation_ =
        std::make_unique<sim::Simulation>(level_.pieces, ground, level_.portals, level_.locks,
                                          world_ ? placed_near(*world_->places) : sim::Nearby());
    if (world_) {
        simulation_->carry(world_->unlocked.taken, world_->unlocked.opened);
    }
    // Nobody follows yet: whoever does is told how all this left things.
    changes_.clear();
}

std::shared_ptr<Link> Host::connect(bool trusted) {
    // The level as it was before anything was placed in it, and then each
    // site there is, as the first client was told them.
    World told{.made_from = made_from_, .level = level_};
    if (told.level.land) {
        told.level.land->holes.clear();
    }
    Client client;
    client.link = std::make_shared<Link>();
    client.trusted = trusted;
    const std::shared_ptr<Link> link = clients_.emplace_back(std::move(client)).link;
    link->told.emplace_back(std::move(told));
    link->told.emplace_back(Accounts{
        .kept = keeps_accounts(),
        .realm = world_ ? world_->realm : account::Realm(),
    });
    for (std::size_t site = 0; site < holed_; ++site) {
        link->told.emplace_back(Placed{.site = sites().at(site)});
    }
    return link;
}

Host::Client* Host::client_of(const Link& link) {
    const auto found = std::ranges::find_if(
        clients_, [&](const Client& each) { return each.link.get() == &link; });
    return found == clients_.end() ? nullptr : &*found;
}

std::optional<account::Account> Host::kept_account(std::string_view name) const {
    if (!world_ || !world_->store) {
        return std::nullopt;
    }
    account::Account account;
    const std::optional<std::string> kept = world_->store->get(account::key_of(name));
    return kept && read_record(*kept, account) ? std::optional(std::move(account)) : std::nullopt;
}

// What is kept of an account is read each time it is wanted: two seats may
// be the same account's, and each adds to its characters.
std::optional<account::Account> Host::account_of(const Client& client, Seat seat) const {
    const auto said = client.accounts.find(seat);
    return said == client.accounts.end() ? std::nullopt : kept_account(said->second);
}

bool Host::may(const Client& client, Seat seat, std::string_view flag) const {
    if (!keeps_accounts() || client.trusted) {
        return true;
    }
    const std::optional<account::Account> account = account_of(client, seat);
    return account && account->has(flag);
}

// A seat says who its player is. A name the host has not heard is a new
// account, whose password is the one this proof is of; one whose password
// was taken away, with the store tool, has this one from now on. A seat
// that had said who it was is the new account's and not the old one's.
void Host::login(Client& client, const Login& login) {
    constexpr int kMostDenied = 5;
    const auto denied = [&] {
        // Whoever runs the host may try as often as they like.
        client.denied += client.trusted ? 0 : 1;
        client.link->told.emplace_back(Denied{.seat = login.seat});
    };
    // Whoever is playing in a seat stays who they are.
    if (in_seat(*client.link, login.seat) != nullptr) {
        denied();
        return;
    }
    client.accounts.erase(login.seat);
    const std::optional<std::string> name = account::name_of(login.name);
    if (!keeps_accounts() || !name || client.denied >= kMostDenied ||
        client.accounts.size() >= kMostSeats) {
        denied();
        return;
    }
    account::Account account = kept_account(*name).value_or(account::Account());
    account::Kept known_by{};
    if (account.kept.bytes.size() == known_by.size()) {
        std::ranges::copy(account.kept.bytes, known_by.begin());
        if (!account::proves(login.proof, known_by)) {
            denied();
            return;
        }
    } else {
        const account::Kept made = account::kept_of(login.proof);
        account.name = *name;
        account.kept.bytes.assign(made.begin(), made.end());
        keep_account(account);
    }
    client.link->told.emplace_back(LoggedIn{
        .seat = login.seat,
        .name = account.name,
        .flags = account.flags,
    });
    client.accounts[login.seat] = account.name;
}

void Host::keep_account(const account::Account& account) {
    if (!world_ || !world_->store) {
        return;
    }
    store::Batch batch;
    batch.put(account::key_of(account.name), record_of(account));
    world_->store->write(std::move(batch));
}

// The number a new character has: the one after the highest there is, kept
// or playing, whether or not what is kept of it can be read.
std::uint64_t Host::new_number(const std::vector<Character>& all) const {
    std::uint64_t highest = all.empty() ? 0 : all.back().number;
    if (world_ && world_->store) {
        world_->store->scan(kPlayers, [&](std::string_view key, std::string_view) {
            std::uint64_t kept = 0;
            const std::string_view digits = key.substr(kPlayers.size());
            std::from_chars(digits.data(), digits.data() + digits.size(), kept);
            highest = std::max(highest, kept);
            return true;
        });
    }
    return highest + 1;
}

// On a host that keeps accounts, a seat that has said who it is plays one
// of its account's characters, or a new one with a name that is a name and
// is no other character's, which becomes the account's; one that has yet to
// say who it is, nobody. On a host that keeps none, every character is new.
std::optional<std::string> Host::why_not(const Client& client, const Join& asked,
                                         const std::vector<Character>& all,
                                         std::string& name) const {
    if (!keeps_accounts()) {
        return asked.character ? std::optional(std::string()) : std::nullopt;
    }
    const std::optional<account::Account> account = account_of(client, asked.seat);
    if (!account) {
        return std::string();
    }
    if (asked.character) {
        const bool theirs =
            std::ranges::find(account->characters, *asked.character) != account->characters.end();
        return theirs ? std::nullopt : std::optional(std::string());
    }
    const std::optional<std::string> written = account::character_name_of(asked.name);
    if (!written) {
        return std::string(Refused::kNoName);
    }
    if (std::ranges::any_of(
            all, [&](const Character& each) { return account::same_name(each.name, *written); })) {
        return std::string(Refused::kNameTaken);
    }
    name = *written;
    return std::nullopt;
}

void Host::disconnect(const Link& link) {
    if (clients_.empty() || clients_.front().link.get() == &link) {
        return;
    }
    // Each leaving takes one out of the players.
    for (auto theirs = std::ranges::find(
             playing_, &link,
             [](const auto& each) { return static_cast<const Link*>(each->client); });
         theirs != playing_.end();
         theirs = std::ranges::find(playing_, &link, [](const auto& each) {
             return static_cast<const Link*>(each->client);
         })) {
        leave(link, (*theirs)->seat);
    }
    std::erase_if(clients_, [&](const Client& client) { return client.link.get() == &link; });
}

void Host::add_character(sim::CharacterId id, const world::Position& spawn,
                         std::vector<std::uint64_t> keys) {
    changes_.emplace_back(Added{.character = id, .spawn = spawn, .keys = keys});
    simulation_->add(id, spawn, std::move(keys));
}

void Host::remove_character(sim::CharacterId id) {
    changes_.emplace_back(Removed{.character = id});
    simulation_->remove(id);
}

void Host::mode_character(sim::CharacterId id, std::uint8_t modes) {
    changes_.emplace_back(Moded{.character = id, .modes = modes});
    simulation_->mode(id, modes);
}

void Host::carry_locks(std::vector<std::uint64_t> taken, std::vector<std::uint64_t> opened) {
    changes_.emplace_back(Carried{.taken = taken, .opened = opened});
    simulation_->carry(std::move(taken), std::move(opened));
}

Host::~Host() {
    try {
        // A character asked to be put somewhere, and not put there yet, is
        // kept there: nothing is simulated for it.
        for (const Client& client : clients_) {
            for (const Asked& asked : client.link->asked) {
                const Place* place = std::get_if<Place>(&asked);
                if (Playing* playing =
                        place != nullptr ? in_seat(*client.link, place->seat) : nullptr) {
                    lift(*playing);
                    playing->player.feet = place->feet;
                }
            }
        }
        keep();
        // What could not be written is given once more.
        if (world_ && world_->store && !world_->store->flush()) {
            keep();
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz: could not keep the world: %s\n", error.what());
    }
}

Host::Playing* Host::in_seat(const Link& client, Seat seat) {
    const auto found = std::ranges::find_if(
        playing_, [&](const auto& each) { return each->client == &client && each->seat == seat; });
    return found == playing_.end() ? nullptr : found->get();
}

world::Position Host::feet(const Playing& playing) const {
    return playing.lifted ? playing.player.feet.value_or(playing.player.start)
                          : simulation_->character(playing.character).feet;
}

void Host::lift(Playing& playing) {
    if (playing.lifted) {
        return;
    }
    playing.player.feet = feet(playing);
    playing.player.keys = simulation_->keys(playing.character);
    remove_character(playing.character);
    playing.lifted = true;
}

// The characters that are kept, and those being played that are not kept
// yet, lowest number first.
std::vector<Character> Host::characters() const {
    std::vector<Character> all;
    if (world_ && world_->store) {
        world_->store->scan(kPlayers, [&](std::string_view, std::string_view bytes) {
            world::Player kept;
            if (read_record(bytes, kept)) {
                all.push_back({
                    .number = kept.number,
                    .name = kept.name,
                    .done = kept.done,
                    .played = kept.trail.played,
                    .playing = false,
                });
            }
            return true;
        });
    }
    for (const std::unique_ptr<Playing>& playing : playing_) {
        const world::Player& player = playing->player;
        auto found = std::ranges::find(all, player.number, &Character::number);
        if (found == all.end()) {
            found = all.insert(all.end(), Character());
            found->number = player.number;
        }
        found->name = player.name;
        found->done = player.done;
        found->played = player.trail.played;
        found->playing = true;
    }
    std::ranges::sort(all, {}, &Character::number);
    return all;
}

std::vector<Character> Host::characters(const account::Account& account) const {
    std::vector<Character> theirs = characters();
    std::erase_if(theirs, [&](const Character& each) {
        return std::ranges::find(account.characters, each.number) == account.characters.end();
    });
    return theirs;
}

void Host::hear() {
    for (Client& client : clients_) {
        hear(client);
    }
}

void Host::hear(Client& client) {
    Link& link = *client.link;
    for (; !link.asked.empty(); link.asked.pop_front()) {
        const Asked& asked = link.asked.front();
        if (!hear_player(link, asked)) {
            hear_follower(client, asked);
        }
    }
}

// What a client asks for its players. False if this is not that.
bool Host::hear_player(Link& link, const Asked& asked) {
    Client* client = client_of(link);
    if (client == nullptr) {
        return true;
    }
    if (const List* list = std::get_if<List>(&asked)) {
        // Those of the seat's account; of a seat that has said none, none.
        const std::optional<account::Account> account = account_of(*client, list->seat);
        link.told.emplace_back(Characters{
            .seat = list->seat,
            .characters = account ? characters(*account) : std::vector<Character>(),
        });
    } else if (const Login* who = std::get_if<Login>(&asked)) {
        login(*client, *who);
    } else if (const Join* join_as = std::get_if<Join>(&asked)) {
        join(link, *join_as);
    } else if (const Leave* leaving = std::get_if<Leave>(&asked)) {
        leave(link, leaving->seat);
    } else if (const Input* input = std::get_if<Input>(&asked)) {
        if (Playing* playing = in_seat(link, input->seat)) {
            hear_input(*playing, *input);
        }
    } else if (const Looked* looked = std::get_if<Looked>(&asked)) {
        // Only passed on: see tell_tick.
        if (Playing* playing = in_seat(link, looked->seat)) {
            playing->look = looked->look;
        }
    } else if (const Mode* mode = std::get_if<Mode>(&asked)) {
        // A mode is for whoever runs the host, and those it lets.
        if (Playing* playing = in_seat(link, mode->seat);
            playing != nullptr && simulation_->has(playing->character) &&
            may(*client, mode->seat, account::kAdmin)) {
            const unsigned now = simulation_->character(playing->character).modes;
            const unsigned which = mode->mode & unsigned{sim::kFlying};
            mode_character(playing->character,
                           static_cast<std::uint8_t>(mode->on ? now | which : now & ~which));
        }
    } else if (const Place* place = std::get_if<Place>(&asked)) {
        // Somewhere that is nowhere is not asked for by anything of ours.
        if (Playing* playing = in_seat(link, place->seat);
            playing != nullptr && somewhere(place->feet) &&
            may(*client, place->seat, account::kAdmin)) {
            start_again(*playing, place->feet);
        }
    } else {
        return false;
    }
    return true;
}

// What a player asks of their character: for the next tick, or for a tick
// it names. Whatever is sent twice, to be sure of it, counts once; and what
// is for a tick too far off to be meant, or more than would ever wait, is
// passed by.
void Host::hear_input(Playing& playing, const Input& input) const {
    constexpr std::uint64_t kFurthest = std::uint64_t{10} * sim::kTicksPerSecond;
    constexpr std::size_t kMostWaiting = 256;
    playing.stamped = input.tick != 0;
    if (!playing.stamped) {
        playing.input = input.input;
    } else if (input.tick > playing.taken_to && input.tick <= simulation_->tick() + kFurthest &&
               playing.ahead.size() < kMostWaiting) {
        playing.ahead.emplace(input.tick, input.input);
    }
}

// What a client asks so as to follow the simulation with one of its own.
void Host::hear_follower(Client& client, const Asked& asked) {
    if (const Reached* reached = std::get_if<Reached>(&asked)) {
        // What it has, it need not be told again. One may come after a
        // later one: the furthest counts.
        while (!client.unsaid.empty() && client.unsaid.front().tick <= reached->told) {
            client.unsaid.pop_front();
        }
        client.ahead = std::max(client.ahead.value_or(0), reached->ahead);
    } else if (const Follow* follow = std::get_if<Follow>(&asked);
               follow != nullptr && !client.follows) {
        // As the simulation stands, with all that has been done to it
        // since the last tick: of that, it is not told again.
        client.follows = true;
        client.again = follow->again;
        client.knows = changes_.size();
        Began began{
            .snapshot = simulation_->save(),
            .sites = static_cast<std::uint32_t>(holed_),
            .looks = {},
        };
        for (const std::unique_ptr<Playing>& playing : playing_) {
            if (playing->look) {
                began.looks.push_back({.character = playing->character, .look = *playing->look});
            }
        }
        client.link->told.emplace_back(std::move(began));
    }
}

void Host::join(Link& client, const Join& asked) {
    const std::vector<Character> all = characters();
    const auto there = [&](std::uint64_t number) {
        return std::ranges::find(all, number, &Character::number);
    };
    // A number is one that can be kept under: ten digits at the most. And
    // a client has only so many players.
    const std::uint64_t number = asked.character.value_or(new_number(all));
    const auto seats = static_cast<std::size_t>(
        std::ranges::count_if(playing_, [&](const auto& each) { return each->client == &client; }));
    Client* whose = client_of(client);
    std::string name;
    std::optional<std::string> why =
        whose == nullptr ? std::optional(std::string()) : why_not(*whose, asked, all, name);
    if (number == 0 || number > kMostNumber || seats >= kMostSeats) {
        why = std::string();
    }
    const bool taken = there(number) != all.end() && there(number)->playing;
    if (!why && taken) {
        why = std::string(Refused::kPlaying);
    }
    // One that is kept and cannot be read is not played: a new character
    // in its place would be kept over it.
    std::optional<world::Player> kept;
    const bool readable = why || !world_ || !world_->store || read_player(*world_, number, kept);
    if (!why && (in_seat(client, asked.seat) != nullptr || !readable)) {
        why = std::string();
    }
    if (why) {
        client.told.emplace_back(Refused{.seat = asked.seat, .why = *why});
        return;
    }
    auto playing = std::make_unique<Playing>();
    playing->client = &client;
    playing->seat = asked.seat;
    playing->character = ++last_character_;
    playing->player.number = number;
    playing->player.name = name;
    Playing& joined = *playing_.emplace_back(std::move(playing));
    if (kept) {
        joined.player = std::move(*kept);
    }
    world::Player& player = joined.player;
    if (!world_) {
        // At the start, or as little east of it as is clear of the others.
        constexpr float kApart = 1.2F;
        constexpr int kFurthest = 64;
        player.start = level_.start;
        player.feet = level_.start;
        for (int east = 1; east < kFurthest && !clear_of_others(joined, *player.feet); ++east) {
            player.feet =
                world::moved(level_.start, {kApart * static_cast<float>(east), 0.0F, 0.0F});
        }
    } else if (kept) {
        joined.journey = journey_of(player);
    } else {
        begin(joined);
    }
    const world::Position at = player.feet.value_or(player.start);
    if (world_) {
        // A key the player holds lies nowhere, whatever was kept of it.
        std::vector<std::uint64_t> held = simulation_->keys_taken();
        std::ranges::copy(player.keys, std::back_inserter(held));
        carry_locks(std::move(held), simulation_->doors_opened());
    }
    add_character(joined.character, at, world_ ? player.keys : std::vector<std::uint64_t>());
    const std::vector<world::Position>& circuit =
        joined.journey ? joined.journey->circuit() : level_.circuit;
    if (bot_ && !circuit.empty()) {
        joined.walker.emplace(circuit);
    }
    client.told.emplace_back(Welcome{
        .seat = joined.seat,
        .number = number,
        .name = player.name,
        .character = joined.character,
        .start = player.start,
        .feet = at,
    });
    // A new character is the account's from now on.
    if (std::optional<account::Account> account = account_of(*whose, asked.seat);
        account && !asked.character) {
        account->characters.push_back(number);
        keep_account(*account);
    }
    hole_new_sites();
    tell_going(joined);
    look_for_next(joined);
    keep();
}

// A player's way through the world, on its land, kept clear of where the
// other characters that are kept have been. None outside a world.
std::unique_ptr<world::Journey> Host::journey_of(world::Player& player) {
    if (!world_ || !level_.land) {
        return nullptr;
    }
    return std::make_unique<world::Journey>(
        *level_.land, *world_->places, player,
        world_->store ? others_trails(*world_->store, player.number) : std::vector<world::Trail>());
}

void Host::begin(Playing& playing) {
    if (!world_ || !level_.land) {
        return;
    }
    const std::optional<world::Cell> asked = world_->start;
    world::Player& player = playing.player;
    const std::uint64_t number = player.number;
    if (playing_.size() > 1) {
        // Beside whoever has been in longest and is on the ground: to their
        // right, or their left, or behind them, and further off if someone
        // is already there. Its way is looked for as the world goes on.
        const auto standing = std::ranges::find_if(
            playing_, [&](const auto& each) { return each.get() != &playing && !each->lifted; });
        sim::CharacterView first;
        if (standing != playing_.end()) {
            first = simulation_->character((*standing)->character);
        } else {
            // All the others are flying: where the first of them took off.
            first.feet = feet(*playing_.front());
            first.facing = {0.0F, 0.0F, 1.0F};
        }
        const world::Vec3 right = world::quarter_turned(first.facing, 1);
        constexpr float kApart = 1.2F;
        world::Position beside = first.feet;
        bool found = false;
        for (int ring = 1; ring <= 4 && !found; ++ring) {
            const float out = kApart * static_cast<float>(ring);
            for (const world::Vec3 way : {right * out, right * -out, first.facing * -out}) {
                beside = world::moved(first.feet, way + world::Vec3(0.0F, 0.3F, 0.0F));
                found = clear_of_others(playing, beside);
                if (found) {
                    break;
                }
            }
        }
        player.start = beside;
        playing.journey = journey_of(player);
        return;
    }
    for (int attempt = 0; attempt < kStartTries; ++attempt) {
        const world::Cell from = asked.value_or(new_start(*map_, number, attempt));
        const std::int32_t ground =
            world::land_top(*level_.land, world::position_of({from.x, 0, from.z}));
        const std::string name = player.name;
        player = world::Player{};
        player.number = number;
        player.name = name;
        player.start = world::position_of(
            {from.x, world::floor_divide(ground, world::kStepsPerCell) + 1, from.z});
        playing.journey = journey_of(player);
        static_cast<void>(playing.journey->place_ahead());
        if (asked || !player.sites.empty()) {
            break;
        }
        std::printf("ersatsz: no way could be placed for player %llu at %.3f km east, %.3f km "
                    "south; trying somewhere else\n",
                    static_cast<unsigned long long>(number),
                    from.x / (1000.0 * world::kCellsPerMetre),
                    from.z / (1000.0 * world::kCellsPerMetre));
    }
}

void Host::leave(const Link& client, Seat seat) {
    // Whoever sits there next says who they are.
    if (Client* whose = client_of(client)) {
        whose->accounts.erase(seat);
    }
    Playing* playing = in_seat(client, seat);
    if (playing == nullptr) {
        return;
    }
    keep();
    lift(*playing);
    if (!world_) {
        // Nothing is kept of a character in a level on its own: the keys it
        // held would be nowhere.
        put_back(playing->player.keys);
    }
    // What is being looked for for them is not waited for.
    if (playing->searching.valid()) {
        abandoned_.push_back(std::move(playing->searching));
    }
    std::erase_if(playing_, [&](const auto& each) { return each.get() == playing; });
    if (Client* whose = client_of(client)) {
        whose->link->told.emplace_back(Left{.seat = seat});
    }
}

bool Host::clear_of_others(const Playing& playing, const world::Position& at) const {
    constexpr float kClear = 1.0F;
    return std::ranges::all_of(playing_, [&](const auto& other) {
        if (other.get() == &playing || other->lifted) {
            return true;
        }
        const world::Vec3 off = world::from_to(feet(*other), at);
        return std::hypot(off.x, off.z) >= kClear || std::abs(off.y) >= 2.0F * kClear;
    });
}

void Host::put_back(const std::vector<std::uint64_t>& keys) {
    std::vector<std::uint64_t> taken = simulation_->keys_taken();
    std::erase_if(taken,
                  [&](std::uint64_t key) { return std::ranges::find(keys, key) != keys.end(); });
    carry_locks(std::move(taken), simulation_->doors_opened());
}

void Host::tick() {
    hear();
    sim::Inputs inputs;
    const std::uint64_t next = simulation_->tick() + 1;
    for (const std::unique_ptr<Playing>& playing : playing_) {
        const sim::Input asked = asked_of(*playing, next);
        if (!playing->lifted) {
            inputs[playing->character] = asked;
        }
    }
    const sim::Rules rules{.characters_collide = true};
    simulation_->step(inputs, rules);
    tell_tick(inputs, rules);
    for (const std::unique_ptr<Playing>& playing : playing_) {
        // One that is flying goes nowhere in the world.
        if (!playing->lifted) {
            if (simulation_->portals(playing->character) != playing->portals) {
                playing->portals = simulation_->portals(playing->character);
                came_through_portal(*playing);
            }
            follow(*playing);
        }
        place_what_was_found(*playing);
        look_for_next(*playing);
        tell_going(*playing);
    }
    std::erase_if(abandoned_, [](const auto& search) {
        return search.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
    });
}

sim::Input Host::asked_of(Playing& playing, std::uint64_t tick) const {
    if (playing.walker) {
        return playing.lifted ? sim::Input{}
                              : playing.walker->input(*simulation_, playing.character);
    }
    if (!playing.stamped) {
        return std::exchange(playing.input, {});
    }
    // Everything asked for this tick and for those before it, which came
    // too late for them: taken now, together.
    bool any = false;
    sim::Input asked;
    while (!playing.ahead.empty() && playing.ahead.begin()->first <= tick) {
        const sim::Input each = playing.ahead.begin()->second;
        asked = any ? sim::merged(asked, each) : each;
        any = true;
        playing.taken_to = playing.ahead.begin()->first;
        playing.ahead.erase(playing.ahead.begin());
    }
    if (any) {
        playing.held = asked;
        playing.held_for = 0;
        return asked;
    }
    // Nothing has come for it: it goes on as it was, for half a second.
    constexpr int kGoesOn = sim::kTicksPerSecond / 2;
    if (playing.held_for < kGoesOn) {
        playing.held_for += 1;
        return playing.held;
    }
    return {};
}

// Tells a client that is told again of a tick, and with it a few of the
// ticks it has not said it has: different ones each tick, and more of them
// the more there are, so that one that has fallen behind catches up and
// one that has not is not told the same things over and over.
void Host::tell_again(Client& client, Ticked ticked) {
    constexpr std::size_t kFewest = 8;
    constexpr std::size_t kMost = 40;
    const std::size_t older = client.unsaid.size();
    client.link->told.emplace_back(ticked);
    client.unsaid.push_back(std::move(ticked));
    const std::size_t count = std::min(older, std::clamp(older / 8, kFewest, kMost));
    for (std::size_t told = 0; told < count; ++told) {
        client.again_at = (client.again_at + 1) % older;
        client.link->told.emplace_back(client.unsaid.at(client.again_at));
    }
}

// Those that follow are told the tick: what was done since the one before,
// and what it was taken with. One that is told again is told some of the
// ticks it has not said it has, too; one that has said nothing for ten
// seconds is told that it is told no more.
void Host::tell_tick(const sim::Inputs& inputs, const sim::Rules& rules) {
    constexpr std::size_t kMostUnsaid = std::size_t{10} * sim::kTicksPerSecond;
    const std::uint64_t tick = simulation_->tick();
    // How each player whose way of looking at the world has changed looks
    // at it now.
    std::vector<Looking> looks;
    for (const std::unique_ptr<Playing>& playing : playing_) {
        if (playing->look && playing->look != playing->look_told) {
            looks.push_back({.character = playing->character, .look = *playing->look});
            playing->look_told = playing->look;
        }
    }
    for (Client& client : clients_) {
        if (client.follows) {
            const auto first = changes_.begin() + static_cast<std::ptrdiff_t>(client.knows);
            Ticked ticked{
                .tick = tick,
                .changes = {first, changes_.end()},
                .inputs = inputs,
                .rules = rules,
                .hash = simulation_->hash(),
                .early = std::nullopt,
                .looks = looks,
            };
            if (client.ahead) {
                ticked.early =
                    static_cast<std::int64_t>(*client.ahead) - static_cast<std::int64_t>(tick);
            }
            if (!client.again) {
                client.link->told.emplace_back(std::move(ticked));
            } else if (client.unsaid.size() >= kMostUnsaid) {
                // Given up on, and told so, which is not lost on the way.
                client.follows = false;
                client.unsaid.clear();
                client.link->told.emplace_back(Dropped{});
            } else {
                tell_again(client, std::move(ticked));
            }
        }
        client.knows = 0;
    }
    changes_.clear();
}

void Host::start_again(Playing& playing, const world::Position& feet) {
    lift(playing);
    playing.lifted = false;
    playing.portals = 0;
    const std::vector<std::uint64_t> keys = playing.player.keys;
    if (world_) {
        add_character(playing.character, feet, keys);
    } else if (playing_.size() == 1) {
        carry_locks({}, {});
        add_character(playing.character, feet, {});
    } else {
        // With others in, the level is as they have left it: only the keys
        // this one held lie where they lay again.
        put_back(keys);
        add_character(playing.character, feet, {});
    }
}

void Host::keep() {
    if (!world_ || !world_->store) {
        return;
    }
    const world::Unlocked unlocked = {
        .taken = simulation_->keys_taken(),
        .opened = simulation_->doors_opened(),
    };
    // The sites that have been placed since the world was last kept, what
    // is unlocked and the players who are in, all at once or not at all.
    // The store takes them and writes them behind: nothing here waits for
    // the disk.
    // If something could not be written, it may have been a site: every
    // site placed since the world was opened is given again, since one that
    // is missing leaves those after it, and the players, unreadable.
    if (world_->store->lost()) {
        world_->kept_sites = world_->opened_sites;
    }
    store::Batch batch;
    batch.put(std::string(kFormatKey), record_of(kFormat));
    const std::deque<world::PlacedSite>& placed = world_->places->sites();
    for (; world_->kept_sites < placed.size(); ++world_->kept_sites) {
        const world::PlacedSite& site = placed.at(world_->kept_sites);
        batch.put(numbered(kSites, site.number), record_of(site.placement));
    }
    batch.put(std::string(kUnlockedKey), record_of(unlocked));
    for (const std::unique_ptr<Playing>& playing : playing_) {
        world::Player& player = playing->player;
        // One whose character has been taken out of the world is kept as
        // it was left.
        if (!playing->lifted) {
            player.feet = feet(*playing);
            player.keys = simulation_->keys(playing->character);
        }
        batch.put(numbered(kPlayers, player.number), record_of(player));
    }
    world_->store->write(std::move(batch));
}

const std::deque<world::PlacedSite>& Host::sites() const {
    static const std::deque<world::PlacedSite> kNone;
    return world_ ? world_->places->sites() : kNone;
}

// Tells the client where a player's way has got to, if it has not been
// told as much already.
void Host::tell_going(Playing& playing) {
    if (!playing.journey) {
        return;
    }
    const Going going{
        .seat = playing.seat,
        .site = playing.journey->going_to(),
        .done = playing.player.done,
    };
    if (playing.going != going) {
        playing.going = going;
        playing.client->told.emplace_back(going);
    }
}

// The ground is made with the land's surface taken away over the cuttings
// of the sites that have been placed; and the client is told of each.
void Host::hole_new_sites() {
    if (holed_ == sites().size()) {
        return;
    }
    for (; holed_ < sites().size(); ++holed_) {
        const world::PlacedSite& site = sites().at(holed_);
        if (level_.land) {
            level_.land->holes.push_back(site.hole);
        }
        for (const Client& client : clients_) {
            client.link->told.emplace_back(Placed{.site = site});
        }
        changes_.emplace_back(Sited{.site = site.number});
    }
    // What is gathered round the characters has changed. There is no
    // simulation yet as the host is made, with what was kept.
    if (simulation_) {
        simulation_->placed();
    }
}

// In the world scene: when a portal has put a character somewhere, and
// that is the way out of the site its player was going to, the world is
// kept.
void Host::came_through_portal(Playing& playing) {
    if (!playing.journey || !playing.journey->came_out(feet(playing))) {
        return;
    }
    look_for_next(playing);
    keep();
}

void Host::follow(Playing& playing) {
    if (!playing.journey) {
        return;
    }
    const world::Position at = feet(playing);
    playing.ticks += 1;
    if (playing.ticks % sim::kTicksPerSecond == 0) {
        world::walked(playing.player.trail, at);
    }
    if (playing.journey->went_in(at)) {
        look_for_next(playing);
        keep();
    }
}

// Looks for the next site of a player's way, if one is wanted and none is
// being looked for: one at a time, for all the players, since each is
// looked for clear of the sites there are when the looking starts.
void Host::look_for_next(Playing& playing) {
    if (!playing.journey ||
        std::ranges::any_of(playing_, [](const auto& each) { return each->searching.valid(); })) {
        return;
    }
    std::vector<world::Position> others;
    for (const std::unique_ptr<Playing>& other : playing_) {
        if (other.get() != &playing) {
            others.push_back(feet(*other));
        }
    }
    if (std::optional<world::Journey::Search> search =
            playing.journey->wanted(feet(playing), others)) {
        playing.searching =
            std::async(std::launch::async, [search = std::move(*search)] { return search.look(); });
    }
}

// Once a site that was being looked for has been found, places it, with a
// hole in the land over its cutting, and keeps the world; and looks for the
// one after for whoever wants one, the others before this player.
void Host::place_what_was_found(Playing& playing) {
    if (!playing.searching.valid() ||
        playing.searching.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    if (const std::optional<std::uint32_t> placed =
            playing.journey->place(playing.searching.get())) {
        std::printf("ersatsz: site %u placed, where it would be noticed for %.0f s\n", *placed,
                    static_cast<double>(playing.journey->noticed()));
        hole_new_sites();
    } else {
        std::printf("ersatsz: no site could be placed next\n");
    }
    keep();
    const auto self =
        std::ranges::find(playing_, &playing, [](const auto& each) { return each.get(); });
    const std::size_t at = static_cast<std::size_t>(self - playing_.begin());
    for (std::size_t next = 1; next <= playing_.size(); ++next) {
        look_for_next(*playing_.at((at + next) % playing_.size()));
    }
}

} // namespace host
