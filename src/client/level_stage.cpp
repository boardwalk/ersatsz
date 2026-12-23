#include "client/camera.h"

#include "bindings/bindings.h"
#include "client/controls.h"
#include "client/stage.h"
#include "logging/logging.h"

#include "account/account.h"
#include "client/host_connection.h"
#include "client/hosts.h"
#include "client/logins.h"
#include "dungeon/made.h"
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
#include <limits>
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

// A site that is placed while the game goes on has its meshes made aside,
// and is put into what is drawn when they are made and a frame has room.
const work::Kind kSiteWork("client.site");

constexpr render::Color kCharacter{0.22F, 0.72F, 0.30F};
constexpr render::Color kNose{0.80F, 0.95F, 0.80F};
constexpr render::Color kBaddie{0.78F, 0.16F, 0.14F};
constexpr render::Color kShadow{0.012F, 0.012F, 0.016F};
// What a door and its key are coloured, lock by lock, and how big a key is
// drawn and how far off the floor: half its size each way, in metres.
constexpr std::array kLockColours = {
    render::Color{0.80F, 0.16F, 0.14F},
    render::Color{0.16F, 0.36F, 0.85F},
    render::Color{0.70F, 0.25F, 0.75F},
};
constexpr float kKeySize = 0.2F;

// The colour of something the player would use if they pressed the button for
// it: most of the way to white, so that it shows on any colour.
render::Color brighter(const render::Color& color) {
    constexpr float kToWhite = 0.55F;
    const auto toward = [](float part) { return part + ((1.0F - part) * kToWhite); };
    return {toward(color.r), toward(color.g), toward(color.b)};
}
constexpr float kKeyHeight = 0.8F;

