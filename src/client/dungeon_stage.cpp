#include "bot/walker.h"
#include "client/camera.h"
#include "client/dungeon_view.h"
#include "client/land_check.h"
#include "client/piece_mesh.h"
#include "client/stage.h"
#include "ease/ease.h"
#include "physics/runtime.h"
#include "render/shapes.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/journey.h"
#include "world/land.h"
#include "world/made_dungeon.h"
#include "world/map.h"
#include "world/pieces.h"
#include "world/places.h"
#include "world/position.h"
#include "world/site.h"
#include "world/spaces.h"
#include "world/trail.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <memory>
#include <numbers>
#include <optional>
#include <random>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace client {

namespace {

constexpr render::Color kCharacter{0.22F, 0.72F, 0.30F};
constexpr render::Color kNose{0.80F, 0.95F, 0.80F};
constexpr render::Color kShadow{0.012F, 0.012F, 0.016F};
// What a door and its key are coloured, lock by lock, and how big a key is
// drawn and how far off the floor: half its size each way, in metres.
constexpr std::array kLockColours = {
    render::Color{0.80F, 0.16F, 0.14F},
    render::Color{0.16F, 0.36F, 0.85F},
    render::Color{0.70F, 0.25F, 0.75F},
};
constexpr float kKeySize = 0.2F;
constexpr float kKeyHeight = 0.8F;

// A portal's doorway: a panel this thick, showing what is seen through it.
constexpr float kDoorwayThick = 0.04F;
// What is seen through a doorway is drawn for the nearest one in sight that
// is nearer than this, in metres.
constexpr float kSeenThroughFrom = 100.0F;
// How far from its middle a doorway reaches, at most, in metres.
constexpr float kDoorwayReach = 1.9F;
// How far from straight ahead, in radians, the camera sees, at most: to the
// corners of a picture as wide as any screen is likely to be.
constexpr float kWidestSeen = 0.8F;

// Flying, the camera looks at a point this far above the character's feet.
constexpr float kFocusHeight = 1.0F;

constexpr render::Color kSky{0.035F, 0.05F, 0.08F};

// How far the finest blocks of a land are drawn from what the camera looks
// at, in cells: 384 m. Each size after reaches twice as far.
constexpr std::int32_t kLandReach = 768;

// Flying, the character goes as far each second as the camera is from it,
// and no slower than this, in metres a second; and this many times as fast
// when it is asked to hurry.
constexpr float kFlySlowest = 10.0F;
constexpr float kFlyHurry = 4.0F;

// How far above the character's feet its middle is: what goes through a
// portal.
constexpr world::Vec3 kMiddle(0.0F, sim::kCharacterHalfHeight + sim::kCharacterRadius, 0.0F);
// The camera lines up through a doorway the character is heading into this
// many seconds ahead, going as it is going.
constexpr float kHeadingInto = 1.5F;

// How far across a portal's doorway a point is, along the way the doorway
// faces: which side of it the point is on.
float across(const world::Portal& portal, const world::Position& point) {
    const world::Vec3 off = world::from_to(portal.at, point);
    return portal.facing % 2U == 0 ? off.x : off.z;
}

// The other way round from a portal's turn.
std::uint8_t back_turn(const world::Portal& portal) {
    return static_cast<std::uint8_t>(4U - (portal.turn % 4U));
}

// The ground of a land for whichever chunk is asked for: blocks of the
// made-up land, and of the land of a map the surface that is drawn of it.
// The land is read as it is when the ground is made, holes and all, and
// must outlive the ground.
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

// What the world scene has beside its level: what has been placed in the
// world, the player, their way through it, and the folder they are kept
// in, if they are kept. Each is where it is for as long as the scene is.
struct WorldState {
    std::unique_ptr<world::Places> places;
    std::unique_ptr<world::Player> player;
    std::unique_ptr<world::Journey> journey;
    std::filesystem::path keep;
};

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

// A site that is placed while the game goes on comes into view over this
// many seconds, so that if it is in sight it does not leap into it.
constexpr float kFadeIn = 2.0F;

// Over open land the world is drawn curving away as the ground of a planet
// this big does, in metres, which is much bigger than the world really is
// round; and things fade into the sky with distance, all but a third of them
// by this far off.
constexpr float kPlanetRadius = 1'000'000.0F;
constexpr float kHaze = 40'000.0F;

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

// Where the player is pushing: x to the right of the view and y away from it,
// each from -1 to 1.
struct Push {
    float x = 0.0F;
    float y = 0.0F;
};

float axis(SDL_Gamepad* pad, SDL_GamepadAxis which) {
    return pad == nullptr ? 0.0F : static_cast<float>(SDL_GetGamepadAxis(pad, which)) / 32767.0F;
}

// A stick's push, with nothing inside the dead zone.
Push stick(SDL_Gamepad* pad, SDL_GamepadAxis x_axis, SDL_GamepadAxis y_axis) {
    const Push push{.x = axis(pad, x_axis), .y = -axis(pad, y_axis)};
    return std::hypot(push.x, push.y) < kStickDeadZone ? Push{} : push;
}

class DungeonStage final : public Stage {
public:
    DungeonStage(render::Renderer& renderer, world::Dungeon dungeon, bool bot, bool steady,
                 std::optional<WorldState> world = std::nullopt)
        : renderer_(renderer), steady_(steady), dungeon_(std::move(dungeon)),
          world_(std::move(world)),
          focus_(world::moved(dungeon_.start, {0.0F, kFocusHeight, 0.0F})),
          capsule_(
              renderer.add_mesh(render::capsule(sim::kCharacterRadius, sim::kCharacterHalfHeight))),
          cube_(renderer.add_mesh(render::cube())), sphere_(renderer.add_mesh(render::sphere())),
          meshes_(add_meshes(renderer, dungeon_)) {
        show_new_sites(false);
        partition_ = new_partition(dungeon_.start);
        if (world_) {
            const world::Player& player = *world_->player;
            partition_->carry(player.keys, player.doors);
        }
        const std::vector<world::Position>& circuit =
            world_ ? world_->journey->circuit() : dungeon_.circuit;
        if (bot && !circuit.empty()) {
            walker_.emplace(circuit);
        }
        // What was placed as the world was opened is kept at once.
        keep_world();

        camera_.behind(partition_->character().facing);
        cut_camera();
        flying_camera_.distance = 19.0F;
        if (dungeon_.land) {
            // Out to where the whole of the land that is drawn can be seen.
            flying_camera_.farthest = reach_of(*dungeon_.land);
        }
    }

