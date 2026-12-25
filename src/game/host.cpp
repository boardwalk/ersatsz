#include "game/host.h"

#include "assets/assets.h"
#include "chance/chance.h"
#include "game/object_messages.h"
#include "game/world_time.h"
#include "land/map.h"
#include "logging/logging.h"
#include "places/encoding.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/value.h"
#include "sim/encoding.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <expected>
#include <format>
#include <map>
#include <set>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>

namespace game {

namespace {

const logging::Tag kLog("game");

// The format of saved worlds (docs/saved-world.md). Raise it with
// any change to what is saved. Worlds with another format are moved aside.
constexpr std::uint64_t kFormat = 22;
constexpr const char* kWorldFolder = "world";
// Held while the world is open.
constexpr const char* kClaimFile = "open.lock";
constexpr std::string_view kFormatKey = "world/format";
constexpr std::string_view kObjectsKey = "world/objects";
constexpr std::string_view kTimeKey = "world/time";
constexpr std::string_view kSitePrefix = "site/";
constexpr std::string_view kSiteColumnPrefix = "column_site/";
constexpr std::string_view kNextSiteKey = "world/next_site";
constexpr std::string_view kPlayerPrefix = "player/";

// Character numbers are also ids in the simulation, below those of objects.
constexpr std::uint64_t kMaxCharacterNumber = sim::IdAllocator::kFirstId - 1;
constexpr std::size_t kMaxSeats = 8;

// Positions from other machines may be invalid.
bool is_in_world(const world::Position& at) {
    constexpr float kFurthest = 2.0F * static_cast<float>(world::kSectorCells) * world::kCellSize;
    constexpr std::int32_t kHalf = world::kWorldSectors / 2;
    const auto near = [](float part) { return std::isfinite(part) && std::abs(part) <= kFurthest; };
    const auto within = [](std::int32_t part) { return part >= -kHalf && part <= kHalf; };
    return near(at.offset.x) && near(at.offset.y) && near(at.offset.z) && within(at.sector.x) &&
           within(at.sector.y) && within(at.sector.z);
}

std::string make_key(std::string_view kind, std::uint64_t number) {
    return std::format("{}{:010}", kind, number);
}

// A player's record in the store: what the host knows of them, and their
// character with everything it holds.
struct SavedPlayer {
    places::Player player;
    sim::CharacterObjects character;
};

template <typename Fields> void describe(Fields& fields, SavedPlayer& saved) {
    describe(fields, saved.player);
    describe(fields, saved.character);
}

template <typename T> std::string encode_record(const T& thing) {
    return record::write_cbor(record::make_value(thing));
}

template <typename T> bool read_record(std::string_view bytes, T& thing) {
    const std::optional<record::Value> value = record::read_cbor(bytes);
    return value && record::read_value(*value, thing);
}

// Returns false on failure, and sets `already_open` if another process has the
// world. A world in another format is moved aside.
bool open_store(const std::filesystem::path& save_folder, WorldState& state, bool& already_open) {
    const std::filesystem::path folder = save_folder / kWorldFolder;
    const std::filesystem::path claim_file = folder / kClaimFile;
    state.claim = files::FileLock::acquire(claim_file, already_open);
    if (!state.claim) {
        logging::log_error(kLog, "the world in {} {}", folder.string(),
                           already_open ? "is already open"
                                        : "cannot be opened, because its folder is not writable");
        return false;
    }
    std::expected<std::unique_ptr<store::Store>, std::string> store = store::Store::open(folder);
    std::uint64_t format = kFormat;
    if (store) {
        bool empty = true;
        (*store)->scan("", [&](std::string_view, std::string_view) {
            empty = false;
            return false;
        });
        const std::optional<std::string> saved_format = (*store)->get(kFormatKey);
        if (!empty && !(saved_format && read_record(*saved_format, format))) {
            format = 0;
        }
    }
    if (store && format != kFormat) {
        store->reset();
        // Some systems cannot move a folder with an open file in it.
        state.claim.reset();
        const std::filesystem::path old_folder =
            save_folder / std::format("world-format-{}", format);
        std::error_code code;
        std::filesystem::remove_all(old_folder, code);
        std::filesystem::rename(folder, old_folder, code);
        logging::log_warning(
            kLog, "the world in {} has another format, and was moved to {}; making a new world",
            folder.string(), old_folder.string());
        state.claim = files::FileLock::acquire(claim_file, already_open);
        if (code) {
            store = std::unexpected(code.message());
        } else if (!state.claim) {
            store = std::unexpected("its folder is not writable");
        } else {
            store = store::Store::open(folder);
        }
    }
    if (!store) {
        logging::log_error(kLog, "could not open the world in {}: {}", folder.string(),
                           store.error());
        return false;
    }
    state.store = std::move(*store);
    return true;
}

// The first form is the prefix of all the keys of a column.
std::string make_site_column_key(world::Sector column) {
    return std::format("{}{}/{}/", kSiteColumnPrefix, column.x, column.z);
}

std::string make_site_column_key(world::Sector column, std::uint32_t number) {
    return std::format("{}{:010}", make_site_column_key(column), number);
}

class StoredSites final : public places::SiteStorage {
public:
    explicit StoredSites(store::Store& store) : store_(store) {}

    [[nodiscard]] std::vector<std::uint32_t> get_numbers(world::Sector column) override {
        const std::string prefix = make_site_column_key(column);
        std::vector<std::uint32_t> numbers;
        store_.scan(prefix, [&](std::string_view key, std::string_view) {
            const std::string_view digits = key.substr(prefix.size());
            std::uint32_t number = 0;
            const auto read = std::from_chars(digits.data(), digits.data() + digits.size(), number);
            if (read.ec == std::errc() && number != 0) {
                numbers.push_back(number);
            }
            return true;
        });
        return numbers;
    }

