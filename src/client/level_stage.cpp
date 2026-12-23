#include "client/camera.h"

#include "bindings/bindings.h"
#include "client/controls.h"
#include "client/stage.h"
#include "logging/logging.h"

#include "account/account.h"
#include "client/host_connection.h"
#include "client/hosts.h"
#include "client/logins.h"
#include "dungeon/generator.h"
#include "ease/ease.h"
#include "game/host.h"
#include "game/level.h"
#include "land/land.h"
#include "land/map.h"
#include "physics/runtime.h"
#include "places/places.h"
#include "places/site.h"
#include "render/shapes.h"
#include "session/link.h"
#include "sim/sim.h"
#include "view/level_view.h"
#include "view/piece_mesh.h"
#include "work/work.h"
#include "world/level.h"
#include "world/pieces.h"
#include "world/position.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <filesystem>
#include <format>
#include <iterator>
#include <map>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace client {

namespace {

const logging::Tag kLog("client.stage");

// Building the meshes of a site placed during play.
const work::Kind kSiteWork("client.site");

constexpr render::Color kCharacter{0.22F, 0.72F, 0.30F};
constexpr render::Color kNose{0.80F, 0.95F, 0.80F};
constexpr render::Color kBaddie{0.78F, 0.16F, 0.14F};
constexpr render::Color kShadow{0.012F, 0.012F, 0.016F};
// The colours of doors and their keys, by lock.
constexpr std::array kLockColours = {
    render::Color{0.80F, 0.16F, 0.14F},
    render::Color{0.16F, 0.36F, 0.85F},
    render::Color{0.70F, 0.25F, 0.75F},
};
constexpr float kKeySize = 0.2F;

// Marks the object the player would use.
render::Color brighten(const render::Color& color) {
    constexpr float kToWhite = 0.55F;
    const auto toward = [](float part) { return part + ((1.0F - part) * kToWhite); };
    return {toward(color.r), toward(color.g), toward(color.b)};
}
constexpr float kKeyHeight = 0.8F;

std::string format_value(const sim::Value& value) {
    if (const bool* boolean = std::get_if<bool>(&value)) {
        return *boolean ? "yes" : "no";
    }
    if (const double* number = std::get_if<double>(&value)) {
        return std::format("{}", *number);
    }
    if (const auto* text = std::get_if<std::string>(&value)) {
        return *text;
    }
    if (const auto* metres = std::get_if<world::Vec3>(&value)) {
        return std::format("{:.2f}, {:.2f}, {:.2f}", metres->x, metres->y, metres->z);
    }
    if (const auto* object = std::get_if<sim::ObjectRef>(&value)) {
        return std::format("object {}", object->id);
    }
    if (const auto* place = std::get_if<world::Position>(&value)) {
        return std::format("sector ({}, {}, {}) + ({:.1f}, {:.1f}, {:.1f})", place->sector.x,
                           place->sector.y, place->sector.z, place->offset.x, place->offset.y,
                           place->offset.z);
    }
    return "nothing";
}

// In metres.
constexpr float kDoorwayThickness = 0.04F;
// Only the nearest visible doorway within this distance shows what is behind
// it. In metres.
constexpr float kMaxSeeThroughDistance = 100.0F;
// The furthest a doorway extends from its middle, in metres.
constexpr float kDoorwayRadius = 1.9F;
// The furthest the corners of a very wide screen are from straight ahead, in
// radians.
constexpr float kMaxViewAngle = 0.8F;
// The camera goes through a doorway once this close to it, in metres. Any
// closer and its near plane would clip the doorway.
constexpr float kCameraPassDistance = 0.2F;

// The height above the character's feet the camera looks at when flying.
constexpr float kFocusHeight = 1.0F;

constexpr render::Color kSky{0.035F, 0.05F, 0.08F};

// From the feet to the middle of the character. A portal moves whoever's
// middle crosses it.
constexpr world::Vec3 kMiddle(0.0F, sim::kCharacterHalfHeight + sim::kCharacterRadius, 0.0F);
// The camera lines up with a doorway the character will reach within this many
// seconds.
constexpr float kDoorwayLookahead = 1.5F;

// Movement between ticks is drawn as a jump if over kMaxSmoothStep metres, a
// line if it misses the speeds by over kMaxCurveError, and else a curve.
constexpr float kMaxCurveError = 0.03F;
constexpr float kMaxSmoothStep = 2.0F;

// Signed: which side of the portal the point is on.
float get_distance_across(const world::Portal& portal, const world::Position& point) {
    const world::Vec3 offset = world::get_offset(portal.position, point);
    return portal.facing % 2U == 0 ? offset.x : offset.z;
}

std::uint8_t get_reverse_turn(const world::Portal& portal) {
    return static_cast<std::uint8_t>(4U - (portal.quarter_turns % 4U));
}

using bindings::Device;
using bindings::get_device;
using bindings::kKeyboard;
using PieceGroup = view::LevelMeshes::PieceGroup;

constexpr float kFadeInSeconds = 2.0F;

// The radius of the planet the land is drawn curving on, and the distance over
// which haze hides it, in metres.
constexpr float kPlanetRadius = 1'000'000.0F;
constexpr float kHazeDistance = 40'000.0F;

render::Vec3 convert_to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

class Seat;

// Sets what the instances are measured from (render::Instance::origin).
std::vector<render::Instance> set_origin(std::vector<render::Instance> instances,
                                         const std::array<std::int64_t, 3>& at) {
    for (render::Instance& instance : instances) {
        instance.origin = at;
    }
    return instances;
}

// State shared by all the seats of a stage.
struct Shared {
    render::Renderer& renderer;
    // Draws everything in exact step with the simulation, for checks.
    bool deterministic;
    bool bot;
    // Declared first so it is destroyed last: other threads may still be
    // building land from the host's map.
    std::unique_ptr<HostConnection> connection;
    world::Level level;
    std::deque<world::Portal> portals;
    // Drawn by every seat.
    view::LevelMeshes level_meshes;
    std::shared_ptr<view::LandPool> land_pool;
    render::MeshId capsule;
    render::MeshId cube;
    render::MeshId sphere;
    // The view bits in use, three per seat (render::Instance::views).
    std::vector<const Seat*> seats;
    std::uint32_t used_view_bits = 0;
    // Any character without a seat here: remote players and creatures.
    struct OtherCharacter {
        sim::CharacterId id = 0;
        sim::CharacterView previous;
        sim::CharacterView latest;
        render::Color color = kCharacter;
    };
    std::vector<OtherCharacter> other_characters;
};

// A local player: their character, camera, pane and device.
class Seat {
public:
    // If the host is remote, the simulation may not have the character yet.
    Seat(Shared& shared, const game::Welcome& welcome, bool can_fly)
        : shared_(shared), renderer_(shared.renderer), connection_(shared.connection.get()),
          requested_feet_(welcome.feet), character_number_(welcome.number), name_(welcome.name),
          level_(shared.level), portals_(shared.portals), seat_(welcome.seat),
          character_id_(welcome.character), deterministic_(shared.deterministic), bot_(shared.bot),
          start_(welcome.start),
          focus_(world::add_offset(level_.start, {0.0F, kFocusHeight, 0.0F})), can_fly_(can_fly),
          capsule_(shared.capsule), cube_(shared.cube), sphere_(shared.sphere),
          screen_bit_(allocate_view_bits(shared)), through_bit_(screen_bit_ + 1),
          map_bit_(screen_bit_ + 2),
          meshes_(view::add_view_meshes(shared.renderer, shared.level, shared.level_meshes,
                                        shared.land_pool, world::get_cell(welcome.feet),
                                        get_world_view_mask())),
          pieces_(renderer_, render::Group::Scenery, get_world_view_mask()),
          character_(renderer_, render::Group::Others, get_world_view_mask() | (1U << map_bit_)),
          crossing_copy_(renderer_, render::Group::Others, 1U << screen_bit_),
          others_(renderer_, render::Group::Others, get_world_view_mask()),
          emerging_copy_(renderer_, render::Group::Others, 1U << through_bit_),
          doorways_(renderer_, render::Group::Doorways, get_world_view_mask()),
          places_(renderer_, render::Group::Scenery, 1U << map_bit_) {
        update_control_layers();
        latest_.feet = welcome.feet;
        snap_to_simulation();
        camera_.snap_behind(latest_.facing);
        reset_camera();
        // Snap the camera behind the character once it arrives.
        awaiting_character_ = requested_feet_.has_value();
    }

    ~Seat() {
        try {
            view::release_land(renderer_, meshes_);
        } catch (const std::exception& error) {
            logging::log_error(kLog, "could not release the land: {}", error.what());
        }
        shared_.used_view_bits &= ~(get_world_view_mask() | (1U << map_bit_));
    }
    Seat(const Seat&) = delete;
    Seat& operator=(const Seat&) = delete;
    Seat(Seat&&) = delete;
    Seat& operator=(Seat&&) = delete;

    // Returns the first of three free bits. There are enough for more than
    // kMaxPanes seats.
    [[nodiscard]] static std::uint32_t allocate_view_bits(Shared& shared) {
        std::uint32_t first = 0;
        while ((shared.used_view_bits & (7U << first)) != 0) {
            first += 3;
        }
        shared.used_view_bits |= 7U << first;
        return first;
    }

    [[nodiscard]] std::uint32_t get_world_view_mask() const {
        return (1U << screen_bit_) | (1U << through_bit_);
    }

    [[nodiscard]] session::Seat get_seat() const {
        return seat_;
    }
    [[nodiscard]] sim::CharacterId get_character_id() const {
        return character_id_;
    }
    [[nodiscard]] std::string get_display_name() const {
        return name_.empty() ? "player " + std::to_string(character_number_) : name_;
    }
    // With one player every device is theirs, and this is the last one used.
    [[nodiscard]] const std::optional<Device>& get_device() const {
        return device_;
    }
    void set_device(std::optional<Device> device) {
        device_ = device;
    }
    void release_device(Device device) {
        controls_.release_all();
        if (device_ == device) {
            device_.reset();
        }
    }
    [[nodiscard]] view::LevelMeshes& get_meshes() {
        return meshes_;
    }
    void set_camera_jumped() {
        jump_pending_ = true;
    }
    // True once per request.
    [[nodiscard]] bool take_leave_request() {
        return std::exchange(wants_to_leave_, false) && !leave_requested_;
    }
    // True once per request.
    [[nodiscard]] bool take_inventory_request() {
        return std::exchange(inventory_requested_, false);
    }
    [[nodiscard]] interface::Inventory get_inventory() const {
        const sim::Simulation& simulation = connection_->get_simulation();
        interface::Inventory inventory;
        if (!simulation.has_character(character_id_)) {
            return inventory;
        }
        if (const std::optional<sim::ObjectId> faced = find_usable_object()) {
            const std::vector<sim::ObjectInfo> all = simulation.get_objects();
            const auto found = std::ranges::find(all, *faced, &sim::ObjectInfo::id);
            inventory.before = found != all.end() ? std::string(found->kind) : "";
        }
        for (const sim::Object& object : simulation.copy_held_objects(character_id_)) {
            // Skip what is inside a held object.
            if (object.owner != character_id_) {
                continue;
            }
            interface::HeldObject& held = inventory.objects.emplace_back();
            held.id = object.id;
            held.kind = object.kind;
            for (const auto& [name, value] : object.values) {
                held.carrying.push_back({.name = name, .value = format_value(value)});
            }
        }
        return inventory;
    }
    // Uses a held object in the next tick, on whatever the character faces if
    // anything.
    void use_held_object(sim::ObjectId object) {
        held_object_to_use_ = object;
    }
    void drop_object(sim::ObjectId object) {
        object_to_drop_ = object;
    }
    [[nodiscard]] bool is_capturing_mouse() const {
        return controls_.should_capture_mouse();
    }
    // The player stays until the host confirms.
    void set_leave_requested() {
        leave_requested_ = true;
    }

    void handle_event(const SDL_Event& event) {
        const std::vector<bindings::Press> presses = controls_.handle(event);
        if (map_open_) {
            map_camera_.rotate_by_mouse(controls_.take_mouse_movement(kMapLook));
        } else {
            camera_.rotate_by_mouse(controls_.take_mouse_movement(kLook));
        }
        for (const bindings::Press& press : presses) {
            handle_press(press);
        }
    }

