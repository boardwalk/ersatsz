#include "game/game.h"

#include "world/map.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <random>
#include <system_error>
#include <utility>

namespace game {

namespace {

// What has been placed in the world near a square, for a partition. The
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
        if (!read_places(state) || !read_player(state, setup.player, kept)) {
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

Game::Game(world::Dungeon level, std::optional<WorldState> world,
           std::shared_ptr<const world::MapLand> map, bool bot)
    : map_(std::move(map)), level_(std::move(level)), world_(std::move(world)) {
    hole_new_sites();
    partition_ = new_partition(level_.start);
    if (world_) {
        const world::Player& player = *world_->player;
        partition_->carry(player.keys, player.doors);
    }
    const std::vector<world::Position>& circuit =
        world_ ? world_->journey->circuit() : level_.circuit;
    if (bot && !circuit.empty()) {
        walker_.emplace(circuit);
    }
    keep(partition_->character().feet);
}

Stepped Game::step(const sim::Input& input) {
    const world::Position before = partition_->character().feet;
    partition_->step(walker_ ? walker_->input(*partition_) : input);
    const bool crossed = partition_->portals() != portals_;
    if (crossed) {
        portals_ = partition_->portals();
        came_through_portal();
    }
    follow_player();
    place_what_was_found();
    return {.crossed = crossed, .before = before};
}

void Game::start_again(const world::Position& feet) {
    std::vector<std::uint64_t> keys = partition_->keys();
    std::vector<std::uint64_t> doors = partition_->doors();
    partition_.reset();
    partition_ = new_partition(feet);
    portals_ = 0;
    if (world_) {
        partition_->carry(std::move(keys), std::move(doors));
    }
}

void Game::keep(const world::Position& feet) {
    if (!world_ || world_->keep.empty() || !partition_) {
        return;
    }
    world::Player& player = *world_->player;
    player.feet = feet;
    player.keys = partition_->keys();
    player.doors = partition_->doors();
    if (!write_file(world_->keep, kPlacesFile, world_->places->written()) ||
        !write_file(world_->keep, player_file(player.number), world::written(player))) {
        std::fprintf(stderr, "ersatsz: could not keep the world in %s\n",
                     world_->keep.string().c_str());
    }
}

const std::deque<world::PlacedSite>& Game::sites() const {
    static const std::deque<world::PlacedSite> kNone;
    return world_ ? world_->places->sites() : kNone;
}

std::vector<const world::Portal*> Game::portals() const {
    std::vector<const world::Portal*> portals;
    portals.reserve(level_.portals.size());
    for (const world::Portal& portal : level_.portals) {
        portals.push_back(&portal);
    }
    for (const world::PlacedSite& site : sites()) {
        for (const world::Portal& portal : site.dungeon.portals) {
            portals.push_back(&portal);
        }
    }
    return portals;
}

std::vector<const world::Lock*> Game::locks() const {
    std::vector<const world::Lock*> locks;
    locks.reserve(level_.locks.size());
    for (const world::Lock& lock : level_.locks) {
        locks.push_back(&lock);
    }
    for (const world::PlacedSite& site : sites()) {
        for (const world::Lock& lock : site.dungeon.locks) {
            locks.push_back(&lock);
        }
    }
    return locks;
}

world::Position Game::start() const {
    return world_ ? world_->player->start : level_.start;
}

std::vector<std::string> Game::status() const {
    std::vector<std::string> status;
    if (!world_ && partition_->portals() > 0) {
        status.emplace_back("out by the way out: done");
    }
    if (world_) {
        const world::Player& player = *world_->player;
        const std::optional<std::uint32_t> next = world_->journey->going_to();
        status.push_back(next ? "going to site " + std::to_string(*next) + ", " +
                                    std::to_string(player.done) + " done"
                              : "nowhere to go");
        status.push_back("keys held: " + std::to_string(partition_->keys().size()));
    } else if (!level_.locks.empty()) {
        status.push_back("keys held: " + std::to_string(partition_->keys().size()) + " of " +
                         std::to_string(level_.locks.size()));
    }
    return status;
}

// The ground is made with the land's surface taken away over the cuttings
// of the sites that have been placed.
void Game::hole_new_sites() {
    for (; holed_ < sites().size(); ++holed_) {
        if (level_.land) {
            level_.land->holes.push_back(sites().at(holed_).hole);
        }
    }
}

// The ground of a land is made where the character is, chunk by chunk.
std::unique_ptr<sim::Partition> Game::new_partition(const world::Position& feet) const {
    const sim::Ground ground =
        level_.land && level_.land->levels >= 2 ? land_ground_of(*level_.land) : sim::Ground();
    return std::make_unique<sim::Partition>(level_.pieces, feet, ground, level_.portals,
                                            level_.locks,
                                            world_ ? placed_near(*world_->places) : sim::Nearby());
}

// In the world scene: when a portal has put the character somewhere, and
// that is the way out of the site it was going to, the world is kept.
void Game::came_through_portal() {
    if (!world_ || !world_->journey->came_out(partition_->character().feet)) {
        return;
    }
    look_for_next();
    keep(partition_->character().feet);
}

void Game::follow_player() {
    if (!world_) {
        return;
    }
    const world::Position& feet = partition_->character().feet;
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
void Game::look_for_next() {
    if (!world_ || searching_.valid()) {
        return;
    }
    if (std::optional<world::Journey::Search> search =
            world_->journey->wanted(partition_->character().feet)) {
        searching_ =
            std::async(std::launch::async, [search = std::move(*search)] { return search.look(); });
    }
}

// Once a site that was being looked for has been found, places it, with a
// hole in the land over its cutting, and keeps the world; and looks for the
// one after, if that is wanted.
void Game::place_what_was_found() {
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
    keep(partition_->character().feet);
    look_for_next();
}

} // namespace game
