#include "host/host.h"

#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "store/dump.h"
#include "world/kept.h"
#include "world/map.h"

#include <algorithm>
#include <chrono>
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

// What has been placed in the world near a square, for a simulation. The
// places must outlive what is given back.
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

// Which character in the simulation is the player's: there is one player.
constexpr sim::CharacterId kCharacter = 1;

// The keys the world is kept under, in its store. A number in a key is
// written with ten digits, so that keys are in the order of their numbers.
//
//   world/format     which way of keeping the world this is: kFormat
//   world/unlocked   the keys taken and the doors opened: world::Unlocked
//   site/N           site N as it was placed: world::Placement
//   player/N         player N: world::Player
//
// The way of keeping the world. It goes up when what is kept can no longer
// be read as it is, and then a world kept the old way is left where it is
// and a new one begun; adding a field to what is kept does not need that
// (see record/fields.h).
constexpr std::uint64_t kFormat = 1;
constexpr const char* kWorldFolder = "world";
constexpr std::string_view kFormatKey = "world/format";
constexpr std::string_view kUnlockedKey = "world/unlocked";
constexpr std::string_view kSites = "site/";
constexpr std::string_view kPlayers = "player/";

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
    if (!good) {
        std::fprintf(stderr, "ersatsz: what is kept of the world cannot be read\n");
    }
    state.kept_sites = state.places->sites().size();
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

// Where the world scene starts unless it is told where: in dry country of
// flat-topped hills and canyons on the world that is kept in assets, 16,347
// km west and 7,197 km north of its middle.
constexpr world::Cell kWorldStart(-32'694'200, 0, -14'393'400);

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

std::string kept_world(const std::filesystem::path& keep) {
    // Looking must not make a store where there is none.
    if (!std::filesystem::exists(keep / kWorldFolder / "data.mdb")) {
        return {};
    }
    const std::unique_ptr<store::Store> store = store::Store::open(keep / kWorldFolder);
    return store ? store::dump(*store) : std::string();
}

bool keep_world(const std::filesystem::path& keep, std::string_view world) {
    const std::unique_ptr<store::Store> store = store::Store::open(keep / kWorldFolder);
    return store && store::load(*store, world) && store->flush();
}

std::optional<Opened> open_world(const world::MapLand& map, const WorldSetup& setup) {
    WorldState state;
    state.places = std::make_unique<world::Places>();
    std::optional<world::Player> kept;
    if (setup.keep) {
        state.store = open_store(*setup.keep);
        if (!state.store || !read_world(state) || !read_player(state, setup.player, kept)) {
            return std::nullopt;
        }
    }
    world::Dungeon level;
    for (int attempt = 0; attempt < kStartTries; ++attempt) {
        world::Player fresh;
        fresh.number = setup.player;
        state.player = std::make_unique<world::Player>(kept.value_or(fresh));
        world::Player& player = *state.player;
        const world::Cell from = kept ? world::cell_of(player.feet.value_or(player.start))
                                      : setup.start.value_or(new_start(map, setup.player, attempt));
        level = world::mapped_land(map, from, kLandReach, setup.block, setup.levels);
        if (!level.land) {
            return std::nullopt;
        }
        if (kept) {
            level.start = player.feet.value_or(player.start);
        } else {
            player.start = level.start;
        }
        state.journey = std::make_unique<world::Journey>(
            *level.land, *state.places, player,
            state.store ? others_trails(*state.store, setup.player) : std::vector<world::Trail>());
        static_cast<void>(state.journey->place_ahead());
        if (kept || setup.start || !player.sites.empty()) {
            break;
        }
        std::printf("ersatsz: no way could be placed for player %llu at %.3f km east, %.3f km "
                    "south; trying somewhere else\n",
                    static_cast<unsigned long long>(setup.player),
                    from.x / (1000.0 * world::kCellsPerMetre),
                    from.z / (1000.0 * world::kCellsPerMetre));
    }
    return Opened{.state = std::move(state), .level = std::move(level)};
}

Host::Host(world::Dungeon level, std::optional<WorldState> world,
           std::shared_ptr<const world::MapLand> map, bool bot)
    : map_(std::move(map)), level_(std::move(level)), world_(std::move(world)),
      link_(std::make_shared<Link>()) {
    link_->told.emplace_back(Welcome{
        .level = level_,
        .character = kCharacter,
        .start = world_ ? world_->player->start : level_.start,
    });
    hole_new_sites();
    // The ground of a land is made where the character is, chunk by chunk.
    const sim::Ground ground =
        level_.land && level_.land->levels >= 2 ? land_ground_of(*level_.land) : sim::Ground();
    simulation_ =
        std::make_unique<sim::Simulation>(level_.pieces, ground, level_.portals, level_.locks,
                                          world_ ? placed_near(*world_->places) : sim::Nearby());
    if (world_) {
        // A key the player holds lies nowhere, whatever was kept of it.
        std::vector<std::uint64_t> taken = world_->unlocked.taken;
        std::ranges::copy(world_->player->keys, std::back_inserter(taken));
        simulation_->carry(std::move(taken), world_->unlocked.opened);
        simulation_->add(kCharacter, level_.start, world_->player->keys);
    } else {
        simulation_->add(kCharacter, level_.start);
    }
    const std::vector<world::Position>& circuit =
        world_ ? world_->journey->circuit() : level_.circuit;
    if (bot && !circuit.empty()) {
        walker_.emplace(circuit);
    }
    keep(simulation_->character(kCharacter).feet);
    tell_going();
}