// Something an object carries, in words.
std::string words_of(const sim::Value& value) {
    if (const bool* truth = std::get_if<bool>(&value)) {
        return *truth ? "yes" : "no";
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
    if (const auto* object = std::get_if<sim::Ref>(&value)) {
        return std::format("object {}", object->id);
    }
    if (const auto* place = std::get_if<world::Position>(&value)) {
        return std::format("sector ({}, {}, {}) + ({:.1f}, {:.1f}, {:.1f})", place->sector.x,
                           place->sector.y, place->sector.z, place->offset.x, place->offset.y,
                           place->offset.z);
    }
    return "nothing";
}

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
// A camera left behind at a doorway is carried through it once it is this
// near the doorway's middle, in metres. Any nearer, and the plane the camera
// sees from, 0.1 m ahead of it and further out to the corners of the
// picture, would cut away the doorway's near face: what is seen through it
// would go, leaving what the doorway is in.
constexpr float kCarriedWithin = 0.2F;

// Flying, the camera looks at a point this far above the character's feet.
constexpr float kFocusHeight = 1.0F;

constexpr render::Color kSky{0.035F, 0.05F, 0.08F};

// Flying, the character goes as far each second as the camera is from it,
// and no slower than this, in metres a second; and this many times as fast
// when it is asked to hurry.

// How far above the character's feet its middle is: what goes through a
// portal.
constexpr world::Vec3 kMiddle(0.0F, sim::kCharacterHalfHeight + sim::kCharacterRadius, 0.0F);
// The camera lines up through a doorway the character is heading into this
// many seconds ahead, going as it is going.
constexpr float kHeadingInto = 1.5F;

// Between two ticks, the character is drawn along a curve that leaves the
// first and comes into the second at the speeds it had at each, if those
// speeds take it to within this many metres of where it went; otherwise, as
// against a wall, along the straight line between. A tick that took it
// further than this many metres is drawn as a jump.
constexpr float kSpeedsAgree = 0.03F;
constexpr float kFurthestStep = 2.0F;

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

using bindings::Device;
using bindings::device_of;
using bindings::kKeyboard;

// A site that is placed while the game goes on comes into view over this
// many seconds, so that if it is in sight it does not leap into it.
constexpr float kFadeIn = 2.0F;

// Pieces drawn together are told apart by the first of their meshes, which
// no other pieces have; pieces with none, by a number no mesh has.
std::uint32_t first_mesh(const view::LevelMeshes::Placed& placed) {
    return placed.meshes.empty() ? std::numeric_limits<std::uint32_t>::max()
                                 : placed.meshes.front().value;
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

class Seat;

// Instances measured from `at`, as render::Instance::at has it.
std::vector<render::Instance> anchored(std::vector<render::Instance> instances,
                                       const std::array<std::int64_t, 3>& at) {
    for (render::Instance& instance : instances) {
        instance.at = at;
    }
    return instances;
}

// What the seats of a stage share: the host, which is this program's own,
// and the way to it; the level as it is drawn and looked into, with the
// sites that have been placed in it; every portal, the level's own and
// the sites'; and who is in.
struct Shared {
    render::Renderer& renderer;
    // Whether what is drawn keeps exactly in step with what happens, and
    // whether the host has a bot play, so that the players are not heard.
    bool steady;
    bool bot;
    // The way to the host, which has the host. It comes before everything
    // that uses what the host keeps, the land of a map among them, so that
    // it is the last of them to go: land may still be being made from it
    // on another thread when the stage is done with.
    std::unique_ptr<HostConnection> reach;
    world::Level level;
    std::deque<world::Portal> portals;
    // The meshes of the level's pieces and of the sites placed, which every
    // seat draws; and the tiles of the land's surface, which each seat
    // draws round where its own camera looks, and shares where another
    // draws the same.
    view::LevelMeshes pieces;
    std::shared_ptr<view::LandPool> land;
    render::MeshId capsule;
    render::MeshId cube;
    render::MeshId sphere;
    // The seats there are, for each to draw the others' characters; and the
    // bits of the views they draw that they have taken, three each: see
    // render::Instance::views.
    std::vector<const Seat*> seats;
    std::uint32_t bits = 0;
    // The characters in the simulation that are no seat's: those of players
    // on other machines, and the objects that walk. Each as the last tick
    // left it and as the one before did, and the colour it is drawn in.
    struct Stranger {
        sim::CharacterId id = 0;
        sim::CharacterView last;
        sim::CharacterView latest;
        render::Color color = kCharacter;
    };
    std::vector<Stranger> strangers;
};

// One player's place at the stage: their character, as it is drawn; the
// camera that follows it, and the pane that camera fills; and the device
// they play with.
class Seat {
public:
    // The seat of a player the host has welcomed, who may fly or not. The
    // character is drawn from the simulation as it stands, and the land
    // round it; until the simulation has it, with a host some way off,
    // where the host said it is put.
    Seat(Shared& shared, const game::Welcome& welcome, bool may_fly)
        : shared_(shared), renderer_(shared.renderer), reach_(shared.reach.get()),
          placing_(welcome.feet), number_(welcome.number), name_(welcome.name),
          level_(shared.level), portals_(shared.portals), seat_(welcome.seat),
          who_(welcome.character), steady_(shared.steady), bot_(shared.bot), start_(welcome.start),
          focus_(world::moved(level_.start, {0.0F, kFocusHeight, 0.0F})), may_fly_(may_fly),
          capsule_(shared.capsule), cube_(shared.cube), sphere_(shared.sphere),
          screen_bit_(take_bits(shared)), through_bit_(screen_bit_ + 1), map_bit_(screen_bit_ + 2),
          meshes_(view::share_meshes(shared.renderer, shared.level, shared.pieces, shared.land,
                                     world::cell_of(welcome.feet), both())),
          pieces_(renderer_, render::Group::Scenery, both()),
          character_(renderer_, render::Group::Others, both() | (1U << map_bit_)),
          behind_copy_(renderer_, render::Group::Others, 1U << screen_bit_),
          others_(renderer_, render::Group::Others, both()),
          coming_out_(renderer_, render::Group::Others, 1U << through_bit_),
          doorways_(renderer_, render::Group::Doorways, both()),
          places_(renderer_, render::Group::Scenery, 1U << map_bit_) {
        play_layers();
        latest_.feet = welcome.feet;
        snap();
        camera_.snap_behind(latest_.facing);
        cut_camera();
        // With a host some way off the simulation may not have the
        // character yet: the camera goes behind it once it does.
        unseen_ = placing_.has_value();
    }

    // The tiles of land the seat drew are given up, and the bits of its
    // views.
    ~Seat() {
        try {
            view::release_land(renderer_, meshes_);
        } catch (const std::exception& error) {
            logging::error(kLog, "could not give up the land drawn: {}", error.what());
        }
        shared_.bits &= ~(both() | (1U << map_bit_));
    }
    Seat(const Seat&) = delete;
    Seat& operator=(const Seat&) = delete;
    Seat(Seat&&) = delete;
    Seat& operator=(Seat&&) = delete;

    // The first of the three bits a new seat takes for its views, which
    // the seats have not taken: there are enough for many more than
    // kMostPanes.
    [[nodiscard]] static std::uint32_t take_bits(Shared& shared) {
        std::uint32_t first = 0;
        while ((shared.bits & (7U << first)) != 0) {
            first += 3;
        }
        shared.bits |= 7U << first;
        return first;
    }

    // Both the seat's views' bits.
    [[nodiscard]] std::uint32_t both() const {
        return (1U << screen_bit_) | (1U << through_bit_);
    }

    [[nodiscard]] session::Seat seat() const {
        return seat_;
    }
    // Which character of the simulation is the player's.
    [[nodiscard]] sim::CharacterId who() const {
        return who_;
    }
    // What the player's character is called; where characters have no
    // names, by its number.
    [[nodiscard]] std::string called() const {
        return name_.empty() ? "player " + std::to_string(number_) : name_;
    }
    // The device the player plays with, once they have one. Playing alone,
    // every device is theirs, and this is the last they pressed anything on.
    [[nodiscard]] const std::optional<Device>& device() const {
        return device_;
    }
    void play_with(std::optional<Device> device) {
        device_ = device;
    }
    // Another player has taken a device that was this one's too.
    void give_up(Device device) {
        controls_.let_go_all();
        if (device_ == device) {
            device_.reset();
        }
    }
    // The seat's meshes, for the tiles over a site's cutting to be made
    // again.
    [[nodiscard]] view::LevelMeshes& meshes() {
        return meshes_;
    }
    // The camera is to start again from where it is: its pane has changed.
    void moved_pane() {
        jump_ = true;
    }
    // Whether the player has asked to leave since this was last asked.
    [[nodiscard]] bool leaving() {
        return std::exchange(leaving_, false) && !asked_to_leave_;
    }
    // Whether the player has asked to look at what their character holds
    // since this was last asked.
    [[nodiscard]] bool wants_inventory() {
        return std::exchange(wants_inventory_, false);
    }
    // What the character holds, and what is before it that any of that
    // would be used on.
    [[nodiscard]] interface::Inventory inventory() const {
        const sim::Simulation& simulation = reach_->get_simulation();
        interface::Inventory inventory;
        if (!simulation.has(who_)) {
            return inventory;
        }
        if (const std::optional<sim::ObjectId> before = to_use()) {
            const std::vector<sim::Seen> all = simulation.objects();
            const auto found = std::ranges::find(all, *before, &sim::Seen::id);
            inventory.before = found != all.end() ? std::string(found->kind) : "";
        }
        for (const sim::Object& object : simulation.holding(who_)) {
            // Not what is held by what it holds.
            if (object.owner != who_) {
                continue;
            }
            interface::HeldObject& held = inventory.objects.emplace_back();
            held.id = object.id;
            held.kind = object.kind;
            for (const auto& [name, value] : object.carrying) {
                held.carrying.push_back({.name = name, .value = words_of(value)});
            }
        }
        return inventory;
    }
    // Has the character use an object it holds, on what is before it if
    // anything is, or put one down: in the next tick.
    void use_held(sim::ObjectId object) {
        use_held_ = object;
    }
    void drop(sim::ObjectId object) {
        drop_ = object;
    }
    // Whether the player is turning the camera with the mouse.
    [[nodiscard]] bool holds_mouse() const {
        return controls_.holds_mouse();
    }
    // The host has been asked to have the player leave: they are in until
    // it says they have.
    void asked_to_leave() {
        asked_to_leave_ = true;
    }

    // An event from the player's own device.
    void handle(const SDL_Event& event) {
        const std::vector<bindings::Press> presses = controls_.handle(event);
        if (mapped_) {
            map_.rotate_by_mouse(controls_.moved(kMapLook));
        } else {
            camera_.rotate_by_mouse(controls_.moved(kLook));
        }
        for (const bindings::Press& press : presses) {
            pressed(press);
        }
    }

    // Before a tick: what the player asks of the character in it. Nothing
    // while it flies, or is still to be put where it was asked to be: it
    // is not in the world. And nothing where a bot plays for the player.
    [[nodiscard]] std::optional<sim::Input> before_tick() {
        if (!arrived()) {
            return std::nullopt;
        }
        last_ = latest_;
        const sim::Simulation& simulation = reach_->get_simulation();
        feet_before_ = simulation.character(who_).feet;
        portals_before_ = simulation.portals(who_);
        return bot_ ? std::nullopt : std::optional(player_input());
    }

    // After a tick, if there was one: takes the character as the tick left
    // it. One that has just come where it was asked to be put is looked at
    // afresh.
    void after_tick(bool ticked) {
        if (ticked) {
            const bool waited = placing_.has_value();
            const sim::Simulation& simulation = reach_->get_simulation();
            if (!arrived()) {
                // Still to come.
            } else if (waited) {
                if (std::exchange(unseen_, false)) {
                    snap();
                    camera_.snap_behind(latest_.facing);
                }
                cut_camera();
            } else {
                latest_ = simulation.character(who_);
                if (simulation.portals(who_) != portals_before_) {
                    went_through(feet_before_);
                }
            }
            // A recording played says how the player looked as each tick
            // was asked for. One that jumped there is not moved to.
            if (const std::optional<game::Look> told = reach_->find_look(who_)) {
                const bool jumped = told->jumped && told != shown_latest_;
                shown_before_ = jumped || !shown_latest_ ? told : shown_latest_;
                shown_latest_ = told;
                shown_jumped_ = shown_jumped_ || jumped;
            }
        }
        controls_.ticked();
    }

    void frame(float seconds, float between) {
        for (const bindings::Press& press : controls_.waited(SDL_GetTicksNS())) {
            pressed(press);
        }
        drawn_before_ = drawn_now_;
        between_ = between;
        fade_in(seconds);
        const bindings::Push look = controls_.pushed(mapped_ ? kMapLook : kLook);
        if (shown_latest_) {
            // A recording played: the player looks as they looked then.
            focus_ = seen().aim;
            jump_ = std::exchange(shown_jumped_, false);
            if (!shown_latest_->behind) {
                behind_.reset();
            }
        } else if (mapped_) {
            // The camera that follows the character goes on following it,
            // to be as it would be when the map is left.
            map_.rotate_by_stick(look.x, look.y, seconds);
            follow_character(seconds);
            map_.follow(FollowCamera::get_pivot(subject()));
        } else {
            camera_.rotate_by_stick(look.x, look.y, seconds);
            follow_character(seconds);
        }

        // Which place the camera is looking into now, which frames it as
        // outdoors or not: the one that the point it looks at is in. While the
        // camera is left behind a doorway the character has gone through, the
        // point it looks at stands for the character seen through the
        // doorway, and may be past the doorway, in the wall round it or out
        // in the open: the camera is still looking into the place it was in.
        if (!behind_) {
            here_ = place_of(focus_);
        }

        // The land that is drawn follows the point the camera looks at.
        follow_land(renderer_, level_, meshes_, world::cell_of(focus_), steady_);

        drawn_now_ = drawn();
        jumped_ = jump_;
        jumped_since_ = jumped_since_ || jump_;
        jump_ = false;
    }

    [[nodiscard]] render::Scene scene() const {
        // Everything drawn is measured from the lowest corner of the sector
        // the camera is looking at, which keeps the numbers small enough for
        // the graphics card's floats wherever in the world that is.
        const world::Position view = world::position_of(world::first_cell(focus_.sector));

        render::Scene scene;
        scene.jumped = jumped_;
        scene.origin = {
            std::int64_t{view.sector.x} * world::kSectorSize,
            std::int64_t{view.sector.y} * world::kSectorSize,
            std::int64_t{view.sector.z} * world::kSectorSize,
        };
        const Seen look = seen();
        scene.camera.position = to_render(world::from_to(view, look.eye));
        scene.camera.target = to_render(world::from_to(view, look.aim));
        scene.camera.fov_y_radians += look.wider;
        scene.background = kSky;
        if (level_.land) {
            scene.curve_radius = kPlanetRadius;
            scene.haze = kHaze;
            // The camera sees as far as from one side of the land to the
            // other.
            scene.camera.far = std::max(scene.camera.far, 3.0F * reach_of(*level_.land));
        }

        // What the picture is, view/level_view.h says.
        const world::Position eye = world::moved(
            view, {scene.camera.position.x, scene.camera.position.y, scene.camera.position.z});
        pieces_.keep(view::piece_instances(meshes_));
        std::vector<render::Instance> body = character_instances(view);
        // The character, but not its shadow, goes from sight as the camera
        // comes close to it, so as not to be seen from inside.
        const float shown = shown_from(look.eye);
        for (render::Instance& instance : body) {
            if (instance.mesh.value != sphere_.value) {
                instance.shown = shown;
            }
        }
        character_.keep(anchored(std::move(body), scene.origin));
        std::vector<render::Instance> character;
        if (behind_) {
            // The character on this side of the doorway it has gone through,
            // while it is in the doorway, of which only what has not gone
            // through yet shows: the doorway hides the rest.
            const world::Portal& portal = *behind_;
            if (in_doorway(portal,
                           world::moved(world::back_through(portal, drawn().feet), kMiddle))) {
                std::ranges::move(followed([&](const sim::CharacterView& real) {
                                      return body_instances(
                                          view, world::back_through(portal, real.feet),
                                          world::quarter_turned(real.facing, back_turn(portal)));
                                  }),
                                  std::back_inserter(character));
            }
        }
        behind_copy_.keep(anchored(std::move(character), scene.origin));
        // The other players' characters are in the world like anything else.
        std::vector<render::Instance> others = lock_instances(view);
        std::ranges::move(other_characters(view), std::back_inserter(others));
        others_.keep(anchored(std::move(others), scene.origin));
        doorways_.keep(anchored(portal_instances(view), scene.origin));
        // In a roofed place the map draws what it shows of the places in
        // place of the world, which would hide them; out in the open, the
        // world as it is (docs/map-view.md).
        if (showing_map() && roofed(drawn().feet)) {
            places_.keep(view::place_instances(meshes_));
            scene.view = view::view_of(meshes_, focus_, view, map_bit_);
            coming_out_.keep({});
            scene.wires = wires_;
            return scene;
        }
        places_.keep({});
        scene.view = view::view_of(meshes_, focus_, view, screen_bit_);
        const world::Position target = world::moved(
            view, {scene.camera.target.x, scene.camera.target.y, scene.camera.target.z});
        if (const std::optional<world::Portal> portal = looked_through(eye, target)) {
            scene.through = seen_through(*portal, scene.camera, view, eye, target);
        } else {
            coming_out_.keep({});
        }
        scene.wires = wires_;
        return scene;
    }

    // Whether the player is looking at the map: or in a recording played,
    // was then.
    [[nodiscard]] bool showing_map() const {
        return shown_latest_ ? shown_latest_->mapped : mapped_;
    }

    // Whether the character with its feet at `feet` is in a roofed place:
    // where its middle is.
    [[nodiscard]] bool roofed(const world::Position& feet) const {
        const view::Place place = place_of(world::moved(feet, kMiddle));
        return place && !world::open_to_sky(level_, *place);
    }

    // The doorway that what is seen through it is drawn for: the nearest
    // that is in sight of the camera at `eye`, looking at `target`, and near
    // enough; or none.
    [[nodiscard]] std::optional<world::Portal> looked_through(const world::Position& eye,
                                                              const world::Position& target) const {
        const render::Vec3 ahead = render::normalize(to_render(world::from_to(eye, target)));
        std::optional<world::Portal> nearest;
        float nearest_away = kSeenThroughFrom;
        for (const world::Portal& portal : portals_) {
            const world::Position middle =
                world::moved(portal.at, {0.0F, world::kPortalHigh * 0.5F, 0.0F});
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
            nearest = portal;
            nearest_away = away;
        }
        return nearest;
    }

    // What is seen through the doorway of `portal`, by `camera`, at `eye`
    // looking at `target`, in a scene measured from `measured_from`: the
    // world beyond where the portal goes, from the camera carried through
    // the portal.
    [[nodiscard]] render::Through seen_through(const world::Portal& portal,
                                               const render::Camera& camera,
                                               const world::Position& measured_from,
                                               const world::Position& eye,
                                               const world::Position& target) const {
        const world::Position far_eye = world::through(portal, eye);
        const world::Position far_target = world::through(portal, target);
        const world::Position view = world::position_of(world::first_cell(far_target.sector));

        render::Through through{
            .camera = camera,
            .origin =
                {
                    std::int64_t{view.sector.x} * world::kSectorSize,
                    std::int64_t{view.sector.y} * world::kSectorSize,
                    std::int64_t{view.sector.z} * world::kSectorSize,
                },
            .view = {},
            .doorway = doorway(portal, measured_from),
        };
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
        const render::View::Plane plane{
            .toward = toward,
            .from = render::dot(toward, to_render(world::from_to(view, portal.to))) -
                    (kDoorwayThick * 0.5F),
        };

        // Everything else is as on this side, clipped to the plane. A
        // character in the doorway, its middle not yet through, is already
        // coming out of the far side: what has gone through of it shows
        // there, the rest clipped away with what is on this side.
        std::vector<render::Instance> things;
        if (!behind_ && in_doorway(portal, world::moved(drawn().feet, kMiddle))) {
            std::ranges::move(followed([&](const sim::CharacterView& real) {
                                  return body_instances(
                                      view, world::through(portal, real.feet),
                                      world::quarter_turned(real.facing, portal.turn));
                              }),
                              std::back_inserter(things));
        }
        coming_out_.keep(anchored(std::move(things), through.origin));
        through.view = view::view_of(meshes_, far_target, view, through_bit_, plane);
        return through;
    }

    // Where the camera is, the point it looks at, and how much wider than
    // usual it sees.
    struct Seen {
        world::Position eye;
        world::Position aim;
        float wider = 0.0F;
    };

    // How the player sees the world now: as their camera has it, or the
    // map's while they look at it; or in a recording played, as they looked
    // then, between how they looked as the last two ticks were asked for, as
    // the character is drawn between where those left it.
    [[nodiscard]] Seen seen() const {
        if (mapped_) {
            const MapCamera::Shot shot = map_.get_shot();
            return {.eye = shot.eye, .aim = shot.aim, .wider = 0.0F};
        }
        if (!shown_latest_) {
            const FollowCamera::Shot shot = camera_.get_shot();
            return {.eye = shot.eye, .aim = shot.aim, .wider = shot.extra_fov};
        }
        constexpr float kWider = 10000.0F;
        const game::Look& from = shown_before_ ? *shown_before_ : *shown_latest_;
        const game::Look& to = *shown_latest_;
        const float t = std::clamp(between_, 0.0F, 1.0F);
        const auto between = [&](const game::Spot& a, const game::Spot& b) {
            const world::Position start = game::position_of(a);
            return world::moved(start, world::from_to(start, game::position_of(b)) * t);
        };
        return {
            .eye = between(from.eye, to.eye),
            .aim = between(from.aim, to.aim),
            .wider =
                (static_cast<float>(from.wider) + (static_cast<float>(to.wider - from.wider) * t)) /
                kWider,
        };
    }

    // How the player looks at the world, to go to the host with what they
    // ask in a tick: whether the camera has jumped is since this was last
    // asked.
    [[nodiscard]] game::Look looked() {
        constexpr float kWider = 10000.0F;
        const Seen shot = seen();
        return {
            .eye = game::spot_of(shot.eye),
            .aim = game::spot_of(shot.aim),
            .wider = static_cast<std::int16_t>(
                std::clamp(std::lround(shot.wider * kWider), -32000L, 32000L)),
            .behind = behind_.has_value(),
            .jumped = std::exchange(jumped_since_, false),
            .mapped = mapped_,
        };
    }

    [[nodiscard]] std::vector<std::string> status() const {
        const world::Position feet = latest_.feet;
        // Where that is from the middle of the world, as --start takes it.
        const world::Cell cell = world::cell_of(feet);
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
        const sim::Simulation& simulation = reach_->get_simulation();
        const bool in = simulation.has(who_);
        if (in && (simulation.character(who_).modes & sim::kFlying) != 0) {
            status.emplace_back("flying");
        }
        const std::size_t held = in ? static_cast<std::size_t>(std::ranges::count(
                                          simulation.held(who_), "key", &sim::Seen::kind))
                                    : 0;
        const bool out = in && simulation.portals(who_) > 0;
        const std::string keys = "keys held: " + std::to_string(held);
        if (level_.land) {
            status.push_back(keys);
        } else {
            if (out) {
                status.emplace_back("out by the way out: done");
            }
            const auto there = std::ranges::count(level_.contents, "key", &world::Content::kind);
            if (there > 0) {
                status.push_back(keys + " of " + std::to_string(there));
            }
        }
        return status;
    }

    void show_wires(bool shown) {
        wires_ = shown;
    }

    void look(float yaw, float pitch, float distance) {
        camera_.pin_to(yaw, pitch, distance);
        cut_camera();
    }

    // Has the player look at the map, if they are not.
    void open_map() {
        if (!mapped_) {
            toggle_map();
        }
    }

    // Puts the sites that have been placed and are not among the seat's
    // meshes yet among them, to be drawn. They come into view over kFadeIn
    // if they are to `fade`, or at once.
    void show_sites(bool fade) {
        // Each as it was shown, if it was; and one that is new comes into
        // view.
        std::vector<view::LevelMeshes::Placed> now = shared_.pieces.pieces;
        bool changed = now.size() != meshes_.pieces.size();
        for (view::LevelMeshes::Placed& each : now) {
            if (each.meshes.empty()) {
                continue;
            }
            const auto was =
                std::ranges::find(meshes_.pieces, each.meshes.front().value, first_mesh);
            if (was != meshes_.pieces.end()) {
                each.shown = was->shown;
                continue;
            }
            changed = true;
            if (fade) {
                each.shown = 0.0F;
                appearing_.push_back({.mesh = each.meshes.front(), .along = 0.0F});
            }
        }
        meshes_.pieces = std::move(now);
        std::erase_if(appearing_, [&](const Appearing& appearing) {
            return std::ranges::find(meshes_.pieces, appearing.mesh.value, first_mesh) ==
                   meshes_.pieces.end();
        });
        if (!changed) {
            return;
        }
        // The spaces may have moved among themselves.
        here_ = std::nullopt;
        here_ = place_of(focus_);
    }

    // The character as it is drawn, for another seat to draw it too: with
    // where it was drawn the frame before.
    [[nodiscard]] std::vector<render::Instance> seen_by_others(const world::Position& view) const {
        return character_instances(view);
    }

private:
    // The other players' characters, as their own seats draw them.
    [[nodiscard]] std::vector<render::Instance>
    other_characters(const world::Position& view) const {
        std::vector<render::Instance> instances;
        for (const Seat* other : shared_.seats) {
            if (other != this) {
                std::ranges::move(other->seen_by_others(view), std::back_inserter(instances));
            }
        }
        // And those of players on other machines, and the objects that
        // walk, part of the way from where the tick before left them to
        // where the last did.
        for (const Shared::Stranger& stranger : shared_.strangers) {
            const world::Vec3 step = world::from_to(stranger.last.feet, stranger.latest.feet);
            const bool far = std::hypot(step.x, step.y, step.z) > kFurthestStep;
            const world::Position feet =
                far ? stranger.latest.feet
                    : world::moved(stranger.last.feet, step * std::min(between_, 1.0F));
            std::ranges::move(body_instances(view, feet, stranger.latest.facing, stranger.color),
                              std::back_inserter(instances));
        }
        return instances;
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
    [[nodiscard]] view::Place place_of(const world::Position& point) const {
        if (here_ && world::inside(level_.spaces[*here_], point)) {
            return here_;
        }
        for (std::size_t i = 0; i < level_.spaces.size(); ++i) {
            if (world::inside(level_.spaces[i], point)) {
                return i;
            }
        }
        return world::inside(level_.sky, point) ? view::Place() : here_;
    }

    // Draws the character from now on where the game has it, with nothing to
    // draw it along from: once it has jumped somewhere.
    void snap() {
        // Flying, it is as it was when it took off; and still to be put
        // somewhere, it is there already as far as the player sees.
        if (arrived()) {
            latest_ = reach_->get_simulation().character(who_);
        }
        last_ = latest_;
        drawn_now_ = latest_;
    }

    // The character as it is drawn: `between_` of the way from where the tick
    // before the last left it to where the last did, along a curve that
    // leaves the one and comes into the other at the speeds it had at each,
    // so that the arc of a jump is drawn as an arc and its speed changes
    // smoothly from tick to tick; or, where the speeds do not agree with
    // where it went, along the straight line. It turns the short way round.
    [[nodiscard]] sim::CharacterView drawn() const {
        const float t = between_;
        const world::Vec3 step = world::from_to(last_.feet, latest_.feet);
        if (t >= 1.0F || std::hypot(step.x, step.y, step.z) > kFurthestStep) {
            return latest_;
        }
        const world::Vec3 leave = last_.velocity * sim::kTickSeconds;
        const world::Vec3 arrive = latest_.velocity * sim::kTickSeconds;
        const world::Vec3 miss = ((leave + arrive) * 0.5F) - step;
        world::Vec3 along = step * t;
        if (std::hypot(miss.x, miss.y, miss.z) < kSpeedsAgree) {
            const float t2 = t * t;
            const float t3 = t2 * t;
            along = (step * ((3.0F * t2) - (2.0F * t3))) + (leave * (t3 - (2.0F * t2) + t)) +
                    (arrive * (t3 - t2));
        }
        sim::CharacterView view = latest_;
        view.feet = world::moved(last_.feet, along);
        view.velocity = (last_.velocity * (1.0F - t)) + (latest_.velocity * t);
        const float from = std::atan2(last_.facing.z, last_.facing.x);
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

    // Takes the character back to where it started, stood on the ground: a
    // new start for the world.
    void go_back() {
        start_again(start_);
    }

    // Snaps to the map and back (docs/map-view.md). The map opens facing
    // round the way the player was looking.
    void toggle_map() {
        mapped_ = !mapped_;
        if (mapped_) {
            map_.open(FollowCamera::get_pivot(subject()), camera_.get_yaw());
        }
        play_layers();
        jump_ = true;
    }

    // What the player's devices are for. What is the window's own does
    // nothing here, having been done already (main.cpp), but is not for
    // anything else, and may be held along with something.
    void play_layers() {
        if (mapped_) {
            controls_.play({&kWorldLayer, &kMapLayer, &kWindowLayer});
        } else {
            controls_.play({&kWorldLayer, &kWindowLayer});
        }
    }

    // Asks the host to have the character fly, or to stop: said once, as a
    // command would be, and done by the host if it lets this player. From
    // then on the character is under other rules, and nothing here is.
    void toggle_flying() {
        const sim::Simulation& simulation = reach_->get_simulation();
        const bool flying =
            simulation.has(who_) && (simulation.character(who_).modes & sim::kFlying) != 0;
        reach_->ask(game::Mode{.seat = seat_, .mode = sim::kFlying, .on = !flying});
    }

    // Has the host put the character down at `feet`, as one new to the
    // world there.
    void start_again(const world::Position& feet) {
        reach_->ask(game::Place{.seat = seat_, .feet = feet});
        // A host right here has put it there already. One some way off has
        // not heard yet: the player sees it there meanwhile, standing.
        placing_ = feet;
        latest_.feet = feet;
        latest_.velocity = {};
        cut_camera();
    }

    // Whether the character is in the simulation where it was last asked
    // to be put, if it was: from then on it is drawn as the simulation has
    // it. It may have moved a little since it was put there, by the ticks
    // the client is ahead of the host.
    [[nodiscard]] bool arrived() {
        constexpr float kNear = 4.0F;
        const sim::Simulation& simulation = reach_->get_simulation();
        if (!simulation.has(who_)) {
            return false;
        }
        if (placing_) {
            const world::Vec3 off = world::from_to(*placing_, simulation.character(who_).feet);
            if (std::hypot(off.x, off.z) >= kNear) {
                return false;
            }
            placing_.reset();
        }
        return true;
    }

    // What the camera follows: the character.
    [[nodiscard]] FollowCamera::Subject subject() const {
        sim::CharacterView character = drawn();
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
        for (const world::Portal& portal : portals_) {
            if (world::goes_through(portal, middle, later)) {
                return &portal;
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

    // The camera following the character, as it is drawn, for `seconds`.
    // Left behind by it at a portal, it is carried over when it comes to the
    // doorway itself, within kCarriedWithin; or at once, wherever it is, when
    // it can no longer see the character through the doorway.
    void follow_character(float seconds) {
        const world::Position eye = camera_.get_shot().eye;
        const FollowCamera::Subject followed = subject();
        camera_.update(followed, seconds);
        keep_camera_out(followed, seconds);
        if (behind_) {
            const world::Position now = camera_.get_shot().eye;
            // The character is drawn a little after the game moves it, so it
            // may not be through the doorway yet, as it is drawn, and seen
            // straight on from this side.
            const world::Position middle = world::moved(followed.feet, kMiddle);
            const bool through_yet =
                (across(*behind_, middle) < 0.0F) != (across(*behind_, now) < 0.0F);
            const bool gone = world::goes_through(*behind_, eye, now) ||
                              world::goes_through(
                                  *behind_, now, world::moved(now, behind_way_ * kCarriedWithin)) ||
                              (through_yet && !world::goes_through(*behind_, now, middle));
            if (gone) {
                camera_.move_through(*behind_);
                behind_.reset();
                jump_ = true;
            }
        }
        focus_ = camera_.get_shot().aim;
    }

    // The character has gone through a portal, from `before`: the camera
    // stays on its side of the doorway, following it, until it goes through
    // too; and where it was at the tick before is carried through as well,
    // so that it is drawn coming out of the doorway. If it cannot be told
    // which portal that was, or the camera was still behind at another, the
    // camera goes over at once, and the character is drawn there at once.
    void went_through(const world::Position& before) {
        const world::Position feet = latest_.feet;
        const world::Portal* gone = nullptr;
        for (const world::Portal& portal : portals_) {
            if (world::goes_through(portal, world::moved(before, kMiddle),
                                    world::moved(world::back_through(portal, feet), kMiddle))) {
                gone = &portal;
                break;
            }
        }
        if (gone == nullptr || behind_) {
            cut_camera();
            return;
        }
        behind_ = *gone;
        behind_way_ = way_through(*gone, world::moved(before, kMiddle));
        last_ = carried(last_, *gone);
        drawn_now_ = carried(drawn_now_, *gone);
    }

    // `character` carried through `portal`.
    [[nodiscard]] static sim::CharacterView carried(sim::CharacterView character,
                                                    const world::Portal& portal) {
        character.feet = world::through(portal, character.feet);
        character.velocity = world::quarter_turned(character.velocity, portal.turn);
        character.facing = world::quarter_turned(character.facing, portal.turn);
        character.ground_up = world::quarter_turned(character.ground_up, portal.turn);
        return character;
    }

    // Puts the camera at once where it would settle round the character, and
    // looks at what it looks at; and draws the character where the game has
    // it, since the camera cuts when the character has jumped somewhere.
    // Whether it is outdoors depends on where it looks, so it is put once to
    // find that out, and again framed for it.
    void cut_camera() {
        jump_ = true;
        snap();
        behind_.reset();
        camera_.snap_to(subject());
        focus_ = camera_.get_shot().aim;
        here_ = place_of(focus_);
        camera_.snap_to(subject());
        keep_camera_out(subject(), 0.0F);
        focus_ = camera_.get_shot().aim;
    }

    // Keeps the camera out of walls and the ground, `seconds` on, following
    // `followed`: a ball swept out from the character as drawn to where the
    // camera would be, which the camera is brought in along, looking the
    // way it would, so that it never turns for a wall; and the
    // same from where the character will be a moment from now, going on as
    // it is, with the camera keeping its place beside it. Not while the
    // camera is left behind at a portal, following the character through
    // it: the character is not where it is drawn from there.
    void keep_camera_out(const FollowCamera::Subject& followed, float seconds) {
        if (behind_ || !reach_->get_simulation().has(who_)) {
            camera_.forget_walls();
            pivot_was_.reset();
            return;
        }
        const sim::Simulation& simulation = reach_->get_simulation();
        const float room = FollowCamera::get_wall_clearance();
        const world::Position pivot = FollowCamera::get_pivot(followed);
        // With a wall close behind the character, the camera rises for room
        // out from it: by the least that has that room, or the most room
        // there is. Then not by way of the point it aims at, which trails
        // the character and may be round a corner the camera's own line is
        // clear of.
        constexpr float kRiseStep = 5.0F * std::numbers::pi_v<float> / 180.0F;
        float raised = 0.0F;
        float most_room = -1.0F;
        const int steps =
            static_cast<int>(std::floor((FollowCamera::get_max_raise() / kRiseStep) + 1.0e-3F));
        for (int step = 0; step <= steps; ++step) {
            const float rise = static_cast<float>(step) * kRiseStep;
            const world::Vec3 line = world::from_to(pivot, camera_.get_raised_shot(rise).eye);
            const float far = std::sqrt((line.x * line.x) + (line.y * line.y) + (line.z * line.z));
            const float wanted_room = std::min(FollowCamera::get_raise_clearance(), far);
            const float has =
                std::min(simulation.clear_along(who_, pivot, line, room), wanted_room);
            if (has > most_room + 0.05F) {
                most_room = has;
                raised = rise;
            }
            if (has >= wanted_room - 0.01F) {
                break;
            }
        }
        camera_.raise(raised, seconds);
        const world::Vec3 out = world::from_to(pivot, camera_.get_unobstructed_shot().eye);
        const float free = simulation.clear_along(who_, pivot, out, room);
        // Ahead: not with nothing moving, nor for a jump of more than 8 m,
        // which is no motion; nor for a character heading into a wall, which
        // will turn.
        float ahead = free;
        if (pivot_was_ && seconds > 0.0F) {
            const world::Vec3 moved =
                world::from_to(*pivot_was_, pivot) * (FollowCamera::get_wall_lookahead() / seconds);
            const float far =
                std::sqrt((moved.x * moved.x) + (moved.y * moved.y) + (moved.z * moved.z));
            if (far >= 0.05F && far <= 8.0F &&
                simulation.clear_along(who_, pivot, moved, room) >= far - 0.1F) {
                ahead = simulation.clear_along(who_, world::moved(pivot, moved), out, room);
            }
        }
        if (seconds > 0.0F) {
            pivot_was_ = pivot;
        }
        camera_.keep_out_of_walls(pivot, free, ahead, seconds);
    }

    // Brings what is coming into view `seconds` further into it.
    void fade_in(float seconds) {
        for (Appearing& appearing : appearing_) {
            appearing.along = ease::toward(appearing.along, 1.0F, seconds / kFadeIn);
            const auto piece = std::ranges::find(meshes_.pieces, appearing.mesh.value, first_mesh);
            if (piece != meshes_.pieces.end()) {
                piece->shown = ease::slow_ends(appearing.along);
            }
        }
        std::erase_if(appearing_,
                      [](const Appearing& appearing) { return appearing.along >= 1.0F; });
    }

    // The doors that are shut and the keys that lie where they were put,
    // which are objects of the simulation: a slab for a door and a small
    // block for a key, off the floor, each lock in a colour of its own so
    // that a key can be told for its door. The one the player would use
    // is brighter.
    [[nodiscard]] std::vector<render::Instance> lock_instances(const world::Position& view) const {
        std::vector<render::Instance> instances;
        const sim::Simulation& simulation = reach_->get_simulation();
        const sim::ObjectId before = to_use().value_or(0);
        for (const sim::Seen& object : simulation.objects()) {
            // One that is held lies nowhere.
            const bool door = object.kind == "door";
            if ((!door && object.kind != "key") || object.owner != 0) {
                continue;
            }
            const sim::Value* lock = simulation.carried(object.id, "lock");
            const double* number = lock != nullptr ? std::get_if<double>(lock) : nullptr;
            const sim::Value* box = simulation.carried(object.id, sim::kBox);
            const auto* size = box != nullptr ? std::get_if<world::Vec3>(box) : nullptr;
            if (number == nullptr || (door && size == nullptr)) {
                continue;
            }
            // Coloured by which of its dungeon's locks it is.
            const render::Color plain =
                kLockColours.at(static_cast<std::uint64_t>(*number) % kLockColours.size());
            const render::Color color = object.id == before ? brighter(plain) : plain;
            const world::Vec3 half =
                door ? *size * 0.5F : world::Vec3(kKeySize, kKeySize, kKeySize);
            const world::Position middle =
                world::moved(object.place, door ? half : world::Vec3(0.0F, kKeyHeight, 0.0F));
            instances.push_back({
                .mesh = cube_,
                .transform =
                    render::transform(to_render(world::from_to(view, middle)), {}, to_render(half)),
                .color = color,
            });
        }
        return instances;
    }

    // The doorways of the portals: each a panel standing upright, facing the
    // way it faces.
    [[nodiscard]] std::vector<render::Instance>
    portal_instances(const world::Position& view) const {
        std::vector<render::Instance> instances;
        instances.reserve(portals_.size());
        for (const world::Portal& portal : portals_) {
            instances.push_back({.mesh = cube_, .transform = doorway(portal, view), .color = {}});
        }
        return instances;
    }

    // Where the cube from -1 to 1 is put to be the doorway of `portal`, as
    // measured from `view`.
    [[nodiscard]] static render::Mat4 doorway(const world::Portal& portal,
                                              const world::Position& view) {
        const render::Vec3 half(kDoorwayThick * 0.5F, world::kPortalHigh * 0.5F,
                                world::kPortalWide * 0.5F);
        // Turned about the upright so that its thin side, along east to
        // begin with, faces the way it faces.
        const float turn = static_cast<float>(portal.facing) * -0.5F * std::numbers::pi_v<float>;
        const world::Position middle =
            world::moved(portal.at, {0.0F, world::kPortalHigh * 0.5F, 0.0F});
        return render::transform(
            to_render(world::from_to(view, middle)),
            render::Quat(0.0F, std::sin(turn * 0.5F), 0.0F, std::cos(turn * 0.5F)), half);
    }

    // The character's body with its feet at `feet`, facing `facing`: a
    // capsule, and a nose to show which way it faces. `view` is where the
    // scene is measured from.
    [[nodiscard]] std::vector<render::Instance>
    body_instances(const world::Position& view, const world::Position& feet, world::Vec3 facing,
                   render::Color color = kCharacter) const {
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
                .color = color,
            },
            {
                .mesh = cube_,
                .transform = render::transform(nose, turned, whole * 0.11F),
                .color = kNose,
            },
        };
    }

    // The instances `parts` makes of the character as it is drawn, each
    // with where it was drawn the frame before, from the same made of the
    // character as it was drawn then.
    template <typename Parts>
    [[nodiscard]] std::vector<render::Instance> followed(const Parts& parts) const {
        std::vector<render::Instance> now = parts(drawn_now_);
        const std::vector<render::Instance> before = parts(drawn_before_);
        if (before.size() == now.size()) {
            for (std::size_t i = 0; i < now.size(); ++i) {
                if (before[i].mesh.value == now[i].mesh.value) {
                    now[i].before = before[i].transform;
                }
            }
        }
        return now;
    }

    // How much of the character is drawn, seen from `eye`: all of it but
    // close to, and none of it from inside or almost.
    [[nodiscard]] float shown_from(const world::Position& eye) const {
        constexpr float kGone = 0.1F;
        constexpr float kWhole = 0.5F;
        const world::Vec3 from_feet = world::from_to(drawn().feet, eye);
        // From the line down its middle, less its girth.
        const float low = sim::kCharacterRadius;
        const float high = sim::kCharacterRadius + (2.0F * sim::kCharacterHalfHeight);
        const float up = std::clamp(from_feet.y, low, high);
        const float away = std::sqrt((from_feet.x * from_feet.x) + (from_feet.z * from_feet.z) +
                                     ((from_feet.y - up) * (from_feet.y - up))) -
                           sim::kCharacterRadius;
        return ease::slow_ends(std::clamp((away - kGone) / (kWhole - kGone), 0.0F, 1.0F));
    }

    // The character: its body, and a shadow straight below to show where a
    // jump will come down. `view` is where the scene is measured from.
    [[nodiscard]] std::vector<render::Instance>
    character_instances(const world::Position& view) const {
        return followed(
            [&](const sim::CharacterView& character) { return character_parts(view, character); });
    }

    // The same, of the character drawn as `character`.
    [[nodiscard]] std::vector<render::Instance>
    character_parts(const world::Position& view, const sim::CharacterView& character) const {
        const render::Vec3 feet = to_render(world::from_to(view, character.feet));
        std::vector<render::Instance> instances =
            body_instances(view, character.feet, character.facing);
        constexpr float kFrom = 0.3F;
        const world::Position knee = world::moved(character.feet, {0.0F, kFrom, 0.0F});
        if (const std::optional<float> drop =
                !reach_->get_simulation().has(who_)
                    ? std::nullopt
                    : reach_->get_simulation().ground_below(who_, knee, 24.0F)) {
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

    // Takes a camera nearer or farther, if that is what the player pressed:
    // whether it was.
    bool zoomed(const bindings::Press& press) {
        const bindings::Action* action = press.action;
        if (action == &kZoomIn || action == &kZoomOut) {
            if (!mapped_) {
                camera_.zoom(action == &kZoomIn ? press.far : -press.far);
            }
            return true;
        }
        if (action == &kMapZoomIn || action == &kMapZoomOut) {
            map_.zoom(action == &kMapZoomIn ? press.far : -press.far);
            return true;
        }
        return false;
    }

    // Does what the player pressed. What is the camera's is not done while
    // they look at the map, which has a camera of its own.
    void pressed(const bindings::Press& press) {
        const bindings::Action* action = press.action;
        if (zoomed(press) || press.times == 0) {
            // Or a wheel turned, but not by a whole notch yet.
            return;
        }
        if (action == &kLookBehind) {
            if (!mapped_) {
                camera_.start_swing_behind();
            }
        } else if (action == (mapped_ ? &kCloseMap : &kOpenMap)) {
            if (!bot_ && !shown_latest_) {
                toggle_map();
            }
        } else if (action == &kFly && !bot_ && may_fly_) {
            toggle_flying();
        } else if (action == &kGoBack && !bot_ && may_fly_) {
            // Being put somewhere is, like flying, for those who are let.
            go_back();
        } else if (action == &kUse) {
            using_ = !mapped_;
        } else if (action == &kOpenInventory) {
            wants_inventory_ = !mapped_;
        } else if (action == &kLeave) {
            leaving_ = true;
        }
    }

    // A push turned to the way the camera faces: away from the camera,
    // along the ground, and to its right. It keeps its way across the
    // ground while the camera turns by itself.
    [[nodiscard]] world::Vec3 heading(bindings::Push push) {
        const world::Vec3 way =
            steering_.steer(push.x, push.y, camera_.get_yaw(), camera_.get_total_rotation());
        // The camera left behind at a portal looks the way it did on this
        // side; the character goes that way turned as the portal turns.
        return behind_ ? world::quarter_turned(way, behind_->turn) : way;
    }

    // What the character would use, if its player pressed the button for it:
    // nothing while they look at the map.
    [[nodiscard]] std::optional<sim::ObjectId> to_use() const {
        const sim::Simulation& simulation = reach_->get_simulation();
        return !mapped_ && simulation.has(who_) ? simulation.to_use(who_) : std::nullopt;
    }

    // What the player's devices ask of the character: nothing while
    // the player looks at the map.
    [[nodiscard]] sim::Input player_input() {
        if (mapped_) {
            using_ = false;
            return {};
        }
        const world::Vec3 move = heading(controls_.pushed(kMove));

        sim::Input input;
        input.move_x = static_cast<std::int8_t>(std::lround(move.x * 127.0F));
        input.move_z = static_cast<std::int8_t>(std::lround(move.z * 127.0F));
        const bool jump = controls_.held(kJump);
        const bool down = controls_.held(kDown);
        input.buttons =
            static_cast<std::uint8_t>((jump ? sim::kJump : 0U) | (down ? sim::kDown : 0U));
        if (std::exchange(using_, false)) {
            input.use = to_use().value_or(0);
        } else if (use_held_ != 0) {
            // It is what is before the character that says what comes of
            // the other being used on it.
            const std::optional<sim::ObjectId> before = to_use();
            input.use = before.value_or(use_held_);
            input.with = before ? use_held_ : 0;
        }
        use_held_ = 0;
        input.drop = std::exchange(drop_, 0);
        return input;
    }

    // The members are in an order that packs them closely. What the seats
    // share, first.
    Shared& shared_;
    render::Renderer& renderer_;
    HostConnection* reach_;
    // Where the character has been asked to be put, until the simulation
    // has it there.
    std::optional<world::Position> placing_;
    // Whether the simulation has not had the character since the seat was
    // made.
    bool unseen_ = false;
    // What the host has told: which character the player plays; the level,
    // its portals and what is in it, which the seats share; in a world, where
    // the player's way has got to; the seat, and which character of the
    // simulation is the player's; and where going back takes it.
    std::uint64_t number_;
    // What the character is called, where characters have names.
    std::string name_;
    const world::Level& level_;
    const std::deque<world::Portal>& portals_;
    // The device the player plays with: see device().
    std::optional<Device> device_;
    session::Seat seat_;
    sim::CharacterId who_;
    // How many portals the character had gone through, and where its feet
    // were, as the tick being taken began.
    std::uint32_t portals_before_ = 0;
    bool steady_;
    bool bot_;
    // Whether the player has pressed to use something, since the last tick.
    bool using_ = false;
    // Whether they have asked to look at what the character holds, since
    // that was last looked at; and of that, what they have asked to use and
    // to put down since the last tick.
    bool wants_inventory_ = false;
    sim::ObjectId use_held_ = 0;
    sim::ObjectId drop_ = 0;
    world::Position start_;
    world::Position feet_before_;
    // The pieces coming into view, by the first of their meshes, and how far
    // along they are, from 0 to 1.
    struct Appearing {
        render::MeshId mesh;
        float along = 0.0F;
    };
    std::vector<Appearing> appearing_;
    // Whether the edges of the world's triangles are drawn over it.
    bool wires_ = false;
    // The character as the tick before the last and the last left it, and
    // how far between them it is drawn: see drawn().
    sim::CharacterView last_;
    sim::CharacterView latest_;
    float between_ = 1.0F;
    // The character as drawn this frame and the one before, measured on the
    // far side of a portal once it has gone through; and whether the camera
    // has jumped since the frame before, and since the last frame began.
    sim::CharacterView drawn_now_;
    sim::CharacterView drawn_before_;
    bool jumped_ = false;
    bool jump_ = false;
    // Whether the camera has jumped since the player's look was last
    // given to go to the host; and whether the host has been asked to have
    // the player leave.
    bool jumped_since_ = false;
    bool asked_to_leave_ = false;
    // In a recording played, how the player looked as the tick before the
    // last and the last were asked for, and whether they have jumped there
    // since a frame was drawn.
    std::optional<game::Look> shown_before_;
    std::optional<game::Look> shown_latest_;
    bool shown_jumped_ = false;

    // What the camera looks at: where the camera that follows the character
    // aims.
    world::Position focus_;
    FollowCamera camera_;
    // Whether the player is looking at the map, and its camera.
    bool mapped_ = false;
    MapCamera map_;
    Steering steering_;
    // The portal the character has gone through and the camera not yet, and
    // the way it went through.
    std::optional<world::Portal> behind_;
    // Where the camera's line out started a frame ago, to look for walls
    // ahead.
    std::optional<world::Position> pivot_was_;
    world::Vec3 behind_way_;
    // What the player does with their devices, and whether they have asked
    // to leave since that was last looked at.
    bindings::Player controls_;
    bool leaving_ = false;
    // Whether the player may fly, and be put somewhere.
    bool may_fly_;

    // Which place the camera looks into, which frames it as outdoors or not.
    view::Place here_;

    render::MeshId capsule_;
    render::MeshId cube_;
    render::MeshId sphere_;
    // The bits of the views the seat draws: its screen's, what is seen
    // through doorways from there, and its map's. See
    // render::Instance::views.
    std::uint32_t screen_bit_;
    std::uint32_t through_bit_;
    std::uint32_t map_bit_;
    // The level's meshes as this seat draws them: the pieces every seat
    // draws, and the land round where its own camera looks.
    view::LevelMeshes meshes_;
    // What the seat draws, as the renderer keeps it, from one frame's scene
    // to the next: the level's pieces; the character, and its copy on this side of a doorway it is
    // going through; the keys, doors and other characters; the character coming out of the far side
    // of a doorway, as seen through it; and the doorways. Kept as the scene is made, which is when
    // they are drawn.
    mutable view::Kept pieces_;
    mutable view::Kept character_;
    mutable view::Kept behind_copy_;
    mutable view::Kept others_;
    mutable view::Kept coming_out_;
    mutable view::Kept doorways_;
    // What the map shows of the roofed places.
    mutable view::Kept places_;
};

// Where the panes of so many seats are in the picture: one fills it, two
// are side by side, and four are in quarters; of three, two are in the
// upper quarters and the third is across the lower half.
std::vector<render::Pane> laid_out(std::size_t seats) {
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
            // Of three, the third has the whole of the lower half: no part
            // of the picture is left without a pane.
            .width = seats == 3 && lower ? 1.0F : 0.5F,
            .height = seats == 2 ? 1.0F : 0.5F,
            .scene = {},
        });
    }
    return panes;
}

class LevelStage final : public Stage {
public:
    // The stage of the client of a host, reached by `reach`, which goes
    // with the stage: the level is drawn as the host tells it, and what has
    // been placed in it is added as the host tells of it. Players join with
    // their own devices as the stage goes on, the first with whichever
    // device is first used.
    //
    // On a host that keeps accounts each says who they are and chooses a
    // character, in a window of the interface's: the first as the stage
    // begins, unless `who` says who they are, and then they are in before
    // anything is drawn. What they have asked to be remembered of who they
    // are is in `own`. On a host that keeps none, each is a new character
    // and is in at once. With `bot`, the host has a bot play for each, and
    // none is heard.
    //
    // `replayed`, it is the stage of a recording being played: nobody is
    // asked anything and no device is heard. Whoever the host welcomed then
    // is in, and looks at the world as they looked then (play).
    LevelStage(render::Renderer& renderer, std::unique_ptr<HostConnection> reach, PlayerSetup who,
               std::optional<std::filesystem::path> own, bool bot, bool steady, bool replayed)
        : shared_{
              .renderer = renderer,
              .steady = steady,
              .bot = bot,
              .reach = std::move(reach),
              .level = {},
              .portals = {},
              .pieces = {},
              .land = std::make_shared<view::LandPool>(),
              .capsule = renderer.add_mesh(
                  render::capsule(sim::kCharacterRadius, sim::kCharacterHalfHeight)),
              .cube = renderer.add_mesh(render::cube()),
              .sphere = renderer.add_mesh(render::sphere()),
              .seats = {},
              .strangers = {},
          },
          who_(std::move(who)), own_(std::move(own)), replayed_(replayed) {
        // The world is the first thing the host has told; the rest is
        // taken as anything told is.
        told_ = shared_.reach->take_messages();
        if (told_.empty() || !std::holds_alternative<game::World>(told_.front())) {
            logging::error(kLog, "the host did not tell the world");
            return;
        }
        shared_.level = std::get<game::World>(std::move(told_.front())).level;
        told_.erase(told_.begin());
        shared_.portals.assign(shared_.level.portals.begin(), shared_.level.portals.end());
        shared_.pieces = view::add_piece_meshes(renderer, shared_.level);
        // The level as it is before any site, which those there are are
        // put into again whenever one comes, changes or goes.
        base_ = shared_.level;
        base_pieces_ = shared_.pieces.pieces.size();
        if (replayed_) {
            listen(false);
        } else {
            begin_first();
        }
    }

    // Whether there is anything to go on with: a player is in, or is
    // saying who they are; or it is a recording, which has them come in
    // when they did.
    [[nodiscard]] bool begun() const {
        return replayed_ || !seats_.empty() || choosing_.has_value();
    }

    // An event from one of the players' devices goes to the seat of the
    // player who plays with it: anyone playing alone plays with them all.
    // While a player who is joining is to say which is theirs, it is the
    // first that nobody else has on which anything is pressed; and what they
    // do on it then is the interface's to hear, which asks for what they
    // choose (see request). A gamepad that is taken away takes its player
    // with it, unless they are the only one.
    void handle_event(const SDL_Event& event) override {
        const std::optional<Device> device = device_of(event);
        if (!device) {
            return;
        }
        if (choosing_ && choosing_->device == *device) {
            if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
                stay_out();
            }
            return;
        }
        if (choosing_ && choosing_->page == Page::Device && claims(event) &&
            (seats_.size() == 1 || seat_with(*device) == nullptr)) {
            join_with(*choosing_, *device);
            return;
        }
        Seat* seat = player_of(*device, pressed(event));
        if (seat == nullptr) {
            return;
        }
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED && seats_.size() > 1) {
            leave(*seat);
            return;
        }
        seat->handle(event);
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED && seat->device() == device) {
            seat->play_with(std::nullopt);
        }
        open_inventory();
    }

    // How things stand: with one player, for them; with more, the same for
    // each, said to be theirs; and how things stand with a host some way
    // off. And whoever is saying who they are and choosing a character.
    void fill_facts(interface::Facts& facts) const override {
        if (seats_.size() == 1) {
            facts.status = seats_.front()->status();
        } else {
            for (const std::unique_ptr<Seat>& seat : seats_) {
                for (const std::string& line : seat->status()) {
                    facts.status.push_back(seat->called() + ": " + line);
                }
            }
        }
        std::ranges::copy(shared_.reach->get_status(), std::back_inserter(facts.status));
        facts.may_add_player = may_add_player();
        if (const Seat* seat = looking_in()) {
            facts.inventory = seat->inventory();
            facts.inventory->whose = seats_.size() > 1 ? seat->called() : "";
        }
        if (!choosing_) {
            return;
        }
        const Choosing& choosing = *choosing_;
        interface::Joining& joining = facts.joining.emplace();
        joining.device = device_name(choosing.device);
        joining.told = choosing.told;
        joining.page = page_name(choosing.page);
        joining.busy = busy();
        joining.account = choosing.account;
        joining.name = choosing.name;
        for (const SavedLogin& saved : choosing.saved) {
            joining.accounts.push_back(saved.name);
        }
        for (const game::Character& character : choosing.characters) {
            joining.characters.push_back({
                .number = character.number,
                .name = character.name,
                .done = character.done,
                .played = character.played,
                .playing = character.playing,
            });
        }
    }

    [[nodiscard]] bool is_capturing_mouse() const override {
        return std::ranges::any_of(seats_, [](const auto& seat) { return seat->holds_mouse(); });
    }

    [[nodiscard]] bool can_interface_take(const SDL_Event& event) const override {
        if (!choosing_) {
            // The window of what a character holds is its own player's, and
            // the others play on.
            const Seat* seat = looking_in();
            return seat == nullptr || seats_.size() == 1 || !seat->device() ||
                   device_of(event) == seat->device();
        }
        if (choosing_->page == Page::Device) {
            return !claims(event);
        }
        if (!choosing_->device) {
            return true;
        }
        // Whoever is choosing types on the keyboard, whatever they play with.
        const bool typing = choosing_->page == Page::Login || choosing_->page == Page::Name;
        const std::optional<Device> from = device_of(event);
        return from == choosing_->device || (typing && from == kKeyboard);
    }

    // What is asked with the interface: for another player to join, what is
    // to be done with something a character holds, and what whoever is
    // choosing asks.
    void handle_request(const interface::Request& asked) override {
        if (std::holds_alternative<interface::AddPlayer>(asked)) {
            if (may_add_player()) {
                choose(std::nullopt).page = Page::Device;
            }
            return;
        }
        if (Seat* seat = looking_in()) {
            if (const auto* used = std::get_if<interface::UseObject>(&asked)) {
                seat->use_held(used->id);
            } else if (const auto* dropped = std::get_if<interface::DropObject>(&asked)) {
                seat->drop(dropped->id);
            } else if (std::holds_alternative<interface::CloseInventory>(asked)) {
                looking_in_.reset();
            }
        }
        if (!choosing_) {
            return;
        }
        if (std::holds_alternative<interface::StayOut>(asked)) {
            stay_out();
            return;
        }
        // One thing at a time: nothing more while the last is still being
        // answered.
        if (busy()) {
            return;
        }
        Choosing& choosing = *choosing_;
        if (std::holds_alternative<interface::Back>(asked)) {
            back(choosing);
        } else if (std::holds_alternative<interface::LoginPage>(asked)) {
            turn(choosing, Page::Login);
        } else if (const auto* saved = std::get_if<interface::LoginSaved>(&asked)) {
            login_saved(choosing, saved->name);
        } else if (const auto* login = std::get_if<interface::Login>(&asked)) {
            log_in(choosing, *login);
        } else if (!choosing.account.empty()) {
            asked_as_account(choosing, asked);
        }
    }

    [[nodiscard]] bool is_finished() const override {
        return over_;
    }

    [[nodiscard]] std::optional<std::string> take_tape() override {
        return shared_.reach->take_tape();
    }

    // A frame of a recording: what the host told in it is there to be
    // taken as its ticks are, and whoever was told they were in before its
    // first tick is.
    void replay_frame(std::string_view taped) override {
        shared_.reach->replay_frame(taped);
        listen(true);
    }

    [[nodiscard]] bool has_diverged() const override {
        return shared_.reach->has_diverged();
    }

    // Has a tick taken, with what each player asks of their character.
    void run_tick() override {
        proved();
        // And how each looks at the world, which goes with it.
        std::map<session::Seat, sim::Input> asked;
        std::map<session::Seat, game::Look> looks;
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (const std::optional<sim::Input> input = seat->before_tick()) {
                asked[seat->seat()] = *input;
            }
            looks[seat->seat()] = seat->looked();
        }
        shared_.reach->run_tick(asked, looks);
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->after_tick(true);
        }
        meet_strangers();
        listen(true);
    }

    void update_frame(float seconds, float between) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->frame(seconds, between);
        }
        open_inventory();
        // A player who has asked to leave does, unless they are the only
        // one playing.
        const auto leaver =
            std::ranges::find_if(seats_, [](const auto& seat) { return seat->leaving(); });
        if (leaver != seats_.end() && seats_.size() > 1 && !shared_.bot) {
            leave(**leaver);
        }
    }

    [[nodiscard]] std::vector<render::Pane> get_panes() const override {
        std::vector<render::Pane> panes = laid_out(seats_.size());
        for (std::size_t seat = 0; seat < seats_.size(); ++seat) {
            panes.at(seat).scene = seats_.at(seat)->scene();
        }
        return panes;
    }

    void show_wireframe(bool shown) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->show_wires(shown);
        }
        wires_ = shown;
    }

    void set_camera(float yaw, float pitch, float distance) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->look(yaw, pitch, distance);
        }
    }

    void open_map() override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->open_map();
        }
    }

