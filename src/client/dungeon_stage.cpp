#include "bot/walker.h"
#include "client/camera.h"
#include "client/stage.h"
#include "physics/runtime.h"
#include "render/shapes.h"
#include "sim/sim.h"
#include "world/dungeon.h"
#include "world/pieces.h"
#include "world/position.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace client {

namespace {

constexpr render::Color kStoneLight{0.36F, 0.38F, 0.42F};
constexpr render::Color kStoneDark{0.30F, 0.32F, 0.36F};
constexpr render::Color kStoneSide{0.44F, 0.38F, 0.32F};
constexpr render::Color kGold{0.95F, 0.66F, 0.10F};
constexpr render::Color kCharacter{0.22F, 0.72F, 0.30F};
constexpr render::Color kNose{0.80F, 0.95F, 0.80F};
constexpr render::Color kShadow{0.012F, 0.012F, 0.016F};

// How fast the right stick turns the camera, in radians a second.
constexpr float kStickTurn = 2.5F;
// A stick this close to its middle counts as not pushed.
constexpr float kDeadZone = 0.2F;
// The camera looks at a point this far above the character's feet.
constexpr float kFocusHeight = 1.0F;

render::Vec3 to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

// The lowest and highest the pieces reach, in cells, to shade the ground by
// height.
struct Heights {
    std::int32_t low = 0;
    std::int32_t high = 1;
};

Heights heights_of(const std::vector<world::Piece>& pieces) {
    Heights heights{
        .low = std::numeric_limits<std::int32_t>::max(),
        .high = std::numeric_limits<std::int32_t>::min(),
    };
    for (const world::Piece& piece : pieces) {
        heights.low = std::min(heights.low, piece.low.y);
        heights.high = std::max(heights.high, piece.low.y + piece.size.y);
    }
    return heights;
}

// The colour of a piece's top where it is `height` of the way from the lowest
// ground to the highest. `light` picks one of the two shades of the
// checkerboard that lets distances be read off the ground. Lower ground is
// darker and bluer, so that a drop shows from above.
render::Color top_color(world::Surface surface, bool light, float height) {
    if (surface == world::Surface::Gold) {
        return kGold;
    }
    const render::Color stone = light ? kStoneLight : kStoneDark;
    const float shade = 0.5F + (0.75F * height);
    return {stone.r * shade * (0.8F + (0.3F * height)), stone.g * shade,
            stone.b * shade * (1.15F - (0.3F * height))};
}

// A flat face with these corners in order round its edge, either way round,
// seen from the side that `out` points to.
void add_face(render::MeshData& mesh, std::vector<render::Vec3> corners, render::Vec3 out,
              render::Color color) {
    if (corners.size() < 3) {
        return;
    }
    render::Vec3 normal = render::normalize(
        render::cross(corners.at(1) - corners.at(0), corners.at(2) - corners.at(0)));
    if (render::dot(normal, out) < 0.0F) {
        std::ranges::reverse(corners);
        normal = normal * -1.0F;
    }
    const auto first = static_cast<std::uint32_t>(mesh.vertices.size());
    for (const render::Vec3 corner : corners) {
        mesh.vertices.push_back({.position = corner, .normal = normal, .color = color});
    }
    for (std::uint32_t i = 2; i < corners.size(); ++i) {
        mesh.indices.insert(mesh.indices.end(), {first, first + i - 1, first + i});
    }
}

// Where to cut a run of cells so that every cut but the ends is on a whole
// metre: the start, each whole metre inside, and the end.
std::vector<std::int32_t> metre_cuts(std::int32_t low, std::int32_t size) {
    std::vector<std::int32_t> cuts = {low};
    for (std::int32_t cell = low + 1; cell < low + size; ++cell) {
        if (cell % world::kCellsPerMetre == 0) {
            cuts.push_back(cell);
        }
    }
    cuts.push_back(low + size);
    return cuts;
}

// What a piece looks like, measured from the lowest corner of its chunk. Made
// from the same shape that it collides as.
void add_piece(render::MeshData& mesh, const world::Piece& piece, world::Cell chunk,
               Heights heights) {
    const render::Vec3 at = to_render(world::to_metres(piece.low - chunk));
    const world::Vec3 size = world::to_metres(piece.size);
    const render::Color side = piece.surface == world::Surface::Gold ? kGold : kStoneSide;
    // A point on the bottom of the piece, and the point of its top above it.
    const auto bottom = [at](float x, float z) { return at + render::Vec3(x, 0.0F, z); };
    const auto top = [at, &piece](float x, float z) {
        return at + render::Vec3(x, world::top_at(piece, x, z), z);
    };

    // The top, in squares a metre on a side that line up across pieces.
    const std::vector<std::int32_t> xs = metre_cuts(piece.low.x, piece.size.x);
    const std::vector<std::int32_t> zs = metre_cuts(piece.low.z, piece.size.z);
    for (std::size_t i = 0; i + 1 < xs.size(); ++i) {
        for (std::size_t j = 0; j + 1 < zs.size(); ++j) {
            const world::Vec3 low =
                world::to_metres({xs.at(i) - piece.low.x, 0, zs.at(j) - piece.low.z});
            const world::Vec3 high =
                world::to_metres({xs.at(i + 1) - piece.low.x, 0, zs.at(j + 1) - piece.low.z});
            const float middle =
                world::top_at(piece, (low.x + high.x) * 0.5F, (low.z + high.z) * 0.5F);
            const float height =
                ((static_cast<float>(piece.low.y - heights.low) * world::kCellSize) + middle) /
                (static_cast<float>(heights.high - heights.low) * world::kCellSize);
            const bool light = (world::floor_divide(xs.at(i), world::kCellsPerMetre) +
                                world::floor_divide(zs.at(j), world::kCellsPerMetre)) %
                                   2 ==
                               0;
            add_face(
                mesh,
                {top(low.x, low.z), top(high.x, low.z), top(high.x, high.z), top(low.x, high.z)},
                {0.0F, 1.0F, 0.0F}, top_color(piece.surface, light, height));
        }
    }

    // The four sides, each from the bottom up to wherever the top is, and the
    // bottom.
    struct Wall {
        float x0;
        float z0;
        float x1;
        float z1;
        render::Vec3 out;
    };
    const std::array walls = {
        Wall{.x0 = 0.0F, .z0 = 0.0F, .x1 = size.x, .z1 = 0.0F, .out = {0.0F, 0.0F, -1.0F}},
        Wall{.x0 = 0.0F, .z0 = size.z, .x1 = size.x, .z1 = size.z, .out = {0.0F, 0.0F, 1.0F}},
        Wall{.x0 = 0.0F, .z0 = 0.0F, .x1 = 0.0F, .z1 = size.z, .out = {-1.0F, 0.0F, 0.0F}},
        Wall{.x0 = size.x, .z0 = 0.0F, .x1 = size.x, .z1 = size.z, .out = {1.0F, 0.0F, 0.0F}},
    };
    for (const Wall& wall : walls) {
        std::vector<render::Vec3> corners = {bottom(wall.x0, wall.z0)};
        if (world::top_at(piece, wall.x0, wall.z0) > 0.0F) {
            corners.push_back(top(wall.x0, wall.z0));
        }
        if (world::top_at(piece, wall.x1, wall.z1) > 0.0F) {
            corners.push_back(top(wall.x1, wall.z1));
        }
        corners.push_back(bottom(wall.x1, wall.z1));
        add_face(mesh, std::move(corners), wall.out, side);
    }
    add_face(
        mesh,
        {bottom(0.0F, 0.0F), bottom(size.x, 0.0F), bottom(size.x, size.z), bottom(0.0F, size.z)},
        {0.0F, -1.0F, 0.0F}, side);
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
          cube_(renderer.add_mesh(render::cube())), sphere_(renderer.add_mesh(render::sphere())) {
        const Heights heights = heights_of(dungeon_.pieces);
        for (const auto& [chunk, pieces] : world::by_chunk(dungeon_.pieces)) {
            render::MeshData mesh;
            for (const world::Piece& piece : pieces) {
                add_piece(mesh, piece, chunk, heights);
            }
            chunks_.push_back({.chunk = chunk, .mesh = renderer.add_mesh(mesh)});
        }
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
        scene.background = {0.035F, 0.05F, 0.08F};

        const render::Vec3 whole(1.0F, 1.0F, 1.0F);
        for (const ChunkMesh& chunk : chunks_) {
            const world::Vec3 corner = world::from_to(view, world::position_of(chunk.chunk));
            scene.instances.push_back({
                .mesh = chunk.mesh,
                .transform = render::transform(to_render(corner), {}, whole),
                .color = {},
            });
        }

        const sim::CharacterView character = partition_.character();
        const render::Vec3 feet = to_render(world::from_to(view, character.feet));
        scene.instances.push_back({
            .mesh = capsule_,
            .transform = render::transform(
                feet + render::Vec3(0.0F, sim::kCharacterHalfHeight + sim::kCharacterRadius, 0.0F),
                {}, whole),
            .color = kCharacter,
        });
        // A nose, to show which way the character faces.
        scene.instances.push_back({
            .mesh = cube_,
            .transform = render::transform(feet + (to_render(character.facing) * 0.36F) +
                                               render::Vec3(0.0F, 1.2F, 0.0F),
                                           {}, whole * 0.11F),
            .color = kNose,
        });
        // A shadow straight below, to show where a jump will come down.
        constexpr float kFrom = 0.3F;
        const world::Position knee = world::moved(character.feet, {0.0F, kFrom, 0.0F});
        if (const std::optional<float> drop = partition_.ground_below(knee, 24.0F)) {
            scene.instances.push_back({
                .mesh = sphere_,
                .transform =
                    render::transform({feet.x, feet.y + kFrom - *drop + 0.03F, feet.z}, {},
                                      {sim::kCharacterRadius, 0.012F, sim::kCharacterRadius}),
                .color = kShadow,
            });
        }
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
    struct ChunkMesh {
        world::Cell chunk;
        render::MeshId mesh;
    };

    // The partition measures from the sector below the one the dungeon's base
    // is in, so that the whole dungeon is above and beside its origin.
    static world::Sector origin() {
        world::Sector sector = world::sector_of(world::kFirstDungeonBase);
        sector.y -= 1;
        return sector;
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

    render::MeshId capsule_;
    render::MeshId cube_;
    render::MeshId sphere_;
    std::vector<ChunkMesh> chunks_;
};

} // namespace

std::unique_ptr<Stage> make_dungeon_stage(render::Renderer& renderer, bool bot) {
    return std::make_unique<DungeonStage>(renderer, bot);
}

} // namespace client