    [[nodiscard]] std::optional<places::Placement> load(std::uint32_t number) override {
        const std::optional<std::string> bytes = store_.get(make_key(kSitePrefix, number));
        places::Placement placement;
        if (!bytes || !read_record(*bytes, placement)) {
            return std::nullopt;
        }
        return placement;
    }

private:
    store::Store& store_;
};

// Sites are read later, when they are needed.
bool read_world(WorldState& state) {
    bool good = true;
    state.stored_sites = std::make_unique<StoredSites>(*state.store);
    state.places->set_storage(*state.stored_sites);
    if (const std::optional<std::string> bytes = state.store->get(kObjectsKey)) {
        good = good && read_record(*bytes, state.objects.emplace());
    }
    if (const std::optional<std::string> bytes = state.store->get(kTimeKey)) {
        SavedTime time;
        good = good && read_record(*bytes, time);
        state.tick = get_tick_now(time);
    }
    // A new world has no number yet.
    const std::optional<std::string> realm = state.store->get(account::kRealmKey);
    record::Bytes kept_realm;
    const std::optional<account::Realm> read =
        realm && read_record(*realm, kept_realm) ? account::read_realm(kept_realm) : std::nullopt;
    if (read) {
        state.realm = *read;
    } else {
        state.realm = account::make_realm();
        store::Batch batch;
        // Written with the format, so that the store is valid even if nothing else is
        // saved.
        batch.put(std::string(kFormatKey), encode_record(kFormat));
        batch.put(std::string(account::kRealmKey),
                  encode_record(account::convert_to_bytes(state.realm)));
        state.store->write(std::move(batch));
    }
    if (!good) {
        logging::log_error(kLog, "could not read the saved world");
    }
    // Numbers are never reused, since objects refer to sites by number.
    std::uint32_t next = 0;
    if (const std::optional<std::string> saved_next = state.store->get(kNextSiteKey);
        saved_next && read_record(*saved_next, next)) {
        state.places->raise_next_number(next);
    }
    return good;
}

// Returns false if the record is damaged. `saved_out` stays empty if there is
// none.
bool read_player(const WorldState& state, std::uint64_t number,
                 std::optional<SavedPlayer>& saved_out) {
    const std::optional<std::string> bytes = state.store->get(make_key(kPlayerPrefix, number));
    if (!bytes) {
        return true;
    }
    SavedPlayer saved;
    if (!read_record(*bytes, saved) || !places::is_valid(saved.player) ||
        saved.player.number != number || saved.character.character.id != number ||
        !is_in_world(saved.character.character.position) ||
        std::ranges::any_of(saved.player.sites_entered, [&](std::uint32_t site) {
            return site >= state.places->get_next_number();
        })) {
        logging::log_error(kLog, "could not read the saved player {}", number);
        return false;
    }
    saved_out = std::move(saved);
    return true;
}

std::map<std::uint64_t, places::Trail> load_trails(store::Store& store) {
    std::map<std::uint64_t, places::Trail> trails;
    store.scan(kPlayerPrefix, [&](std::string_view, std::string_view bytes) {
        SavedPlayer saved;
        if (read_record(bytes, saved) && places::is_valid(saved.player)) {
            trails.insert_or_assign(saved.player.number, std::move(saved.player.trail));
        }
        return true;
    });
    return trails;
}

constexpr int kMaxStartAttempts = 8;
// In cells.
constexpr std::int32_t kNearbySiteDistance = 800 * world::kCellsPerMetre;

// Returns the usual start for the first player, and a random dry place for
// others. Each attempt gives another place.
world::Cell choose_start_cell(const land::MapLand& map, std::uint64_t number, int attempt) {
    if (number == 1 && attempt == 0) {
        return kWorldStart;
    }
    chance::Stream chance(chance::scramble((number << 8U) + static_cast<std::uint64_t>(attempt)));
    constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
    const auto anywhere = [&chance] { return chance.choose_between(-kHalfWorld, kHalfWorld - 1); };
    // Ten metres above the sea.
    constexpr std::int32_t kDry = 10 * world::kStepsPerMetre;
    world::Cell cell(anywhere(), 0, anywhere());
    for (int tries = 0; tries < 200 && map.get_height(cell.x, cell.z, 1024) < kDry; ++tries) {
        cell = world::Cell(anywhere(), 0, anywhere());
    }
    return cell;
}

// Allows for ground being gathered around a body, not only under it. In cells.
constexpr std::int32_t kSiteMargin = (sim::kGroundChunks + 2) * world::kChunkCells;

// In cells. Sites stay shown a little further out than where they appear, so
// that they do not flicker at the edge.
constexpr std::int32_t kShowWholeWithin = 256 * world::kCellsPerMetre;
constexpr std::int32_t kKeepWholeWithin = 384 * world::kCellsPerMetre;
constexpr std::int32_t kShowWithin = 2000 * world::kCellsPerMetre;
constexpr std::int32_t kKeepShownWithin = 2200 * world::kCellsPerMetre;

// The cells of a column and of `more` columns on each side.
struct Square {
    world::Cell low;
    world::Cell high;
};
Square get_square(PartId column, std::int32_t more = 0) {
    const std::int32_t across = world::kSectorCells;
    return {
        .low = world::Cell((column.x - more) * across, 0, (column.z - more) * across),
        .high = world::Cell((column.x + more + 1) * across, 0, (column.z + more + 1) * across),
    };
}

// Horizontal distance to the nearest of `from`, in cells.
double get_distance(const world::Box& extent, const std::vector<world::Cell>& from) {
    double least = std::numeric_limits<double>::infinity();
    for (const world::Cell at : from) {
        const std::int32_t east =
            std::max({extent.low.x - at.x, at.x - (extent.low.x + extent.size.x), 0});
        const std::int32_t south =
            std::max({extent.low.z - at.z, at.z - (extent.low.z + extent.size.z), 0});
        least = std::min(least, std::hypot(east, south));
    }
    return least;
}

// Returns nothing if it is missing or negative.
std::optional<double> get_number(const sim::Message& message, std::string_view name) {
    const sim::Value* value = sim::find_value(message.values, name);
    const double* number = value != nullptr ? std::get_if<double>(value) : nullptr;
    return number != nullptr && *number >= 0.0 ? std::optional(*number) : std::nullopt;
}

} // namespace

std::optional<OpenedWorld> open_world(const land::MapLand& map, const WorldSetup& setup,
                                      bool* already_open) {
    WorldState state;
    state.places = std::make_unique<places::PlacedSites>();
    state.start = setup.start;
    if (setup.save_folder) {
        bool store_in_use = false;
        const bool opened = open_store(*setup.save_folder, state, store_in_use);
        if (already_open != nullptr) {
            *already_open = store_in_use;
        }
        if (!opened || !read_world(state)) {
            return std::nullopt;
        }
    }
    world::Level level = land::make_map_level(map, setup.start.value_or(kWorldStart), kLandReach,
                                              setup.block, setup.levels);
    if (!level.land) {
        return std::nullopt;
    }
    return OpenedWorld{.state = std::move(state), .level = std::move(level)};
}

class Host::PlannerWorld final : public Planner::WorldAccess {
public:
    PlannerWorld(Host& host, const world::Land& land, places::PlacedSites& places)
        : host_(host), land_(land), placed_sites_(places) {}