    // Returns the input for the next tick, or nothing if a bot plays or the
    // character has not arrived.
    [[nodiscard]] std::optional<sim::Input> begin_tick() {
        if (!has_arrived()) {
            return std::nullopt;
        }
        previous_ = latest_;
        const sim::Simulation& simulation = connection_->get_simulation();
        feet_before_ = simulation.get_character(character_id_).feet;
        portals_before_ = simulation.count_portals_used(character_id_);
        return bot_ ? std::nullopt : std::optional(read_player_input());
    }

    void finish_tick(bool ticked) {
        if (ticked) {
            const bool waited = requested_feet_.has_value();
            const sim::Simulation& simulation = connection_->get_simulation();
            if (!has_arrived()) {
                // Still to come.
            } else if (waited) {
                if (std::exchange(awaiting_character_, false)) {
                    snap_to_simulation();
                    camera_.snap_behind(latest_.facing);
                }
                reset_camera();
            } else {
                latest_ = simulation.get_character(character_id_);
                if (simulation.count_portals_used(character_id_) != portals_before_) {
                    handle_portal_crossing(feet_before_);
                }
            }
            // In a replay, take the look from the recording.
            if (const std::optional<game::Look> look = connection_->find_look(character_id_)) {
                const bool jumped = look->jumped && look != latest_look_;
                previous_look_ = jumped || !latest_look_ ? look : latest_look_;
                latest_look_ = look;
                replay_jumped_ = replay_jumped_ || jumped;
            }
        }
        controls_.finish_tick();
    }

    void update_frame(float seconds, float tick_fraction) {
        for (const bindings::Press& press : controls_.update_holds(SDL_GetTicksNS())) {
            handle_press(press);
        }
        previously_drawn_ = drawn_;
        tick_fraction_ = tick_fraction;
        update_fades(seconds);
        const bindings::Push look = controls_.get_push(map_open_ ? kMapLook : kLook);
        if (latest_look_) {
            // In a replay, use the recorded look.
            focus_ = get_view_point().aim;
            jump_pending_ = std::exchange(replay_jumped_, false);
            if (!latest_look_->behind_portal) {
                crossed_portal_.reset();
            }
        } else if (map_open_) {
            // Keep the follow camera up to date for when the map closes.
            map_camera_.rotate_by_stick(look.x, look.y, seconds);
            follow_character(seconds);
            map_camera_.follow(FollowCamera::get_pivot(get_camera_subject()));
        } else {
            camera_.rotate_by_stick(look.x, look.y, seconds);
            follow_character(seconds);
        }

        // While the camera is still behind a doorway the character went through, the focus
        // may be inside a wall, so keep the last place.
        if (!crossed_portal_) {
            current_place_ = find_place(focus_);
        }

        update_land(renderer_, level_, meshes_, world::get_cell(focus_), deterministic_);

        drawn_ = interpolate_character();
        frame_jumped_ = jump_pending_;
        look_jumped_ = look_jumped_ || jump_pending_;
        jump_pending_ = false;
    }

    [[nodiscard]] render::Scene build_scene() const {
        // Measure from the sector being looked at, so the GPU's floats stay precise.
        const world::Position view = world::make_position(world::get_first_cell(focus_.sector));

        render::Scene scene;
        scene.jumped = frame_jumped_;
        scene.origin = {
            std::int64_t{view.sector.x} * world::kSectorSize,
            std::int64_t{view.sector.y} * world::kSectorSize,
            std::int64_t{view.sector.z} * world::kSectorSize,
        };
        const ViewPoint look = get_view_point();
        scene.camera.position = convert_to_render(world::get_offset(view, look.eye));
        scene.camera.target = convert_to_render(world::get_offset(view, look.aim));
        scene.camera.fov_y_radians += look.extra_fov;
        scene.background = kSky;
        if (level_.land) {
            scene.curve_radius = kPlanetRadius;
            scene.haze_distance = kHazeDistance;
            // See from one side of the land to the other.
            scene.camera.far = std::max(scene.camera.far, 3.0F * get_land_radius(*level_.land));
        }

        const world::Position eye = world::add_offset(
            view, {scene.camera.position.x, scene.camera.position.y, scene.camera.position.z});
        pieces_.update(view::make_piece_instances(meshes_));
        std::vector<render::Instance> body = create_character_instances(view);
        // Fade the character out when the camera is close, but not its shadow.
        const float shown = get_opacity_from(look.eye);
        for (render::Instance& instance : body) {
            if (instance.mesh.value != sphere_.value) {
                instance.coverage = shown;
            }
        }
        character_.update(set_origin(std::move(body), scene.origin));
        std::vector<render::Instance> character;
        if (crossed_portal_) {
            // The part of the character that is still on this side of the doorway.
            const world::Portal& portal = *crossed_portal_;
            if (is_in_doorway(portal, world::add_offset(world::get_entry_position(
                                                            portal, interpolate_character().feet),
                                                        kMiddle))) {
                std::ranges::move(
                    create_moving_instances([&](const sim::CharacterView& real) {
                        return create_body_instances(
                            view, world::get_entry_position(portal, real.feet),
                            world::rotate_quarters(real.facing, get_reverse_turn(portal)));
                    }),
                    std::back_inserter(character));
            }
        }
        crossing_copy_.update(set_origin(std::move(character), scene.origin));
        std::vector<render::Instance> others = create_lock_instances(view);
        std::ranges::move(create_other_characters(view), std::back_inserter(others));
        others_.update(set_origin(std::move(others), scene.origin));
        doorways_.update(set_origin(create_portal_instances(view), scene.origin));
        // In a roofed place the map replaces the world, which would hide it
        // (docs/map-view.md).
        if (is_showing_map() && is_roofed(interpolate_character().feet)) {
            places_.update(view::make_place_instances(meshes_));
            scene.view = view::make_view(meshes_, focus_, view, map_bit_);
            emerging_copy_.update({});
            scene.wires = wireframe_;
            return scene;
        }
        places_.update({});
        scene.view = view::make_view(meshes_, focus_, view, screen_bit_);
        const world::Position target = world::add_offset(
            view, {scene.camera.target.x, scene.camera.target.y, scene.camera.target.z});
        if (const std::optional<world::Portal> portal = find_visible_doorway(eye, target)) {
            scene.doorway_view = build_doorway_view(*portal, scene.camera, view, eye, target);
        } else {
            emerging_copy_.update({});
        }
        scene.wires = wireframe_;
        return scene;
    }

    [[nodiscard]] bool is_showing_map() const {
        return latest_look_ ? latest_look_->map_open : map_open_;
    }

    [[nodiscard]] bool is_roofed(const world::Position& feet) const {
        const view::Place place = find_place(world::add_offset(feet, kMiddle));
        return place && !world::is_open_to_sky(level_, *place);
    }

    [[nodiscard]] std::optional<world::Portal>
    find_visible_doorway(const world::Position& eye, const world::Position& target) const {
        const render::Vec3 ahead =
            render::normalize(convert_to_render(world::get_offset(eye, target)));
        std::optional<world::Portal> nearest;
        float nearest_away = kMaxSeeThroughDistance;
        for (const world::Portal& portal : portals_) {
            const world::Position middle =
                world::add_offset(portal.position, {0.0F, world::kPortalHeight * 0.5F, 0.0F});
            const render::Vec3 to_middle = convert_to_render(world::get_offset(eye, middle));
            const float away = std::sqrt(render::compute_dot(to_middle, to_middle));
            if (away >= nearest_away) {
                continue;
            }
            // Visible if any part is within the view angle, or the camera is right next to
            // it.
            const float off = std::acos(
                std::clamp(render::compute_dot(ahead, to_middle * (1.0F / std::max(away, 1.0e-3F))),
                           -1.0F, 1.0F));
            if (away > kDoorwayRadius && off > kMaxViewAngle + std::atan(kDoorwayRadius / away)) {
                continue;
            }
            nearest = portal;
            nearest_away = away;
        }
        return nearest;
    }

    // The view through a doorway, drawn from the camera moved through the
    // portal. `measured_from` is the origin of the main scene.
    [[nodiscard]] render::DoorwayView build_doorway_view(const world::Portal& portal,
                                                         const render::Camera& camera,
                                                         const world::Position& measured_from,
                                                         const world::Position& eye,
                                                         const world::Position& target) const {
        const world::Position far_eye = world::get_exit_position(portal, eye);
        const world::Position far_target = world::get_exit_position(portal, target);
        const world::Position view = world::make_position(world::get_first_cell(far_target.sector));

        render::DoorwayView through{
            .camera = camera,
            .origin =
                {
                    std::int64_t{view.sector.x} * world::kSectorSize,
                    std::int64_t{view.sector.y} * world::kSectorSize,
                    std::int64_t{view.sector.z} * world::kSectorSize,
                },
            .view = {},
            .doorway = get_doorway_transform(portal, measured_from),
        };
        through.camera.position = convert_to_render(world::get_offset(view, far_eye));
        through.camera.target = convert_to_render(world::get_offset(view, far_target));
        // Clip whatever lies between the camera and the doorway.
        world::Vec3 across = world::rotate_quarters({1.0F, 0.0F, 0.0F}, portal.facing);
        if (render::compute_dot(convert_to_render(across), convert_to_render(world::get_offset(
                                                               portal.position, eye))) > 0.0F) {
            across = across * -1.0F;
        }
        const render::Vec3 toward =
            convert_to_render(world::rotate_quarters(across, portal.quarter_turns));
        // Clip at the doorway's near face so nothing inside the doorway disappears from
        // both sides.
        const render::View::Plane plane{
            .normal = toward,
            .distance =
                render::compute_dot(toward, convert_to_render(world::get_offset(view, portal.to))) -
                (kDoorwayThickness * 0.5F),
        };

        // Show the part of the character that already sticks out of the far side.
        std::vector<render::Instance> things;
        if (!crossed_portal_ &&
            is_in_doorway(portal, world::add_offset(interpolate_character().feet, kMiddle))) {
            std::ranges::move(create_moving_instances([&](const sim::CharacterView& real) {
                                  return create_body_instances(
                                      view, world::get_exit_position(portal, real.feet),
                                      world::rotate_quarters(real.facing, portal.quarter_turns));
                              }),
                              std::back_inserter(things));
        }
        emerging_copy_.update(set_origin(std::move(things), through.origin));
        through.view = view::make_view(meshes_, far_target, view, through_bit_, plane);
        return through;
    }

    struct ViewPoint {
        world::Position eye;
        world::Position aim;
        float extra_fov = 0.0F;
    };

    // In a replay this comes from the recorded looks, blended between ticks.
    [[nodiscard]] ViewPoint get_view_point() const {
        if (map_open_) {
            const MapCamera::Shot shot = map_camera_.get_shot();
            return {.eye = shot.eye, .aim = shot.aim, .extra_fov = 0.0F};
        }
        if (!latest_look_) {
            const FollowCamera::Shot shot = camera_.get_shot();
            return {.eye = shot.eye, .aim = shot.aim, .extra_fov = shot.extra_fov};
        }
        constexpr float kWider = 10000.0F;
        const game::Look& from = previous_look_ ? *previous_look_ : *latest_look_;
        const game::Look& to = *latest_look_;
        const float t = std::clamp(tick_fraction_, 0.0F, 1.0F);
        const auto blend = [&](const game::Spot& a, const game::Spot& b) {
            const world::Position start = game::get_position(a);
            return world::add_offset(start, world::get_offset(start, game::get_position(b)) * t);
        };
        return {
            .eye = blend(from.eye, to.eye),
            .aim = blend(from.aim, to.aim),
            .extra_fov = (static_cast<float>(from.extra_fov) +
                          (static_cast<float>(to.extra_fov - from.extra_fov) * t)) /
                         kWider,
        };
    }

