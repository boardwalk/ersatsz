#include "host/host.h"

#include "world/map.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <exception>
#include <fstream>
#include <iterator>
#include <random>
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

// Writes text to a file in a folder, by way of a file beside it so that
// what was there is never half written over. Whether it was written.
bool write_file(const std::filesystem::path& folder, const std::string& name,
                const std::string& text) {
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    const std::filesystem::path path = folder / name;
    const std::filesystem::path aside = folder / (name + ".new");
    {
        std::ofstream file(aside, std::ios::binary | std::ios::trunc);
        file << text;
        if (!file.good()) {
            return false;
        }
    }
    std::filesystem::rename(aside, path, error);
    return !error;
}

// The text of a file in a folder, if there is one.
std::optional<std::string> read_file(const std::filesystem::path& path) {
    std::ifstream file(path, std::ios::binary);
    if (!file) {
        return std::nullopt;
    }
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

// What a player is kept as, in the folder.
std::string player_file(std::uint64_t number) {
    return "player-" + std::to_string(number) + ".txt";
}
constexpr const char* kPlacesFile = "places.txt";
constexpr const char* kLocksFile = "locks.txt";

// Which character in the simulation is the player's: there is one player.
constexpr sim::CharacterId kCharacter = 1;

// The trails of every other player kept in a folder: those that can be
// read.
std::vector<world::Trail> others_trails(const std::filesystem::path& keep, std::uint64_t number) {
    std::vector<world::Trail> trails;
    std::error_code error;
    for (std::filesystem::directory_iterator file(keep, error);
         !error && file != std::filesystem::directory_iterator(); file.increment(error)) {
        const std::string name = file->path().filename().string();
        if (!name.starts_with("player-") || !name.ends_with(".txt") ||
            name == player_file(number)) {
            continue;
        }
        if (const std::optional<std::string> text = read_file(file->path())) {
            if (std::optional<world::Player> other = world::read_player(*text)) {
                trails.push_back(std::move(other->trail));
            }
        }
    }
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

// Reads what has been placed in the world from where it is kept, if
// anything has been. False, and says why, if it cannot be read.
bool read_places(WorldState& state) {
    const std::optional<std::string> text = read_file(state.keep / kPlacesFile);
    if (!text) {
        return true;
    }
    std::optional<world::Places> read = world::Places::read(*text);
    if (!read) {
        std::fprintf(stderr, "ersatsz: what has been placed in the world, in %s, cannot be read\n",
                     (state.keep / kPlacesFile).string().c_str());
        return false;
    }
    *state.places = std::move(*read);
    return true;
}

// Reads what has been unlocked in the world from where it is kept, if
// anything has been. False, and says why, if it cannot be read.
bool read_unlocked(WorldState& state) {
    const std::optional<std::string> text = read_file(state.keep / kLocksFile);
    if (!text) {
        return true;
    }
    std::optional<world::Unlocked> read = world::read_unlocked(*text);
    if (!read) {
        std::fprintf(stderr,
                     "ersatsz: what has been unlocked in the world, in %s, cannot be read\n",
                     (state.keep / kLocksFile).string().c_str());
        return false;
    }
    state.unlocked = std::move(*read);
    return true;
}

// The player kept in the folder of `state` as `number`, if there is one.
// False, and says why, if they cannot be read.
bool read_player(const WorldState& state, std::uint64_t number,
                 std::optional<world::Player>& kept) {
    const std::optional<std::string> text = read_file(state.keep / player_file(number));
    if (!text) {
        return true;
    }
    kept = world::read_player(*text);
    if (!kept || std::ranges::any_of(kept->sites, [&](std::uint32_t site) {
            return site == 0 || site > state.places->sites().size();
        })) {
        std::fprintf(stderr, "ersatsz: player %llu, in %s, cannot be read\n",
                     static_cast<unsigned long long>(number), state.keep.string().c_str());
        return false;
    }
    return true;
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

std::optional<Opened> open_world(const world::MapLand& map, const WorldSetup& setup) {
    WorldState state;
    state.places = std::make_unique<world::Places>();
    std::optional<world::Player> kept;
    if (setup.keep) {
        state.keep = *setup.keep;
        if (!read_places(state) || !read_unlocked(state) ||
            !read_player(state, setup.player, kept)) {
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
            setup.keep ? others_trails(state.keep, setup.player) : std::vector<world::Trail>());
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
    if (!world_ || world_->keep.empty() || !simulation_) {
        return;
    }
    world::Player& player = *world_->player;
    player.feet = feet;
    player.keys = simulation_->keys(kCharacter);
    const world::Unlocked unlocked = {
        .taken = simulation_->keys_taken(),
        .opened = simulation_->doors_opened(),
    };
    if (!write_file(world_->keep, kPlacesFile, world_->places->written()) ||
        !write_file(world_->keep, kLocksFile, world::written(unlocked)) ||
        !write_file(world_->keep, player_file(player.number), world::written(player))) {
        std::fprintf(stderr, "ersatsz: could not keep the world in %s\n",
                     world_->keep.string().c_str());
    }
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
