#include "bot/walker.h"
#include "client/camera.h"
#include "client/dungeon_view.h"
#include "client/land_check.h"
#include "client/piece_mesh.h"
#include "client/stage.h"
#include "physics/runtime.h"
#include "render/shapes.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/made_dungeon.h"
#include "world/map.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/site.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <random>
#include <string>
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

// How fast the right stick turns the camera, in radians a second.
constexpr float kStickTurn = 2.5F;
// A stick this close to its middle counts as not pushed.
constexpr float kDeadZone = 0.2F;
// The camera looks at a point this far above the character's feet.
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

// The ground of a land for whichever chunk is asked for: blocks of the
// made-up land, and of the land of a map the surface that is drawn of it.
sim::Ground land_ground_of(const world::Land& land) {
    return [land = world::Land(land)](world::Cell chunk) {
        return sim::ChunkGround{
            .pieces =
                world::land_ground(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
            .faces =
                world::land_faces(land, chunk.x, chunk.z, world::kChunkCells, world::kChunkCells),
        };
    };
}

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
    return std::hypot(push.x, push.y) < kDeadZone ? Push{} : push;
}

class DungeonStage final : public Stage {
public:
    DungeonStage(render::Renderer& renderer, world::Dungeon dungeon, bool bot, bool steady)
        : renderer_(renderer), steady_(steady), dungeon_(std::move(dungeon)),
          partition_(std::make_unique<sim::Partition>(dungeon_.pieces, dungeon_.start, ground(),
                                                      dungeon_.portals, dungeon_.locks)),
          focus_(world::moved(dungeon_.start, {0.0F, kFocusHeight, 0.0F})),
          capsule_(
              renderer.add_mesh(render::capsule(sim::kCharacterRadius, sim::kCharacterHalfHeight))),
          cube_(renderer.add_mesh(render::cube())), sphere_(renderer.add_mesh(render::sphere())),
          meshes_(add_meshes(renderer, dungeon_)) {
        if (bot && !dungeon_.circuit.empty()) {
            walker_.emplace(dungeon_.circuit);
        }

        camera_.yaw = -0.35F;
        camera_.pitch = 0.8F;
        camera_.distance = 19.0F;
        if (dungeon_.land) {
            // Out to where the whole of the land that is drawn can be seen.
            camera_.farthest = reach_of(*dungeon_.land);
        }
    }

    ~DungeonStage() override {
        if (pad_ != nullptr) {
            SDL_CloseGamepad(pad_);
        }
    }
    DungeonStage(const DungeonStage&) = delete;
    DungeonStage& operator=(const DungeonStage&) = delete;