    [[nodiscard]] const world::Land& get_land() const override {
        return land_;
    }
    [[nodiscard]] places::PlacedSites& get_placed_sites() override {
        return placed_sites_;
    }
    [[nodiscard]] std::vector<std::uint64_t> get_players() const override {
        std::vector<std::uint64_t> numbers;
        for (const std::unique_ptr<ActivePlayer>& active : host_.players_) {
            if (!active->out_of_world) {
                numbers.push_back(active->player.number);
            }
        }
        return numbers;
    }
    [[nodiscard]] std::optional<Planner::Player> find_player(std::uint64_t number) const override {
        for (const std::unique_ptr<ActivePlayer>& active : host_.players_) {
            if (active->player.number == number) {
                return Planner::Player{
                    .saved = &active->player,
                    .at = host_.get_feet(*active),
                    .flying = !active->out_of_world &&
                              (host_.simulation_->get_character(active->character).modes &
                               sim::kFlying) != 0,
                };
            }
        }
        return std::nullopt;
    }
    [[nodiscard]] places::Viewpoints find_remembered(world::Cell near,
                                                     std::int32_t reach) const override {
        places::Viewpoints seen;
        for (const auto& [number, trail] : host_.absent_trails_) {
            places::add_viewpoints(seen, trail, near, reach);
        }
        for (const std::unique_ptr<ActivePlayer>& active : host_.players_) {
            places::add_viewpoints(seen, active->player.trail, near, reach);
            if (!active->out_of_world) {
                places::add_current_viewpoint(seen, host_.get_feet(*active));
            }
        }
        return seen;
    }
    void handle_placed(std::uint32_t number) override {
        host_.handle_new_site(number);
        host_.save();
    }

private:
    Host& host_;
    const world::Land& land_;
    places::PlacedSites& placed_sites_;
};

Host::Host(world::Level level, std::optional<WorldState> world,
           std::shared_ptr<const land::MapLand> map, bool bot, Recipe recipe, sim::Kinds kinds)
    : map_(std::move(map)), level_(std::move(level)), recipe_(std::move(recipe)),
      world_(std::move(world)), bot_(bot) {
    update_standing_sites();
    const sim::GroundSource ground = level_.land && level_.land->levels >= 2
                                         ? game::make_land_ground(*level_.land)
                                         : sim::GroundSource();
    simulation_ = std::make_unique<sim::Simulation>(
        level_.pieces, ground,
        world_ ? game::make_site_lookup(*world_->places) : sim::PlacedSource(), std::move(kinds));
    // Followers need to know what each column wakes with.
    columns_ =
        std::make_unique<ColumnStore>(world_ && world_->store ? world_->store.get() : nullptr,
                                      [this](const sim::ColumnContents& woke) {
                                          report_change(
                                              ColumnWoken{
                                                  .column = woke.column,
                                                  .values = woke.values,
                                                  .objects = woke.objects,
                                              },
                                              std::vector{woke.column});
                                      });
    simulation_->set_storage(*columns_);
    // Only the host gives out ids.
    simulation_->set_grant_callback([this](world::Sector column, sim::IdRange range) {
        report_change(IdsGranted{.column = column, .range = range}, std::vector{column});
    });
    if (bot_) {
        // The bot cannot fight.
        std::erase_if(level_.objects,
                      [](const world::LevelObject& each) { return each.kind == "spawner"; });
    }
    // The messages below create nothing that a saved world already has.
    if (world_) {
        simulation_->set_tick(world_->tick);
        if (const std::optional<sim::ObjectsState> kept = std::exchange(world_->objects, {})) {
            simulation_->restore_objects(*kept);
        }
    }
    send_all_to_partitions(make_object_messages(level_));
    if (world_ && level_.land) {
        if (world_->store) {
            absent_trails_ = load_trails(*world_->store);
        }
        planner_world_ = std::make_unique<PlannerWorld>(*this, *level_.land, *world_->places);
        planner_ = std::make_unique<Planner>(*planner_world_, assets::find("planner.luau"));
    }
}

void Host::set_server(session::Server& server) {
    server_ = &server;
}

// Sent without holes, because the client hears of nearby sites separately.
void Host::add_client(session::ClientId client) {
    WorldInfo info{.recipe = recipe_, .level = level_};
    if (info.level.land) {
        info.level.land->holes.clear();
    }
    server_->send(client, std::move(info));
    server_->send(client, AccountsInfo{
                              .enabled = has_accounts(),
                              .realm = world_ ? world_->realm : account::Realm(),
                          });
    client_sites_[client];
}

void Host::remove_client(session::ClientId client) {
    const auto belongs_to_client = [&](const std::unique_ptr<ActivePlayer>& each) {
        return each->client == client;
    };
    // Leaving changes players_, so search again each time.
    for (auto next = std::ranges::find_if(players_, belongs_to_client); next != players_.end();
         next = std::ranges::find_if(players_, belongs_to_client)) {
        remove_player(client, (*next)->seat);
    }
    clients_.erase(client);
    client_sites_.erase(client);
}

// Returns the changes that give the client exactly the sites over `parts`.
std::vector<Change> Host::collect_follower_changes(session::ClientId client,
                                                   const std::vector<PartId>& parts, bool all) {
    update_standing_sites();
    ClientSites& sites = client_sites_[client];
    if (all) {
        sites.followed.clear();
    } else if (sites.followed_stamp == last_stamp_ && sites.followed_parts == parts) {
        return {};
    }
    sites.followed_stamp = last_stamp_;
    sites.followed_parts = parts;
    std::map<std::uint32_t, std::uint64_t> wanted;
    if (world_) {
        const places::PlacedSites& places = *world_->places;
        const world::Cell margin(kSiteMargin, 0, kSiteMargin);
        for (const PartId part : parts) {
            const Square near = get_square(part);
            for (const places::PlacedSite* site :
                 places.find_in_area(near.low - margin, near.high + margin)) {
                wanted.emplace(site->number, site_stamps_.at(site->number));
            }
        }
    }
    std::map<std::uint32_t, std::uint64_t>& followed = sites.followed;
    std::vector<Change> changes;
    for (const auto& [number, stamp] : followed) {
        if (!wanted.contains(number)) {
            changes.emplace_back(SiteRemoved{.number = number});
        }
    }
    for (const auto& [number, stamp] : wanted) {
        const auto old = followed.find(number);
        if (old == followed.end() || old->second != stamp) {
            changes.emplace_back(
                SiteAdded{.number = number, .placement = get_sites().at(number).placement});
        }
    }
    followed = std::move(wanted);
    return changes;
}

void Host::add_inputs(Inputs& inputs) {
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        if (active->walker && !active->out_of_world) {
            inputs[active->character] =
                active->walker->choose_input(*simulation_, active->character);
        }
    }
}

Rules Host::get_rules() const {
    return {.characters_collide = true};
}

// Players' trails are updated once a second.
void Host::finish_tick() {
    handle_rule_messages();
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        if (!active->out_of_world) {
            update_trail(*active);
        }
    }
    if (planner_) {
        planner_->run_tick();
    }
    update_standing_sites();
    load_sites_near_players();
    send_sites();
    // Limits what is lost if the program crashes. The world only changes while
    // somebody is in it.
    ticks_since_save_ += 1;
    if (ticks_since_save_ >= kSaveTicks && !players_.empty()) {
        save();
    }
}