    ~DungeonStage() override {
        try {
            keep_world();
        } catch (const std::exception& error) {
            std::fprintf(stderr, "ersatsz: could not keep the world: %s\n", error.what());
        }
        if (pad_ != nullptr) {
            SDL_CloseGamepad(pad_);
        }
    }
    DungeonStage(const DungeonStage&) = delete;
    DungeonStage& operator=(const DungeonStage&) = delete;

    void handle(const SDL_Event& event) override {
        if (flying_) {
            flying_camera_.handle(event);
        } else {
            camera_.handle(event);
        }
        const bool key =
            event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F && !event.key.repeat;
        const bool button = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                            event.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH;
        if ((key || button) && !walker_) {
            if (flying_) {
                put_down();
            } else {
                take_off();
            }
        }
        const bool away_key =
            event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_R && !event.key.repeat;
        const bool away_button = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                                 event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK;
        if ((away_key || away_button) && !walker_) {
            go_back();
        }
        if (event.type == SDL_EVENT_GAMEPAD_ADDED && pad_ == nullptr) {
            pad_ = SDL_OpenGamepad(event.gdevice.which);
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED && pad_ != nullptr &&
                   SDL_GetGamepadID(pad_) == event.gdevice.which) {
            SDL_CloseGamepad(pad_);
            pad_ = nullptr;
        }
    }