Host::~Host() {
    try {
        std::optional<world::Position> put;
        for (const Asked& asked : link_->asked) {
            if (const Place* place = std::get_if<Place>(&asked)) {
                put = place->feet;
            }
        }
        keep(put.value_or(simulation_->character(kCharacter).feet));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz: could not keep the world: %s\n", error.what());
    }
}

void Host::hear() {
    for (; !link_->asked.empty(); link_->asked.pop_front()) {
        const Asked& asked = link_->asked.front();
        if (const Input* input = std::get_if<Input>(&asked)) {
            input_ = input->input;
        } else if (const Place* place = std::get_if<Place>(&asked)) {
            start_again(place->feet);
        }
    }
}

void Host::tick() {
    hear();
    simulation_->step({{kCharacter, walker_ ? walker_->input(*simulation_, kCharacter) : input_}});
    input_ = {};
    if (simulation_->portals(kCharacter) != portals_) {
        portals_ = simulation_->portals(kCharacter);
        came_through_portal();
    }
    follow_player();
    place_what_was_found();
    tell_going();
}

void Host::start_again(const world::Position& feet) {
    std::vector<std::uint64_t> keys = simulation_->keys(kCharacter);
    simulation_->remove(kCharacter);
    portals_ = 0;
    if (world_) {
        simulation_->add(kCharacter, feet, std::move(keys));
    } else {
        simulation_->carry({}, {});
        simulation_->add(kCharacter, feet);
    }
}

void Host::keep(const world::Position& feet) {
    if (!world_ || !world_->store || !simulation_) {
        return;
    }
    world::Player& player = *world_->player;
    player.feet = feet;
    player.keys = simulation_->keys(kCharacter);
    const world::Unlocked unlocked = {
        .taken = simulation_->keys_taken(),
        .opened = simulation_->doors_opened(),
    };
    // The sites that have been placed since the world was last kept, what
    // is unlocked and the player, all at once or not at all. The store
    // takes them and writes them behind: nothing here waits for the disk.
    store::Batch batch;
    batch.put(std::string(kFormatKey), record_of(kFormat));
    const std::deque<world::PlacedSite>& placed = world_->places->sites();
    for (; world_->kept_sites < placed.size(); ++world_->kept_sites) {
        const world::PlacedSite& site = placed.at(world_->kept_sites);
        batch.put(numbered(kSites, site.number), record_of(site.placement));
    }
    batch.put(std::string(kUnlockedKey), record_of(unlocked));
    batch.put(numbered(kPlayers, player.number), record_of(player));
    world_->store->write(std::move(batch));
}

const std::deque<world::PlacedSite>& Host::sites() const {
    static const std::deque<world::PlacedSite> kNone;
    return world_ ? world_->places->sites() : kNone;
}

// Tells the client where the player's way has got to, if it has not been
// told as much already.
void Host::tell_going() {
    if (!world_) {
        return;
    }
    const Going going{.site = world_->journey->going_to(), .done = world_->player->done};
    if (going_ != going) {
        going_ = going;
        link_->told.emplace_back(going);
    }
}

// The ground is made with the land's surface taken away over the cuttings
// of the sites that have been placed; and the client is told of each.
void Host::hole_new_sites() {
    for (; holed_ < sites().size(); ++holed_) {
        const world::PlacedSite& site = sites().at(holed_);
        if (level_.land) {
            level_.land->holes.push_back(site.hole);
        }
        link_->told.emplace_back(Placed{.site = site});
    }
}

// In the world scene: when a portal has put the character somewhere, and
// that is the way out of the site it was going to, the world is kept.
void Host::came_through_portal() {
    if (!world_ || !world_->journey->came_out(simulation_->character(kCharacter).feet)) {
        return;
    }
    look_for_next();
    keep(simulation_->character(kCharacter).feet);
}

void Host::follow_player() {
    if (!world_) {
        return;
    }
    const world::Position feet = simulation_->character(kCharacter).feet;
    ticks_ += 1;
    if (ticks_ % sim::kTicksPerSecond == 0) {
        world::walked(world_->player->trail, feet);
    }
    if (world_->journey->went_in(feet)) {
        look_for_next();
        keep(feet);
    }
}

// Looks for the next site of the player's way, if one is wanted and is not
// being looked for already.
void Host::look_for_next() {
    if (!world_ || searching_.valid()) {
        return;
    }
    if (std::optional<world::Journey::Search> search =
            world_->journey->wanted(simulation_->character(kCharacter).feet)) {
        searching_ =
            std::async(std::launch::async, [search = std::move(*search)] { return search.look(); });
    }
}

// Once a site that was being looked for has been found, places it, with a
// hole in the land over its cutting, and keeps the world; and looks for the
// one after, if that is wanted.
void Host::place_what_was_found() {
    if (!world_ || !searching_.valid() ||
        searching_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
        return;
    }
    if (const std::optional<std::uint32_t> placed = world_->journey->place(searching_.get())) {
        std::printf("ersatsz: site %u placed, where it would be noticed for %.0f s\n", *placed,
                    static_cast<double>(world_->journey->noticed()));
        hole_new_sites();
    } else {
        std::printf("ersatsz: no site could be placed next\n");
    }
    keep(simulation_->character(kCharacter).feet);
    look_for_next();
}

} // namespace host