// There is no server yet during construction.
void Host::report_change(Change change, std::optional<std::vector<PartId>> touched) {
    if (server_ != nullptr) {
        server_->add_change(std::move(change), std::move(touched));
    }
}

namespace {

PartId get_column(const world::Position& place) {
    const world::Sector sector = world::normalize(place).sector;
    return {sector.x, 0, sector.z};
}

} // namespace

PartId Host::get_character_column(sim::CharacterId character) const {
    return get_column(simulation_->get_character(character).feet);
}

namespace {

// Awake columns that touch are in the same group.
struct ColumnGroups {
    std::map<PartId, std::size_t> group_of;
    std::vector<std::vector<PartId>> columns;
};

ColumnGroups find_groups(const std::vector<PartId>& awake) {
    ColumnGroups groups;
    const auto join = [&](PartId beside, std::vector<PartId>& group) {
        if (std::ranges::binary_search(awake, beside) &&
            groups.group_of.emplace(beside, groups.columns.size() - 1).second) {
            group.push_back(beside);
        }
    };
    for (const PartId first : awake) {
        if (groups.group_of.contains(first)) {
            continue;
        }
        std::vector<PartId>& group = groups.columns.emplace_back();
        join(first, group);
        for (std::size_t next = 0; next < group.size(); ++next) {
            const PartId from = group[next];
            for (std::int32_t south = -1; south <= 1; ++south) {
                for (std::int32_t east = -1; east <= 1; ++east) {
                    join({from.x + east, 0, from.z + south}, group);
                }
            }
        }
    }
    return groups;
}

// A portal counts if it is over the column or one beside it.
void add_groups_through_portals(const std::vector<world::Portal>& portals, PartId column,
                                const std::map<PartId, std::size_t>& group_of,
                                std::set<std::size_t>& groups) {
    for (const world::Portal& portal : portals) {
        const PartId at = get_column(portal.position);
        const auto far = group_of.find(get_column(portal.to));
        if (std::abs(at.x - column.x) <= 1 && std::abs(at.z - column.z) <= 1 &&
            far != group_of.end()) {
            groups.insert(far->second);
        }
    }
}

} // namespace

// Groups cannot affect each other within a tick (sim/objects.h). Players also
// hold the groups behind nearby portals, to see and walk through them.
std::vector<std::vector<PartId>>
Host::find_parts_in_reach(const std::vector<std::vector<Entity>>& players) const {
    const ColumnGroups groups = find_groups(simulation_->find_waking_columns());
    const std::vector<world::Portal> portals = simulation_->get_portals();
    std::vector<std::vector<PartId>> result;
    for (const std::vector<Entity>& each : players) {
        std::set<std::size_t> player_groups;
        for (const Entity character : each) {
            if (!simulation_->has_character(character)) {
                continue;
            }
            const PartId column = get_character_column(character);
            if (const auto group = groups.group_of.find(column); group != groups.group_of.end()) {
                player_groups.insert(group->second);
            }
            add_groups_through_portals(portals, column, groups.group_of, player_groups);
        }
        std::vector<PartId>& parts = result.emplace_back();
        for (const std::size_t group : player_groups) {
            parts.append_range(groups.columns[group]);
        }
        std::ranges::sort(parts);
    }
    return result;
}

std::optional<account::Account> Host::load_account(std::string_view name) const {
    if (!world_ || !world_->store) {
        return std::nullopt;
    }
    account::Account account;
    const std::optional<std::string> bytes = world_->store->get(account::make_key(name));
    return bytes && read_record(*bytes, account) ? std::optional(std::move(account)) : std::nullopt;
}

// Read again each time, since two seats may use the same account.
std::optional<account::Account> Host::get_account(session::ClientId client, Seat seat) const {
    const auto client_info = clients_.find(client);
    if (client_info == clients_.end()) {
        return std::nullopt;
    }
    const auto entry = client_info->second.accounts.find(seat);
    return entry == client_info->second.accounts.end() ? std::nullopt : load_account(entry->second);
}

bool Host::has_permission(session::ClientId client, Seat seat, std::string_view flag) const {
    if (!has_accounts() || server_->is_trusted(client)) {
        return true;
    }
    const std::optional<account::Account> account = get_account(client, seat);
    return account && account->has_flag(flag);
}

// Creates an account for an unknown name, or sets a password that was removed.
// Repeated wrong proofs make others wait, but not the host's own player.
void Host::log_in(session::ClientId client, const Login& login) {
    constexpr int kMostDenied = 5;
    constexpr std::uint64_t kFirstWait = kTicksPerSecond;
    constexpr std::uint64_t kLongestWait = std::uint64_t{60} * kTicksPerSecond;
    ClientInfo& info = clients_[client];
    const auto deny = [&] {
        info.failed_logins += server_->is_trusted(client) ? 0 : 1;
        server_->send(client, LoginDenied{.seat = login.seat});
    };
    // A seat that is playing cannot change accounts.
    if (find_player_in_seat(client, login.seat) != nullptr) {
        deny();
        return;
    }
    info.accounts.erase(login.seat);
    const std::optional<std::string> name = account::normalize_name(login.name);
    if (!has_accounts() || !name || info.failed_logins >= kMostDenied ||
        info.accounts.size() >= kMaxSeats) {
        deny();
        return;
    }
    account::Account account = load_account(*name).value_or(account::Account());
    account::ProofHash saved_proof{};
    if (account.proof_hash.bytes.size() == saved_proof.size()) {
        const bool limited = !server_->is_trusted(client);
        const std::uint64_t now = simulation_->get_tick();
        if (const auto delay = login_delays_.find(*name);
            limited && delay != login_delays_.end() && now < delay->second.until_tick) {
            server_->send(client, LoginDenied{.seat = login.seat, .wait = true});
            return;
        }
        std::ranges::copy(account.proof_hash.bytes, saved_proof.begin());
        if (!account::is_correct_proof(login.proof, saved_proof)) {
            if (limited) {
                LoginDelay& delay = login_delays_[*name];
                delay.failures += 1;
                if (delay.failures >= 2) {
                    const std::uint64_t doubled = std::min<std::uint64_t>(delay.failures - 2, 6);
                    delay.until_tick = now + std::min(kFirstWait << doubled, kLongestWait);
                }
            }
            deny();
            return;
        }
        login_delays_.erase(*name);
    } else {
        const account::ProofHash proof_hash = account::hash_proof(login.proof);
        account.name = *name;
        account.proof_hash.bytes.assign(proof_hash.begin(), proof_hash.end());
        save_account(account);
    }
    server_->send(client, LoginAccepted{
                              .seat = login.seat,
                              .name = account.name,
                              .flags = account.flags,
                          });
    info.accounts[login.seat] = account.name;
}

