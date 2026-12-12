#include "bot/walker.h"
#include "client/camera.h"
#include "client/dungeon_view.h"
#include "client/piece_mesh.h"
#include "client/stage.h"
#include "physics/runtime.h"
#include "render/shapes.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace client {

namespace {

constexpr render::Color kCharacter{0.22F, 0.72F, 0.30F};
constexpr render::Color kNose{0.80F, 0.95F, 0.80F};
constexpr render::Color kShadow{0.012F, 0.012F, 0.016F};

// How fast the right stick turns the camera, in radians a second.
constexpr float kStickTurn = 2.5F;
// A stick this close to its middle counts as not pushed.
constexpr float kDeadZone = 0.2F;
// The camera looks at a point this far above the character's feet.
constexpr float kFocusHeight = 1.0F;

constexpr render::Color kSky{0.035F, 0.05F, 0.08F};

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
    DungeonStage(render::Renderer& renderer, bool bot)
        : dungeon_(world::first_dungeon(world::kFirstDungeonBase)),
          partition_(dungeon_.pieces, origin(), dungeon_.start),
          focus_(world::moved(dungeon_.start, {0.0F, kFocusHeight, 0.0F})),
          capsule_(
              renderer.add_mesh(render::capsule(sim::kCharacterRadius, sim::kCharacterHalfHeight))),
          cube_(renderer.add_mesh(render::cube())), sphere_(renderer.add_mesh(render::sphere())),
          meshes_(add_meshes(renderer, dungeon_)) {
        if (bot) {
            walker_.emplace(dungeon_.circuit);
        }

        camera_.yaw = -0.35F;
        camera_.pitch = 0.8F;
        camera_.distance = 19.0F;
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

        partition_.step(walker_ ? walker_->input(partition_) : player_input());

        // The camera keeps up exactly along the ground, but eases up and down,
        // so that the view does not bob with every jump.
        const world::Position above =
            world::moved(partition_.character().feet, {0.0F, kFocusHeight, 0.0F});
        const world::Vec3 gap = world::from_to(focus_, above);
        const float ease = std::abs(gap.y) > 8.0F ? 1.0F : 0.1F;
        focus_ = world::moved(focus_, {gap.x, gap.y * ease, gap.z});

        // Which place the camera is looking into now: the one that the point
        // it looks at is in. Nothing about the picture depends on where the
        // character is, only on the camera. When that point passes through a
        // doorway, the picture changes to that of the next place at once.
        here_ = place_of(focus_);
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

        // What the picture is, client/dungeon_view.h says.
        const world::Position eye = world::moved(
            view, {scene.camera.position.x, scene.camera.position.y, scene.camera.position.z});
        // The character is what the camera is there to follow, so no cut
        // takes anything away from it.
        scene.view = view_into(dungeon_, meshes_, here_, eye, view, {}, character_instances(view));
        return scene;
    }

    [[nodiscard]] std::string status() const override {
        const world::Position feet = partition_.character().feet;
        std::array<char, 128> text{};
        std::snprintf(text.data(), text.size(), "sector (%d, %d, %d) + (%.1f, %.1f, %.1f)",
                      feet.sector.x, feet.sector.y, feet.sector.z,
                      static_cast<double>(feet.offset.x), static_cast<double>(feet.offset.y),
                      static_cast<double>(feet.offset.z));
        return text.data();
    }

private:
    // The partition measures from the sector below the one the dungeon's base
    // is in, so that the whole dungeon is above and beside its origin.
    static world::Sector origin() {
        world::Sector sector = world::sector_of(world::kFirstDungeonBase);
        sector.y -= 1;
        return sector;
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

    // The character: a capsule, a nose to show which way it faces, and a
    // shadow straight below to show where a jump will come down. `view` is
    // where the scene is measured from.
    [[nodiscard]] std::vector<render::Instance>
    character_instances(const world::Position& view) const {
        const sim::CharacterView character = partition_.character();
        const render::Vec3 feet = to_render(world::from_to(view, character.feet));
        const render::Vec3 whole(1.0F, 1.0F, 1.0F);
        const render::Vec3 middle =
            feet + render::Vec3(0.0F, sim::kCharacterHalfHeight + sim::kCharacterRadius, 0.0F);
        const render::Vec3 nose =
            feet + (to_render(character.facing) * 0.36F) + render::Vec3(0.0F, 1.2F, 0.0F);
        std::vector<render::Instance> instances = {
            {
                .mesh = capsule_,
                .transform = render::transform(middle, {}, whole),
                .color = kCharacter,
            },
            {
                .mesh = cube_,
                .transform = render::transform(nose, {}, whole * 0.11F),
                .color = kNose,
            },
        };
        constexpr float kFrom = 0.3F;
        const world::Position knee = world::moved(character.feet, {0.0F, kFrom, 0.0F});
        if (const std::optional<float> drop = partition_.ground_below(knee, 24.0F)) {
            instances.push_back({
                .mesh = sphere_,
                .transform =
                    render::transform({feet.x, feet.y + kFrom - *drop + 0.03F, feet.z}, {},
                                      {sim::kCharacterRadius, 0.012F, sim::kCharacterRadius}),
                .color = kShadow,
            });
        }
        return instances;
    }

    // What the keyboard and the gamepad ask for, turned to the way the camera
    // faces.
    [[nodiscard]] sim::Input player_input() const {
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

        // Away from the camera, along the ground, and to its right.
        const world::Vec3 away(-std::sin(camera_.yaw), 0.0F, -std::cos(camera_.yaw));
        const world::Vec3 right(std::cos(camera_.yaw), 0.0F, -std::sin(camera_.yaw));
        const world::Vec3 move = (right * push.x) + (away * push.y);

        sim::Input input;
        input.move_x = static_cast<std::int8_t>(std::lround(move.x * 127.0F));
        input.move_z = static_cast<std::int8_t>(std::lround(move.z * 127.0F));
        const bool jump = keys[SDL_SCANCODE_SPACE] ||
                          (pad_ != nullptr && SDL_GetGamepadButton(pad_, SDL_GAMEPAD_BUTTON_SOUTH));
        input.buttons = jump ? sim::kJump : 0;
        return input;
    }

    world::Dungeon dungeon_;
    physics::Runtime runtime_;
    sim::Partition partition_;
    std::optional<bot::Walker> walker_;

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
    return std::make_unique<DungeonStage>(renderer, bot);
}

} // namespace client