private:
    // Whether an event is something pressed, which says that its device is
    // being played with: a stick may drift, and a mouse be nudged.
    [[nodiscard]] static bool pressed(const SDL_Event& event) {
        return (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) ||
               event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
               event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    }

    // Whether an event is something pressed on what a player who is joining
    // will play with: any key or button but those that go back, which are the
    // interface's to hear, as the mouse is.
    [[nodiscard]] static bool claims(const SDL_Event& event) {
        return (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat &&
                event.key.key != SDLK_ESCAPE) ||
               (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                event.gbutton.button != SDL_GAMEPAD_BUTTON_EAST);
    }

    // Has a player who has asked to look at what their character holds do
    // so: one at a time, and none while another is joining, since the
    // interface is one for the whole screen.
    void open_inventory() {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (seat->wants_inventory() && !choosing_ && looking_in() == nullptr) {
                looking_in_ = seat->seat();
            }
        }
    }

    // The seat whose player is looking at what their character holds, if one
    // is.
    [[nodiscard]] Seat* looking_in() const {
        const auto found = std::ranges::find_if(
            seats_, [&](const auto& seat) { return seat->seat() == looking_in_; });
        return found == seats_.end() ? nullptr : found->get();
    }

    // Whether there is room for another player, and nobody is joining.
    [[nodiscard]] bool may_add_player() const {
        return !replayed_ && !shared_.bot && !choosing_ && !seats_.empty() &&
               seats_.size() + joining_.size() < render::kMostPanes;
    }

    // Whose an event from a device is, if anyone's: with `pressed`, one whose
    // player had none takes it, and of someone playing alone it is the one
    // they are playing with. Not one that a player who is joining will have.
    [[nodiscard]] Seat* player_of(Device device, bool pressed) const {
        if (std::ranges::any_of(joining_,
                                [&](const auto& each) { return each.second == device; })) {
            return nullptr;
        }
        Seat* seat = seats_.size() == 1 ? seats_.front().get() : seat_with(device);
        if (seat == nullptr && pressed) {
            const auto free = std::ranges::find_if(
                seats_, [](const auto& each) { return !each->device().has_value(); });
            seat = free == seats_.end() ? nullptr : free->get();
        }
        if (seat != nullptr && pressed) {
            seat->play_with(device);
        }
        return seat;
    }

    // Takes the characters of players on other machines as the tick left
    // them: every character in the simulation that is no seat's. And the
    // objects that walk, which have bodies as characters have.
    void meet_strangers() {
        const sim::Simulation& simulation = shared_.reach->get_simulation();
        std::vector<Shared::Stranger> now;
        const auto meet = [&](sim::CharacterId id, render::Color color) {
            const sim::CharacterView latest = simulation.character(id);
            const auto known = std::ranges::find(shared_.strangers, id, &Shared::Stranger::id);
            now.push_back({
                .id = id,
                .last = known == shared_.strangers.end() ? latest : known->latest,
                .latest = latest,
                .color = color,
            });
        };
        for (const sim::CharacterId id : simulation.characters()) {
            if (std::ranges::none_of(seats_, [&](const auto& seat) { return seat->who() == id; })) {
                meet(id, kCharacter);
            }
        }
        for (const sim::Seen& object : simulation.objects()) {
            if (simulation.has(object.id)) {
                meet(object.id, kBaddie);
            }
        }
        shared_.strangers = std::move(now);
    }

    // The pages of the window a player says who they are and chooses a
    // character in: see interface::Joining.
    enum class Page : std::uint8_t { Device, Accounts, Login, Characters, Name };
    [[nodiscard]] static const char* page_name(Page page) {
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

    // A player who is saying who they are and choosing a character to
    // join as: the device they will play with, if it is known yet; the seat
    // they are to have; the page they are at, the pages they came to it
    // by, and what they were told of what they last asked; the account
    // they are, once the host knows them; the name they last gave; the
    // proof of their password being worked on, and the name it is for;
    // whether they asked to be remembered; the accounts remembered here;
    // and their account's characters.
    struct Choosing {
        std::optional<Device> device;
        session::Seat seat = 0;
        Page page = Page::Accounts;
        std::vector<Page> behind;
        std::string told;
        std::string account;
        std::string name;
        work::Aside<account::Proof> working;
        std::string proving;
        bool remember = false;
        std::vector<SavedLogin> saved;
        std::vector<game::Character> characters;
    };

    // Has ticks taken until something is so, for what the host is asked
    // before anything is drawn: with a host some way off, an answer takes
    // the way there and back. Whether it came to be so.
    template <typename Done> bool await(Done done) {
        constexpr int kLongest = 600;
        listen(false);
        for (int tick = 0; tick < kLongest && !done(); ++tick) {
            shared_.reach->run_tick({}, {});
            shared_.reach->wait_for_tick();
            listen(false);
        }
        return done();
    }

    // The lowest seat nobody is in, has asked for or is choosing for.
    [[nodiscard]] session::Seat free_seat() const {
        session::Seat seat = 1;
        while (
            std::ranges::any_of(seats_, [&](const auto& each) { return each->seat() == seat; }) ||
            joining_.contains(seat) || (choosing_ && choosing_->seat == seat)) {
            seat += 1;
        }
        return seat;
    }

    // What a player plays with, in words: nothing, of one who has yet to
    // touch anything.
    [[nodiscard]] static std::string_view device_name(std::optional<Device> device) {
        if (!device) {
            return {};
        }
        return device == kKeyboard ? "the keyboard" : "a gamepad";
    }

    // Why a player was not let in, as they are told it.
    [[nodiscard]] static std::string_view said_of(std::string_view why) {
        if (why == game::Refused::kPlaying) {
            return "That character is being played.";
        }
        if (why == game::Refused::kNoName) {
            return "A name is 2 to 16 letters.";
        }
        return why == game::Refused::kNameTaken ? "That name is taken."
                                                : "That character can't join now.";
    }

    // Whether the player in a seat may fly: on a host that keeps accounts
    // and is not this program's own, only one whose account is let to.
    [[nodiscard]] bool may_fly(session::Seat seat) const {
        if (!accounts_.kept || shared_.reach->is_host_local()) {
            return true;
        }
        const auto flags = flags_.find(seat);
        return flags != flags_.end() &&
               std::ranges::find(flags->second, account::kAdmin) != flags->second.end();
    }

    // The first player: in at once where there are no accounts, or as who
    // was said where the game was started; else they are asked who they
    // are.
    void begin_first() {
        if (!await([&] { return accounts_told_; })) {
            logging::error(kLog, "the host did not say whether it keeps accounts");
            return;
        }
        if (!accounts_.kept) {
            join(std::nullopt, free_seat(), std::nullopt, {});
            static_cast<void>(await([&] { return !seats_.empty() || joining_.empty(); }));
            if (seats_.empty()) {
                logging::error(kLog, "the player could not join the world");
            }
        } else if (who_.first.account) {
            first_as_said(*who_.first.account);
        } else if (who_.can_ask) {
            static_cast<void>(choose(std::nullopt));
        } else {
            logging::error(kLog, "the world keeps accounts: --login NAME says who plays, and "
                                 "--character NAME as whom");
        }
    }

    // Says who the player in a seat is, and waits for the host's answer:
    // whether they are.
    [[nodiscard]] bool logs_in(session::Seat seat, const std::string& name,
                               const account::Proof& proof) {
        answered_.reset();
        ask_login(seat, name, proof, false, false);
        static_cast<void>(await([&] { return answered_.has_value(); }));
        logging_.reset();
        return answered_.value_or(false);
    }

    // How the first player, said where the game was started, came to be
    // known to the host or not: whether they are, and whether anything
    // was tried.
    struct Known {
        bool in = false;
        bool tried = false;
    };

    // Has the host know the first player: by what is remembered of their
    // password here, or else by the password, if there is one to be had.
    [[nodiscard]] Known know_first(session::Seat seat, const std::string& name) {
        Known known;
        const std::vector<SavedLogin> saved = load_logins(own_, accounts_.realm);
        const auto kept = std::ranges::find(saved, name, &SavedLogin::name);
        if (kept != saved.end()) {
            known = {.in = logs_in(seat, name, kept->proof), .tried = true};
            // One the host would not look at yet may still be right.
            if (!known.in && !told_to_wait_) {
                remove_login(own_, accounts_.realm, name);
            }
        }
        const std::optional<std::string> password =
            !known.in && who_.first.password ? who_.first.password() : std::nullopt;
        if (password) {
            const account::Proof proof = account::proof_of(accounts_.realm, name, *password);
            known = {.in = logs_in(seat, name, proof), .tried = true};
        }
        return known;
    }

    // The first player as they were said to be where the game was started.
    // One the host does not come to know that way is asked, if there is
    // anyone to ask.
    void first_as_said(const std::string& login) {
        const std::optional<std::string> name = account::name_of(login);
        if (!name) {
            logging::error(kLog,
                           "{} is not a name an account can have: three to twenty-four letters, "
                           "digits, hyphens and underlines",
                           login);
            return;
        }
        const session::Seat seat = free_seat();
        const Known known = know_first(seat, *name);
        if (known.in) {
            join_first(seat, *name);
        } else if (who_.can_ask) {
            Choosing& choosing = choose(std::nullopt);
            if (choosing.page != Page::Login) {
                turn(choosing, Page::Login);
            }
            choosing.name = *name;
            choosing.told = known.tried ? "That's not the right password." : "";
        } else {
            logging::error(kLog, "{}",
                           known.tried
                               ? "that is not the account's password"
                               : "the world keeps accounts: the password is wanted, a line of "
                                 "what the program is given to read");
        }
    }

    // The first player, known to the host, joins: as the character said,
    // if the account has it; or its first; or a new one, called as was
    // said or as the account is.
    void join_first(session::Seat seat, const std::string& account_name) {
        const std::optional<std::string>& asked = who_.first.character;
        shared_.reach->ask(game::List{.seat = seat});
        static_cast<void>(await([&] { return listed_.has_value(); }));
        const std::vector<game::Character> theirs = std::exchange(listed_, {}).value_or({});
        auto as = theirs.begin();
        if (asked) {
            as = std::ranges::find_if(theirs, [&](const game::Character& each) {
                return account::same_name(each.name, *asked);
            });
        }
        std::string called = asked.value_or(account_name);
        if (!asked && !called.empty()) {
            called.front() = static_cast<char>(std::toupper(called.front()));
        }
        if (as != theirs.end()) {
            join(std::nullopt, seat, as->number, {});
        } else {
            join(std::nullopt, seat, std::nullopt, called);
        }
        static_cast<void>(await([&] { return !seats_.empty() || joining_.empty(); }));
        if (seats_.empty()) {
            logging::error(kLog, "the player could not join the world as {}: {}", called,
                           why_refused_);
        }
    }

    // A player who is joining will play with `device`, which is not the one
    // who was playing alone's any more: they are in at once on a host that
    // keeps no accounts, and else say who they are.
    void join_with(Choosing& choosing, Device device) {
        if (seats_.size() == 1) {
            seats_.front()->give_up(device);
        }
        if (accounts_.kept) {
            choosing.device = device;
            turn(choosing, first_page(choosing));
            return;
        }
        const session::Seat seat = choosing.seat;
        choosing_.reset();
        join(device, seat, std::nullopt, {});
    }

    // Where someone says who they are: from the accounts remembered here, if
    // there are any.
    [[nodiscard]] static Page first_page(const Choosing& choosing) {
        return choosing.saved.empty() ? Page::Login : Page::Accounts;
    }

    // Someone begins to say who they are, to play with `device` if they
    // have one yet: from the accounts remembered here, if there are any.
    Choosing& choose(std::optional<Device> device) {
        looking_in_.reset();
        Choosing& choosing = choosing_.emplace();
        choosing.device = device;
        choosing.seat = free_seat();
        choosing.saved = load_logins(own_, accounts_.realm);
        choosing.page = first_page(choosing);
        return choosing;
    }

    // Whether what whoever is choosing last asked is still being answered.
    [[nodiscard]] bool busy() const {
        return choosing_ &&
               (choosing_->working.valid() || (logging_ && logging_->seat == choosing_->seat) ||
                joining_.contains(choosing_->seat));
    }

    // Whoever is choosing does not join after all, whatever they last
    // asked is still being answered: the host is told the seat is nobody's,
    // which has it forget who they said they were and has them leave at
    // once if it lets them in; and a proof being made is left to finish by
    // itself. If nobody is in, there is nothing to go on with.
    void stay_out() {
        if (!choosing_) {
            return;
        }
        if (choosing_->page == Page::Device) {
            // The host has heard nothing of them.
            choosing_.reset();
            return;
        }
        if (choosing_->working.valid()) {
            unwanted_.push_back(std::move(choosing_->working));
        }
        joining_.erase(choosing_->seat);
        if (logging_ && logging_->seat == choosing_->seat) {
            logging_.reset();
        }
        shared_.reach->ask(game::Leave{.seat = choosing_->seat});
        choosing_.reset();
        over_ = seats_.empty() && joining_.empty();
    }

    // Whoever is choosing turns to a page, from which they can go back to
    // the one they are at.
    static void turn(Choosing& choosing, Page page) {
        choosing.behind.push_back(choosing.page);
        choosing.page = page;
        choosing.told.clear();
    }

    // What whoever is choosing asks that is for someone the host knows.
    void asked_as_account(Choosing& choosing, const interface::Request& asked) {
        if (const auto* as = std::get_if<interface::Join>(&asked)) {
            join(choosing.device, choosing.seat, as->character, {});
        } else if (std::holds_alternative<interface::NamePage>(asked)) {
            turn(choosing, Page::Name);
        } else if (const auto* fresh = std::get_if<interface::JoinNew>(&asked)) {
            join(choosing.device, choosing.seat, std::nullopt, fresh->name);
        }
    }

    // Whoever is choosing goes back a page; from the first, out. Back
    // from their characters, they are nobody again, to the host too.
    void back(Choosing& choosing) {
        if (choosing.behind.empty()) {
            stay_out();
            return;
        }
        choosing.told.clear();
        choosing.page = choosing.behind.back();
        choosing.behind.pop_back();
        if (choosing.page == Page::Device) {
            choosing.device.reset();
        }
        if (choosing.page != Page::Characters && !choosing.account.empty()) {
            choosing.account.clear();
            shared_.reach->ask(game::Leave{.seat = choosing.seat});
        }
    }

    // Whoever is choosing is to be an account remembered here.
    void login_saved(const Choosing& choosing, std::string_view name) {
        const auto kept = std::ranges::find(choosing.saved, name, &SavedLogin::name);
        if (kept != choosing.saved.end()) {
            ask_login(choosing.seat, kept->name, kept->proof, true, false);
        }
    }

    // Whoever is choosing is to be the account whose name and password
    // they gave. The password is worked on aside, which takes a while, and
    // is then forgotten: what is sent is the proof made of it.
    void log_in(Choosing& choosing, const interface::Login& login) const {
        choosing.name = login.name;
        const std::optional<std::string> name = account::name_of(login.name);
        if (!name) {
            choosing.told = "A name is 3 to 24 letters, digits, hyphens or underscores.";
        } else if (login.password.empty()) {
            choosing.told = "Type a password.";
        } else {
            choosing.told.clear();
            choosing.remember = login.remember;
            choosing.proving = *name;
            choosing.working =
                work::aside([realm = accounts_.realm, name = *name, password = login.password] {
                    return account::proof_of(realm, name, password);
                });
        }
    }

    // Once the proof of a password has been made, it is sent.
    void proved() {
        std::erase_if(unwanted_,
                      [](const work::Aside<account::Proof>& each) { return each.ready(); });
        if (!choosing_) {
            return;
        }
        Choosing& choosing = *choosing_;
        if (choosing.working.ready()) {
            ask_login(choosing.seat, choosing.proving, choosing.working.take(), false,
                      choosing.remember);
        }
    }

    // A seat saying who its player is, until the host answers: the proof
    // sent, whether it was one remembered here, and whether it is to be.
    struct Asking {
        session::Seat seat = 0;
        std::string name;
        account::Proof proof{};
        bool saved = false;
        bool remember = false;
    };

    void ask_login(session::Seat seat, const std::string& name, const account::Proof& proof,
                   bool saved, bool remember) {
        logging_ = Asking{
            .seat = seat,
            .name = name,
            .proof = proof,
            .saved = saved,
            .remember = remember,
        };
        shared_.reach->ask(game::Login{.seat = seat, .name = name, .proof = proof});
        listen(true);
    }

    // The host has said whether a seat's player is who they said.
    void login_answered(session::Seat seat, bool in, bool wait) {
        if (!logging_ || logging_->seat != seat) {
            return;
        }
        const Asking asked = *logging_;
        logging_.reset();
        answered_ = in;
        told_to_wait_ = wait;
        if (!choosing_ || choosing_->seat != seat) {
            return;
        }
        Choosing& choosing = *choosing_;
        if (in) {
            // Remembered only if they asked to be.
            if (asked.remember) {
                save_login(own_, accounts_.realm, asked.name, asked.proof);
            }
            choosing.account = asked.name;
            if (choosing.page != Page::Characters) {
                turn(choosing, Page::Characters);
            }
            choosing.told.clear();
            choosing.characters.clear();
            shared_.reach->ask(game::List{.seat = seat});
            return;
        }
        if (asked.saved && !wait) {
            // One remembered that is not right any more is not kept.
            remove_login(own_, accounts_.realm, asked.name);
            std::erase_if(choosing.saved,
                          [&](const SavedLogin& each) { return each.name == asked.name; });
        }
        if (choosing.saved.empty()) {
            // There is no page of those remembered to go back to.
            std::erase(choosing.behind, Page::Accounts);
            choosing.page = Page::Login;
        } else if (choosing.page != Page::Login) {
            turn(choosing, Page::Login);
        }
        choosing.account.clear();
        choosing.name = asked.name;
        if (wait) {
            choosing.told = "Too many wrong tries. Try again in a minute.";
            return;
        }
        choosing.told = asked.saved ? "The saved password is no longer right. Type the new one."
                                    : "That's not the right password.";
    }

    [[nodiscard]] Seat* seat_with(Device device) const {
        const auto found = std::ranges::find_if(
            seats_, [&](const auto& each) { return each->device() == device; });
        return found == seats_.end() ? nullptr : found->get();
    }

    // Asks for a player to join in a seat, to play with `device` if they
    // have one yet: as their account's character `character`, or as a new
    // one called `name`. The host's answer is heard as anything it tells
    // is.
    void join(std::optional<Device> device, session::Seat seat,
              std::optional<std::uint64_t> character, std::string name) {
        joining_[seat] = device;
        shared_.reach->ask(
            game::Join{.seat = seat, .character = character, .name = std::move(name)});
        listen(true);
    }

    // The host has let a player in: they have a seat, with the device
    // they asked from, and whoever was choosing with it has chosen.
    void welcomed(const game::Welcome& welcome) {
        // In a recording played, whoever was welcomed then is in, with
        // nothing to play with.
        const auto asked = joining_.find(welcome.seat);
        if (asked == joining_.end() && !replayed_) {
            return;
        }
        const std::optional<Device> device = asked == joining_.end() ? std::nullopt : asked->second;
        if (asked != joining_.end()) {
            joining_.erase(asked);
        }
        // In the order of their seats, which is the order of their panes.
        const auto after = std::ranges::find_if(
            seats_, [&](const auto& each) { return each->seat() > welcome.seat; });
        Seat& joined =
            **seats_.insert(after, std::make_unique<Seat>(shared_, welcome, may_fly(welcome.seat)));
        joined.play_with(device);
        joined.show_wires(wires_);
        seated();
        if (choosing_ && choosing_->seat == welcome.seat) {
            choosing_.reset();
        }
    }

    // The host has not let a player in: whoever was choosing is told why,
    // and chooses again.
    void refused(const game::Refused& no) {
        if (joining_.erase(no.seat) == 0) {
            return;
        }
        why_refused_ = said_of(no.why);
        if (choosing_ && choosing_->seat == no.seat) {
            choosing_->told = why_refused_;
            if (choosing_->page == Page::Characters) {
                shared_.reach->ask(game::List{.seat = no.seat});
            }
        }
    }

    // Asks the host to have a player leave: they are in until it says
    // they have, which a host right here does at once.
    void leave(Seat& seat) {
        seat.asked_to_leave();
        shared_.reach->ask(game::Leave{.seat = seat.seat()});
        listen(true);
    }

    // The host has said that a seat's player has left.
    void left(session::Seat seat) {
        if (std::erase_if(seats_, [&](const auto& each) { return each->seat() == seat; }) > 0) {
            seated();
        }
    }

    // The seats have changed: each is told of the others, and that its
    // pane is not the pane it had.
    void seated() {
        shared_.seats.clear();
        for (const std::unique_ptr<Seat>& seat : seats_) {
            shared_.seats.push_back(seat.get());
            seat->moved_pane();
        }
    }

    // Takes what the host has told. A site that has been placed is put into
    // the level, to be drawn and to be looked into, with its portals: the
    // land's surface is taken away over its cutting. It comes into view over kFadeIn if it is to
    // `fade`, or at once.
    //
    // While the game goes on, a site's meshes are made aside, and all of it
    // is put into the level once they are made and a frame has room: until
    // then nothing of it is drawn or looked into, though the simulation
    // has it. Before the game goes on, and where what is drawn keeps
    // exactly in step with what happens, it is all done here and now.
    void listen(bool fade) {
        const bool aside = fade && !shared_.steady;
        std::vector<world::Box> holes;
        if (!aside) {
            put_coming(holes, true);
        }
        // With a host right here, hearing a refusal asks for the characters
        // again, which are told at once: so until nothing more is told.
        for (std::vector<session::Told> told = take_told(); !told.empty(); told = take_told()) {
            hear(told, holes, aside);
        }
        put_coming(holes, false);
        show_holes(holes, fade);
    }

    // A site that has been placed and is not in the level yet: what the
    // host told of it, and its meshes, being made.
    struct Coming {
        game::Placed placed;
        work::Aside<view::SiteMade> made;
    };

    // A site has been placed: its meshes are made, `aside` or here and now,
    // and with them it is put into the level.
    void placed(const game::Placed& site, std::vector<world::Box>& holes, bool aside) {
        // One that is told again before it was made is made as it now is.
        forget_coming(site.site.number);
        if (!aside) {
            put_site(site, view::make_site(site.site.dungeon), holes);
            return;
        }
        coming_.push_back({
            .placed = site,
            .made = work::aside([made = site.site.dungeon] { return view::make_site(made); }),
        });
    }

    // Puts the sites whose meshes were being made into the level, in the
    // order they were placed in: those that are made, while a frame has
    // room for another; or with `all`, every one, waited for.
    void put_coming(std::vector<world::Box>& holes, bool all) {
        while (!coming_.empty() &&
               (all || (coming_.front().made.ready() && work::may_begin(kSiteWork)))) {
            const work::Item timed(kSiteWork);
            put_site(coming_.front().placed, coming_.front().made.take(), holes);
            coming_.pop_front();
        }
    }

    // A site whose meshes were being made is not wanted as it was: what is
    // being made is left to finish by itself.
    void forget_coming(std::uint32_t number) {
        for (auto each = coming_.begin(); each != coming_.end();) {
            if (each->placed.site.number == number) {
                unwanted_sites_.push_back(std::move(each->made));
                each = coming_.erase(each);
            } else {
                ++each;
            }
        }
        std::erase_if(unwanted_sites_, [](const auto& made) { return made.ready(); });
    }

    // A mesh for something of a site's: one that a site taken out has
    // left, if there is one.
    [[nodiscard]] render::MeshId site_mesh(render::PackedMesh made) {
        if (spare_meshes_.empty()) {
            return shared_.renderer.add_mesh(std::move(made));
        }
        const render::MeshId mesh = spare_meshes_.back();
        spare_meshes_.pop_back();
        shared_.renderer.replace_mesh(mesh, std::move(made));
        return mesh;
    }

    // Puts a site into the level, with its meshes: in place of what was
    // there of that number, if anything was.
    void put_site(const game::Placed& placed, view::SiteMade made, std::vector<world::Box>& holes) {
        take_site(placed.site.number, holes);
        Shown shown{
            .site = placed.site,
            .origin = made.origin,
            .pieces = {},
            .places = {},
        };
        for (render::PackedMesh& mesh : made.pieces) {
            shown.pieces.push_back(site_mesh(std::move(mesh)));
        }
        for (render::PackedMesh& mesh : made.places) {
            shown.places.push_back(site_mesh(std::move(mesh)));
        }
        sites_.insert_or_assign(placed.site.number, std::move(shown));
        relevel();
        holes.push_back(placed.site.hole);
    }

    // Takes a site out of the level, if it is in it: its meshes are spare,
    // with nothing in them, and the land is whole again where its cutting
    // was.
    void take_site(std::uint32_t number, std::vector<world::Box>& holes) {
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
        relevel();
    }

    // The level is as it was before any site, with each site there is put
    // into it: its spaces, to be looked into; its portals; the hole in the
    // land over its cutting; and its meshes, to be drawn.
    void relevel() {
        world::Level level = base_;
        shared_.portals.assign(level.portals.begin(), level.portals.end());
        shared_.pieces.pieces.resize(base_pieces_);
        for (const auto& [number, shown] : sites_) {
            if (level.land) {
                level.land->holes.push_back(shown.site.hole);
            }
            places::add_spaces(level, shown.site.dungeon);
            std::ranges::copy(shown.site.dungeon.portals, std::back_inserter(shared_.portals));
            shared_.pieces.pieces.push_back(
                {.meshes = shown.pieces, .places = shown.places, .origin = shown.origin});
        }
        shared_.level = std::move(level);
    }

    // What the host has told and the stage has not taken, in order.
    [[nodiscard]] std::vector<session::Told> take_told() {
        std::vector<session::Told> told = std::exchange(told_, {});
        std::ranges::move(shared_.reach->take_messages(), std::back_inserter(told));
        return told;
    }

    void hear(const std::vector<session::Told>& told, std::vector<world::Box>& holes, bool aside) {
        for (const session::Told& each : told) {
            if (const auto* welcome = std::get_if<game::Welcome>(&each)) {
                welcomed(*welcome);
            } else if (const auto* no = std::get_if<game::Refused>(&each)) {
                refused(*no);
            } else if (const auto* gone = std::get_if<session::Unseated>(&each)) {
                left(gone->seat);
            } else if (const auto* list = std::get_if<game::Characters>(&each)) {
                listed_ = list->characters;
                if (choosing_ && choosing_->seat == list->seat) {
                    choosing_->characters = list->characters;
                }
            } else if (const auto* accounts = std::get_if<game::Accounts>(&each)) {
                // The realm passwords are worked with is the host's with
                // the key it showed: another host that says the same realm
                // showed another key, and is given nothing of use there.
                accounts_ = *accounts;
                accounts_.realm = account::realm_at(
                    accounts->realm, shared_.reach->get_host_key().value_or(net::Key()));
                accounts_told_ = true;
            } else if (const auto* in = std::get_if<game::LoggedIn>(&each)) {
                flags_[in->seat] = in->flags;
                login_answered(in->seat, true, false);
            } else if (const auto* denied = std::get_if<game::Denied>(&each)) {
                login_answered(denied->seat, false, denied->wait);
            } else if (const auto* site = std::get_if<game::Placed>(&each)) {
                placed(*site, holes, aside);
            } else if (const auto* taken = std::get_if<game::Unplaced>(&each)) {
                forget_coming(taken->number);
                take_site(taken->number, holes);
            }
        }
    }

    // The sites newly told come into view, with the land's surface taken
    // away over their cuttings.
    void show_holes(const std::vector<world::Box>& holes, bool fade) {
        if (!holes.empty()) {
            // Every seat draws the new sites, and the land with their
            // cuttings in it.
            std::vector<view::LevelMeshes*> views;
            for (const std::unique_ptr<Seat>& seat : seats_) {
                seat->show_sites(fade);
                views.push_back(&seat->meshes());
            }
            for (const world::Box& hole : holes) {
                view::remake_land(shared_.renderer, shared_.level, views, hole);
            }
        }
    }

    Shared shared_;
    // The players' seats, in the order of their numbers, which is the order
    // of their panes.
    std::vector<std::unique_ptr<Seat>> seats_;
    // Who the first player is, if that was said; and the folder what
    // players have asked to be remembered of who they are is kept in.
    PlayerSetup who_;
    std::optional<std::filesystem::path> own_;
    // Whether this is a recording being played.
    bool replayed_ = false;
    // Whether the host keeps accounts, and its realm, once it has said;
    // and what each seat's account is let do, as the host said when the
    // seat said whose it was.
    // Whether the host keeps accounts; and its realm as it is to this
    // client (account::realm_at), not as the host said it.
    game::Accounts accounts_;
    bool accounts_told_ = false;
    std::map<session::Seat, std::vector<std::string>> flags_;
    // A player who is saying who they are and choosing a character to
    // join as, if one is.
    std::optional<Choosing> choosing_;
    // Whose player is looking at what their character holds, if any is.
    std::optional<session::Seat> looking_in_;
    // Proofs still being made for those who stayed out after all.
    std::vector<work::Aside<account::Proof>> unwanted_;
    // The sites that have been placed and are not in the level yet, in the
    // order they were placed in; and meshes still being made of sites that
    // are not wanted as they were.
    std::deque<Coming> coming_;
    std::vector<work::Aside<view::SiteMade>> unwanted_sites_;
    // The level as it was told, before any site; how many of the meshes
    // that every seat draws are its own; the sites that are in the level,
    // by number, each with its meshes and the cell they are measured from;
    // and the meshes that sites taken out have left.
    struct Shown {
        places::PlacedSite site;
        world::Cell origin;
        std::vector<render::MeshId> pieces;
        std::vector<render::MeshId> places;
    };
    world::Level base_;
    std::size_t base_pieces_ = 0;
    std::map<std::uint32_t, Shown> sites_;
    std::vector<render::MeshId> spare_meshes_;
    // A seat that is saying who its player is, until the host answers; and
    // for whoever waits for one, the last answer, the characters last
    // listed, and why a player was last not let in.
    std::optional<Asking> logging_;
    std::optional<bool> answered_;
    // Whether the host's last answer was that it would not look yet.
    bool told_to_wait_ = false;
    std::optional<std::vector<game::Character>> listed_;
    std::string why_refused_;
    // Whether the stage is done with: the first player did not join after
    // all.
    bool over_ = false;
    // The players who have asked to join and have not been answered, by
    // the seat asked for, each with the device they are to play with; and
    // what the host has told that has not been taken.
    std::map<session::Seat, std::optional<Device>> joining_;
    std::vector<session::Told> told_;
    bool wires_ = false;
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
    if (!stage->begun()) {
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
    return create_level_stage(renderer, game::first_dungeon_recipe(), options, bot, true);
}

std::unique_ptr<Stage> make_generated_stage(render::Renderer& renderer, std::uint64_t seed,
                                            world::Cell shape, bool bot,
                                            const HostOptions& options) {
    return create_level_stage(renderer, game::made_dungeon_recipe(seed, shape), options, bot, true);
}

std::unique_ptr<Stage> make_land_stage(render::Renderer& renderer, int levels, bool deterministic,
                                       const HostOptions& options) {
    return create_level_stage(renderer, game::trial_land_recipe(levels), options, false,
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