void Host::save_account(const account::Account& account) {
    if (!world_ || !world_->store) {
        return;
    }
    store::Batch batch;
    batch.put(account::make_key(account.name), encode_record(account));
    world_->store->write(std::move(batch));
}

// Damaged records count too, so that they are not overwritten.
std::uint64_t Host::get_new_number(const std::vector<CharacterInfo>& all) const {
    std::uint64_t highest = all.empty() ? 0 : all.back().number;
    if (world_ && world_->store) {
        world_->store->scan(kPlayerPrefix, [&](std::string_view key, std::string_view) {
            std::uint64_t number = 0;
            const std::string_view digits = key.substr(kPlayerPrefix.size());
            std::from_chars(digits.data(), digits.data() + digits.size(), number);
            highest = std::max(highest, number);
            return true;
        });
    }
    return highest + 1;
}

std::optional<std::string> Host::check_join(session::ClientId client, const Join& request,
                                            const std::vector<CharacterInfo>& all,
                                            std::string& name) const {
    if (!has_accounts()) {
        return request.character ? std::optional(std::string()) : std::nullopt;
    }
    const std::optional<account::Account> account = get_account(client, request.seat);
    if (!account) {
        return std::string();
    }
    if (request.character) {
        const bool owned =
            std::ranges::find(account->characters, *request.character) != account->characters.end();
        return owned ? std::nullopt : std::optional(std::string());
    }
    const std::optional<std::string> new_name = account::normalize_character_name(request.name);
    if (!new_name) {
        return std::string(JoinRefused::kNoName);
    }
    if (std::ranges::any_of(all, [&](const CharacterInfo& each) {
            return account::is_same_name(each.name, *new_name);
        })) {
        return std::string(JoinRefused::kNameTaken);
    }
    name = *new_name;
    return std::nullopt;
}

void Host::add_character(sim::CharacterObjects added) {
    const world::Position at = added.character.position;
    // Load the ground it will stand on first.
    load_sites_near(at);
    report_change(CharacterAdded{.added = added}, std::vector{get_column(at)});
    simulation_->add_character(std::move(added));
}

// Covers more than the parts that a character wakes.
void Host::load_sites_near(const world::Position& at) {
    if (!world_) {
        return;
    }
    const Square near = get_square(get_column(at), 2);
    if (world_->places->load_area(near.low, near.high)) {
        update_standing_sites();
    }
}

void Host::load_sites_near_players() {
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        if (!active->out_of_world) {
            load_sites_near(get_feet(*active));
        }
    }
}

sim::CharacterObjects Host::remove_character(sim::CharacterId id) {
    report_change(CharacterRemoved{.character = id}, std::vector{get_character_column(id)});
    return simulation_->remove_character(id);
}

void Host::set_modes(sim::CharacterId id, std::uint8_t modes) {
    report_change(ModesSet{.character = id, .modes = modes}, std::vector{get_character_column(id)});
    simulation_->set_modes(id, modes);
}

void Host::send_to_partition(PartitionMessage message) {
    simulation_->send_to_partition(message.at, message.name, message.values);
    std::vector<PartId> touched{get_column(message.at)};
    report_change(std::move(message), std::move(touched));
}

void Host::send_all_to_partitions(std::vector<PartitionMessage> messages) {
    for (PartitionMessage& message : messages) {
        send_to_partition(std::move(message));
    }
}

Host::~Host() {
    try {
        save();
        // Try again if something could not be written.
        if (world_ && world_->store && !world_->store->flush()) {
            save();
        }
    } catch (const std::exception& error) {
        logging::log_error(kLog, "could not save the world: {}", error.what());
    }
}

Host::ActivePlayer* Host::find_player_in_seat(session::ClientId client, Seat seat) {
    const auto found = std::ranges::find_if(
        players_, [&](const auto& each) { return each->client == client && each->seat == seat; });
    return found == players_.end() ? nullptr : found->get();
}

world::Position Host::get_feet(const ActivePlayer& active) const {
    return active.out_of_world ? active.kept.character.position
                               : simulation_->get_character(active.character).feet;
}

void Host::take_out_of_world(ActivePlayer& active) {
    if (active.out_of_world) {
        return;
    }
    active.kept = remove_character(active.character);
    active.out_of_world = true;
}

// Includes characters that are being played but not saved yet.
std::vector<CharacterInfo> Host::load_characters() const {
    std::vector<CharacterInfo> all;
    if (world_ && world_->store) {
        world_->store->scan(kPlayerPrefix, [&](std::string_view, std::string_view bytes) {
            SavedPlayer record;
            if (read_record(bytes, record)) {
                const places::Player& saved = record.player;
                all.push_back({
                    .number = saved.number,
                    .name = saved.name,
                    .sites_finished = saved.sites_finished.size(),
                    .seconds_played = saved.trail.seconds_played,
                    .in_use = false,
                });
            }
            return true;
        });
    }
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        const places::Player& player = active->player;
        auto found = std::ranges::find(all, player.number, &CharacterInfo::number);
        if (found == all.end()) {
            found = all.insert(all.end(), CharacterInfo());
            found->number = player.number;
        }
        found->name = player.name;
        found->sites_finished = player.sites_finished.size();
        found->seconds_played = player.trail.seconds_played;
        found->in_use = true;
    }
    std::ranges::sort(all, {}, &CharacterInfo::number);
    return all;
}

std::vector<CharacterInfo> Host::load_characters(const account::Account& account) const {
    std::vector<CharacterInfo> owned = load_characters();
    std::erase_if(owned, [&](const CharacterInfo& each) {
        return std::ranges::find(account.characters, each.number) == account.characters.end();
    });
    return owned;
}