    // The view to send to the host with the next tick.
    [[nodiscard]] game::Look take_look() {
        constexpr float kWider = 10000.0F;
        const ViewPoint shot = get_view_point();
        return {
            .eye = game::make_spot(shot.eye),
            .aim = game::make_spot(shot.aim),
            .extra_fov = static_cast<std::int16_t>(
                std::clamp(std::lround(shot.extra_fov * kWider), -32000L, 32000L)),
            .behind_portal = crossed_portal_.has_value(),
            .jumped = std::exchange(look_jumped_, false),
            .map_open = map_open_,
        };
    }

    [[nodiscard]] std::vector<std::string> get_status() const {
        const world::Position feet = latest_.feet;
        // In the same form as --start.
        const world::Cell cell = world::get_cell(feet);
        const double cells_per_kilometre = 1000.0 * world::kCellsPerMetre;
        std::array<char, 96> sector{};
        std::snprintf(sector.data(), sector.size(), "sector (%d, %d, %d) + (%.1f, %.1f, %.1f)",
                      feet.sector.x, feet.sector.y, feet.sector.z,
                      static_cast<double>(feet.offset.x), static_cast<double>(feet.offset.y),
                      static_cast<double>(feet.offset.z));
        std::array<char, 64> along{};
        std::snprintf(along.data(), along.size(), "%.3f km east, %.3f km south",
                      cell.x / cells_per_kilometre, cell.z / cells_per_kilometre);
        std::vector<std::string> status = {sector.data(), along.data()};
        const sim::Simulation& simulation = connection_->get_simulation();
        const bool in = simulation.has_character(character_id_);
        if (in && (simulation.get_character(character_id_).modes & sim::kFlying) != 0) {
            status.emplace_back("flying");
        }
        const std::size_t held =
            in ? static_cast<std::size_t>(std::ranges::count(
                     simulation.get_held_objects(character_id_), "key", &sim::ObjectInfo::kind))
               : 0;
        const bool out = in && simulation.count_portals_used(character_id_) > 0;
        const std::string keys = "keys held: " + std::to_string(held);
        if (level_.land) {
            status.push_back(keys);
        } else {
            if (out) {
                status.emplace_back("you left by the way out: done");
            }
            const auto there = std::ranges::count(level_.objects, "key", &world::LevelObject::kind);
            if (there > 0) {
                status.push_back(keys + " of " + std::to_string(there));
            }
        }
        return status;
    }

    void show_wireframe(bool shown) {
        wireframe_ = shown;
    }

    void set_camera(float yaw, float pitch, float distance) {
        camera_.pin_to(yaw, pitch, distance);
        reset_camera();
    }

    void open_map() {
        if (!map_open_) {
            toggle_map();
        }
    }

    // Until the character is in the simulation.
    [[nodiscard]] bool is_arriving() const {
        return awaiting_character_;
    }

    // Draws the current sites. `fade` fades in the ones that were not drawn
    // before.
    void show_sites(bool fade) {
        std::vector<PieceGroup> pieces = shared_.level_meshes.pieces;
        for (PieceGroup& each : pieces) {
            // A site gets new meshes when its exterior is swapped for the whole
            // site, or back. That must not be seen, so go by its number.
            const auto shown = std::ranges::find(meshes_.pieces, each.site, &PieceGroup::site);
            if (shown != meshes_.pieces.end()) {
                each.shown = shown->shown;
            } else if (fade && each.site) {
                each.shown = 0.0F;
                fading_sites_.push_back({.number = *each.site, .progress = 0.0F});
            }
        }
        meshes_.pieces = std::move(pieces);
        std::erase_if(fading_sites_, [&](const FadingSite& appearing) {
            return std::ranges::find(meshes_.pieces, appearing.number, &PieceGroup::site) ==
                   meshes_.pieces.end();
        });
        // The indices of the spaces may have changed.
        current_place_ = std::nullopt;
        current_place_ = find_place(focus_);
    }

    [[nodiscard]] std::vector<render::Instance>
    create_instances_for_others(const world::Position& view) const {
        return create_character_instances(view);
    }

private:
    [[nodiscard]] std::vector<render::Instance>
    create_other_characters(const world::Position& view) const {
        std::vector<render::Instance> instances;
        for (const Seat* other : shared_.seats) {
            if (other != this) {
                std::ranges::move(other->create_instances_for_others(view),
                                  std::back_inserter(instances));
            }
        }
        // Characters without a seat move in straight lines between ticks.
        for (const Shared::OtherCharacter& other : shared_.other_characters) {
            const world::Vec3 step = world::get_offset(other.previous.feet, other.latest.feet);
            const bool jumped = std::hypot(step.x, step.y, step.z) > kMaxSmoothStep;
            const world::Position feet =
                jumped
                    ? other.latest.feet
                    : world::add_offset(other.previous.feet, step * std::min(tick_fraction_, 1.0F));
            std::ranges::move(create_body_instances(view, feet, other.latest.facing, other.color),
                              std::back_inserter(instances));
        }
        return instances;
    }

    // In metres.
    [[nodiscard]] static float get_land_radius(const world::Land& land) {
        return static_cast<float>(land.reach) * world::kCellSize *
               static_cast<float>(1U << static_cast<unsigned>(land.levels - 1));
    }

    // On a border between two places, or inside something solid, the current
    // place is kept.
    [[nodiscard]] view::Place find_place(const world::Position& point) const {
        if (current_place_ && world::is_inside(level_.spaces[*current_place_], point)) {
            return current_place_;
        }
        for (std::size_t i = 0; i < level_.spaces.size(); ++i) {
            if (world::is_inside(level_.spaces[i], point)) {
                return i;
            }
        }
        return world::is_inside(level_.sky, point) ? view::Place() : current_place_;
    }

    // Draws the character at its simulated position, without smoothing.
    void snap_to_simulation() {
        // If it has not arrived, keep the requested position.
        if (has_arrived()) {
            latest_ = connection_->get_simulation().get_character(character_id_);
        }
        previous_ = latest_;
        drawn_ = latest_;
    }

    // The character `tick_fraction_` of the way between the last two ticks.
    // Uses a Hermite curve so that jumps are drawn as smooth arcs.
    [[nodiscard]] sim::CharacterView interpolate_character() const {
        const float t = tick_fraction_;
        const world::Vec3 step = world::get_offset(previous_.feet, latest_.feet);
        if (t >= 1.0F || std::hypot(step.x, step.y, step.z) > kMaxSmoothStep) {
            return latest_;
        }
        const world::Vec3 leave = previous_.velocity * sim::kTickSeconds;
        const world::Vec3 arrive = latest_.velocity * sim::kTickSeconds;
        const world::Vec3 miss = ((leave + arrive) * 0.5F) - step;
        world::Vec3 along = step * t;
        if (std::hypot(miss.x, miss.y, miss.z) < kMaxCurveError) {
            const float t2 = t * t;
            const float t3 = t2 * t;
            along = (step * ((3.0F * t2) - (2.0F * t3))) + (leave * (t3 - (2.0F * t2) + t)) +
                    (arrive * (t3 - t2));
        }
        sim::CharacterView view = latest_;
        view.feet = world::add_offset(previous_.feet, along);
        view.velocity = (previous_.velocity * (1.0F - t)) + (latest_.velocity * t);
        const float from = std::atan2(previous_.facing.z, previous_.facing.x);
        float turn = std::atan2(latest_.facing.z, latest_.facing.x) - from;
        constexpr float kPi = std::numbers::pi_v<float>;
        if (turn > kPi) {
            turn -= 2.0F * kPi;
        } else if (turn < -kPi) {
            turn += 2.0F * kPi;
        }
        const float facing = from + (turn * t);
        view.facing = world::Vec3(std::cos(facing), 0.0F, std::sin(facing));
        return view;
    }

    void reset_to_start() {
        request_placement(start_);
    }

    void toggle_map() {
        map_open_ = !map_open_;
        if (map_open_) {
            map_camera_.open(FollowCamera::get_pivot(get_camera_subject()), camera_.get_yaw());
        }
        update_control_layers();
        jump_pending_ = true;
    }

    // The window's actions are handled in main.cpp, but listed so nothing else
    // uses their keys.
    void update_control_layers() {
        if (map_open_) {
            controls_.set_layers({&kWorldLayer, &kMapLayer, &kWindowLayer});
        } else {
            controls_.set_layers({&kWorldLayer, &kWindowLayer});
        }
    }

    // The host decides whether the player may fly.
    void toggle_flying() {
        const sim::Simulation& simulation = connection_->get_simulation();
        const bool flying = simulation.has_character(character_id_) &&
                            (simulation.get_character(character_id_).modes & sim::kFlying) != 0;
        connection_->ask(game::SetMode{.seat = seat_, .mode = sim::kFlying, .on = !flying});
    }

    // Asks the host to move the character to `feet`.
    void request_placement(const world::Position& feet) {
        connection_->ask(game::MoveCharacter{.seat = seat_, .feet = feet});
        // A remote host takes a while, so show it there already.
        requested_feet_ = feet;
        latest_.feet = feet;
        latest_.velocity = {};
        reset_camera();
    }

    // Allows for the character having moved a little since it was placed.
    [[nodiscard]] bool has_arrived() {
        constexpr float kNear = 4.0F;
        const sim::Simulation& simulation = connection_->get_simulation();
        if (!simulation.has_character(character_id_)) {
            return false;
        }
        if (requested_feet_) {
            const world::Vec3 offset =
                world::get_offset(*requested_feet_, simulation.get_character(character_id_).feet);
            if (std::hypot(offset.x, offset.z) >= kNear) {
                return false;
            }
            requested_feet_.reset();
        }
        return true;
    }

    [[nodiscard]] FollowCamera::Subject get_camera_subject() const {
        sim::CharacterView character = interpolate_character();
        std::optional<FollowCamera::Doorway> doorway;
        if (crossed_portal_) {
            // Follow the character as if it were still on the camera's side.
            const std::uint8_t back = get_reverse_turn(*crossed_portal_);
            character.feet = world::get_entry_position(*crossed_portal_, character.feet);
            character.velocity = world::rotate_quarters(character.velocity, back);
            character.facing = world::rotate_quarters(character.facing, back);
            character.ground_up = world::rotate_quarters(character.ground_up, back);
            doorway = FollowCamera::Doorway{
                .foot = crossed_portal_->position,
                .way = crossing_direction_,
            };
        } else if (const world::Portal* portal = find_doorway_ahead(character)) {
            doorway = FollowCamera::Doorway{
                .foot = portal->position,
                .way = get_way_through(*portal, character.feet),
            };
        }
        return {
            .feet = character.feet,
            .velocity = character.velocity,
            .facing = character.facing,
            .ground_up = character.on_ground ? std::optional(character.ground_up) : std::nullopt,
            .outdoors = !current_place_,
            .doorway = doorway,
        };
    }

    // Returns the portal the character will go through soon at its current
    // speed.
    [[nodiscard]] const world::Portal*
    find_doorway_ahead(const sim::CharacterView& character) const {
        const world::Position middle = world::add_offset(character.feet, kMiddle);
        const world::Position later = world::add_offset(
            middle,
            world::Vec3(character.velocity.x, 0.0F, character.velocity.z) * kDoorwayLookahead);
        for (const world::Portal& portal : portals_) {
            if (world::is_portal_crossed(portal, middle, later)) {
                return &portal;
            }
        }
        return nullptr;
    }

    // The horizontal direction through the doorway, away from `place`.
    [[nodiscard]] static world::Vec3 get_way_through(const world::Portal& portal,
                                                     const world::Position& place) {
        const world::Vec3 way = world::rotate_quarters({1.0F, 0.0F, 0.0F}, portal.facing);
        return get_distance_across(portal, place) < 0.0F ? way : way * -1.0F;
    }

    // True if part of the character is through the doorway.
    [[nodiscard]] static bool is_in_doorway(const world::Portal& portal,
                                            const world::Position& middle) {
        const world::Vec3 way = world::rotate_quarters({1.0F, 0.0F, 0.0F}, portal.facing);
        const float reach = sim::kCharacterRadius + 0.1F;
        return std::abs(get_distance_across(portal, middle)) < reach &&
               world::is_portal_crossed(portal, world::add_offset(middle, way * -reach),
                                        world::add_offset(middle, way * reach));
    }

