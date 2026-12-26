#include "client/seat.h"

#include "client/controls.h"
#include "client/markers.h"
#include "ease/ease.h"
#include "logging/logging.h"
#include "world/spaces.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <exception>
#include <format>
#include <numbers>
#include <ranges>
#include <string_view>
#include <utility>
#include <variant>

namespace client {

namespace {

const logging::Tag kLog("client.seat");

// The name of the control that says where the camera points.
constexpr std::string_view kCameraControl = "camera";
constexpr render::Color kShadow{0.012F, 0.012F, 0.016F};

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
// The camera's ball is smaller than the room it wants by this, so that it does
// not scrape along every wall.
constexpr float kBallGap = 0.02F;
// The shortest path, in metres, along which the camera looks ahead.
constexpr float kMinLookahead = 0.1F;
// The camera sees through gaps of this radius, in metres. A place for it needs a
// wider one, or it would lose the character as soon as it is there.
constexpr float kSight = 0.05F;
constexpr float kClearSight = 0.2F;

// Movement between ticks is drawn as a jump if over kMaxSmoothStep metres, a
// line if it misses the speeds by over kMaxCurveError, and else a curve.
constexpr float kMaxCurveError = 0.03F;

// Signed: which side of the portal the point is on.
float get_distance_across(const world::Portal& portal, const world::Position& point) {
    const world::Vec3 offset = world::get_offset(portal.position, point);
    return portal.facing % 2U == 0 ? offset.x : offset.z;
}

std::uint8_t get_reverse_turn(const world::Portal& portal) {
    return static_cast<std::uint8_t>(4U - (portal.quarter_turns % 4U));
}

using bindings::Device;
using PieceGroup = view::LevelMeshes::PieceGroup;

constexpr float kFadeInSeconds = 2.0F;

// The radius of the planet the land is drawn curving on, and the distance over
// which haze hides it, in metres.
constexpr float kPlanetRadius = 1'000'000.0F;
constexpr float kHazeDistance = 40'000.0F;

render::Vec3 convert_to_render(world::Vec3 value) {
    return {value.x, value.y, value.z};
}

// Sets what the instances are measured from (render::Instance::origin).
std::vector<render::Instance> set_origin(std::vector<render::Instance> instances,
                                         const std::array<std::int64_t, 3>& at) {
    for (render::Instance& instance : instances) {
        instance.origin = at;
    }
    return instances;
}

// Returns the first of three free bits. There are enough for more than
// kMaxPanes seats.
std::uint32_t allocate_view_bits(StageState& state) {
    std::uint32_t first = 0;
    while ((state.used_view_bits & (7U << first)) != 0) {
        first += 3;
    }
    state.used_view_bits |= 7U << first;
    return first;
}

// In metres.
float get_land_radius(const world::Land& land) {
    return static_cast<float>(land.reach) * world::kCellSize *
           static_cast<float>(1U << static_cast<unsigned>(land.levels - 1));
}

// The horizontal direction through the doorway, away from `place`.
world::Vec3 get_way_through(const world::Portal& portal, const world::Position& place) {
    const world::Vec3 way = world::rotate_quarters({1.0F, 0.0F, 0.0F}, portal.facing);
    return get_distance_across(portal, place) < 0.0F ? way : way * -1.0F;
}

// True if a part of the character may be through the doorway, such as a hand
// or what it holds.
bool is_in_doorway(const world::Portal& portal, const world::Position& middle) {
    constexpr float kReach = 2.0F; // metres
    const world::Vec3 way = world::rotate_quarters({1.0F, 0.0F, 0.0F}, portal.facing);
    return std::abs(get_distance_across(portal, middle)) < kReach &&
           world::is_portal_crossed(portal, world::add_offset(middle, way * -kReach),
                                    world::add_offset(middle, way * kReach));
}

sim::CharacterView move_through(sim::CharacterView character, const world::Portal& portal) {
    character.feet = world::get_exit_position(portal, character.feet);
    character.velocity = world::rotate_quarters(character.velocity, portal.quarter_turns);
    character.facing = world::rotate_quarters(character.facing, portal.quarter_turns);
    character.ground_up = world::rotate_quarters(character.ground_up, portal.quarter_turns);
    return character;
}

// The transform of a unit cube to the doorway, measured from `view`.
render::Mat4 get_doorway_transform(const world::Portal& portal, const world::Position& view) {
    const render::Vec3 half(kDoorwayThickness * 0.5F, world::kPortalHeight * 0.5F,
                            world::kPortalWidth * 0.5F);
    const float turn = static_cast<float>(portal.facing) * -0.5F * std::numbers::pi_v<float>;
    const world::Position middle =
        world::add_offset(portal.position, {0.0F, world::kPortalHeight * 0.5F, 0.0F});
    return render::make_transform(
        convert_to_render(world::get_offset(view, middle)),
        render::Quat(0.0F, std::sin(turn * 0.5F), 0.0F, std::cos(turn * 0.5F)), half);
}

} // namespace

Seat::Seat(StageState& state, const game::Welcome& welcome, bool can_fly)
    : state_(state), renderer_(state.renderer), connection_(state.connection.get()),
      requested_feet_(welcome.feet), character_number_(welcome.number), name_(welcome.name),
      level_(state.level), portals_(state.portals), seat_(welcome.seat),
      character_id_(welcome.character), deterministic_(state.deterministic), bot_(state.bot),
      start_(welcome.start), focus_(world::add_offset(level_.start, {0.0F, kFocusHeight, 0.0F})),
      can_fly_(can_fly), cube_(state.cube), sphere_(state.sphere),
      screen_bit_(allocate_view_bits(state)), through_bit_(screen_bit_ + 1),
      map_bit_(screen_bit_ + 2),
      meshes_(view::add_view_meshes(state.renderer, state.level, state.level_meshes,
                                    state.land_pool, world::get_cell(welcome.feet),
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

Seat::~Seat() {
    try {
        view::release_land(renderer_, meshes_);
    } catch (const std::exception& error) {
        logging::log_error(kLog, "could not release the land: {}", error.what());
    }
    state_.used_view_bits &= ~(get_world_view_mask() | (1U << map_bit_));
}

std::uint32_t Seat::get_world_view_mask() const {
    return (1U << screen_bit_) | (1U << through_bit_);
}

std::string Seat::get_display_name() const {
    return name_.empty() ? "player " + std::to_string(character_number_) : name_;
}

void Seat::release_device(Device device) {
    controls_.release_all();
    if (device_ == device) {
        device_.reset();
    }
}

bool Seat::take_leave_request() {
    return std::exchange(wants_to_leave_, false) && !leave_requested_;
}

bool Seat::take_inventory_request() {
    return std::exchange(inventory_requested_, false);
}

interface::Inventory Seat::get_inventory() const {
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

bool Seat::is_capturing_mouse() const {
    return controls_.should_capture_mouse();
}

void Seat::handle_event(const SDL_Event& event) {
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

std::optional<sim::Input> Seat::begin_tick() {
    if (!has_arrived()) {
        return std::nullopt;
    }
    previous_ = latest_;
    const sim::Simulation& simulation = connection_->get_simulation();
    feet_before_ = simulation.get_character(character_id_).feet;
    travels_before_ = simulation.count_travels(character_id_);
    return bot_ ? std::nullopt : std::optional(read_player_input());
}

void Seat::finish_tick(bool ticked) {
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
            if (simulation.count_travels(character_id_) != travels_before_) {
                handle_travel(feet_before_);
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

void Seat::update_frame(float seconds, float tick_fraction, timing::Time now) {
    for (const bindings::Press& press : controls_.update_holds(now)) {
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

render::Scene Seat::build_scene() const {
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
            character.append_range(
                create_moving_instances([&](const sim::CharacterView& real, Frame frame) {
                    return create_body_instances(
                        view, world::get_entry_position(portal, real.feet),
                        world::rotate_quarters(real.facing, get_reverse_turn(portal)), frame);
                }));
            const render::Vec3 near = convert_to_render(get_way_through(portal, eye) * -1.0F);
            const world::Vec3 middle = world::get_offset(view, portal.position);
            remove_parts_behind(
                character,
                {.normal = near, .distance = render::compute_dot(near, convert_to_render(middle))});
        }
    }
    crossing_copy_.update(set_origin(std::move(character), scene.origin));
    std::vector<render::Instance> others = create_object_instances(view);
    others.append_range(create_other_characters(view));
    if (kMarkers.get()) {
        others.append_range(create_markers(state_, view));
    }
    others_.update(set_origin(std::move(others), scene.origin));
    doorways_.update(set_origin(create_portal_instances(view), scene.origin));
    // In a roofed place the map replaces the world, which would hide it
    // (docs/map-view.md).
    if (is_showing_map() && is_roofed(interpolate_character().feet)) {
        places_.update(view::make_place_instances(meshes_));
        scene.view = view::make_view(meshes_, focus_, view, map_bit_);
        emerging_copy_.update({});
        scene.wires = state_.debug_view == DebugView::Wireframe;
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
    scene.wires = state_.debug_view == DebugView::Wireframe;
    return scene;
}

bool Seat::is_showing_map() const {
    return latest_look_ ? latest_look_->map_open : map_open_;
}

bool Seat::is_roofed(const world::Position& feet) const {
    const view::Place place = find_place(world::add_offset(feet, kMiddle));
    return place && !world::is_open_to_sky(level_, *place);
}

std::optional<world::Portal> Seat::find_visible_doorway(const world::Position& eye,
                                                        const world::Position& target) const {
    const render::Vec3 ahead = render::normalize(convert_to_render(world::get_offset(eye, target)));
    std::optional<world::Portal> nearest;
    float nearest_away = kMaxSeeThroughDistance;
    for (const world::Portal& portal : find_doorways()) {
        const world::Position middle =
            world::add_offset(portal.position, {0.0F, world::kPortalHeight * 0.5F, 0.0F});
        const render::Vec3 to_middle = convert_to_render(world::get_offset(eye, middle));
        const float away = std::sqrt(render::compute_dot(to_middle, to_middle));
        if (away >= nearest_away) {
            continue;
        }
        // Visible if any part is within the view angle, or the camera is right next to
        // it.
        const float off = std::acos(std::clamp(
            render::compute_dot(ahead, to_middle * (1.0F / std::max(away, 1.0e-3F))), -1.0F, 1.0F));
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
render::DoorwayView Seat::build_doorway_view(const world::Portal& portal,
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
    if (render::compute_dot(convert_to_render(across),
                            convert_to_render(world::get_offset(portal.position, eye))) > 0.0F) {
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
        things.append_range(create_moving_instances([&](const sim::CharacterView& real,
                                                        Frame frame) {
            return create_body_instances(view, world::get_exit_position(portal, real.feet),
                                         world::rotate_quarters(real.facing, portal.quarter_turns),
                                         frame);
        }));
    }
    emerging_copy_.update(set_origin(std::move(things), through.origin));
    through.view = view::make_view(meshes_, far_target, view, through_bit_, plane);
    return through;
}

// In a replay this comes from the recorded looks, blended between ticks.
Seat::ViewPoint Seat::get_view_point() const {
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

game::Look Seat::take_look() {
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

std::vector<std::string> Seat::get_status() const {
    const world::Position feet = latest_.feet;
    // In the same form as --start.
    const world::Cell cell = world::get_cell(feet);
    const double cells_per_kilometre = 1000.0 * world::kCellsPerMetre;
    std::array<char, 96> sector{};
    std::snprintf(sector.data(), sector.size(), "sector (%d, %d, %d) + (%.1f, %.1f, %.1f)",
                  feet.sector.x, feet.sector.y, feet.sector.z, static_cast<double>(feet.offset.x),
                  static_cast<double>(feet.offset.y), static_cast<double>(feet.offset.z));
    std::array<char, 64> along{};
    std::snprintf(along.data(), along.size(), "%.3f km east, %.3f km south",
                  cell.x / cells_per_kilometre, cell.z / cells_per_kilometre);
    std::vector<std::string> status = {sector.data(), along.data()};
    const sim::Simulation& simulation = connection_->get_simulation();
    const bool in = simulation.has_character(character_id_);
    if (in && (simulation.get_character(character_id_).modes & sim::kFlying) != 0) {
        status.emplace_back("flying");
    }
    return status;
}

void Seat::set_camera(float yaw, float pitch, float distance) {
    camera_.pin_to(yaw, pitch, distance);
    reset_camera();
}

void Seat::open_map() {
    if (!map_open_) {
        toggle_map();
    }
}

void Seat::show_sites(bool fade) {
    std::vector<PieceGroup> pieces = state_.level_meshes.pieces;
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

std::vector<render::Instance> Seat::create_instances_for_others(const world::Position& view) const {
    return create_character_instances(view);
}

std::vector<render::Instance> Seat::create_other_characters(const world::Position& view) const {
    std::vector<render::Instance> instances;
    for (const Seat* other : state_.seats) {
        if (other != this) {
            instances.append_range(other->create_instances_for_others(view));
        }
    }
    const sim::ObjectId usable = find_usable_object().value_or(0);
    for (const StageState::OtherCharacter& other : state_.other_characters) {
        std::vector<render::Instance> parts =
            create_look_instances(state_, other.id, view, other.drawn.feet, other.drawn.facing);
        add_motion(parts, create_look_instances(state_, other.id, view, other.previously_drawn.feet,
                                                other.previously_drawn.facing, Frame::Last));
        if (other.id == usable) {
            brighten(parts);
        }
        instances.append_range(std::move(parts));
    }
    return instances;
}

// On a border between two places, or inside something solid, the current
// place is kept.
view::Place Seat::find_place(const world::Position& point) const {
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
void Seat::snap_to_simulation() {
    // If it has not arrived, keep the requested position.
    if (has_arrived()) {
        latest_ = connection_->get_simulation().get_character(character_id_);
    }
    previous_ = latest_;
    drawn_ = latest_;
}

// The character `tick_fraction_` of the way between the last two ticks.
// Uses a Hermite curve so that jumps are drawn as smooth arcs.
sim::CharacterView Seat::interpolate_character() const {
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

void Seat::reset_to_start() {
    request_placement(start_);
}

void Seat::toggle_map() {
    map_open_ = !map_open_;
    if (map_open_) {
        map_camera_.open(FollowCamera::get_pivot(get_camera_subject()), camera_.get_yaw());
    }
    update_control_layers();
    jump_pending_ = true;
}

// The window's actions are handled in main.cpp, but listed so nothing else
// uses their keys.
void Seat::update_control_layers() {
    if (map_open_) {
        controls_.set_layers({&kWorldLayer, &kMapLayer, &kWindowLayer});
    } else {
        controls_.set_layers({&kWorldLayer, &kWindowLayer});
    }
}

// The host decides whether the player may fly.
void Seat::toggle_flying() {
    const sim::Simulation& simulation = connection_->get_simulation();
    const bool flying = simulation.has_character(character_id_) &&
                        (simulation.get_character(character_id_).modes & sim::kFlying) != 0;
    connection_->ask(game::SetMode{.seat = seat_, .mode = sim::kFlying, .on = !flying});
}

// Asks the host to move the character to `feet`.
void Seat::request_placement(const world::Position& feet) {
    connection_->ask(game::MoveCharacter{.seat = seat_, .feet = feet});
    // A remote host takes a while, so show it there already.
    requested_feet_ = feet;
    latest_.feet = feet;
    latest_.velocity = {};
    reset_camera();
}

// Allows for the character having moved a little since it was placed.
bool Seat::has_arrived() {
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

FollowCamera::Subject Seat::get_camera_subject() const {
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
const world::Portal* Seat::find_doorway_ahead(const sim::CharacterView& character) const {
    const world::Position middle = world::add_offset(character.feet, kMiddle);
    const world::Position later = world::add_offset(
        middle, world::Vec3(character.velocity.x, 0.0F, character.velocity.z) * kDoorwayLookahead);
    for (const world::Portal& portal : portals_) {
        if (world::is_portal_crossed(portal, middle, later)) {
            return &portal;
        }
    }
    return nullptr;
}

// Moves the camera after the character, also through a doorway.
void Seat::follow_character(float seconds) {
    const FollowCamera::Subject followed = get_camera_subject();
    camera_.update(followed, seconds);
    move_camera_ball(followed, seconds);
    if (crossed_portal_) {
        const world::Vec3 past =
            world::get_offset(crossed_portal_->position, camera_.get_shot().eye);
        if ((past.x * crossing_direction_.x) + (past.z * crossing_direction_.z) >
            -kCameraPassDistance) {
            camera_.move_through(*crossed_portal_);
            crossed_portal_.reset();
            jump_pending_ = true;
        }
    }
    focus_ = camera_.get_shot().aim;
}

// The camera stays behind and follows later, or jumps at once if it was
// already behind or the portal cannot be found.
void Seat::handle_travel(const world::Position& feet_before) {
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

// Snaps twice: the first shows if the camera is outdoors, which changes the
// framing of the second.
void Seat::reset_camera() {
    jump_pending_ = true;
    snap_to_simulation();
    crossed_portal_.reset();
    camera_.snap_to(get_camera_subject());
    focus_ = camera_.get_shot().aim;
    current_place_ = find_place(focus_);
    camera_.snap_to(get_camera_subject());
    move_camera_ball(get_camera_subject(), 0.0F);
    focus_ = camera_.get_shot().aim;
}

// `width` is the radius of the gap that it needs to see through.
bool Seat::can_see(const world::Position& from, const world::Position& to, float width) const {
    const world::Vec3 line = world::get_offset(from, to);
    return connection_->get_simulation().measure_clear_distance(character_id_, from, line, width) >=
           std::hypot(line.x, line.y, line.z) - 0.05F;
}

// Returns the offset from `pivot` where a camera fits that wants to be at `out`.
// Beside a wall that is further along the wall, and otherwise in front of it.
world::Vec3 Seat::find_camera_room(const world::Position& pivot, world::Vec3 out) const {
    const sim::Simulation& simulation = connection_->get_simulation();
    const float room = FollowCamera::get_wall_clearance();
    const world::Position slid = simulation.move_ball(character_id_, pivot, out, room);
    if (can_see(pivot, slid, kClearSight)) {
        return world::get_offset(pivot, slid);
    }
    const float wanted = std::hypot(out.x, out.y, out.z);
    return out * (simulation.measure_clear_distance(character_id_, pivot, out, room) / wanted);
}

// With a wall close behind the character, returns the least rise that gives the
// camera enough room.
float Seat::find_camera_rise(const world::Position& pivot) const {
    constexpr float kRiseStep = 5.0F * std::numbers::pi_v<float> / 180.0F;
    float raised = 0.0F;
    float most_room = -1.0F;
    const int steps =
        static_cast<int>(std::floor((FollowCamera::get_max_raise() / kRiseStep) + 1.0e-3F));
    for (int step = 0; step <= steps; ++step) {
        const float rise = static_cast<float>(step) * kRiseStep;
        const world::Vec3 out = world::get_offset(pivot, camera_.get_raised_shot(rise).eye);
        const float wanted =
            std::min(FollowCamera::get_raise_clearance(), std::hypot(out.x, out.y, out.z));
        const world::Vec3 found = find_camera_room(pivot, out);
        const float clear = std::min(std::hypot(found.x, found.y, found.z), wanted);
        if (clear > most_room + 0.05F) {
            most_room = clear;
            raised = rise;
        }
        if (clear >= wanted - 0.01F) {
            break;
        }
    }
    return raised;
}

// Returns a place past the middle of the doorway that the camera has yet to go
// through, as high as `eye`. It does not depend on where the character went.
world::Position Seat::find_pass_goal(const world::Portal& portal,
                                     const world::Position& eye) const {
    constexpr float kPast = 1.0F;
    const float height = world::get_offset(portal.position, eye).y;
    return world::add_offset(portal.position,
                             (crossing_direction_ * kPast) + world::Vec3(0.0F, height, 0.0F));
}

// Moves the camera's ball towards where the camera wants to be, as far as walls
// let it and the character stays in sight.
void Seat::move_camera_ball(const FollowCamera::Subject& followed, float seconds) {
    const sim::Simulation& simulation = connection_->get_simulation();
    if (crossed_portal_ || !simulation.has_character(character_id_)) {
        // The walls that are known are on the character's side.
        camera_.raise(0.0F, seconds);
        const world::Position wanted = camera_.get_unobstructed_shot().eye;
        const world::Vec3 move =
            crossed_portal_
                ? camera_.calculate_pass(find_pass_goal(*crossed_portal_, wanted), seconds)
                : camera_.calculate_move(wanted, seconds);
        camera_.finish_move(world::add_offset(camera_.get_ball_position(), move), seconds);
        return;
    }
    const float room = FollowCamera::get_wall_clearance();
    const world::Position pivot = FollowCamera::get_pivot(followed);
    camera_.raise(find_camera_rise(pivot), seconds);
    const world::Vec3 out = world::get_offset(pivot, camera_.get_unobstructed_shot().eye);
    world::Vec3 to = find_camera_room(pivot, out);
    // Also find what will soon hide the character, unless it runs into a wall.
    const world::Vec3 path = followed.velocity * FollowCamera::get_wall_lookahead();
    const float length = std::hypot(path.x, path.y, path.z);
    if (length >= kMinLookahead &&
        simulation.measure_clear_distance(character_id_, pivot, path, room) >=
            length - kMinLookahead) {
        const world::Vec3 later = find_camera_room(world::add_offset(pivot, path), out);
        if (std::hypot(later.x, later.y, later.z) < std::hypot(to.x, to.y, to.z)) {
            to = later;
        }
    }
    const bool hidden = !can_see(pivot, camera_.get_ball_position(), kSight);
    hidden_seconds_ = hidden ? hidden_seconds_ + seconds : 0.0F;
    // A door may have closed between the two.
    constexpr float kLongestHidden = 0.6F;
    if (seconds <= 0.0F || hidden_seconds_ > kLongestHidden) {
        hidden_seconds_ = 0.0F;
        jump_pending_ = true;
        last_seen_ = pivot;
        camera_.put_ball_at(world::add_offset(pivot, find_camera_room(pivot, out)));
        return;
    }
    if (!hidden) {
        last_seen_ = pivot;
    }
    // Come round a corner as if pulled by a string.
    const world::Position goal = hidden ? last_seen_ : world::add_offset(pivot, to);
    camera_.finish_move(simulation.move_ball(character_id_, camera_.get_ball_position(),
                                             camera_.calculate_move(goal, seconds),
                                             std::max(0.05F, room - kBallGap)),
                        seconds);
}

void Seat::update_fades(float seconds) {
    for (FadingSite& appearing : fading_sites_) {
        appearing.progress = ease::move_toward(appearing.progress, 1.0F, seconds / kFadeInSeconds);
        const auto piece = std::ranges::find(meshes_.pieces, appearing.number, &PieceGroup::site);
        if (piece != meshes_.pieces.end()) {
            piece->shown = ease::ease_in_out(appearing.progress);
        }
    }
    std::erase_if(fading_sites_,
                  [](const FadingSite& appearing) { return appearing.progress >= 1.0F; });
}

// The objects that lie in the world. Those with bodies move, and are drawn
// apart.
std::vector<render::Instance> Seat::create_object_instances(const world::Position& view) const {
    std::vector<render::Instance> instances;
    const sim::ObjectId usable = find_usable_object().value_or(0);
    for (const auto& [id, object] : state_.lying_objects.get_all()) {
        std::vector<render::Instance> parts = create_look_instances(state_, id, view, object.drawn);
        if (object.drawn != object.previously_drawn) {
            add_motion(parts, create_look_instances(state_, id, view, object.previously_drawn));
        }
        if (id == usable) {
            brighten(parts);
        }
        instances.append_range(std::move(parts));
    }
    return instances;
}

// The simulation may already have dropped the one that the camera has yet to go
// through, if the character is now far away.
std::vector<world::Portal> Seat::find_doorways() const {
    std::vector<world::Portal> doorways = portals_;
    if (crossed_portal_ && !std::ranges::contains(doorways, *crossed_portal_)) {
        doorways.push_back(*crossed_portal_);
    }
    return doorways;
}

std::vector<render::Instance> Seat::create_portal_instances(const world::Position& view) const {
    std::vector<render::Instance> instances;
    for (const world::Portal& portal : find_doorways()) {
        instances.push_back(
            {.mesh = cube_, .transform = get_doorway_transform(portal, view), .color = {}});
    }
    return instances;
}

std::vector<render::Instance> Seat::create_body_instances(const world::Position& view,
                                                          const world::Position& feet,
                                                          world::Vec3 facing, Frame frame) const {
    return create_look_instances(state_, character_id_, view, feet, facing, frame);
}

// Builds instances with `parts` for this frame and the last, so that they
// carry motion for the upscaler.
template <typename Parts>
std::vector<render::Instance> Seat::create_moving_instances(const Parts& parts) const {
    std::vector<render::Instance> current = parts(drawn_, Frame::Current);
    add_motion(current, parts(previously_drawn_, Frame::Last));
    return current;
}

// Hidden when the camera is inside or almost, and solid from kWhole
// metres.
float Seat::get_opacity_from(const world::Position& eye) const {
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
std::vector<render::Instance> Seat::create_character_instances(const world::Position& view) const {
    return create_moving_instances([&](const sim::CharacterView& character, Frame frame) {
        return create_character_parts(view, character, frame);
    });
}

std::vector<render::Instance> Seat::create_character_parts(const world::Position& view,
                                                           const sim::CharacterView& character,
                                                           Frame frame) const {
    const render::Vec3 feet = convert_to_render(world::get_offset(view, character.feet));
    std::vector<render::Instance> instances =
        create_body_instances(view, character.feet, character.facing, frame);
    constexpr float kFrom = 0.3F;
    const world::Position knee = world::add_offset(character.feet, {0.0F, kFrom, 0.0F});
    if (const std::optional<float> drop =
            !connection_->get_simulation().has_character(character_id_)
                ? std::nullopt
                : connection_->get_simulation().measure_ground_below(character_id_, knee, 24.0F)) {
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
bool Seat::handle_zoom(const bindings::Press& press) {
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

void Seat::handle_press(const bindings::Press& press) {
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
    } else if (action == &kOpenInventory) {
        inventory_requested_ = !map_open_;
    } else if (action == &kLeave) {
        wants_to_leave_ = true;
    }
}

std::optional<sim::ObjectId> Seat::find_usable_object() const {
    const sim::Simulation& simulation = connection_->get_simulation();
    return !map_open_ && simulation.has_character(character_id_)
               ? simulation.find_usable_object(character_id_)
               : std::nullopt;
}

// The state of the controls that the character's script reads, by the names
// of their actions.
sim::Input Seat::read_player_input() {
    if (map_open_) {
        return {};
    }
    sim::Input input;
    const bindings::Push push = controls_.get_push(kMove);
    sim::set_control(input, kMove.get_key(), {push.x, push.y, 0.0F});
    for (const bindings::Action* button : kCharacterButtons) {
        if (controls_.is_held(*button)) {
            sim::push_control(input, button->get_key());
        }
    }
    // The camera's yaw, pitch and the player's own turning of it, in half
    // turns. A camera still on the other side of a portal is turned like it.
    constexpr float kHalfTurn = std::numbers::pi_v<float>;
    const float ahead =
        crossed_portal_
            ? -0.5F * kHalfTurn * static_cast<float>(crossed_portal_->quarter_turns % 4U)
            : 0.0F;
    const auto wrap = [&](float radians) {
        return std::remainder(radians + ahead, 2.0F * kHalfTurn) / kHalfTurn;
    };
    sim::set_control(input, kCameraControl,
                     {wrap(camera_.get_yaw()), camera_.get_pitch() / kHalfTurn,
                      wrap(camera_.get_total_rotation())});
    return input;
}

void Seat::use_held_object(sim::ObjectId object) {
    connection_->ask(game::AskCharacter{
        .seat = seat_,
        .name = "use",
        .values = {{"object", sim::ObjectRef{.id = object}}},
    });
}

void Seat::drop_object(sim::ObjectId object) {
    connection_->ask(game::AskCharacter{
        .seat = seat_,
        .name = "drop",
        .values = {{"object", sim::ObjectRef{.id = object}}},
    });
}

Seat* find_seat_with(const StageState& state, Device device) {
    const auto found = std::ranges::find_if(
        state.seats, [&](const Seat* each) { return each->get_device() == device; });
    return found == state.seats.end() ? nullptr : *found;
}

} // namespace client