void Host::handle_message(session::ClientId client, const session::ClientMessage& message) {
    if (const ListCharacters* list = std::get_if<ListCharacters>(&message)) {
        const std::optional<account::Account> account = get_account(client, list->seat);
        server_->send(client, CharacterList{
                                  .seat = list->seat,
                                  .characters = account ? load_characters(*account)
                                                        : std::vector<CharacterInfo>(),
                              });
    } else if (const Login* login = std::get_if<Login>(&message)) {
        log_in(client, *login);
    } else if (const Join* join = std::get_if<Join>(&message)) {
        join_player(client, *join);
    } else if (const Leave* leave = std::get_if<Leave>(&message)) {
        remove_player(client, leave->seat);
    } else if (const SetMode* mode = std::get_if<SetMode>(&message)) {
        // Only admins and the host's own player may do this.
        if (ActivePlayer* active = find_player_in_seat(client, mode->seat);
            active != nullptr && simulation_->has_character(active->character) &&
            has_permission(client, mode->seat, account::kAdmin)) {
            const unsigned modes = simulation_->get_character(active->character).modes;
            const unsigned mask = mode->mode & unsigned{sim::kFlying};
            set_modes(active->character,
                      static_cast<std::uint8_t>(mode->on ? modes | mask : modes & ~mask));
        }
    } else if (const AskCharacter* ask = std::get_if<AskCharacter>(&message)) {
        ActivePlayer* active = find_player_in_seat(client, ask->seat);
        if (active == nullptr || !simulation_->has_character(active->character)) {
            return;
        }
        // Another machine may send anything, so only valid requests go further.
        if (simulation_->send_request(active->character, ask->name, ask->values)) {
            report_change(
                RequestMade{
                    .character = active->character,
                    .name = ask->name,
                    .values = ask->values,
                },
                std::vector{get_character_column(active->character)});
        } else if (!std::exchange(clients_[client].sent_invalid_request, true)) {
            logging::log_warning(kLog, "ignoring invalid requests from client {}", client);
        }
    } else if (const MoveCharacter* move = std::get_if<MoveCharacter>(&message)) {
        // Ignore invalid positions.
        if (ActivePlayer* active = find_player_in_seat(client, move->seat);
            active != nullptr && is_in_world(move->feet) &&
            has_permission(client, move->seat, account::kAdmin)) {
            move_player(*active, move->feet);
        }
    }
}

void Host::join_player(session::ClientId client, const Join& request) {
    const std::vector<CharacterInfo> all = load_characters();
    const auto find_character = [&](std::uint64_t number) {
        return std::ranges::find(all, number, &CharacterInfo::number);
    };
    const std::uint64_t number = request.character.value_or(get_new_number(all));
    const auto seats_used = static_cast<std::size_t>(
        std::ranges::count_if(players_, [&](const auto& each) { return each->client == client; }));
    std::string name;
    std::optional<std::string> refusal = check_join(client, request, all, name);
    if (number == 0 || number > kMaxCharacterNumber || seats_used >= kMaxSeats) {
        refusal = std::string();
    }
    const bool in_use = find_character(number) != all.end() && find_character(number)->in_use;
    if (!refusal && in_use) {
        refusal = std::string(JoinRefused::kPlaying);
    }
    // Refuse damaged records, or a new character would overwrite them.
    std::optional<SavedPlayer> saved;
    const bool readable =
        refusal || !world_ || !world_->store || read_player(*world_, number, saved);
    if (!refusal && (find_player_in_seat(client, request.seat) != nullptr || !readable)) {
        refusal = std::string();
    }
    if (refusal) {
        server_->send(client, JoinRefused{.seat = request.seat, .reason = *refusal});
        return;
    }
    auto active = std::make_unique<ActivePlayer>();
    active->client = client;
    active->seat = request.seat;
    // The character's number is its id in the simulation, so it owns what it
    // holds.
    active->character = number;
    active->player.number = number;
    active->player.name = name;
    active->kept.character = sim::make_character(number, {});
    ActivePlayer& joined = *players_.emplace_back(std::move(active));
    if (saved) {
        joined.player = std::move(saved->player);
        joined.kept = std::move(saved->character);
    }
    places::Player& player = joined.player;
    // A saved character goes back to where it was.
    world::Position& at = joined.kept.character.position;
    if (!world_) {
        // Try places further east until one is free.
        constexpr float kApart = 1.2F;
        constexpr int kFurthest = 64;
        player.start = level_.start;
        at = level_.start;
        for (int east = 1; east < kFurthest && !is_clear_of_others(joined, at); ++east) {
            at = world::add_offset(level_.start, {kApart * static_cast<float>(east), 0.0F, 0.0F});
        }
    } else if (!saved) {
        choose_start(joined);
        at = player.start;
    }
    absent_trails_.erase(number);
    const world::Position feet = at;
    add_character(std::exchange(joined.kept, {}));
    if (bot_ && !world_ && !level_.circuit.empty()) {
        joined.walker.emplace(level_.circuit);
    }
    server_->assign_seat(client, joined.seat, joined.character);
    server_->send(client, Welcome{
                              .seat = joined.seat,
                              .number = number,
                              .name = player.name,
                              .character = joined.character,
                              .start = player.start,
                              .feet = feet,
                          });
    // New characters belong to the account from now on.
    if (std::optional<account::Account> account = get_account(client, request.seat);
        account && !request.character) {
        account->characters.push_back(number);
        save_account(*account);
    }
    update_standing_sites();
    send_sites();
    save();
}

// Tries the right, left and back of the first player who is in the world, then
// further out.
world::Position Host::find_position_beside(const ActivePlayer& active) const {
    const auto other = std::ranges::find_if(
        players_, [&](const auto& each) { return each.get() != &active && !each->out_of_world; });
    sim::CharacterView first;
    if (other != players_.end()) {
        first = simulation_->get_character((*other)->character);
    } else {
        // Nobody else is in the simulation.
        first.feet = get_feet(*players_.front());
        first.facing = {0.0F, 0.0F, 1.0F};
    }
    const world::Vec3 right = world::rotate_quarters(first.facing, 1);
    constexpr float kApart = 1.2F;
    world::Position at = first.feet;
    for (int ring = 1; ring <= 4; ++ring) {
        const float distance = kApart * static_cast<float>(ring);
        for (const world::Vec3 offset :
             {right * distance, right * -distance, first.facing * -distance}) {
            at = world::add_offset(first.feet, offset + world::Vec3(0.0F, 0.3F, 0.0F));
            if (is_clear_of_others(active, at)) {
                return at;
            }
        }
    }
    return at;
}

void Host::choose_start(ActivePlayer& active) {
    if (!planner_ || !world_ || !level_.land) {
        return;
    }
    places::Player& player = active.player;
    if (players_.size() > 1) {
        // The planner adds more to do nearby later on.
        player.start = find_position_beside(active);
        return;
    }
    // Keep them out of the world until the start is settled, so that they do
    // not count as having seen what is placed.
    active.out_of_world = true;
    const std::optional<world::Cell> preferred = world_->start;
    for (int attempt = 0; attempt < kMaxStartAttempts; ++attempt) {
        const world::Cell from =
            preferred.value_or(choose_start_cell(*map_, player.number, attempt));
        const std::int32_t ground =
            land::get_ground_height(*level_.land, world::make_position({from.x, 0, from.z}));
        player.start = world::make_position(
            {from.x, world::divide_down(ground, world::kStepsPerCell) + 1, from.z});
        active.kept.character.position = player.start;
        // Another player's sites may be there already.
        const world::Cell margin(kNearbySiteDistance, 0, kNearbySiteDistance);
        if (planner_->run_turns_for(player.number) > 0 || preferred ||
            !world_->places->get_areas(from - margin, from + margin).empty()) {
            break;
        }
        logging::log_info(
            kLog,
            "nothing could be placed for player {} at {:.3f} km east, {:.3f} km south; "
            "trying somewhere else",
            player.number, from.x / (1000.0 * world::kCellsPerMetre),
            from.z / (1000.0 * world::kCellsPerMetre));
    }
    active.out_of_world = false;
}