    // Moves the camera through the doorway after the character, or at once if
    // it can no longer see the character through it.
    void follow_character(float seconds) {
        const world::Position eye = camera_.get_shot().eye;
        const FollowCamera::Subject followed = get_camera_subject();
        camera_.update(followed, seconds);
        keep_camera_out_of_walls(followed, seconds);
        if (crossed_portal_) {
            const world::Position new_eye = camera_.get_shot().eye;
            // The drawn character lags the simulated one, so it may not be through the
            // doorway yet.
            const world::Position middle = world::add_offset(followed.feet, kMiddle);
            const bool character_crossed = (get_distance_across(*crossed_portal_, middle) < 0.0F) !=
                                           (get_distance_across(*crossed_portal_, new_eye) < 0.0F);
            const bool crossed =
                world::is_portal_crossed(*crossed_portal_, eye, new_eye) ||
                world::is_portal_crossed(
                    *crossed_portal_, new_eye,
                    world::add_offset(new_eye, crossing_direction_ * kCameraPassDistance)) ||
                (character_crossed && !world::is_portal_crossed(*crossed_portal_, new_eye, middle));
            if (crossed) {
                camera_.move_through(*crossed_portal_);
                crossed_portal_.reset();
                jump_pending_ = true;
            }
        }
        focus_ = camera_.get_shot().aim;
    }

    // The camera stays behind and follows later, or jumps at once if it was
    // already behind or the portal cannot be found.
    void handle_portal_crossing(const world::Position& feet_before) {
        const world::Position feet = latest_.feet;
        const world::Portal* crossed = nullptr;
        for (const world::Portal& portal : portals_) {
            if (world::is_portal_crossed(
                    portal, world::add_offset(feet_before, kMiddle),
                    world::add_offset(world::get_entry_position(portal, feet), kMiddle))) {
                crossed = &portal;
                break;
            }
        }
        if (crossed == nullptr || crossed_portal_) {
            reset_camera();
            return;
        }
        crossed_portal_ = *crossed;
        crossing_direction_ = get_way_through(*crossed, world::add_offset(feet_before, kMiddle));
        previous_ = move_through(previous_, *crossed);
        drawn_ = move_through(drawn_, *crossed);
    }

    [[nodiscard]] static sim::CharacterView move_through(sim::CharacterView character,
                                                         const world::Portal& portal) {
        character.feet = world::get_exit_position(portal, character.feet);
        character.velocity = world::rotate_quarters(character.velocity, portal.quarter_turns);
        character.facing = world::rotate_quarters(character.facing, portal.quarter_turns);
        character.ground_up = world::rotate_quarters(character.ground_up, portal.quarter_turns);
        return character;
    }

    // Snaps twice: the first shows if the camera is outdoors, which changes the
    // framing of the second.
    void reset_camera() {
        jump_pending_ = true;
        snap_to_simulation();
        crossed_portal_.reset();
        camera_.snap_to(get_camera_subject());
        focus_ = camera_.get_shot().aim;
        current_place_ = find_place(focus_);
        camera_.snap_to(get_camera_subject());
        keep_camera_out_of_walls(get_camera_subject(), 0.0F);
        focus_ = camera_.get_shot().aim;
    }

    // Sweeps a ball from the character to the camera, now and a moment ahead,
    // and pulls the camera in so that it stays clear of walls.
    void keep_camera_out_of_walls(const FollowCamera::Subject& followed, float seconds) {
        if (crossed_portal_ || !connection_->get_simulation().has_character(character_id_)) {
            camera_.forget_walls();
            previous_pivot_.reset();
            return;
        }
        const sim::Simulation& simulation = connection_->get_simulation();
        const float room = FollowCamera::get_wall_clearance();
        const world::Position pivot = FollowCamera::get_pivot(followed);
        // With a wall close behind the character, raise the camera by the least that gives
        // enough room.
        constexpr float kRiseStep = 5.0F * std::numbers::pi_v<float> / 180.0F;
        float raised = 0.0F;
        float most_room = -1.0F;
        const int steps =
            static_cast<int>(std::floor((FollowCamera::get_max_raise() / kRiseStep) + 1.0e-3F));
        for (int step = 0; step <= steps; ++step) {
            const float rise = static_cast<float>(step) * kRiseStep;
            const world::Vec3 line = world::get_offset(pivot, camera_.get_raised_shot(rise).eye);
            const float distance =
                std::sqrt((line.x * line.x) + (line.y * line.y) + (line.z * line.z));
            const float wanted_room = std::min(FollowCamera::get_raise_clearance(), distance);
            const float clear = std::min(
                simulation.measure_clear_distance(character_id_, pivot, line, room), wanted_room);
            if (clear > most_room + 0.05F) {
                most_room = clear;
                raised = rise;
            }
            if (clear >= wanted_room - 0.01F) {
                break;
            }
        }
        camera_.raise(raised, seconds);
        const world::Vec3 out = world::get_offset(pivot, camera_.get_unobstructed_shot().eye);
        const float free = simulation.measure_clear_distance(character_id_, pivot, out, room);
        // Skip the look-ahead when standing still, after a jump of over 8 m, or when
        // heading into a wall.
        float ahead = free;
        if (previous_pivot_ && seconds > 0.0F) {
            const world::Vec3 moved = world::get_offset(*previous_pivot_, pivot) *
                                      (FollowCamera::get_wall_lookahead() / seconds);
            const float distance =
                std::sqrt((moved.x * moved.x) + (moved.y * moved.y) + (moved.z * moved.z));
            if (distance >= 0.05F && distance <= 8.0F &&
                simulation.measure_clear_distance(character_id_, pivot, moved, room) >=
                    distance - 0.1F) {
                ahead = simulation.measure_clear_distance(
                    character_id_, world::add_offset(pivot, moved), out, room);
            }
        }
        if (seconds > 0.0F) {
            previous_pivot_ = pivot;
        }
        camera_.keep_out_of_walls(pivot, free, ahead, seconds);
    }

    void update_fades(float seconds) {
        for (FadingSite& appearing : fading_sites_) {
            appearing.progress =
                ease::move_toward(appearing.progress, 1.0F, seconds / kFadeInSeconds);
            const auto piece =
                std::ranges::find(meshes_.pieces, appearing.number, &PieceGroup::site);
            if (piece != meshes_.pieces.end()) {
                piece->shown = ease::ease_in_out(appearing.progress);
            }
        }
        std::erase_if(fading_sites_,
                      [](const FadingSite& appearing) { return appearing.progress >= 1.0F; });
    }

    // Doors that are shut and keys that nobody holds, coloured by lock.
    [[nodiscard]] std::vector<render::Instance>
    create_lock_instances(const world::Position& view) const {
        std::vector<render::Instance> instances;
        const sim::Simulation& simulation = connection_->get_simulation();
        const sim::ObjectId usable = find_usable_object().value_or(0);
        for (const sim::ObjectInfo& object : simulation.get_objects()) {
            const bool door = object.kind == "door";
            if ((!door && object.kind != "key") || object.owner != 0) {
                continue;
            }
            const sim::Value* lock = simulation.get_value(object.id, "lock");
            const double* number = lock != nullptr ? std::get_if<double>(lock) : nullptr;
            const sim::Value* box = simulation.get_value(object.id, sim::kBox);
            const auto* size = box != nullptr ? std::get_if<world::Vec3>(box) : nullptr;
            if (number == nullptr || (door && size == nullptr)) {
                continue;
            }
            // Each lock of a dungeon has its own colour.
            const render::Color plain =
                kLockColours.at(static_cast<std::uint64_t>(*number) % kLockColours.size());
            const render::Color color = object.id == usable ? brighten(plain) : plain;
            const world::Vec3 half =
                door ? *size * 0.5F : world::Vec3(kKeySize, kKeySize, kKeySize);
            const world::Position middle = world::add_offset(
                object.position, door ? half : world::Vec3(0.0F, kKeyHeight, 0.0F));
            instances.push_back({
                .mesh = cube_,
                .transform =
                    render::make_transform(convert_to_render(world::get_offset(view, middle)), {},
                                           convert_to_render(half)),
                .color = color,
            });
        }
        return instances;
    }

    [[nodiscard]] std::vector<render::Instance>
    create_portal_instances(const world::Position& view) const {
        std::vector<render::Instance> instances;
        instances.reserve(portals_.size());
        for (const world::Portal& portal : portals_) {
            instances.push_back(
                {.mesh = cube_, .transform = get_doorway_transform(portal, view), .color = {}});
        }
        return instances;
    }

    // The transform of a unit cube to the doorway, measured from `view`.
    [[nodiscard]] static render::Mat4 get_doorway_transform(const world::Portal& portal,
                                                            const world::Position& view) {
        const render::Vec3 half(kDoorwayThickness * 0.5F, world::kPortalHeight * 0.5F,
                                world::kPortalWidth * 0.5F);
        const float turn = static_cast<float>(portal.facing) * -0.5F * std::numbers::pi_v<float>;
        const world::Position middle =
            world::add_offset(portal.position, {0.0F, world::kPortalHeight * 0.5F, 0.0F});
        return render::make_transform(
            convert_to_render(world::get_offset(view, middle)),
            render::Quat(0.0F, std::sin(turn * 0.5F), 0.0F, std::cos(turn * 0.5F)), half);
    }

    // A capsule, and a nose that shows the facing.
    [[nodiscard]] std::vector<render::Instance>
    create_body_instances(const world::Position& view, const world::Position& feet,
                          world::Vec3 facing, render::Color color = kCharacter) const {
        const render::Vec3 at = convert_to_render(world::get_offset(view, feet));
        const render::Vec3 whole(1.0F, 1.0F, 1.0F);
        const render::Vec3 middle = at + convert_to_render(kMiddle);
        const render::Vec3 nose =
            at + (convert_to_render(facing) * 0.36F) + render::Vec3(0.0F, 1.2F, 0.0F);
        // Turn the nose to the facing, using half-angle formulas.
        const float half_cos = std::sqrt(std::max(0.0F, (1.0F + facing.x) * 0.5F));
        const float half_sin = std::sqrt(std::max(0.0F, (1.0F - facing.x) * 0.5F));
        const render::Quat turned(0.0F, facing.z > 0.0F ? -half_sin : half_sin, 0.0F, half_cos);
        return {
            {
                .mesh = capsule_,
                .transform = render::make_transform(middle, {}, whole),
                .color = color,
            },
            {
                .mesh = cube_,
                .transform = render::make_transform(nose, turned, whole * 0.11F),
                .color = kNose,
            },
        };
    }

    // Builds instances with `parts` for this frame and the last, so that they
    // carry motion for the upscaler.
    template <typename Parts>
    [[nodiscard]] std::vector<render::Instance> create_moving_instances(const Parts& parts) const {
        std::vector<render::Instance> current = parts(drawn_);
        const std::vector<render::Instance> previous = parts(previously_drawn_);
        if (previous.size() == current.size()) {
            for (std::size_t i = 0; i < current.size(); ++i) {
                if (previous[i].mesh.value == current[i].mesh.value) {
                    current[i].previous_transform = previous[i].transform;
                }
            }
        }
        return current;
    }

    // Hidden when the camera is inside or almost, and solid from kWhole
    // metres.
    [[nodiscard]] float get_opacity_from(const world::Position& eye) const {
        constexpr float kGone = 0.1F;
        constexpr float kWhole = 0.5F;
        const world::Vec3 from_feet = world::get_offset(interpolate_character().feet, eye);
        // Measure from the surface of the capsule.
        const float low = sim::kCharacterRadius;
        const float high = sim::kCharacterRadius + (2.0F * sim::kCharacterHalfHeight);
        const float up = std::clamp(from_feet.y, low, high);
        const float away = std::sqrt((from_feet.x * from_feet.x) + (from_feet.z * from_feet.z) +
                                     ((from_feet.y - up) * (from_feet.y - up))) -
                           sim::kCharacterRadius;
        return ease::ease_in_out(std::clamp((away - kGone) / (kWhole - kGone), 0.0F, 1.0F));
    }

    // The body, and a shadow straight below that shows where a jump will land.
    [[nodiscard]] std::vector<render::Instance>
    create_character_instances(const world::Position& view) const {
        return create_moving_instances([&](const sim::CharacterView& character) {
            return create_character_parts(view, character);
        });
    }