    void tick() override {
        fade_in();
        const Push look = stick(pad_, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
        if (flying_) {
            flying_camera_.push(look.x, look.y, sim::kTickSeconds);
            fly();
        } else {
            camera_.push(look.x, look.y, sim::kTickSeconds);
            const world::Position feet_before = partition_->character().feet;
            partition_->step(walker_ ? walker_->input(*partition_) : player_input());
            const bool crossed = partition_->portals() != portals_;
            if (crossed) {
                portals_ = partition_->portals();
                came_through_portal();
            }
            follow_player();
            place_what_was_found();

            if (crossed) {
                went_through(feet_before);
            } else {
                follow_character();
            }
        }

        // Which place the camera is looking into now: the one that the point
        // it looks at is in. Nothing about the picture depends on where the
        // character is, only on the camera. When that point passes through a
        // doorway, the picture changes to that of the next place at once.
        // While the camera is left behind a doorway the character has gone
        // through, the point it looks at stands for the character seen
        // through the doorway, and may be past the doorway, in the wall
        // round it or out in the open: the camera is still looking into the
        // place it was in.
        if (!behind_) {
            here_ = place_of(focus_);
        }

        // The land that is drawn follows the point the camera looks at.
        follow_land(renderer_, dungeon_, meshes_, world::cell_of(focus_), steady_);
    }

    [[nodiscard]] render::Scene scene() const override {
        // Everything drawn is measured from the lowest corner of the sector
        // the camera is looking at, which keeps the numbers small enough for
        // the graphics card's floats wherever in the world that is.
        const world::Position view = world::position_of(world::first_cell(focus_.sector));

        render::Scene scene;
        if (flying_) {
            OrbitCamera camera = flying_camera_;
            camera.target = to_render(focus_.offset);
            scene.camera = camera.camera();
        } else {
            const FollowCamera::Shot shot = camera_.shot();
            scene.camera.position = to_render(world::from_to(view, shot.eye));
            scene.camera.target = to_render(world::from_to(view, shot.aim));
            scene.camera.fov_y_radians += shot.wider;
        }
        scene.background = kSky;
        if (dungeon_.land) {
            scene.curve_radius = kPlanetRadius;
            scene.haze = kHaze;
            // The camera sees as far as from one side of the land to the
            // other.
            scene.camera.far = std::max(scene.camera.far, 3.0F * reach_of(*dungeon_.land));
        }

        // What the picture is, client/dungeon_view.h says.
        const world::Position eye = world::moved(
            view, {scene.camera.position.x, scene.camera.position.y, scene.camera.position.z});
        // The character is what the camera is there to follow, so no cut
        // takes anything away from it.
        std::vector<render::Instance> character = character_instances(view);
        if (behind_) {
            // The character on this side of the doorway it has gone through,
            // while it is in the doorway, of which only what has not gone
            // through yet shows: the doorway hides the rest.
            const sim::CharacterView real = partition_->character();
            const world::Position feet = world::back_through(*behind_, real.feet);
            if (in_doorway(*behind_, world::moved(feet, kMiddle))) {
                std::ranges::move(
                    body_instances(view, feet,
                                   world::quarter_turned(real.facing, back_turn(*behind_))),
                    std::back_inserter(character));
            }
        }
        scene.view =
            view_into(dungeon_, meshes_, here_, eye, focus_, view, lock_instances(view), character);
        scene.view.doorways = portal_instances(view);
        const world::Position target = world::moved(
            view, {scene.camera.target.x, scene.camera.target.y, scene.camera.target.z});
        if (const std::optional<world::Portal> portal = looked_through(eye, target)) {
            scene.through = seen_through(*portal, scene.camera, eye, target);
        }
        scene.wires = wires_;
        return scene;
    }

    // The doorway that what is seen through it is drawn for: the nearest
    // that is in sight of the camera at `eye`, looking at `target`, and near
    // enough; or none.
    [[nodiscard]] std::optional<world::Portal> looked_through(const world::Position& eye,
                                                              const world::Position& target) const {
        const render::Vec3 ahead = render::normalize(to_render(world::from_to(eye, target)));
        std::optional<world::Portal> nearest;
        float nearest_away = kSeenThroughFrom;
        for (const world::Portal* portal : all_portals()) {
            const world::Position middle =
                world::moved(portal->at, {0.0F, world::kPortalHigh * 0.5F, 0.0F});
            const render::Vec3 to_middle = to_render(world::from_to(eye, middle));
            const float away = std::sqrt(render::dot(to_middle, to_middle));
            if (away >= nearest_away) {
                continue;
            }
            // In sight if some of it is within the widest the camera sees,
            // from its middle, or the camera is right by it.
            const float off = std::acos(std::clamp(
                render::dot(ahead, to_middle * (1.0F / std::max(away, 1.0e-3F))), -1.0F, 1.0F));
            if (away > kDoorwayReach && off > kWidestSeen + std::atan(kDoorwayReach / away)) {
                continue;
            }
            nearest = *portal;
            nearest_away = away;
        }
        return nearest;
    }

    // What is seen through the doorway of `portal`, by `camera`, at `eye`
    // looking at `target`: the world beyond where the portal goes, from the
    // camera carried through the portal.
    [[nodiscard]] render::Through seen_through(const world::Portal& portal,
                                               const render::Camera& camera,
                                               const world::Position& eye,
                                               const world::Position& target) const {
        const world::Position far_eye = world::through(portal, eye);
        const world::Position far_target = world::through(portal, target);
        const world::Position view = world::position_of(world::first_cell(far_target.sector));

        render::Through through{.camera = camera, .view = {}};
        through.camera.position = to_render(world::from_to(view, far_eye));
        through.camera.target = to_render(world::from_to(view, far_target));
        // The doorway is a plane. What is between the camera and there is on
        // this side of the doorway, not seen through it.
        world::Vec3 across = world::quarter_turned({1.0F, 0.0F, 0.0F}, portal.facing);
        if (render::dot(to_render(across), to_render(world::from_to(portal.at, eye))) > 0.0F) {
            across = across * -1.0F;
        }
        const render::Vec3 toward = to_render(world::quarter_turned(across, portal.turn));
        // From the doorway's near face, which is where what is on this side
        // stops showing: so that nothing in the doorway shows on neither.
        const render::Cut::Plane plane{
            .toward = toward,
            .from = render::dot(toward, to_render(world::from_to(view, portal.to))) -
                    (kDoorwayThick * 0.5F),
        };

        std::vector<render::Instance> things = lock_instances(view);
        std::ranges::move(character_instances(view), std::back_inserter(things));
        // A character in the doorway, its middle not yet through, is already
        // coming out of the far side: what has gone through of it shows
        // there, the rest cut away with what is on this side.
        const sim::CharacterView real = partition_->character();
        if (!behind_ && !flying_ && in_doorway(portal, world::moved(real.feet, kMiddle))) {
            std::ranges::move(body_instances(view, world::through(portal, real.feet),
                                             world::quarter_turned(real.facing, portal.turn)),
                              std::back_inserter(things));
        }
        through.view = view_beyond(meshes_, plane, far_target, view, things);
        through.view.doorways = portal_instances(view);
        return through;
    }

    [[nodiscard]] std::string status() const override {
        const world::Position feet = feet_now();
        // Where that is from the middle of the world, as --start takes it.
        const world::Cell cell = world::cell_of(feet);
        const double cells_per_kilometre = 1000.0 * world::kCellsPerMetre;
        std::array<char, 192> text{};
        std::snprintf(
            text.data(), text.size(),
            "sector (%d, %d, %d) + (%.1f, %.1f, %.1f); %.3f km east, %.3f km south%s%s",
            feet.sector.x, feet.sector.y, feet.sector.z, static_cast<double>(feet.offset.x),
            static_cast<double>(feet.offset.y), static_cast<double>(feet.offset.z),
            cell.x / cells_per_kilometre, cell.z / cells_per_kilometre, flying_ ? "; flying" : "",
            !world_ && partition_ && partition_->portals() > 0 ? "; out by the way out: done" : "");
        std::string status = text.data();
        if (world_) {
            const world::Player& player = *world_->player;
            const std::optional<std::uint32_t> next = world_->journey->going_to();
            status += next ? "; going to site " + std::to_string(*next) + ", " +
                                 std::to_string(player.done) + " done"
                           : "; nowhere to go";
            if (partition_) {
                status += "; keys held: " + std::to_string(partition_->keys().size());
            }
        } else if (partition_ && !dungeon_.locks.empty()) {
            status += "; keys held: " + std::to_string(partition_->keys().size()) + " of " +
                      std::to_string(dungeon_.locks.size());
        }
        return status;
    }

    void show_wires(bool shown) override {
        wires_ = shown;
    }

    void look(float yaw, float pitch, float distance) override {
        camera_.look(yaw, pitch, distance);
        cut_camera();
    }

    // Keeps the land of the map that the stage's land is made from.
    void keep(std::shared_ptr<const world::MapLand> map) {
        map_ = std::move(map);
    }

private:
    // The ground of a land is made where the character is, chunk by chunk:
    // blocks of the made-up land, and of the land of a map the surface that
    // is drawn of it.
    [[nodiscard]] sim::Ground ground() const {
        if (!dungeon_.land || dungeon_.land->levels < 2) {
            return {};
        }
        return land_ground_of(*dungeon_.land);
    }

    // How far a land that is drawn reaches from its centre, in metres.
    [[nodiscard]] static float reach_of(const world::Land& land) {
        return static_cast<float>(land.reach) * world::kCellSize *
               static_cast<float>(1U << static_cast<unsigned>(land.levels - 1));
    }

    // The place a point is in. A point in the side that two places share is
    // in both, and counts as in the one looked into already. So does a point
    // that is in no place at all, inside something solid, where the point the
    // camera looks at can be for a moment.
    [[nodiscard]] Place place_of(const world::Position& point) const {
        if (here_ && world::inside(dungeon_.spaces[*here_], point)) {
            return here_;
        }
        for (std::size_t i = 0; i < dungeon_.spaces.size(); ++i) {
            if (world::inside(dungeon_.spaces[i], point)) {
                return i;
            }
        }
        return world::inside(dungeon_.sky, point) ? Place() : here_;
    }

    // Where the character's feet are: where the world has them, or flying,
    // under the point the camera looks at.
    [[nodiscard]] world::Position feet_now() const {
        return flying_ ? world::moved(focus_, {0.0F, -kFocusHeight, 0.0F})
                       : partition_->character().feet;
    }

    // Flying. The character leaves the world for as long as it flies: the
    // world does not tick, and what moves is the point the camera looks at,
    // with the character drawn under it. Nothing stops it. It is a way of
    // getting about and of looking at things, not part of the game, and is
    // not in what the world keeps of what happened.
    void fly() {
        const bool* keys = SDL_GetKeyboardState(nullptr);
        const auto held = [&](SDL_Scancode key, SDL_GamepadButton button) {
            return keys[key] || (pad_ != nullptr && SDL_GetGamepadButton(pad_, button)) ? 1.0F
                                                                                        : 0.0F;
        };
        const float up = held(SDL_SCANCODE_SPACE, SDL_GAMEPAD_BUTTON_SOUTH) -
                         held(SDL_SCANCODE_C, SDL_GAMEPAD_BUTTON_EAST);
        const bool hurry = keys[SDL_SCANCODE_LSHIFT] || keys[SDL_SCANCODE_RSHIFT] ||
                           axis(pad_, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 0.5F;
        const float speed =
            std::max(flying_camera_.distance, kFlySlowest) * (hurry ? kFlyHurry : 1.0F);
        const world::Vec3 along = heading(pushed());
        focus_ = world::moved(focus_,
                              (along + world::Vec3(0.0F, up, 0.0F)) * (speed * sim::kTickSeconds));
        const float length = std::hypot(along.x, along.z);
        if (length > 0.01F) {
            flying_facing_ = along * (1.0F / length);
        }
    }

    // Takes the character back to where it started, stood on the ground: a
    // new start for the world, as putting down is.
    void go_back() {
        if (flying_) {
            flying_ = false;
            camera_.round_to(flying_camera_.yaw);
        }
        start_again(world_ ? world_->player->start : dungeon_.start);
    }

    // Takes the character off the ground to fly, the camera looking the way
    // it looked.
    void take_off() {
        flying_ = true;
        steering_ = {};
        flying_facing_ = partition_->character().facing;
        focus_ = world::moved(partition_->character().feet, {0.0F, kFocusHeight, 0.0F});
        flying_camera_.yaw = camera_.yaw();
        flying_camera_.pitch = std::clamp(camera_.pitch(), 0.05F, 1.5F);
    }

    // Puts the character down where it has flown to: a new start for the
    // world, there. In the ground, it is put on top of the ground. In a
    // dungeon, somewhere that is neither a room nor the open air is no
    // place to be, and the character goes back to where it left the ground.
    void put_down() {
        world::Position feet = feet_now();
        flying_ = false;
        camera_.round_to(flying_camera_.yaw);
        if (!dungeon_.land) {
            if (!world::inside(dungeon_.sky, feet) &&
                std::ranges::none_of(dungeon_.spaces, [&](const world::Space& space) {
                    return world::inside(space, feet);
                })) {
                cut_camera();
                return;
            }
        } else if (const world::Cell cell = world::cell_of(feet);
                   world::in_ground(*dungeon_.land, cell, feet) &&
                   std::ranges::none_of(dungeon_.spaces, [&](const world::Space& space) {
                       return world::inside(space, feet);
                   })) {
            // Straight up to the top of the ground there, and half a metre
            // over.
            const float top = static_cast<float>(world::land_top(*dungeon_.land, feet)) /
                              static_cast<float>(world::kStepsPerMetre);
            const float height = world::from_to(world::position_of({cell.x, 0, cell.z}), feet).y;
            feet = world::moved(feet, {0.0F, top + 0.5F - height, 0.0F});
        }
        start_again(feet);
    }

    // A partition with the character at `feet`.
    [[nodiscard]] std::unique_ptr<sim::Partition> new_partition(const world::Position& feet) const {
        return std::make_unique<sim::Partition>(
            dungeon_.pieces, feet, ground(), dungeon_.portals, dungeon_.locks,
            world_ ? placed_near(*world_->places) : sim::Nearby());
    }

    // Puts the character down at `feet` in a new partition: in the world
    // scene, holding the keys it held, with the doors it opened open. The
    // partition it was in goes first: there is one at a time.
    void start_again(const world::Position& feet) {
        std::vector<std::uint64_t> keys = partition_->keys();
        std::vector<std::uint64_t> doors = partition_->doors();
        partition_.reset();
        partition_ = new_partition(feet);
        portals_ = 0;
        if (world_) {
            partition_->carry(std::move(keys), std::move(doors));
        }
        cut_camera();
    }

    // What the camera follows: the character.
    [[nodiscard]] FollowCamera::Subject subject() const {
        sim::CharacterView character = partition_->character();
        std::optional<FollowCamera::Doorway> doorway;
        if (behind_) {
            // Carried back through the portal it has gone through, to the
            // camera's side.
            const std::uint8_t back = back_turn(*behind_);
            character.feet = world::back_through(*behind_, character.feet);
            character.velocity = world::quarter_turned(character.velocity, back);
            character.facing = world::quarter_turned(character.facing, back);
            character.ground_up = world::quarter_turned(character.ground_up, back);
            doorway = FollowCamera::Doorway{.foot = behind_->at, .way = behind_way_};
        } else if (const world::Portal* portal = heading_into(character)) {
            doorway = FollowCamera::Doorway{
                .foot = portal->at,
                .way = way_through(*portal, character.feet),
            };
        }
        return {
            .feet = character.feet,
            .velocity = character.velocity,
            .facing = character.facing,
            .ground_up = character.on_ground ? std::optional(character.ground_up) : std::nullopt,
            // Outdoors where the camera looks into no room.
            .outdoors = !here_,
            .doorway = doorway,
        };
    }

    // The portal whose doorway the character is heading into, going as it
    // is going, if any.
    [[nodiscard]] const world::Portal* heading_into(const sim::CharacterView& character) const {
        const world::Position middle = world::moved(character.feet, kMiddle);
        const world::Position later = world::moved(
            middle, world::Vec3(character.velocity.x, 0.0F, character.velocity.z) * kHeadingInto);
        for (const world::Portal* portal : all_portals()) {
            if (world::goes_through(*portal, middle, later)) {
                return portal;
            }
        }
        return nullptr;
    }

    // The way through a portal's doorway, across the ground, for what is at
    // `place` on one side of it.
    [[nodiscard]] static world::Vec3 way_through(const world::Portal& portal,
                                                 const world::Position& place) {
        const world::Vec3 way = world::quarter_turned({1.0F, 0.0F, 0.0F}, portal.facing);
        return across(portal, place) < 0.0F ? way : way * -1.0F;
    }

    // Whether the character's middle is in a portal's doorway: near enough
    // its plane for some of the character to be through it.
    [[nodiscard]] static bool in_doorway(const world::Portal& portal,
                                         const world::Position& middle) {
        const world::Vec3 way = world::quarter_turned({1.0F, 0.0F, 0.0F}, portal.facing);
        const float reach = sim::kCharacterRadius + 0.1F;
        return std::abs(across(portal, middle)) < reach &&
               world::goes_through(portal, world::moved(middle, way * -reach),
                                   world::moved(middle, way * reach));
    }

    // The camera following the character for a tick. Left behind by it at a
    // portal, it is carried over when it goes through the doorway itself; or
    // at once, wherever it is, when it can no longer see the character
    // through the doorway.
    void follow_character() {
        const world::Position eye = camera_.shot().eye;
        const FollowCamera::Subject followed = subject();
        camera_.step(followed, sim::kTickSeconds);
        if (behind_) {
            const world::Position now = camera_.shot().eye;
            const bool gone =
                world::goes_through(*behind_, eye, now) ||
                !world::goes_through(*behind_, now, world::moved(followed.feet, kMiddle));
            if (gone) {
                camera_.carry(*behind_);
                behind_.reset();
            }
        }
        focus_ = camera_.shot().aim;
    }

    // The character has gone through a portal, from `before`: the camera
    // stays on its side of the doorway, following it, until it goes through
    // too. If it cannot be told which portal that was, or the camera was
    // still behind at another, the camera goes over at once.
    void went_through(const world::Position& before) {
        const world::Position feet = partition_->character().feet;
        const world::Portal* gone = nullptr;
        for (const world::Portal* portal : all_portals()) {
            if (world::goes_through(*portal, world::moved(before, kMiddle),
                                    world::moved(world::back_through(*portal, feet), kMiddle))) {
                gone = portal;
                break;
            }
        }
        if (gone == nullptr || behind_) {
            cut_camera();
            return;
        }
        behind_ = *gone;
        behind_way_ = way_through(*gone, world::moved(before, kMiddle));
        follow_character();
    }

    // Puts the camera at once where it would settle round the character, and
    // looks at what it looks at. Whether it is outdoors depends on where it
    // looks, so it is put once to find that out, and again framed for it.
    void cut_camera() {
        behind_.reset();
        camera_.cut(subject());
        focus_ = camera_.shot().aim;
        here_ = place_of(focus_);
        camera_.cut(subject());
        focus_ = camera_.shot().aim;
    }

    // In the world scene: when a portal has put the character somewhere,
    // and that is the way out of the site it was going to, the world is
    // kept.
    void came_through_portal() {
        if (!world_ || !world_->journey->came_out(partition_->character().feet)) {
            return;
        }
        look_for_next();
        keep_world();
    }

    // In the world scene: a second at a time, where the character is goes
    // on the player's trail; and when it goes into the dungeon it was to go
    // into, the next site is looked for, aside while the game goes on, and
    // the world is kept.
    void follow_player() {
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
            keep_world();
        }
    }

    // Looks for the next site of the player's way, if one is wanted and is
    // not being looked for already.
    void look_for_next() {
        if (!world_ || searching_.valid()) {
            return;
        }
        if (std::optional<world::Journey::Search> search =
                world_->journey->wanted(partition_->character().feet)) {
            searching_ = std::async(std::launch::async,
                                    [search = std::move(*search)] { return search.look(); });
        }
    }

    // Once a site that was being looked for has been found, places it, and
    // keeps the world; and looks for the one after, if that is wanted.
    void place_what_was_found() {
        if (!world_ || !searching_.valid() ||
            searching_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) {
            return;
        }
        if (const std::optional<std::uint32_t> placed = world_->journey->place(searching_.get())) {
            std::printf("ersatsz: site %u placed, where it would be noticed for %.0f s\n", *placed,
                        static_cast<double>(world_->journey->noticed()));
        } else {
            std::printf("ersatsz: no site could be placed next\n");
        }
        show_new_sites(true);
        keep_world();
        look_for_next();
    }

    // Puts the sites that have been placed and are not in the level yet
    // into it, to be drawn and to be looked into: the land's surface is
    // taken away over their cuttings. They come into view over kFadeIn if
    // they `fade`, or at once.
    void show_new_sites(bool fade) {
        if (!world_) {
            return;
        }
        const std::size_t first = meshes_.pieces.size();
        const std::deque<world::PlacedSite>& sites = world_->places->sites();
        for (; shown_ < sites.size(); ++shown_) {
            const world::PlacedSite& site = sites.at(shown_);
            if (dungeon_.land) {
                dungeon_.land->holes.push_back(site.hole);
            }
            world::add_spaces(dungeon_, site.dungeon);
            add_site_meshes(renderer_, dungeon_, meshes_, site.dungeon, site.hole);
        }
        for (std::size_t piece = first; fade && piece < meshes_.pieces.size(); ++piece) {
            meshes_.pieces.at(piece).shown = 0.0F;
            appearing_.push_back({.piece = piece, .along = 0.0F});
        }
        // The spaces may have moved among themselves.
        here_ = std::nullopt;
        here_ = place_of(focus_);
    }

    // Brings what is coming into view a tick further into it.
    void fade_in() {
        for (Appearing& appearing : appearing_) {
            appearing.along = ease::toward(appearing.along, 1.0F, sim::kTickSeconds / kFadeIn);
            meshes_.pieces.at(appearing.piece).shown = ease::slow_ends(appearing.along);
        }
        std::erase_if(appearing_,
                      [](const Appearing& appearing) { return appearing.along >= 1.0F; });
    }

    // In the world scene, keeps what has been placed and the player, if
    // they are kept.
    void keep_world() {
        if (!world_ || world_->keep.empty() || !partition_) {
            return;
        }
        world::Player& player = *world_->player;
        player.feet = feet_now();
        player.keys = partition_->keys();
        player.doors = partition_->doors();
        if (!write_file(world_->keep, kPlacesFile, world_->places->written()) ||
            !write_file(world_->keep, player_file(player.number), world::written(player))) {
            std::fprintf(stderr, "ersatsz: could not keep the world in %s\n",
                         world_->keep.string().c_str());
        }
    }

    // The doors that are shut and the keys that lie where they were put: a
    // slab for a door and a small block for a key, off the floor, each lock
    // in a colour of its own so that a key can be told for its door.
    [[nodiscard]] std::vector<render::Instance> lock_instances(const world::Position& view) const {
        std::vector<render::Instance> instances;
        if (!partition_) {
            return instances;
        }
        std::vector<const world::Lock*> locks;
        locks.reserve(dungeon_.locks.size());
        for (const world::Lock& lock : dungeon_.locks) {
            locks.push_back(&lock);
        }
        if (world_) {
            for (const world::PlacedSite& site : world_->places->sites()) {
                for (const world::Lock& lock : site.dungeon.locks) {
                    locks.push_back(&lock);
                }
            }
        }
        for (const world::Lock* each : locks) {
            const world::Lock& made = *each;
            // Coloured by which of its dungeon's locks it is.
            const render::Color color = kLockColours.at((made.id & 0xffffU) % kLockColours.size());
            if (!partition_->opened(made.id)) {
                const world::Vec3 half = world::to_metres(made.door.size) * 0.5F;
                const world::Position middle =
                    world::moved(world::position_of(made.door.low), half);
                instances.push_back({
                    .mesh = cube_,
                    .transform = render::transform(to_render(world::from_to(view, middle)), {},
                                                   to_render(half)),
                    .color = color,
                    .far_form = {},
                });
            }
            if (!partition_->holds(made.id)) {
                const world::Position middle = world::moved(made.key, {0.0F, kKeyHeight, 0.0F});
                instances.push_back({
                    .mesh = cube_,
                    .transform = render::transform(to_render(world::from_to(view, middle)), {},
                                                   render::Vec3(kKeySize, kKeySize, kKeySize)),
                    .color = color,
                    .far_form = {},
                });
            }
        }
        return instances;
    }

    // The doorways of the portals: each a panel standing upright, facing the
    // way it faces.
    [[nodiscard]] std::vector<render::Instance>
    portal_instances(const world::Position& view) const {
        const std::vector<const world::Portal*> portals = all_portals();
        std::vector<render::Instance> instances;
        instances.reserve(portals.size());
        const render::Vec3 half(kDoorwayThick * 0.5F, world::kPortalHigh * 0.5F,
                                world::kPortalWide * 0.5F);
        for (const world::Portal* portal : portals) {
            // Turned about the upright so that its thin side, along east to
            // begin with, faces the way it faces.
            const float turn =
                static_cast<float>(portal->facing) * -0.5F * std::numbers::pi_v<float>;
            const world::Position middle =
                world::moved(portal->at, {0.0F, world::kPortalHigh * 0.5F, 0.0F});
            instances.push_back({
                .mesh = cube_,
                .transform = render::transform(
                    to_render(world::from_to(view, middle)),
                    render::Quat(0.0F, std::sin(turn * 0.5F), 0.0F, std::cos(turn * 0.5F)), half),
                .color = {},
                .far_form = {},
            });
        }
        return instances;
    }

    // Every portal: the dungeon's own, and those of the sites placed in the
    // world.
    [[nodiscard]] std::vector<const world::Portal*> all_portals() const {
        std::vector<const world::Portal*> portals;
        portals.reserve(dungeon_.portals.size());
        for (const world::Portal& portal : dungeon_.portals) {
            portals.push_back(&portal);
        }
        if (world_) {
            for (const world::PlacedSite& site : world_->places->sites()) {
                for (const world::Portal& portal : site.dungeon.portals) {
                    portals.push_back(&portal);
                }
            }
        }
        return portals;
    }

    // The character's body with its feet at `feet`, facing `facing`: a
    // capsule, and a nose to show which way it faces. `view` is where the
    // scene is measured from.
    [[nodiscard]] std::vector<render::Instance> body_instances(const world::Position& view,
                                                               const world::Position& feet,
                                                               world::Vec3 facing) const {
        const render::Vec3 at = to_render(world::from_to(view, feet));
        const render::Vec3 whole(1.0F, 1.0F, 1.0F);
        const render::Vec3 middle = at + to_render(kMiddle);
        const render::Vec3 nose = at + (to_render(facing) * 0.36F) + render::Vec3(0.0F, 1.2F, 0.0F);
        // The nose is turned the way the character faces, as well as put on
        // that side of it: a turn about the upright that takes east to the
        // facing, from the half of the angle between them.
        const float half_cos = std::sqrt(std::max(0.0F, (1.0F + facing.x) * 0.5F));
        const float half_sin = std::sqrt(std::max(0.0F, (1.0F - facing.x) * 0.5F));
        const render::Quat turned(0.0F, facing.z > 0.0F ? -half_sin : half_sin, 0.0F, half_cos);
        return {
            {
                .mesh = capsule_,
                .transform = render::transform(middle, {}, whole),
                .color = kCharacter,
                .far_form = {},
            },
            {
                .mesh = cube_,
                .transform = render::transform(nose, turned, whole * 0.11F),
                .color = kNose,
                .far_form = {},
            },
        };
    }

    // The character: its body, and a shadow straight below to show where a
    // jump will come down. `view` is where the scene is measured from.
    [[nodiscard]] std::vector<render::Instance>
    character_instances(const world::Position& view) const {
        sim::CharacterView character = partition_->character();
        if (flying_) {
            character.feet = feet_now();
            character.facing = flying_facing_;
        }
        const render::Vec3 feet = to_render(world::from_to(view, character.feet));
        std::vector<render::Instance> instances =
            body_instances(view, character.feet, character.facing);
        // Flying, there is no world under the character to cast it on.
        constexpr float kFrom = 0.3F;
        const world::Position knee = world::moved(character.feet, {0.0F, kFrom, 0.0F});
        if (const std::optional<float> drop =
                flying_ ? std::nullopt : partition_->ground_below(knee, 24.0F)) {
            instances.push_back({
                .mesh = sphere_,
                .transform =
                    render::transform({feet.x, feet.y + kFrom - *drop + 0.03F, feet.z}, {},
                                      {sim::kCharacterRadius, 0.012F, sim::kCharacterRadius}),
                .color = kShadow,
                .far_form = {},
            });
        }
        return instances;
    }

    // Which way the keyboard and the gamepad's left stick push, and no
    // harder than all the way.
    [[nodiscard]] Push pushed() const {
        const bool* keys = SDL_GetKeyboardState(nullptr);
        const auto down = [keys](SDL_Scancode a, SDL_Scancode b) {
            return keys[a] || keys[b] ? 1.0F : 0.0F;
        };
        Push push = stick(pad_, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
        push.x +=
            down(SDL_SCANCODE_D, SDL_SCANCODE_RIGHT) - down(SDL_SCANCODE_A, SDL_SCANCODE_LEFT);
        push.y += down(SDL_SCANCODE_W, SDL_SCANCODE_UP) - down(SDL_SCANCODE_S, SDL_SCANCODE_DOWN);
        const float length = std::hypot(push.x, push.y);
        if (length > 1.0F) {
            push.x /= length;
            push.y /= length;
        }
        return push;
    }

    // A push turned to the way the camera faces: away from the camera,
    // along the ground, and to its right. Walking, it keeps its way across
    // the ground while the camera turns by itself.
    [[nodiscard]] world::Vec3 heading(Push push) {
        if (!flying_) {
            const world::Vec3 way =
                steering_.heading(push.x, push.y, camera_.yaw(), camera_.turned());
            // The camera left behind at a portal looks the way it did on this
            // side; the character goes that way turned as the portal turns.
            return behind_ ? world::quarter_turned(way, behind_->turn) : way;
        }
        const float yaw = flying_camera_.yaw;
        const world::Vec3 away(-std::sin(yaw), 0.0F, -std::cos(yaw));
        const world::Vec3 right(std::cos(yaw), 0.0F, -std::sin(yaw));
        return (right * push.x) + (away * push.y);
    }

    // What the keyboard and the gamepad ask of the character.
    [[nodiscard]] sim::Input player_input() {
        const bool* keys = SDL_GetKeyboardState(nullptr);
        const world::Vec3 move = heading(pushed());

        sim::Input input;
        input.move_x = static_cast<std::int8_t>(std::lround(move.x * 127.0F));
        input.move_z = static_cast<std::int8_t>(std::lround(move.z * 127.0F));
        const bool jump = keys[SDL_SCANCODE_SPACE] ||
                          (pad_ != nullptr && SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_SOUTH));
        input.buttons = jump ? sim::kJump : 0;
        return input;
    }

    render::Renderer& renderer_;
    // Whether what is drawn keeps exactly in step with what happens.
    bool steady_;
    // The land of the map that the stage's land is made from, if it is made
    // from one. It comes before everything that uses it, so that it is the
    // last of them to go: ground may still be being made from it on another
    // thread when the stage is done with.
    std::shared_ptr<const world::MapLand> map_;
    world::Dungeon dungeon_;
    // In the world scene, what there is beside the level, and how many of
    // the sites that have been placed are in the level.
    std::optional<WorldState> world_;
    std::size_t shown_ = 0;
    // The meshes of pieces coming into view, and how far along they are,
    // from 0 to 1.
    struct Appearing {
        std::size_t piece = 0;
        float along = 0.0F;
    };
    std::vector<Appearing> appearing_;
    // The next site of the player's way, while it is being looked for.
    std::future<std::optional<world::SiteAndWay>> searching_;
    physics::Runtime runtime_;
    // The world the character is in. It is made again, somewhere else, when
    // the character is put down from flying.
    std::unique_ptr<sim::Partition> partition_;
    std::optional<bot::Walker> walker_;
    // How many times the character had gone through a portal at the last
    // tick, and how many ticks it has been followed for.
    std::uint32_t portals_ = 0;
    std::uint64_t ticks_ = 0;
    // Whether the edges of the world's triangles are drawn over it.
    bool wires_ = false;
    // Whether the character is flying, and which way it faces as it does.
    bool flying_ = false;
    world::Vec3 flying_facing_{1.0F, 0.0F, 0.0F};

    // What the camera looks at: walking, where the camera that follows the
    // character aims; flying, what the flying camera circles.
    world::Position focus_;
    FollowCamera camera_;
    Steering steering_;
    // The portal the character has gone through and the camera not yet, and
    // the way it went through.
    std::optional<world::Portal> behind_;
    world::Vec3 behind_way_;
    OrbitCamera flying_camera_;
    SDL_Gamepad* pad_ = nullptr;

    // Which place the camera looks into.
    Place here_;

    render::MeshId capsule_;
    render::MeshId cube_;
    render::MeshId sphere_;
    DungeonMeshes meshes_;
};

} // namespace

std::unique_ptr<Stage> make_dungeon_stage(render::Renderer& renderer, bool bot) {
    return std::make_unique<DungeonStage>(renderer, world::first_dungeon(world::kFirstDungeonBase),
                                          bot, true);
}

std::unique_ptr<Stage> make_made_stage(render::Renderer& renderer, std::uint64_t seed,
                                       world::Cell shape, bool bot) {
    if (shape.x < 2 || shape.y < 5 || shape.z < 1 || shape.y > world::kMostEnvelopeFloors) {
        return nullptr;
    }
    // Where the first dungeon is, for no reason but to be somewhere.
    const world::Cell size(shape.x * world::kColumnCells, shape.y * world::kFloorCells,
                           shape.z * world::kColumnCells);
    const world::Box envelope = {.low = world::kFirstDungeonBase, .size = size};
    return std::make_unique<DungeonStage>(renderer, world::made_dungeon(seed, envelope).dungeon,
                                          bot, true);
}

std::unique_ptr<Stage> make_land_stage(render::Renderer& renderer, int block, int levels,
                                       bool steady) {
    // Three kilometres east of home and one south, for no reason but to be
    // somewhere.
    return std::make_unique<DungeonStage>(renderer,
                                          world::trial_land(world::Cell(6000, 0, 2000),
                                                            levels == 1 ? 192 : kLandReach, block,
                                                            levels),
                                          false, steady);
}

namespace {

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

// The world as it is kept, with a player in it, and the level they are in.
struct Opened {
    WorldState state;
    world::Dungeon level;
};

// Reads what has been placed in the world and a player from where they are
// kept, or begins them anew: a new player comes in at the start asked for,
// or if none was, as new_start says. Then places the player's way ahead of
// them. A new player whose way cannot be placed from where they came in,
// when nobody said where that was to be, is tried somewhere else. Nothing,
// and says why, if what is kept cannot be read.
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

std::optional<Opened> open_world(const world::MapLand& map, const WorldSetup& setup) {
    WorldState state;
    state.places = std::make_unique<world::Places>();
    if (setup.keep) {
        state.keep = *setup.keep;
        if (!read_places(state)) {
            return std::nullopt;
        }
    }
    std::optional<world::Player> kept;
    if (setup.keep) {
        if (const std::optional<std::string> text =
                read_file(state.keep / player_file(setup.player))) {
            kept = world::read_player(*text);
            if (!kept || std::ranges::any_of(kept->sites, [&](std::uint32_t site) {
                    return site == 0 || site > state.places->sites().size();
                })) {
                std::fprintf(stderr, "ersatsz: player %llu, in %s, cannot be read\n",
                             static_cast<unsigned long long>(setup.player),
                             state.keep.string().c_str());
                return std::nullopt;
            }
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

} // namespace

// How high the land is when it is made level, in metres above the sea.
constexpr std::int16_t kLevelLand = 100;

std::unique_ptr<Stage> make_world_stage(render::Renderer& renderer, const WorldSetup& setup) {
    std::optional<world::Map> read = world::load_map(setup.map.c_str());
    if (!read || !world::makes_land(*read)) {
        return nullptr;
    }
    if (setup.level) {
        read = world::flattened(std::move(*read), kLevelLand);
    }
    // The stage's land points into the land of the map, so that is kept for
    // as long as the stage is.
    auto map = std::make_shared<const world::MapLand>(std::move(*read));
    std::optional<Opened> opened = open_world(*map, setup);
    if (!opened) {
        return nullptr;
    }
    auto stage = std::make_unique<DungeonStage>(renderer, std::move(opened->level), setup.bot,
                                                setup.steady, std::move(opened->state));
    stage->keep(std::move(map));
    return stage;
}

bool check_world_land(const char* map_path, std::optional<world::Cell> start, int block,
                      int levels) {
    std::optional<world::Map> read = world::load_map(map_path);
    if (!read || !world::makes_land(*read)) {
        return false;
    }
    const world::MapLand map(std::move(*read));
    const WorldSetup setup{
        .map = map_path,
        .level = false,
        .block = block,
        .levels = levels,
        .steady = true,
        .player = 1,
        .start = start,
        .keep = std::nullopt,
        .bot = false,
    };
    std::optional<Opened> opened = open_world(map, setup);
    if (!opened || !opened->level.land) {
        return false;
    }
    world::Dungeon& level = opened->level;
    for (const world::PlacedSite& site : opened->state.places->sites()) {
        level.land->holes.push_back(site.hole);
    }
    if (!check_land_surface(*level.land)) {
        return false;
    }
    // A character at the start, left alone for two seconds.
    const physics::Runtime runtime;
    sim::Partition partition(level.pieces, level.start, land_ground_of(*level.land));
    for (int tick = 0; tick < 120; ++tick) {
        partition.step({});
    }
    const world::Position feet = partition.character().feet;
    const world::Cell cell = world::cell_of(feet);
    const float top = static_cast<float>(world::land_top(*level.land, feet)) /
                      static_cast<float>(world::kStepsPerMetre);
    const float height = world::from_to(world::position_of({cell.x, 0, cell.z}), feet).y;
    // On steep ground its feet are over the ground and not on it: it is the
    // round of its bottom that touches, uphill of its middle, and it may be
    // sliding. So it is held if it has not fallen through and its feet are
    // no more than its bottom's roundness allows above the ground below
    // them, on a slope of anything up to seventy degrees.
    const bool stands = partition.falls() == 0 && height - top > -0.1F && height - top < 0.7F;
    std::printf("ersatsz: a character at the start %s, %.2f m above the top of the ground%s\n",
                stands ? "is held up by the ground" : "is not held up by the ground",
                static_cast<double>(height - top),
                partition.character().on_ground ? "" : ", not at rest");
    return stands;
}

} // namespace client