void Host::remove_player(session::ClientId client, Seat seat) {
    if (const auto entry = clients_.find(client); entry != clients_.end()) {
        entry->second.accounts.erase(seat);
    }
    ActivePlayer* active = find_player_in_seat(client, seat);
    if (active == nullptr) {
        return;
    }
    if (!world_ && !active->out_of_world) {
        // Outside a saved world the character is destroyed, so give the level its objects
        // back first.
        put_back_objects(active->character);
    }
    save();
    take_out_of_world(*active);
    if (planner_) {
        planner_->remove_player(active->player.number);
        absent_trails_.insert_or_assign(active->player.number, active->player.trail);
    }
    std::erase_if(players_, [&](const auto& each) { return each.get() == active; });
    server_->clear_seat(client, seat);
}

bool Host::is_clear_of_others(const ActivePlayer& active, const world::Position& at) const {
    constexpr float kClear = 1.0F;
    return std::ranges::all_of(players_, [&](const auto& other) {
        if (other.get() == &active || other->out_of_world) {
            return true;
        }
        const world::Vec3 offset = world::get_offset(get_feet(*other), at);
        return std::hypot(offset.x, offset.z) >= kClear || std::abs(offset.y) >= 2.0F * kClear;
    });
}

void Host::put_back_objects(sim::CharacterId character) {
    for (const sim::ObjectInfo& held : simulation_->get_held_objects(character)) {
        const sim::Value* carried = simulation_->get_value(held.id, "index");
        const double* index = carried != nullptr ? std::get_if<double>(carried) : nullptr;
        if (index == nullptr || *index < 0.0 ||
            *index >= static_cast<double>(level_.objects.size())) {
            continue;
        }
        const world::Position& at = level_.objects.at(static_cast<std::size_t>(*index)).position;
        report_change(ObjectPlaced{.object = held.id, .at = at},
                      std::vector{get_character_column(character), get_column(at)});
        simulation_->put_object(held.id, at);
    }
}

void Host::move_player(ActivePlayer& active, const world::Position& feet) {
    // If others are playing, only this player's objects are reset.
    if (!world_ && !active.out_of_world) {
        put_back_objects(active.character);
    }
    take_out_of_world(active);
    active.out_of_world = false;
    if (!world_ && players_.size() == 1) {
        send_all_to_partitions(make_object_messages(level_));
    }
    active.kept.character.position = feet;
    add_character(std::exchange(active.kept, {}));
}

void Host::save() {
    ticks_since_save_ = 0;
    if (!world_ || !world_->store) {
        return;
    }
    // Everything is written in one batch, so that a save is complete or not
    // there at all.
    const bool lost = world_->store->take_write_error();
    if (lost) {
        for (const auto& [number, was_over] : world_->changed_sites) {
            world_->unsaved_sites.try_emplace(number, was_over);
        }
    }
    store::Batch batch;
    batch.put(std::string(kFormatKey), encode_record(kFormat));
    for (const auto& [number, was_over] : std::exchange(world_->unsaved_sites, {})) {
        for (const world::Sector column : was_over) {
            batch.erase(make_site_column_key(column, number));
        }
        if (const places::PlacedSite* site = world_->places->find(number)) {
            batch.put(make_key(kSitePrefix, number), encode_record(site->placement));
            for (const world::Sector column : places::get_site_columns(site->placement.site)) {
                batch.put(make_site_column_key(column, number), std::string());
            }
        } else {
            batch.erase(make_key(kSitePrefix, number));
        }
    }
    batch.put(std::string(kNextSiteKey), encode_record(world_->places->get_next_number()));
    batch.put(std::string(kTimeKey), encode_record(make_saved_time(simulation_->get_tick())));
    batch.put(std::string(kObjectsKey),
              encode_record(sim::unload_columns(simulation_->save().objects)));
    columns_->save(batch, simulation_->get_column_contents(), lost);
    for (const std::unique_ptr<ActivePlayer>& active : players_) {
        // Players outside the world keep the position they left from.
        const SavedPlayer saved{
            .player = active->player,
            .character = active->out_of_world ? active->kept
                                              : simulation_->copy_character(active->character),
        };
        batch.put(make_key(kPlayerPrefix, saved.player.number), encode_record(saved));
    }
    world_->store->write(std::move(batch));
}

const std::map<std::uint32_t, places::PlacedSite>& Host::get_sites() const {
    static const std::map<std::uint32_t, places::PlacedSite> kNone;
    return world_ ? world_->places->get_sites() : kNone;
}

void Host::update_land_holes() {
    if (!level_.land) {
        return;
    }
    level_.land->holes.clear();
    for (const auto& [number, site] : get_sites()) {
        level_.land->holes.push_back(site.hole);
    }
}

// Called wherever site_stamps_ is used, since the planner loads sites too.
void Host::update_standing_sites() {
    // Loaded sites always include the standing ones, so equal sizes mean
    // nothing is new.
    if (!world_ || world_->places->get_sites().size() == site_stamps_.size()) {
        return;
    }
    for (const auto& [number, site] : world_->places->get_sites()) {
        if (site_stamps_.try_emplace(number, last_stamp_ + 1).second) {
            last_stamp_ += 1;
        }
    }
    update_land_holes();
    // There is no simulation yet during construction.
    if (simulation_) {
        simulation_->reload_ground();
    }
}

// Objects are created only for new sites. Saved ones already have theirs.
void Host::handle_new_site(std::uint32_t number) {
    if (!world_) {
        return;
    }
    WorldState& world = *world_;
    const places::PlacedSite* site = world.places->find(number);
    if (site == nullptr) {
        return;
    }
    world.unsaved_sites.try_emplace(number);
    world.changed_sites.try_emplace(number);
    send_all_to_partitions(make_object_messages(*site));
    // Only the first site has one, because one at every site would be too many.
    if (number == 1 && level_.land) {
        send_to_partition(make_bind_point_message(*level_.land, *site));
    }
    update_standing_sites();
}