    [[nodiscard]] std::vector<render::Instance>
    create_character_parts(const world::Position& view, const sim::CharacterView& character) const {
        const render::Vec3 feet = convert_to_render(world::get_offset(view, character.feet));
        std::vector<render::Instance> instances =
            create_body_instances(view, character.feet, character.facing);
        constexpr float kFrom = 0.3F;
        const world::Position knee = world::add_offset(character.feet, {0.0F, kFrom, 0.0F});
        if (const std::optional<float> drop =
                !connection_->get_simulation().has_character(character_id_)
                    ? std::nullopt
                    : connection_->get_simulation().measure_ground_below(character_id_, knee,
                                                                         24.0F)) {
            instances.push_back({
                .mesh = sphere_,
                .transform =
                    render::make_transform({feet.x, feet.y + kFrom - *drop + 0.03F, feet.z}, {},
                                           {sim::kCharacterRadius, 0.012F, sim::kCharacterRadius}),
                .color = kShadow,
            });
        }
        return instances;
    }

    // Returns whether the press was a zoom action.
    bool handle_zoom(const bindings::Press& press) {
        const bindings::Action* action = press.action;
        if (action == &kZoomIn || action == &kZoomOut) {
            if (!map_open_) {
                camera_.zoom(action == &kZoomIn ? press.amount : -press.amount);
            }
            return true;
        }
        if (action == &kMapZoomIn || action == &kMapZoomOut) {
            map_camera_.zoom(action == &kMapZoomIn ? press.amount : -press.amount);
            return true;
        }
        return false;
    }

    void handle_press(const bindings::Press& press) {
        const bindings::Action* action = press.action;
        if (handle_zoom(press) || press.count == 0) {
            // The wheel has not turned a whole notch yet.
            return;
        }
        if (action == &kLookBehind) {
            if (!map_open_) {
                camera_.start_swing_behind();
            }
        } else if (action == (map_open_ ? &kCloseMap : &kOpenMap)) {
            if (!bot_ && !latest_look_) {
                toggle_map();
            }
        } else if (action == &kFly && !bot_ && can_fly_) {
            toggle_flying();
        } else if (action == &kGoBack && !bot_ && can_fly_) {
            // Only those who may fly may move themselves.
            reset_to_start();
        } else if (action == &kUse) {
            use_requested_ = !map_open_;
        } else if (action == &kOpenInventory) {
            inventory_requested_ = !map_open_;
        } else if (action == &kLeave) {
            wants_to_leave_ = true;
        }
    }

    // Converts a push of the stick to a direction on the ground. It stays the
    // same while the camera turns by itself.
    [[nodiscard]] world::Vec3 get_heading(bindings::Push push) {
        const world::Vec3 way =
            steering_.steer(push.x, push.y, camera_.get_yaw(), camera_.get_total_rotation());
        // The camera is still on the other side of the portal, so turn the direction as the
        // portal does.
        return crossed_portal_ ? world::rotate_quarters(way, crossed_portal_->quarter_turns) : way;
    }

    [[nodiscard]] std::optional<sim::ObjectId> find_usable_object() const {
        const sim::Simulation& simulation = connection_->get_simulation();
        return !map_open_ && simulation.has_character(character_id_)
                   ? simulation.find_usable_object(character_id_)
                   : std::nullopt;
    }

    [[nodiscard]] sim::Input read_player_input() {
        if (map_open_) {
            use_requested_ = false;
            return {};
        }
        const world::Vec3 move = get_heading(controls_.get_push(kMove));

        sim::Input input;
        input.move_x = static_cast<std::int8_t>(std::lround(move.x * 127.0F));
        input.move_z = static_cast<std::int8_t>(std::lround(move.z * 127.0F));
        const bool jump = controls_.is_held(kJump);
        const bool down = controls_.is_held(kDown);
        input.buttons =
            static_cast<std::uint8_t>((jump ? sim::kJump : 0U) | (down ? sim::kDown : 0U));
        if (std::exchange(use_requested_, false)) {
            input.use = find_usable_object().value_or(0);
        } else if (held_object_to_use_ != 0) {
            // The object faced decides what happens, so it is the one used.
            const std::optional<sim::ObjectId> faced = find_usable_object();
            input.use = faced.value_or(held_object_to_use_);
            input.use_with = faced ? held_object_to_use_ : 0;
        }
        held_object_to_use_ = 0;
        input.drop = std::exchange(object_to_drop_, 0);
        return input;
    }

    Shared& shared_;
    render::Renderer& renderer_;
    HostConnection* connection_;
    // Set until the simulation has the character there.
    std::optional<world::Position> requested_feet_;
    // Set until the simulation first has the character.
    bool awaiting_character_ = false;
    std::uint64_t character_number_;
    std::string name_;
    const world::Level& level_;
    const std::deque<world::Portal>& portals_;
    std::optional<Device> device_;
    session::Seat seat_;
    sim::CharacterId character_id_;
    // As the current tick began.
    std::uint32_t portals_before_ = 0;
    bool deterministic_;
    bool bot_;
    bool use_requested_ = false;
    // Requests for the next tick.
    bool inventory_requested_ = false;
    sim::ObjectId held_object_to_use_ = 0;
    sim::ObjectId object_to_drop_ = 0;
    world::Position start_;
    world::Position feet_before_;
    // `progress` goes from 0 to 1.
    struct FadingSite {
        std::uint32_t number = 0;
        float progress = 0.0F;
    };
    std::vector<FadingSite> fading_sites_;
    bool wireframe_ = false;
    // The character after the last two ticks.
    sim::CharacterView previous_;
    sim::CharacterView latest_;
    float tick_fraction_ = 1.0F;
    // As drawn this frame and the last. Already moved through any portal the
    // character has crossed.
    sim::CharacterView drawn_;
    sim::CharacterView previously_drawn_;
    bool frame_jumped_ = false;
    bool jump_pending_ = false;
    // The camera has jumped since the last take_look.
    bool look_jumped_ = false;
    bool leave_requested_ = false;
    // The recorded looks of the last two ticks, in a replay.
    std::optional<game::Look> previous_look_;
    std::optional<game::Look> latest_look_;
    bool replay_jumped_ = false;

    world::Position focus_;
    FollowCamera camera_;
    bool map_open_ = false;
    MapCamera map_camera_;
    Steering steering_;
    // Set while the character has gone through a portal and the camera has
    // not.
    std::optional<world::Portal> crossed_portal_;
    // Of the last frame, to look for walls ahead.
    std::optional<world::Position> previous_pivot_;
    world::Vec3 crossing_direction_;
    bindings::Player controls_;
    bool wants_to_leave_ = false;
    bool can_fly_;

    view::Place current_place_;

    render::MeshId capsule_;
    render::MeshId cube_;
    render::MeshId sphere_;
    // See render::Instance::views.
    std::uint32_t screen_bit_;
    std::uint32_t through_bit_;
    std::uint32_t map_bit_;
    view::LevelMeshes meshes_;
    // Instances the renderer keeps between frames. Mutable because build_scene
    // updates them.
    mutable view::InstanceSet pieces_;
    mutable view::InstanceSet character_;
    mutable view::InstanceSet crossing_copy_;
    mutable view::InstanceSet others_;
    mutable view::InstanceSet emerging_copy_;
    mutable view::InstanceSet doorways_;
    mutable view::InstanceSet places_;
};

// One pane fills the screen, two are side by side, and more are in quarters.
std::vector<render::Pane> create_panes(std::size_t seats) {
    if (seats <= 1) {
        return {render::Pane{}};
    }
    std::vector<render::Pane> panes;
    for (std::size_t seat = 0; seat < seats; ++seat) {
        const bool right = seat % 2 == 1;
        const bool lower = seat >= 2;
        panes.push_back({
            .left = right ? 0.5F : 0.0F,
            .top = lower ? 0.5F : 0.0F,
            // The third of three gets the whole lower half.
            .width = seats == 3 && lower ? 1.0F : 0.5F,
            .height = seats == 2 ? 1.0F : 0.5F,
            .scene = {},
        });
    }
    return panes;
}

class LevelStage final : public Stage {
public:
    // `players` may log the first player in. With `replayed`, input is ignored
    // and players come from the recording.
    LevelStage(render::Renderer& renderer, std::unique_ptr<HostConnection> connection,
               PlayerSetup players, std::optional<std::filesystem::path> user_folder, bool bot,
               bool deterministic, bool replayed)
        : shared_{
              .renderer = renderer,
              .deterministic = deterministic,
              .bot = bot,
              .connection = std::move(connection),
              .level = {},
              .portals = {},
              .level_meshes = {},
              .land_pool = std::make_shared<view::LandPool>(),
              .capsule = renderer.add_mesh(
                  render::make_capsule(sim::kCharacterRadius, sim::kCharacterHalfHeight)),
              .cube = renderer.add_mesh(render::make_cube()),
              .sphere = renderer.add_mesh(render::make_sphere()),
              .seats = {},
              .other_characters = {},
          },
          player_setup_(std::move(players)), user_folder_(std::move(user_folder)),
          replayed_(replayed) {
        // The world is always the first message.
        messages_ = shared_.connection->take_messages();
        if (messages_.empty() || !std::holds_alternative<game::WorldInfo>(messages_.front())) {
            logging::log_error(kLog, "the host did not send its world");
            return;
        }
        shared_.level = std::get<game::WorldInfo>(std::move(messages_.front())).level;
        messages_.erase(messages_.begin());
        shared_.portals.assign(shared_.level.portals.begin(), shared_.level.portals.end());
        shared_.level_meshes = view::add_piece_meshes(renderer, shared_.level);
        // Sites are added to a copy of this whenever they change.
        base_level_ = shared_.level;
        base_piece_count_ = shared_.level_meshes.pieces.size();
        if (replayed_) {
            process_messages(false);
        } else {
            start_first_player();
        }
    }

    // True if a player is in or joining, or this is a replay.
    [[nodiscard]] bool has_started() const {
        return replayed_ || !seats_.empty() || joiner_.has_value();
    }