    void handle(const SDL_Event& event) override {
        camera_.handle(event);
        const bool key =
            event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F && !event.key.repeat;
        const bool button = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                            event.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH;
        if ((key || button) && !walker_) {
            if (flying_) {
                put_down();
            } else {
                flying_ = true;
                flying_facing_ = partition_->character().facing;
            }
        }
        const bool away_key =
            event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_R && !event.key.repeat;
        const bool away_button = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                                 event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK;
        if ((away_key || away_button) && !walker_) {
            go_somewhere();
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
        const Push look = stick(pad_, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
        camera_.turn(-look.x * kStickTurn * sim::kTickSeconds,
                     -look.y * kStickTurn * sim::kTickSeconds);

        if (flying_) {
            fly();
        } else {
            partition_->step(walker_ ? walker_->input(*partition_) : player_input());

            // The camera keeps up exactly along the ground, but eases up and
            // down, so that the view does not bob with every jump.
            const world::Position above =
                world::moved(partition_->character().feet, {0.0F, kFocusHeight, 0.0F});
            const world::Vec3 gap = world::from_to(focus_, above);
            const float ease = std::abs(gap.y) > 8.0F ? 1.0F : 0.1F;
            focus_ = world::moved(focus_, {gap.x, gap.y * ease, gap.z});
        }

        // Which place the camera is looking into now: the one that the point
        // it looks at is in. Nothing about the picture depends on where the
        // character is, only on the camera. When that point passes through a
        // doorway, the picture changes to that of the next place at once.
        here_ = place_of(focus_);

        // The land that is drawn follows the point the camera looks at.
        follow_land(renderer_, dungeon_, meshes_, world::cell_of(focus_), steady_);
    }

    [[nodiscard]] render::Scene scene() const override {
        // Everything drawn is measured from the lowest corner of the sector
        // the camera is looking at, which keeps the numbers small enough for
        // the graphics card's floats wherever in the world that is.
        const world::Position view = world::position_of(world::first_cell(focus_.sector));

        render::Scene scene;
        OrbitCamera camera = camera_;
        camera.target = to_render(focus_.offset);
        scene.camera = camera.camera();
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
        scene.view = view_into(dungeon_, meshes_, here_, eye, focus_, view, lock_instances(view),
                               character_instances(view));
        scene.wires = wires_;
        return scene;
    }

    [[nodiscard]] std::string status() const override {
        const world::Position feet = feet_now();
        // Where that is from the middle of the world, as --start takes it.
        const world::Cell cell = world::cell_of(feet);
        const double cells_per_kilometre = 1000.0 * world::kCellsPerMetre;
        std::array<char, 192> text{};
        std::snprintf(text.data(), text.size(),
                      "sector (%d, %d, %d) + (%.1f, %.1f, %.1f); %.3f km east, %.3f km south%s%s",
                      feet.sector.x, feet.sector.y, feet.sector.z,
                      static_cast<double>(feet.offset.x), static_cast<double>(feet.offset.y),
                      static_cast<double>(feet.offset.z), cell.x / cells_per_kilometre,
                      cell.z / cells_per_kilometre, flying_ ? "; flying" : "",
                      partition_ && partition_->portals() > 0 ? "; out by the way out: done" : "");
        std::string status = text.data();
        if (partition_ && !dungeon_.locks.empty()) {
            status += "; keys held: " + std::to_string(std::popcount(partition_->keys())) + " of " +
                      std::to_string(dungeon_.locks.size());
        }
        return status;
    }

    void show_wires(bool shown) override {
        wires_ = shown;
    }

    void look(float yaw, float pitch, float distance) override {
        camera_.yaw = yaw;
        camera_.pitch = pitch;
        camera_.distance = distance;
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
        const float speed = std::max(camera_.distance, kFlySlowest) * (hurry ? kFlyHurry : 1.0F);
        const world::Vec3 along = heading(pushed());
        focus_ = world::moved(focus_,
                              (along + world::Vec3(0.0F, up, 0.0F)) * (speed * sim::kTickSeconds));
        const float length = std::hypot(along.x, along.z);
        if (length > 0.01F) {
            flying_facing_ = along * (1.0F / length);
        }
    }

    // Takes the character somewhere else on the land of a map, anywhere in
    // the world that is not sea, chosen by chance: to see what other country
    // looks like. Walking, it is stood on the ground there, a new start for
    // the world as putting down is; flying, it goes on flying, a little over
    // the ground. Like flying, this is for getting about and is not in what
    // the world keeps of what happened.
    void go_somewhere() {
        if (!map_ || !dungeon_.land) {
            return;
        }
        // Any cell of the world, which is as far round as it is across.
        constexpr std::int32_t kHalfWorld = (world::kWorldSectors / 2) * world::kSectorCells;
        std::uniform_int_distribution<std::int32_t> anywhere(-kHalfWorld, kHalfWorld - 1);
        // Land that stands this far out of the sea, in steps: ten metres.
        constexpr std::int32_t kDry = 10 * world::kStepsPerMetre;
        world::Cell cell(anywhere(chance_), 0, anywhere(chance_));
        for (int tries = 0; tries < 200 && map_->height(cell.x, cell.z, 1024) < kDry; ++tries) {
            cell = world::Cell(anywhere(chance_), 0, anywhere(chance_));
        }
        const world::Position on_sea = world::position_of(cell);
        const float top = static_cast<float>(world::land_top(*dungeon_.land, on_sea)) /
                          static_cast<float>(world::kStepsPerMetre);
        const world::Position feet = world::moved(on_sea, {0.0F, top + 0.5F, 0.0F});
        if (flying_) {
            focus_ = world::moved(feet, {0.0F, kFocusHeight + 2.0F, 0.0F});
            return;
        }
        partition_.reset();
        partition_ = std::make_unique<sim::Partition>(dungeon_.pieces, feet, ground(),
                                                      dungeon_.portals, dungeon_.locks);
        focus_ = world::moved(feet, {0.0F, kFocusHeight, 0.0F});
    }

    // Puts the character down where it has flown to: a new start for the
    // world, there. In the ground, it is put on top of the ground. In a
    // dungeon, somewhere that is neither a room nor the open air is no
    // place to be, and the character goes back to where it left the ground.
    void put_down() {
        world::Position feet = feet_now();
        flying_ = false;
        if (!dungeon_.land) {
            if (!world::inside(dungeon_.sky, feet) &&
                std::ranges::none_of(dungeon_.spaces, [&](const world::Space& space) {
                    return world::inside(space, feet);
                })) {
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
        // The world it was in goes first: there is one at a time.
        partition_.reset();
        partition_ = std::make_unique<sim::Partition>(dungeon_.pieces, feet, ground(),
                                                      dungeon_.portals, dungeon_.locks);
    }

    // The doors that are shut and the keys that lie where they were put: a
    // slab for a door and a small block for a key, off the floor, each lock
    // in a colour of its own so that a key can be told for its door.
    [[nodiscard]] std::vector<render::Instance> lock_instances(const world::Position& view) const {
        std::vector<render::Instance> instances;
        if (!partition_) {
            return instances;
        }
        for (std::size_t lock = 0; lock < dungeon_.locks.size(); ++lock) {
            const std::uint32_t bit = 1U << lock;
            const render::Color color = kLockColours.at(lock % kLockColours.size());
            const world::Lock& made = dungeon_.locks.at(lock);
            if ((partition_->doors() & bit) == 0) {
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
            if ((partition_->keys() & bit) == 0) {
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

    // The character: a capsule, a nose to show which way it faces, and a
    // shadow straight below to show where a jump will come down. `view` is
    // where the scene is measured from.
    [[nodiscard]] std::vector<render::Instance>
    character_instances(const world::Position& view) const {
        sim::CharacterView character = partition_->character();
        if (flying_) {
            character.feet = feet_now();
            character.facing = flying_facing_;
        }
        const render::Vec3 feet = to_render(world::from_to(view, character.feet));
        const render::Vec3 whole(1.0F, 1.0F, 1.0F);
        const render::Vec3 middle =
            feet + render::Vec3(0.0F, sim::kCharacterHalfHeight + sim::kCharacterRadius, 0.0F);
        const render::Vec3 nose =
            feet + (to_render(character.facing) * 0.36F) + render::Vec3(0.0F, 1.2F, 0.0F);
        // The nose is turned the way the character faces, as well as put on
        // that side of it: a turn about the upright that takes east to the
        // facing, from the half of the angle between them.
        const float half_cos = std::sqrt(std::max(0.0F, (1.0F + character.facing.x) * 0.5F));
        const float half_sin = std::sqrt(std::max(0.0F, (1.0F - character.facing.x) * 0.5F));
        const render::Quat turned(0.0F, character.facing.z > 0.0F ? -half_sin : half_sin, 0.0F,
                                  half_cos);
        std::vector<render::Instance> instances = {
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
    // along the ground, and to its right.
    [[nodiscard]] world::Vec3 heading(Push push) const {
        const world::Vec3 away(-std::sin(camera_.yaw), 0.0F, -std::cos(camera_.yaw));
        const world::Vec3 right(std::cos(camera_.yaw), 0.0F, -std::sin(camera_.yaw));
        return (right * push.x) + (away * push.y);
    }

    // What the keyboard and the gamepad ask of the character.
    [[nodiscard]] sim::Input player_input() const {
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
    physics::Runtime runtime_;
    // The world the character is in. It is made again, somewhere else, when
    // the character is put down from flying.
    std::unique_ptr<sim::Partition> partition_;
    std::optional<bot::Walker> walker_;
    // Whether the edges of the world's triangles are drawn over it.
    bool wires_ = false;
    // Whether the character is flying, and which way it faces as it does.
    bool flying_ = false;
    // What chooses where to go when asked to go somewhere else: different
    // every time the game is run.
    std::mt19937 chance_{std::random_device{}()};
    world::Vec3 flying_facing_{1.0F, 0.0F, 0.0F};

    // What the camera looks at. It follows the character.
    world::Position focus_;
    OrbitCamera camera_;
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

// The first site of the world, if there is room for one: a dungeon near
// where the world scene starts unless told otherwise, under the ground, with
// a tower beside the way down to it. It is there wherever the scene starts.
// See world/site.h.
std::optional<world::MadeDungeon> add_first_site(world::Dungeon& level) {
    if (!level.land) {
        return std::nullopt;
    }
    const std::optional<world::Site> site = world::site_near(*level.land, kWorldStart);
    if (!site) {
        return std::nullopt;
    }
    return world::add_site(level, *site, world::site_seed(*site));
}

} // namespace

std::unique_ptr<Stage> make_world_stage(render::Renderer& renderer, const char* map_path,
                                        std::optional<world::Cell> start, int block, int levels,
                                        bool steady, bool bot) {
    std::optional<world::Map> read = world::load_map(map_path);
    if (!read || !world::makes_land(*read)) {
        return nullptr;
    }
    // The stage's land points into the land of the map, so that is kept for
    // as long as the stage is.
    auto map = std::make_shared<const world::MapLand>(std::move(*read));
    world::Dungeon level =
        world::mapped_land(*map, start.value_or(kWorldStart), kLandReach, block, levels);
    static_cast<void>(add_first_site(level));
    auto stage = std::make_unique<DungeonStage>(renderer, std::move(level), bot, steady);
    stage->keep(std::move(map));
    return stage;
}

namespace {

// Whether the site of a level can be played: from the ground at the top of
// its cutting, a bot goes down into the dungeon, takes every way of it,
// opening every door, and comes out by the way out onto the ground, with
// the land's own surface round it and not a field. Says what happened.
bool walks_site(const world::Dungeon& level, const std::optional<world::MadeDungeon>& site) {
    if (!site || !level.land) {
        std::printf("ersatsz: there is no site near the start\n");
        return false;
    }
    const world::Vec3 away = world::from_to(level.start, level.circuit.front());
    std::printf("ersatsz: the site is %.0f m from the start, its dungeon of %zu rooms with %zu "
                "locked doors\n",
                std::hypot(static_cast<double>(away.x), static_cast<double>(away.z)),
                site->plan.rooms.size(), level.locks.size());
    sim::Partition partition(level.pieces, world::moved(level.circuit.front(), {0.0F, 0.3F, 0.0F}),
                             land_ground_of(*level.land), level.portals, level.locks);
    bot::Walker walker(level.circuit);
    constexpr std::uint64_t kMostTicks = 60ULL * 60 * 10;
    std::uint64_t tick = 0;
    for (; tick < kMostTicks && walker.places_reached() < level.circuit.size(); ++tick) {
        partition.step(walker.input(partition));
    }
    const std::uint32_t every_door = (1U << level.locks.size()) - 1U;
    const bool round = walker.places_reached() >= level.circuit.size() &&
                       partition.portals() == 1 && partition.doors() == every_door &&
                       partition.falls() == 0;
    std::printf("ersatsz: a bot %s, in %.0f s: %llu of %zu places, %d of %zu doors opened, "
                "out by the way out %u times, %u falls\n",
                round ? "went down into it, round it and out onto the ground"
                      : "did not get round it",
                static_cast<double>(tick) * static_cast<double>(sim::kTickSeconds),
                static_cast<unsigned long long>(walker.places_reached()), level.circuit.size(),
                std::popcount(partition.doors()), level.locks.size(), partition.portals(),
                partition.falls());
    return round;
}

} // namespace

bool check_world_land(const char* map_path, std::optional<world::Cell> start, int block,
                      int levels) {
    std::optional<world::Map> read = world::load_map(map_path);
    if (!read || !world::makes_land(*read)) {
        return false;
    }
    const world::MapLand map(std::move(*read));
    world::Dungeon level =
        world::mapped_land(map, start.value_or(kWorldStart), kLandReach, block, levels);
    const std::optional<world::MadeDungeon> site = add_first_site(level);
    if (!level.land || !check_land_surface(*level.land)) {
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
    return walks_site(level, site) && stands;
}

} // namespace client