void Host::send_sites() {
    if (!world_) {
        return;
    }
    // Movements shorter than this are ignored.
    constexpr std::int32_t kMoved = 8 * world::kCellsPerMetre;
    places::PlacedSites& places = *world_->places;
    const auto has_barely_moved = [](world::Cell was, world::Cell now) {
        return std::abs(was.x - now.x) < kMoved && std::abs(was.z - now.z) < kMoved;
    };
    for (auto& [client, sites] : client_sites_) {
        std::vector<world::Cell> positions;
        for (const std::unique_ptr<ActivePlayer>& active : players_) {
            if (active->client == client) {
                positions.push_back(world::get_cell(get_feet(*active)));
            }
        }
        if (sites.shown_stamp == last_stamp_ &&
            std::ranges::equal(sites.positions, positions, has_barely_moved)) {
            continue;
        }
        // Load the sites within reach first.
        const world::Cell reach(kKeepShownWithin, 0, kKeepShownWithin);
        bool loaded = false;
        for (const world::Cell at : positions) {
            loaded = places.load_area(at - reach, at + reach + world::Cell(1, 0, 1)) || loaded;
        }
        if (loaded) {
            update_standing_sites();
        }
        sites.shown_stamp = last_stamp_;
        sites.positions = std::move(positions);
        send_sites_to(client, sites);
    }
}

void Host::send_sites_to(session::ClientId client, ClientSites& sites) {
    if (!world_) {
        return;
    }
    const places::PlacedSites& places = *world_->places;
    // Remove the ones that are gone or too far away.
    std::erase_if(sites.shown, [&](const auto& shown) {
        const places::PlacedSite* site = places.find(shown.first);
        if (site != nullptr && get_distance(site->area, sites.positions) <= kKeepShownWithin) {
            return false;
        }
        server_->send(client, SiteHidden{.number = shown.first});
        return true;
    });
    std::map<std::uint32_t, const places::PlacedSite*> nearby;
    const world::Cell reach(kKeepShownWithin, 0, kKeepShownWithin);
    for (const world::Cell at : sites.positions) {
        for (const places::PlacedSite* site :
             places.find_in_area(at - reach, at + reach + world::Cell(1, 0, 1))) {
            nearby.emplace(site->number, site);
        }
    }
    for (const auto& [number, found] : nearby) {
        const places::PlacedSite& site = *found;
        const double distance = get_distance(site.area, sites.positions);
        const auto old = sites.shown.find(number);
        const bool was_shown = old != sites.shown.end();
        const ShownSite current{
            .stamp = site_stamps_.at(number),
            .whole = distance <= kShowWholeWithin ||
                     (was_shown && old->second.whole && distance <= kKeepWholeWithin),
        };
        if (was_shown ? old->second == current : distance > kShowWithin) {
            continue;
        }
        server_->send(
            client,
            SiteShown{
                .site = current.whole ? site : places::make_placed_exterior(number, site.placement),
            });
        sites.shown.insert_or_assign(number, current);
    }
}

// Removes the site's objects that nobody holds.
void Host::clear_site(const places::PlacedSite& site) {
    if (!world_) {
        return;
    }
    WorldState& world = *world_;
    const std::vector<world::Sector> columns = places::get_site_columns(site.placement.site);
    world.unsaved_sites.insert_or_assign(site.number, columns);
    world.changed_sites.insert_or_assign(site.number, columns);
    send_all_to_partitions(make_removal_messages(site));
}

void Host::replace_site(std::uint32_t number, std::uint64_t seed) {
    if (!world_) {
        return;
    }
    places::PlacedSites& places = *world_->places;
    const places::PlacedSite* site = places.find_or_load(number);
    if (site == nullptr || site->placement.seed == seed) {
        return;
    }
    places::Placement placement = site->placement;
    placement.seed = seed;
    placement.attempt = 0;
    const places::PlacedSite old_site = *site;
    try {
        static_cast<void>(places.put(number, placement));
    } catch (const std::exception&) {
        // That seed does not work here, so keep the old dungeon.
        return;
    }
    clear_site(old_site);
    site_stamps_.erase(number);
    handle_new_site(number);
    save();
}

void Host::remove_site(std::uint32_t number) {
    if (!world_) {
        return;
    }
    places::PlacedSites& places = *world_->places;
    const places::PlacedSite* site = places.find_or_load(number);
    if (site == nullptr) {
        return;
    }
    clear_site(*site);
    static_cast<void>(places.remove(number));
    site_stamps_.erase(number);
    last_stamp_ += 1;
    update_land_holes();
    if (simulation_) {
        simulation_->reload_ground();
    }
    save();
}

// The messages come from assets/kinds/site.luau: characters going in and out
// of a dungeon, and requests to replace or remove a site.
void Host::handle_rule_messages() {
    // Handling a message may produce more, so copy the list.
    const std::vector<sim::Message> messages = simulation_->get_world_messages();
    for (const sim::Message& message : messages) {
        const std::optional<double> site = get_number(message, "site");
        const std::optional<double> seed = get_number(message, "seed");
        if (message.name == "site_entered" || message.name == "site_finished") {
            ActivePlayer* active = find_named_player(message, "character");
            if (active == nullptr || !site || !world_) {
                continue;
            }
            const auto number = static_cast<std::uint32_t>(*site);
            const bool leaving = message.name == "site_finished";
            if (leaving ? places::add_finished_site(active->player, number)
                        : places::add_entered_site(active->player, number)) {
                logging::log_debug(kLog, "player {} has {} site {}", active->player.number,
                                   leaving ? "left" : "entered", number);
                save();
            }
        } else if (message.name == "remove_site" && site) {
            remove_site(static_cast<std::uint32_t>(*site));
        } else if (message.name == "replace_site" && site && seed) {
            replace_site(static_cast<std::uint32_t>(*site), static_cast<std::uint64_t>(*seed));
        }
    }
}

Host::ActivePlayer* Host::find_named_player(const sim::Message& message, std::string_view name) {
    const sim::Value* value = sim::find_value(message.values, name);
    const sim::ObjectRef* character =
        value != nullptr ? std::get_if<sim::ObjectRef>(value) : nullptr;
    if (character == nullptr) {
        return nullptr;
    }
    const auto found =
        std::ranges::find_if(players_, [&](const std::unique_ptr<ActivePlayer>& each) {
            return each->character == character->id && !each->out_of_world;
        });
    return found != players_.end() ? found->get() : nullptr;
}

void Host::update_trail(ActivePlayer& active) {
    if (!world_) {
        return;
    }
    active.ticks += 1;
    if (active.ticks % sim::kTicksPerSecond == 0) {
        places::add_to_trail(active.player.trail, get_feet(active));
    }
}

std::unique_ptr<session::Game> create_host(world::Level level, std::optional<WorldState> world,
                                           std::shared_ptr<const land::MapLand> map, bool bot,
                                           Recipe recipe, sim::Kinds kinds) {
    return std::make_unique<Host>(std::move(level), std::move(world), std::move(map), bot,
                                  std::move(recipe), std::move(kinds));
}

} // namespace game