    // Sends the event to the seat that uses the device. With one player that
    // is every device.
    void handle_event(const SDL_Event& event) override {
        const std::optional<Device> device = get_device(event);
        if (!device) {
            return;
        }
        if (joiner_ && joiner_->device == *device) {
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                cancel_join();
            }
            return;
        }
        if (joiner_ && joiner_->page == Page::Device && can_claim_device(event) &&
            (seats_.size() == 1 || find_seat_with(*device) == nullptr)) {
            set_joiner_device(*joiner_, *device);
            return;
        }
        Seat* seat = find_seat_for(*device, is_press(event));
        if (seat == nullptr) {
            return;
        }
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED && seats_.size() > 1) {
            ask_to_leave(*seat);
            return;
        }
        seat->handle_event(event);
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED && seat->get_device() == device) {
            seat->set_device(std::nullopt);
        }
        open_requested_inventory();
    }

    // With several players, each line says whose it is.
    void fill_facts(interface::Facts& facts) const override {
        if (seats_.size() == 1) {
            facts.status = seats_.front()->get_status();
        } else {
            for (const std::unique_ptr<Seat>& seat : seats_) {
                for (const std::string& line : seat->get_status()) {
                    facts.status.push_back(seat->get_display_name() + ": " + line);
                }
            }
        }
        std::ranges::copy(shared_.connection->get_status(), std::back_inserter(facts.status));
        facts.may_add_player = can_add_player();
        if (const Seat* seat = get_inventory_seat()) {
            facts.inventory = seat->get_inventory();
            facts.inventory->whose = seats_.size() > 1 ? seat->get_display_name() : "";
        }
        if (!joiner_) {
            return;
        }
        const Joiner& joiner = *joiner_;
        interface::Joining& joining = facts.joining.emplace();
        joining.device = get_device_name(joiner.device);
        joining.told = joiner.message;
        joining.page = get_page_name(joiner.page);
        joining.busy = is_waiting();
        joining.account = joiner.account;
        joining.name = joiner.name;
        for (const SavedLogin& saved : joiner.saved_logins) {
            joining.accounts.push_back(saved.name);
        }
        for (const game::CharacterInfo& character : joiner.characters) {
            joining.characters.push_back({
                .number = character.number,
                .name = character.name,
                .done = character.sites_finished,
                .played = character.seconds_played,
                .playing = character.in_use,
            });
        }
    }

    [[nodiscard]] bool is_capturing_mouse() const override {
        return std::ranges::any_of(seats_,
                                   [](const auto& seat) { return seat->is_capturing_mouse(); });
    }

    [[nodiscard]] bool can_interface_take(const SDL_Event& event) const override {
        if (!joiner_) {
            // Only the player who opened the inventory controls it. The others play on.
            const Seat* seat = get_inventory_seat();
            return seat == nullptr || seats_.size() == 1 || !seat->get_device() ||
                   get_device(event) == seat->get_device();
        }
        if (joiner_->page == Page::Device) {
            return !can_claim_device(event);
        }
        if (!joiner_->device) {
            return true;
        }
        // Typing uses the keyboard, whatever they play with.
        const bool typing = joiner_->page == Page::Login || joiner_->page == Page::Name;
        const std::optional<Device> from = get_device(event);
        return from == joiner_->device || (typing && from == kKeyboard);
    }

    void handle_request(const interface::Request& request) override {
        if (std::holds_alternative<interface::AddPlayer>(request)) {
            if (can_add_player()) {
                start_joiner(std::nullopt).page = Page::Device;
            }
            return;
        }
        if (Seat* seat = get_inventory_seat()) {
            if (const auto* used = std::get_if<interface::UseObject>(&request)) {
                seat->use_held_object(used->id);
            } else if (const auto* dropped = std::get_if<interface::DropObject>(&request)) {
                seat->drop_object(dropped->id);
            } else if (std::holds_alternative<interface::CloseInventory>(request)) {
                inventory_seat_.reset();
            }
        }
        if (!joiner_) {
            return;
        }
        if (std::holds_alternative<interface::StayOut>(request)) {
            cancel_join();
            return;
        }
        // Ignore requests until the last one is answered.
        if (is_waiting()) {
            return;
        }
        Joiner& joiner = *joiner_;
        if (std::holds_alternative<interface::Back>(request)) {
            close_page(joiner);
        } else if (std::holds_alternative<interface::LoginPage>(request)) {
            open_page(joiner, Page::Login);
        } else if (const auto* saved = std::get_if<interface::LoginSaved>(&request)) {
            log_in_with_saved(joiner, saved->name);
        } else if (const auto* login = std::get_if<interface::Login>(&request)) {
            start_login(joiner, *login);
        } else if (!joiner.account.empty()) {
            handle_account_request(joiner, request);
        }
    }

    [[nodiscard]] bool is_finished() const override {
        return finished_;
    }

    [[nodiscard]] std::optional<std::string> take_tape() override {
        return shared_.connection->take_tape();
    }

    void replay_frame(std::string_view taped) override {
        shared_.connection->replay_frame(taped);
        process_messages(true);
    }

    [[nodiscard]] bool has_diverged() const override {
        return shared_.connection->has_diverged();
    }

    void run_tick() override {
        send_finished_proof();
        std::map<session::Seat, sim::Input> inputs;
        std::map<session::Seat, game::Look> looks;
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (const std::optional<sim::Input> input = seat->begin_tick()) {
                inputs[seat->get_seat()] = *input;
            }
            looks[seat->get_seat()] = seat->take_look();
        }
        shared_.connection->run_tick(inputs, looks);
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->finish_tick(true);
        }
        update_other_characters();
        process_messages(true);
    }

    void update_frame(float seconds, float tick_fraction) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->update_frame(seconds, tick_fraction);
        }
        open_requested_inventory();
        // The last player cannot leave this way.
        const auto leaver = std::ranges::find_if(
            seats_, [](const auto& seat) { return seat->take_leave_request(); });
        if (leaver != seats_.end() && seats_.size() > 1 && !shared_.bot) {
            ask_to_leave(**leaver);
        }
    }

    [[nodiscard]] std::vector<render::Pane> get_panes() const override {
        std::vector<render::Pane> panes = create_panes(seats_.size());
        for (std::size_t seat = 0; seat < seats_.size(); ++seat) {
            panes.at(seat).scene = seats_.at(seat)->build_scene();
        }
        return panes;
    }

    void show_wireframe(bool shown) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->show_wireframe(shown);
        }
        wireframe_ = shown;
    }

    void set_camera(float yaw, float pitch, float distance) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->set_camera(yaw, pitch, distance);
        }
    }

    void open_map() override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->open_map();
        }
    }

private:
    // Ignores stick drift and mouse movement.
    [[nodiscard]] static bool is_press(const SDL_Event& event) {
        return (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) ||
               event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
               event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    }

    // Escape and east go back, so they do not claim a device.
    [[nodiscard]] static bool can_claim_device(const SDL_Event& event) {
        return (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                event.key.key != SDLK_ESCAPE) ||
               (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                event.gbutton.button != SDL_GAMEPAD_BUTTON_EAST);
    }

    // One at a time, and not while someone is joining: the screen has one
    // interface.
    void open_requested_inventory() {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (seat->take_inventory_request() && !joiner_ && get_inventory_seat() == nullptr) {
                inventory_seat_ = seat->get_seat();
            }
        }
    }

    [[nodiscard]] Seat* get_inventory_seat() const {
        const auto found = std::ranges::find_if(
            seats_, [&](const auto& seat) { return seat->get_seat() == inventory_seat_; });
        return found == seats_.end() ? nullptr : found->get();
    }

    [[nodiscard]] bool can_add_player() const {
        return !replayed_ && !shared_.bot && !joiner_ && !seats_.empty() &&
               seats_.size() + pending_joins_.size() < render::kMaxPanes;
    }

    // A press gives the device to a player without one. Returns nothing for
    // the device of a player who is joining.
    [[nodiscard]] Seat* find_seat_for(Device device, bool pressed) const {
        if (std::ranges::any_of(pending_joins_,
                                [&](const auto& each) { return each.second == device; })) {
            return nullptr;
        }
        Seat* seat = seats_.size() == 1 ? seats_.front().get() : find_seat_with(device);
        if (seat == nullptr && pressed) {
            const auto free = std::ranges::find_if(
                seats_, [](const auto& each) { return !each->get_device().has_value(); });
            seat = free == seats_.end() ? nullptr : free->get();
        }
        if (seat != nullptr && pressed) {
            seat->set_device(device);
        }
        return seat;
    }

    // Gathers the characters that have no seat, keeping where each was in the
    // last tick.
    void update_other_characters() {
        const sim::Simulation& simulation = shared_.connection->get_simulation();
        std::vector<Shared::OtherCharacter> others;
        const auto add = [&](sim::CharacterId id, render::Color color) {
            const sim::CharacterView latest = simulation.get_character(id);
            const auto known =
                std::ranges::find(shared_.other_characters, id, &Shared::OtherCharacter::id);
            others.push_back({
                .id = id,
                .previous = known == shared_.other_characters.end() ? latest : known->latest,
                .latest = latest,
                .color = color,
            });
        };
        for (const sim::CharacterId id : simulation.get_characters()) {
            if (std::ranges::none_of(
                    seats_, [&](const auto& seat) { return seat->get_character_id() == id; })) {
                add(id, kCharacter);
            }
        }
        for (const sim::ObjectInfo& object : simulation.get_objects()) {
            if (simulation.has_character(object.id)) {
                add(object.id, kBaddie);
            }
        }
        shared_.other_characters = std::move(others);
    }

    // The pages of the join window (interface::Joining).
    enum class Page : std::uint8_t { Device, Accounts, Login, Characters, Name };
    [[nodiscard]] static const char* get_page_name(Page page) {
        switch (page) {
        case Page::Device:
            return "device";
        case Page::Accounts:
            return "accounts";
        case Page::Login:
            return "login";
        case Page::Characters:
            return "characters";
        case Page::Name:
            break;
        }
        return "name";
    }

    // A player who is logging in or joiner a character.
    struct Joiner {
        std::optional<Device> device;
        session::Seat seat = 0;
        Page page = Page::Accounts;
        std::vector<Page> previous_pages;
        std::string message;
        std::string account;
        std::string name;
        work::Task<account::Proof> pending_proof;
        std::string pending_name;
        bool remember = false;
        std::vector<SavedLogin> saved_logins;
        std::vector<game::CharacterInfo> characters;
    };

    // Runs ticks until `done` returns true, or gives up after ten seconds.
    // Returns whether it did.
    template <typename Done> bool run_ticks_until(Done done) {
        constexpr int kLongest = 600;
        process_messages(false);
        for (int tick = 0; tick < kLongest && !done(); ++tick) {
            shared_.connection->run_tick({}, {});
            shared_.connection->wait_for_tick();
            process_messages(false);
        }
        return done();
    }

    [[nodiscard]] session::Seat find_free_seat() const {
        session::Seat seat = 1;
        while (std::ranges::any_of(seats_,
                                   [&](const auto& each) { return each->get_seat() == seat; }) ||
               pending_joins_.contains(seat) || (joiner_ && joiner_->seat == seat)) {
            seat += 1;
        }
        return seat;
    }

    [[nodiscard]] static std::string_view get_device_name(std::optional<Device> device) {
        if (!device) {
            return {};
        }
        return device == kKeyboard ? "the keyboard" : "a gamepad";
    }

    [[nodiscard]] static std::string_view get_refusal_message(std::string_view reason) {
        if (reason == game::JoinRefused::kPlaying) {
            return "That character is being played.";
        }
        if (reason == game::JoinRefused::kNoName) {
            return "A name is 2 to 16 letters.";
        }
        return reason == game::JoinRefused::kNameTaken ? "That name is taken."
                                                       : "That character can't join now.";
    }

    // On a remote host with accounts, only admins may fly.
    [[nodiscard]] bool can_fly(session::Seat seat) const {
        if (!accounts_.enabled || shared_.connection->is_host_local()) {
            return true;
        }
        const auto flags = account_flags_.find(seat);
        return flags != account_flags_.end() &&
               std::ranges::find(flags->second, account::kAdmin) != flags->second.end();
    }

    // Lets the first player in, logs them in as requested at startup, or asks
    // who they are.
    void start_first_player() {
        if (!run_ticks_until([&] { return accounts_received_; })) {
            logging::log_error(kLog, "the host did not say whether it keeps accounts");
            return;
        }
        if (!accounts_.enabled) {
            ask_to_join(std::nullopt, find_free_seat(), std::nullopt, {});
            static_cast<void>(
                run_ticks_until([&] { return !seats_.empty() || pending_joins_.empty(); }));
            if (seats_.empty()) {
                logging::log_error(kLog, "the player could not join");
            }
        } else if (player_setup_.first.account) {
            join_as_requested(*player_setup_.first.account);
        } else if (player_setup_.can_ask) {
            static_cast<void>(start_joiner(std::nullopt));
        } else {
            logging::log_error(kLog,
                               "this world has accounts: use --login NAME, and --character NAME "
                               "to choose a character");
        }
    }

    // Returns whether the host accepted the login.
    [[nodiscard]] bool log_in_and_wait(session::Seat seat, const std::string& name,
                                       const account::Proof& proof) {
        login_answer_.reset();
        send_login(seat, name, proof, false, false);
        static_cast<void>(run_ticks_until([&] { return login_answer_.has_value(); }));
        login_attempt_.reset();
        return login_answer_.value_or(false);
    }

    struct LoginResult {
        bool succeeded = false;
        bool attempted = false;
    };

    // Tries the saved login, then the password given at startup.
    [[nodiscard]] LoginResult log_in_first_player(session::Seat seat, const std::string& name) {
        LoginResult known;
        const std::vector<SavedLogin> saved = load_logins(user_folder_, accounts_.realm);
        const auto kept = std::ranges::find(saved, name, &SavedLogin::name);
        if (kept != saved.end()) {
            known = {.succeeded = log_in_and_wait(seat, name, kept->proof), .attempted = true};
            // The host may refuse to look at a correct one for a while.
            if (!known.succeeded && !told_to_wait_) {
                remove_login(user_folder_, accounts_.realm, name);
            }
        }
        const std::optional<std::string> password = !known.succeeded && player_setup_.first.password
                                                        ? player_setup_.first.password()
                                                        : std::nullopt;
        if (password) {
            const account::Proof proof = account::make_proof(accounts_.realm, name, *password);
            known = {.succeeded = log_in_and_wait(seat, name, proof), .attempted = true};
        }
        return known;
    }

    // Falls back to asking the player if the login fails.
    void join_as_requested(const std::string& login) {
        const std::optional<std::string> name = account::normalize_name(login);
        if (!name) {
            logging::log_error(
                kLog,
                "{} is not a valid account name: use 3 to 24 letters, digits, hyphens "
                "or underscores",
                login);
            return;
        }
        const session::Seat seat = find_free_seat();
        const LoginResult known = log_in_first_player(seat, *name);
        if (known.succeeded) {
            join_first_player(seat, *name);
        } else if (player_setup_.can_ask) {
            Joiner& joiner = start_joiner(std::nullopt);
            if (joiner.page != Page::Login) {
                open_page(joiner, Page::Login);
            }
            joiner.name = *name;
            joiner.message = known.attempted ? "That's not the right password." : "";
        } else {
            logging::log_error(
                kLog, "{}",
                known.attempted
                    ? "wrong password"
                    : "this world has accounts: give the password as a line on standard input");
        }
    }

    // Joins as the requested character, else the account's first, else a new
    // one.
    void join_first_player(session::Seat seat, const std::string& account_name) {
        const std::optional<std::string>& wanted_name = player_setup_.first.character;
        shared_.connection->ask(game::ListCharacters{.seat = seat});
        static_cast<void>(run_ticks_until([&] { return received_characters_.has_value(); }));
        const std::vector<game::CharacterInfo> characters =
            std::exchange(received_characters_, {}).value_or({});
        auto chosen = characters.begin();
        if (wanted_name) {
            chosen = std::ranges::find_if(characters, [&](const game::CharacterInfo& each) {
                return account::is_same_name(each.name, *wanted_name);
            });
        }
        std::string name = wanted_name.value_or(account_name);
        if (!wanted_name && !name.empty()) {
            name.front() = static_cast<char>(std::toupper(name.front()));
        }
        if (chosen != characters.end()) {
            ask_to_join(std::nullopt, seat, chosen->number, {});
        } else {
            ask_to_join(std::nullopt, seat, std::nullopt, name);
        }
        static_cast<void>(
            run_ticks_until([&] { return !seats_.empty() || pending_joins_.empty(); }));
        if (seats_.empty()) {
            logging::log_error(kLog, "the player could not join as {}: {}", name, refusal_message_);
        }
    }

    // With no accounts they join at once, otherwise they log in.
    void set_joiner_device(Joiner& joiner, Device device) {
        if (seats_.size() == 1) {
            seats_.front()->release_device(device);
        }
        if (accounts_.enabled) {
            joiner.device = device;
            open_page(joiner, get_first_page(joiner));
            return;
        }
        const session::Seat seat = joiner.seat;
        joiner_.reset();
        ask_to_join(device, seat, std::nullopt, {});
    }

    [[nodiscard]] static Page get_first_page(const Joiner& joiner) {
        return joiner.saved_logins.empty() ? Page::Login : Page::Accounts;
    }

    Joiner& start_joiner(std::optional<Device> device) {
        inventory_seat_.reset();
        Joiner& joiner = joiner_.emplace();
        joiner.device = device;
        joiner.seat = find_free_seat();
        joiner.saved_logins = load_logins(user_folder_, accounts_.realm);
        joiner.page = get_first_page(joiner);
        return joiner;
    }

    [[nodiscard]] bool is_waiting() const {
        return joiner_ && (joiner_->pending_proof.is_started() ||
                           (login_attempt_ && login_attempt_->seat == joiner_->seat) ||
                           pending_joins_.contains(joiner_->seat));
    }

    // Can be called while a request is in progress. The host then forgets the
    // login and frees the seat.
    void cancel_join() {
        if (!joiner_) {
            return;
        }
        if (joiner_->page == Page::Device) {
            // The host does not know about them yet.
            joiner_.reset();
            return;
        }
        if (joiner_->pending_proof.is_started()) {
            abandoned_proofs_.push_back(std::move(joiner_->pending_proof));
        }
        pending_joins_.erase(joiner_->seat);
        if (login_attempt_ && login_attempt_->seat == joiner_->seat) {
            login_attempt_.reset();
        }
        shared_.connection->ask(game::Leave{.seat = joiner_->seat});
        joiner_.reset();
        finished_ = seats_.empty() && pending_joins_.empty();
    }

    static void open_page(Joiner& joiner, Page page) {
        joiner.previous_pages.push_back(joiner.page);
        joiner.page = page;
        joiner.message.clear();
    }

    void handle_account_request(Joiner& joiner, const interface::Request& request) {
        if (const auto* existing = std::get_if<interface::Join>(&request)) {
            ask_to_join(joiner.device, joiner.seat, existing->character, {});
        } else if (std::holds_alternative<interface::NamePage>(request)) {
            open_page(joiner, Page::Name);
        } else if (const auto* created = std::get_if<interface::JoinNew>(&request)) {
            ask_to_join(joiner.device, joiner.seat, std::nullopt, created->name);
        }
    }

    // Closes the window from the first page. Going back from the characters
    // logs out.
    void close_page(Joiner& joiner) {
        if (joiner.previous_pages.empty()) {
            cancel_join();
            return;
        }
        joiner.message.clear();
        joiner.page = joiner.previous_pages.back();
        joiner.previous_pages.pop_back();
        if (joiner.page == Page::Device) {
            joiner.device.reset();
        }
        if (joiner.page != Page::Characters && !joiner.account.empty()) {
            joiner.account.clear();
            shared_.connection->ask(game::Leave{.seat = joiner.seat});
        }
    }

    void log_in_with_saved(const Joiner& joiner, std::string_view name) {
        const auto saved_login = std::ranges::find(joiner.saved_logins, name, &SavedLogin::name);
        if (saved_login != joiner.saved_logins.end()) {
            send_login(joiner.seat, saved_login->name, saved_login->proof, true, false);
        }
    }

    // Making the proof is slow, so it runs on another thread. The password
    // itself is never sent.
    void start_login(Joiner& joiner, const interface::Login& login) const {
        joiner.name = login.name;
        const std::optional<std::string> name = account::normalize_name(login.name);
        if (!name) {
            joiner.message = "A name is 3 to 24 letters, digits, hyphens or underscores.";
        } else if (login.password.empty()) {
            joiner.message = "Type a password.";
        } else {
            joiner.message.clear();
            joiner.remember = login.remember;
            joiner.pending_name = *name;
            joiner.pending_proof = work::start_task(
                [realm = accounts_.realm, name = *name, password = login.password] {
                    return account::make_proof(realm, name, password);
                });
        }
    }

    void send_finished_proof() {
        std::erase_if(abandoned_proofs_,
                      [](const work::Task<account::Proof>& each) { return each.is_ready(); });
        if (!joiner_) {
            return;
        }
        Joiner& joiner = *joiner_;
        if (joiner.pending_proof.is_ready()) {
            send_login(joiner.seat, joiner.pending_name, joiner.pending_proof.take(), false,
                       joiner.remember);
        }
    }

    // A login sent to the host and not answered yet.
    struct LoginAttempt {
        session::Seat seat = 0;
        std::string name;
        account::Proof proof{};
        bool was_saved = false;
        bool remember = false;
    };

    void send_login(session::Seat seat, const std::string& name, const account::Proof& proof,
                    bool saved, bool remember) {
        login_attempt_ = LoginAttempt{
            .seat = seat,
            .name = name,
            .proof = proof,
            .was_saved = saved,
            .remember = remember,
        };
        shared_.connection->ask(game::Login{.seat = seat, .name = name, .proof = proof});
        process_messages(true);
    }

    void handle_login_answer(session::Seat seat, bool accepted, bool wait) {
        if (!login_attempt_ || login_attempt_->seat != seat) {
            return;
        }
        const LoginAttempt attempt = *login_attempt_;
        login_attempt_.reset();
        login_answer_ = accepted;
        told_to_wait_ = wait;
        if (!joiner_ || joiner_->seat != seat) {
            return;
        }
        Joiner& joiner = *joiner_;
        if (accepted) {
            if (attempt.remember) {
                save_login(user_folder_, accounts_.realm, attempt.name, attempt.proof);
            }
            joiner.account = attempt.name;
            if (joiner.page != Page::Characters) {
                open_page(joiner, Page::Characters);
            }
            joiner.message.clear();
            joiner.characters.clear();
            shared_.connection->ask(game::ListCharacters{.seat = seat});
            return;
        }
        if (attempt.was_saved && !wait) {
            // The password has changed.
            remove_login(user_folder_, accounts_.realm, attempt.name);
            std::erase_if(joiner.saved_logins,
                          [&](const SavedLogin& each) { return each.name == attempt.name; });
        }
        if (joiner.saved_logins.empty()) {
            // The accounts page would be empty.
            std::erase(joiner.previous_pages, Page::Accounts);
            joiner.page = Page::Login;
        } else if (joiner.page != Page::Login) {
            open_page(joiner, Page::Login);
        }
        joiner.account.clear();
        joiner.name = attempt.name;
        if (wait) {
            joiner.message = "Too many wrong tries. Try again in a minute.";
            return;
        }
        joiner.message = attempt.was_saved
                             ? "The saved password is no longer right. Type the new one."
                             : "That's not the right password.";
    }

    [[nodiscard]] bool is_anyone_arriving() const {
        return std::ranges::any_of(seats_, [](const auto& seat) { return seat->is_arriving(); });
    }

    [[nodiscard]] Seat* find_seat_with(Device device) const {
        const auto found = std::ranges::find_if(
            seats_, [&](const auto& each) { return each->get_device() == device; });
        return found == seats_.end() ? nullptr : found->get();
    }

    // Joins as an existing character, or a new one called `name`.
    void ask_to_join(std::optional<Device> device, session::Seat seat,
                     std::optional<std::uint64_t> character, std::string name) {
        pending_joins_[seat] = device;
        shared_.connection->ask(
            game::Join{.seat = seat, .character = character, .name = std::move(name)});
        process_messages(true);
    }

    void handle_welcome(const game::Welcome& welcome) {
        // In a replay, everyone who was let in then is let in.
        const auto pending = pending_joins_.find(welcome.seat);
        if (pending == pending_joins_.end() && !replayed_) {
            return;
        }
        const std::optional<Device> device =
            pending == pending_joins_.end() ? std::nullopt : pending->second;
        if (pending != pending_joins_.end()) {
            pending_joins_.erase(pending);
        }
        // Keep the seats sorted, since that is the order of the panes.
        const auto after = std::ranges::find_if(
            seats_, [&](const auto& each) { return each->get_seat() > welcome.seat; });
        Seat& joined =
            **seats_.insert(after, std::make_unique<Seat>(shared_, welcome, can_fly(welcome.seat)));
        joined.set_device(device);
        joined.show_wireframe(wireframe_);
        update_seats();
        if (joiner_ && joiner_->seat == welcome.seat) {
            joiner_.reset();
        }
    }

    void handle_refusal(const game::JoinRefused& refusal) {
        if (pending_joins_.erase(refusal.seat) == 0) {
            return;
        }
        refusal_message_ = get_refusal_message(refusal.reason);
        if (joiner_ && joiner_->seat == refusal.seat) {
            joiner_->message = refusal_message_;
            if (joiner_->page == Page::Characters) {
                shared_.connection->ask(game::ListCharacters{.seat = refusal.seat});
            }
        }
    }

    void ask_to_leave(Seat& seat) {
        seat.set_leave_requested();
        shared_.connection->ask(game::Leave{.seat = seat.get_seat()});
        process_messages(true);
    }

    void remove_seat(session::Seat seat) {
        if (std::erase_if(seats_, [&](const auto& each) { return each->get_seat() == seat; }) > 0) {
            update_seats();
        }
    }

    void update_seats() {
        shared_.seats.clear();
        for (const std::unique_ptr<Seat>& seat : seats_) {
            shared_.seats.push_back(seat.get());
            seat->set_camera_jumped();
        }
    }

    // Handles everything the host has sent. During play, the meshes of new
    // sites are built on another thread and added when a frame has time.
    void process_messages(bool fade) {
        const bool aside = fade && !shared_.deterministic;
        std::vector<world::Box> holes;
        if (!aside) {
            finish_pending_sites(holes, true);
        }
        // Handling a refusal asks a local host for more, which answers at once, so repeat
        // until nothing is left.
        for (std::vector<session::HostMessage> messages = take_messages(); !messages.empty();
             messages = take_messages()) {
            handle_messages(messages, holes, aside);
        }
        finish_pending_sites(holes, false);
        update_land_holes(holes, fade);
    }

    // A placed site whose meshes are being built.
    struct PendingSite {
        game::SiteShown placed;
        work::Task<view::SiteMeshes> meshes;
    };

    void add_site(const game::SiteShown& site, std::vector<world::Box>& holes, bool aside) {
        // Replace a pending site with the same number.
        forget_pending_site(site.site.number);
        if (!aside) {
            insert_site(site, view::make_site_meshes(site.site.dungeon), holes);
            return;
        }
        pending_sites_.push_back({
            .placed = site,
            .meshes = work::start_task(
                [made = site.site.dungeon] { return view::make_site_meshes(made); }),
        });
    }

    // Adds pending sites in the order they were placed. With `all`, waits for
    // every one instead of stopping when the frame is out of time.
    void finish_pending_sites(std::vector<world::Box>& holes, bool all) {
        while (!pending_sites_.empty() &&
               (all || (pending_sites_.front().meshes.is_ready() && work::can_begin(kSiteWork)))) {
            const work::ItemTimer timed(kSiteWork);
            insert_site(pending_sites_.front().placed, pending_sites_.front().meshes.take(), holes);
            pending_sites_.pop_front();
        }
    }

    // Lets the unfinished work run out by itself.
    void forget_pending_site(std::uint32_t number) {
        for (auto each = pending_sites_.begin(); each != pending_sites_.end();) {
            if (each->placed.site.number == number) {
                abandoned_sites_.push_back(std::move(each->meshes));
                each = pending_sites_.erase(each);
            } else {
                ++each;
            }
        }
        std::erase_if(abandoned_sites_, [](const auto& made) { return made.is_ready(); });
    }

    // Reuses the mesh of a removed site if there is one.
    [[nodiscard]] render::MeshId add_site_mesh(render::PackedMesh mesh_data) {
        if (spare_meshes_.empty()) {
            return shared_.renderer.add_mesh(std::move(mesh_data));
        }
        const render::MeshId mesh = spare_meshes_.back();
        spare_meshes_.pop_back();
        shared_.renderer.replace_mesh(mesh, std::move(mesh_data));
        return mesh;
    }

    // Replaces any site with the same number.
    void insert_site(const game::SiteShown& placed, view::SiteMeshes meshes,
                     std::vector<world::Box>& holes) {
        remove_site(placed.site.number, holes);
        ShownSite shown{
            .site = placed.site,
            .origin = meshes.origin,
            .pieces = {},
            .places = {},
        };
        for (render::PackedMesh& mesh : meshes.pieces) {
            shown.pieces.push_back(add_site_mesh(std::move(mesh)));
        }
        for (render::PackedMesh& mesh : meshes.places) {
            shown.places.push_back(add_site_mesh(std::move(mesh)));
        }
        sites_.insert_or_assign(placed.site.number, std::move(shown));
        rebuild_level();
        holes.push_back(placed.site.hole);
    }

    void remove_site(std::uint32_t number, std::vector<world::Box>& holes) {
        const auto found = sites_.find(number);
        if (found == sites_.end()) {
            return;
        }
        const auto spare = [&](render::MeshId mesh) {
            shared_.renderer.replace_mesh(mesh, render::PackedMesh{});
            spare_meshes_.push_back(mesh);
        };
        std::ranges::for_each(found->second.pieces, spare);
        std::ranges::for_each(found->second.places, spare);
        holes.push_back(found->second.site.hole);
        sites_.erase(found);
        rebuild_level();
    }

    // Builds the level again from the base level and the sites.
    void rebuild_level() {
        world::Level level = base_level_;
        shared_.portals.assign(level.portals.begin(), level.portals.end());
        shared_.level_meshes.pieces.resize(base_piece_count_);
        for (const auto& [number, shown] : sites_) {
            if (level.land) {
                level.land->holes.push_back(shown.site.hole);
            }
            places::add_spaces(level, shown.site.dungeon);
            std::ranges::copy(shown.site.dungeon.portals, std::back_inserter(shared_.portals));
            shared_.level_meshes.pieces.push_back({
                .meshes = shown.pieces,
                .place_meshes = shown.places,
                .origin = shown.origin,
                .site = number,
            });
        }
        shared_.level = std::move(level);
    }

    [[nodiscard]] std::vector<session::HostMessage> take_messages() {
        std::vector<session::HostMessage> messages = std::exchange(messages_, {});
        std::ranges::move(shared_.connection->take_messages(), std::back_inserter(messages));
        return messages;
    }

    void handle_messages(const std::vector<session::HostMessage>& messages,
                         std::vector<world::Box>& holes, bool aside) {
        for (const session::HostMessage& each : messages) {
            if (const auto* welcome = std::get_if<game::Welcome>(&each)) {
                handle_welcome(*welcome);
            } else if (const auto* refusal = std::get_if<game::JoinRefused>(&each)) {
                handle_refusal(*refusal);
            } else if (const auto* left = std::get_if<session::SeatCleared>(&each)) {
                remove_seat(left->seat);
            } else if (const auto* list = std::get_if<game::CharacterList>(&each)) {
                received_characters_ = list->characters;
                if (joiner_ && joiner_->seat == list->seat) {
                    joiner_->characters = list->characters;
                }
            } else if (const auto* accounts = std::get_if<game::AccountsInfo>(&each)) {
                // Mix in the host's key, so that a login sent to an impostor is useless on
                // the real host.
                accounts_ = *accounts;
                accounts_.realm = account::make_client_realm(
                    accounts->realm, shared_.connection->get_host_key().value_or(net::Key()));
                accounts_received_ = true;
            } else if (const auto* in = std::get_if<game::LoginAccepted>(&each)) {
                account_flags_[in->seat] = in->flags;
                handle_login_answer(in->seat, true, false);
            } else if (const auto* denied = std::get_if<game::LoginDenied>(&each)) {
                handle_login_answer(denied->seat, false, denied->wait);
            } else if (const auto* site = std::get_if<game::SiteShown>(&each)) {
                // The sites around a new character must be there from the start.
                add_site(*site, holes, aside && !is_anyone_arriving());
            } else if (const auto* removed = std::get_if<game::SiteHidden>(&each)) {
                forget_pending_site(removed->number);
                remove_site(removed->number, holes);
            }
        }
    }

    // Shows new sites and rebuilds the land where it was cut.
    void update_land_holes(const std::vector<world::Box>& holes, bool fade) {
        if (!holes.empty()) {
            std::vector<view::LevelMeshes*> views;
            for (const std::unique_ptr<Seat>& seat : seats_) {
                seat->show_sites(fade && !seat->is_arriving());
                views.push_back(&seat->get_meshes());
            }
            for (const world::Box& hole : holes) {
                view::rebuild_land(shared_.renderer, shared_.level, views, hole);
            }
        }
    }

    Shared shared_;
    // Sorted by number, which is the order of the panes.
    std::vector<std::unique_ptr<Seat>> seats_;
    PlayerSetup player_setup_;
    std::optional<std::filesystem::path> user_folder_;
    bool replayed_ = false;
    // The realm is mixed with the host's key (account::realm_at).
    game::AccountsInfo accounts_;
    bool accounts_received_ = false;
    std::map<session::Seat, std::vector<std::string>> account_flags_;
    std::optional<Joiner> joiner_;
    std::optional<session::Seat> inventory_seat_;
    // Work that was cancelled but has not finished.
    std::vector<work::Task<account::Proof>> abandoned_proofs_;
    std::deque<PendingSite> pending_sites_;
    std::vector<work::Task<view::SiteMeshes>> abandoned_sites_;
    // The level without any sites, and the number of meshes it has.
    struct ShownSite {
        places::PlacedSite site;
        world::Cell origin;
        std::vector<render::MeshId> pieces;
        std::vector<render::MeshId> places;
    };
    world::Level base_level_;
    std::size_t base_piece_count_ = 0;
    std::map<std::uint32_t, ShownSite> sites_;
    std::vector<render::MeshId> spare_meshes_;
    // The latest answers from the host.
    std::optional<LoginAttempt> login_attempt_;
    std::optional<bool> login_answer_;
    // The host limits how often it checks passwords.
    bool told_to_wait_ = false;
    std::optional<std::vector<game::CharacterInfo>> received_characters_;
    std::string refusal_message_;
    // Set if the first player cancels.
    bool finished_ = false;
    // Players waiting for the host to let them in, and their devices.
    std::map<session::Seat, std::optional<Device>> pending_joins_;
    std::vector<session::HostMessage> messages_;
    bool wireframe_ = false;
};

} // namespace

namespace {

std::unique_ptr<Stage> create_stage(render::Renderer& renderer,
                                    std::unique_ptr<HostConnection> connection,
                                    const PlayerSetup& players,
                                    std::optional<std::filesystem::path> user_folder, bool bot,
                                    bool deterministic, bool replayed = false) {
    if (!connection) {
        return nullptr;
    }
    auto stage = std::make_unique<LevelStage>(renderer, std::move(connection), players,
                                              std::move(user_folder), bot, deterministic, replayed);
    if (!stage->has_started()) {
        return nullptr;
    }
    return stage;
}

std::unique_ptr<Stage> create_level_stage(render::Renderer& renderer, const game::Recipe& recipe,
                                          const HostOptions& options, bool bot,
                                          bool deterministic) {
    std::unique_ptr<session::Server> host = create_level_host(recipe, bot);
    if (!host) {
        return nullptr;
    }
    return create_stage(renderer, connect_to_local_host(std::move(host), options), {},
                        options.user_folder, bot, deterministic);
}

} // namespace

std::unique_ptr<Stage> make_dungeon_stage(render::Renderer& renderer, bool bot,
                                          const HostOptions& options) {
    return create_level_stage(renderer, game::make_first_dungeon_recipe(), options, bot, true);
}

std::unique_ptr<Stage> make_generated_stage(render::Renderer& renderer, std::uint64_t seed,
                                            world::Cell shape, bool bot,
                                            const HostOptions& options) {
    return create_level_stage(renderer, game::make_generated_dungeon_recipe(seed, shape), options,
                              bot, true);
}

std::unique_ptr<Stage> make_land_stage(render::Renderer& renderer, int levels, bool deterministic,
                                       const HostOptions& options) {
    return create_level_stage(renderer, game::make_trial_land_recipe(levels), options, false,
                              deterministic);
}

std::unique_ptr<Stage> make_world_stage(render::Renderer& renderer, const WorldSetup& setup,
                                        bool* already_open) {
    std::unique_ptr<session::Server> host = create_world_host(setup, already_open);
    if (!host) {
        return nullptr;
    }
    return create_stage(renderer, connect_to_local_host(std::move(host), setup.host), setup.players,
                        setup.host.user_folder, false, setup.deterministic);
}

std::unique_ptr<Stage> make_connected_stage(render::Renderer& renderer,
                                            std::unique_ptr<HostConnection> connection,
                                            const PlayerSetup& players,
                                            std::optional<std::filesystem::path> user_folder,
                                            bool deterministic) {
    return create_stage(renderer, std::move(connection), players, std::move(user_folder), false,
                        deterministic);
}

std::unique_ptr<Stage> make_replay_stage(render::Renderer& renderer, std::string_view initial_tape,
                                         const std::string& map, bool deterministic) {
    return create_stage(renderer, create_replay_connection(initial_tape, map), {}, std::nullopt,
                        false, deterministic, true);
}

std::unique_ptr<Stage> make_joined_stage(render::Renderer& renderer, const JoinSetup& setup) {
    return make_connected_stage(renderer, connect_to_remote_host(setup), setup.players,
                                setup.user_folder, setup.deterministic);
}

} // namespace client
