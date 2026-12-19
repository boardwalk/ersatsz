#include "client/camera.h"
#include "client/devices.h"
#include "client/stage.h"

#include "account/account.h"
#include "client/hosts.h"
#include "client/logins.h"
#include "client/reach.h"
#include "ease/ease.h"
#include "host/host.h"
#include "host/level.h"
#include "host/link.h"
#include "physics/runtime.h"
#include "render/shapes.h"
#include "sim/sim.h"
#include "view/dungeon_view.h"
#include "view/piece_mesh.h"
#include "world/dungeon.h"
#include "world/land.h"
#include "world/made_dungeon.h"
#include "world/map.h"
#include "world/pieces.h"
#include "world/places.h"
#include "world/position.h"
#include "world/site.h"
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
#include <future>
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
constexpr float kFlySlowest = 10.0F;
constexpr float kFlyHurry = 4.0F;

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

// A device a player plays with: the keyboard with the mouse, or a gamepad.
// Nought is the keyboard, and a gamepad is one more than SDL's number for
// it.
using Device = std::int64_t;
constexpr Device kKeyboard = 0;

// The device an event is from, if it is from one a player plays with.
std::optional<Device> device_of(const SDL_Event& event) {
    switch (event.type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
    case SDL_EVENT_MOUSE_MOTION:
    case SDL_EVENT_MOUSE_WHEEL:
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP:
        return kKeyboard;
    case SDL_EVENT_GAMEPAD_ADDED:
    case SDL_EVENT_GAMEPAD_REMOVED:
        return Device{event.gdevice.which} + 1;
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        return Device{event.gbutton.which} + 1;
    case SDL_EVENT_GAMEPAD_AXIS_MOTION:
        return Device{event.gaxis.which} + 1;
    default:
        return std::nullopt;
    }
}

// How long a player holds their leave button to leave, in seconds.
constexpr float kLeaveHeld = 1.0F;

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

// A stick's push, with nothing inside the dead zone.
Push stick(const Devices& devices, SDL_GamepadAxis x_axis, SDL_GamepadAxis y_axis) {
    const Push push{.x = devices.axis(x_axis), .y = -devices.axis(y_axis)};
    return std::hypot(push.x, push.y) < kStickDeadZone ? Push{} : push;
}

class Seat;

// What the seats of a stage share: the host, which is this program's own,
// and the way to it; the level as it is drawn and looked into, with the
// sites that have been placed in it; every portal and every lock, the
// level's own and the sites'; and who is in.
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
    std::unique_ptr<Reach> reach;
    world::Dungeon level;
    std::deque<world::Portal> portals;
    std::deque<world::Lock> locks;
    // The meshes of the level's pieces and of the sites placed, which every
    // seat draws; and the tiles of the land's surface, which each seat
    // draws round where its own camera looks, and shares where another
    // draws the same.
    view::DungeonMeshes pieces;
    std::shared_ptr<view::LandPool> land;
    render::MeshId capsule;
    render::MeshId cube;
    render::MeshId sphere;
    // The seats there are, for each to draw the others' characters.
    std::vector<const Seat*> seats;
    // The characters in the simulation that are no seat's: those of players
    // on other machines. Each as the last tick left it and as the one
    // before did.
    struct Stranger {
        sim::CharacterId id = 0;
        sim::CharacterView last;
        sim::CharacterView latest;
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
    Seat(Shared& shared, const host::Welcome& welcome, bool may_fly)
        : shared_(shared), renderer_(shared.renderer), reach_(shared.reach.get()),
          placing_(welcome.feet), number_(welcome.number), name_(welcome.name),
          level_(shared.level), portals_(shared.portals), locks_(shared.locks), seat_(welcome.seat),
          who_(welcome.character), steady_(shared.steady), bot_(shared.bot), start_(welcome.start),
          focus_(world::moved(level_.start, {0.0F, kFocusHeight, 0.0F})), may_fly_(may_fly),
          capsule_(shared.capsule), cube_(shared.cube), sphere_(shared.sphere),
          meshes_(view::share_meshes(shared.renderer, shared.level, shared.pieces, shared.land,
                                     world::cell_of(welcome.feet))) {
        latest_.feet = welcome.feet;
        snap();
        camera_.behind(latest_.facing);
        cut_camera();
        // With a host some way off the simulation may not have the
        // character yet: the camera goes behind it once it does.
        unseen_ = placing_.has_value();
        flying_camera_.distance = 19.0F;
        if (level_.land) {
            // Out to where the whole of the land that is drawn can be seen.
            flying_camera_.farthest = reach_of(*level_.land);
        }
    }

    // When the stage goes while the character is flying, it is to be where
    // it has flown to: the host keeps it there as it goes. The tiles of
    // land the seat drew are given up.
    ~Seat() {
        try {
            if (flying_) {
                reach_->ask(host::Place{.seat = seat_, .feet = feet_now()});
            }
            view::release_land(meshes_);
        } catch (const std::exception& error) {
            std::fprintf(stderr, "ersatsz: could not keep the world: %s\n", error.what());
        }
    }
    Seat(const Seat&) = delete;
    Seat& operator=(const Seat&) = delete;
    Seat(Seat&&) = delete;
    Seat& operator=(Seat&&) = delete;

    [[nodiscard]] host::Seat seat() const {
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
    [[nodiscard]] bool flying() const {
        return flying_;
    }
    // The device the player plays with, once they have one.
    [[nodiscard]] const std::optional<Device>& device() const {
        return device_;
    }
    void play_with(std::optional<Device> device) {
        device_ = device;
    }
    // The seat's meshes, for the tiles over a site's cutting to be made
    // again.
    [[nodiscard]] view::DungeonMeshes& meshes() {
        return meshes_;
    }
    // Before the player leaves: a character that is flying is put down,
    // for the host to keep it where it has flown to.
    void land() {
        if (flying_) {
            put_down();
        }
    }
    // The camera is to start again from where it is: its pane has changed.
    void moved_pane() {
        jump_ = true;
    }
    // Whether the player has asked to leave: by holding Backspace, or a
    // gamepad's back button, for a second.
    [[nodiscard]] bool leaving() const {
        return leave_held_ >= kLeaveHeld;
    }

    // An event from the player's own device.
    void handle(const SDL_Event& event) {
        devices_.handle(event);
        if (flying_) {
            flying_camera_.handle(event);
        } else {
            camera_.handle(event);
        }
        const bool key =
            event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_F && !event.key.repeat;
        const bool button = event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                            event.gbutton.button == SDL_GAMEPAD_BUTTON_NORTH;
        if ((key || button) && !bot_) {
            if (flying_) {
                put_down();
            } else if (may_fly_) {
                take_off();
            }
        }
        // A gamepad's back button takes the character back when it is let
        // go: held, it has the player leave, and they have left by then.
        const bool away_key =
            event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_R && !event.key.repeat;
        const bool away_button = event.type == SDL_EVENT_GAMEPAD_BUTTON_UP &&
                                 event.gbutton.button == SDL_GAMEPAD_BUTTON_BACK;
        // Being put somewhere is, like flying, for those who are let.
        if ((away_key || away_button) && !bot_ && may_fly_) {
            go_back();
        }
    }

    // Before a tick: what the player asks of the character in it. Nothing
    // while it flies, or is still to be put where it was asked to be: it
    // is not in the world. And nothing where a bot plays for the player.
    [[nodiscard]] std::optional<sim::Input> before_tick() {
        if (flying_ || !arrived()) {
            return std::nullopt;
        }
        last_ = latest_;
        const sim::Simulation& simulation = reach_->simulation();
        feet_before_ = simulation.character(who_).feet;
        portals_before_ = simulation.portals(who_);
        return bot_ ? std::nullopt : std::optional(player_input());
    }

    // After a tick, if there was one: takes the character as the tick left
    // it. One that has just come where it was asked to be put is looked at
    // afresh.
    void after_tick(bool ticked) {
        if (ticked && !flying_) {
            const bool waited = placing_.has_value();
            const sim::Simulation& simulation = reach_->simulation();
            if (!arrived()) {
                // Still to come.
            } else if (waited) {
                if (std::exchange(unseen_, false)) {
                    snap();
                    camera_.behind(latest_.facing);
                }
                cut_camera();
            } else {
                latest_ = simulation.character(who_);
                if (simulation.portals(who_) != portals_before_) {
                    went_through(feet_before_);
                }
            }
        }
        devices_.ticked();
    }

    void frame(float seconds, float between) {
        // Held long enough, the leave button has the player leave.
        const bool leave =
            devices_.held(SDL_SCANCODE_BACKSPACE) || devices_.held(SDL_GAMEPAD_BUTTON_BACK);
        leave_held_ = leave ? leave_held_ + seconds : 0.0F;
        drawn_before_ = drawn_now_;
        between_ = between;
        fade_in(seconds);
        const Push look = stick(devices_, SDL_GAMEPAD_AXIS_RIGHTX, SDL_GAMEPAD_AXIS_RIGHTY);
        if (shown_) {
            // A recording played: the player looks as they looked then.
            focus_ = shown_->aim;
            flying_facing_ = shown_->facing;
            jump_ = shown_->jumped;
            if (!shown_->behind) {
                behind_.reset();
            }
        } else if (flying_) {
            flying_camera_.push(look.x, look.y, seconds);
            fly(seconds);
        } else {
            camera_.push(look.x, look.y, seconds);
            follow_character(seconds);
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
        follow_land(renderer_, level_, meshes_, world::cell_of(focus_), steady_);

        drawn_now_ = drawn();
        if (flying_) {
            drawn_now_.feet = feet_now();
            drawn_now_.facing = flying_facing_;
        }
        jumped_ = jump_;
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
        const Look look = looked();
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
        // The other players' characters are in the world like anything else.
        std::vector<render::Instance> others = lock_instances(view);
        std::ranges::move(other_characters(view), std::back_inserter(others));
        scene.view = view_into(level_, meshes_, here_, eye, focus_, view, others, character);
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
    // looking at `target`: the world beyond where the portal goes, from the
    // camera carried through the portal.
    [[nodiscard]] render::Through seen_through(const world::Portal& portal,
                                               const render::Camera& camera,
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
        const render::Cut::Plane plane{
            .toward = toward,
            .from = render::dot(toward, to_render(world::from_to(view, portal.to))) -
                    (kDoorwayThick * 0.5F),
        };

        std::vector<render::Instance> things = lock_instances(view);
        std::ranges::move(other_characters(view), std::back_inserter(things));
        std::ranges::move(character_instances(view), std::back_inserter(things));
        // A character in the doorway, its middle not yet through, is already
        // coming out of the far side: what has gone through of it shows
        // there, the rest cut away with what is on this side.
        if (!behind_ && !flying_ && in_doorway(portal, world::moved(drawn().feet, kMiddle))) {
            std::ranges::move(followed([&](const sim::CharacterView& real) {
                                  return body_instances(
                                      view, world::through(portal, real.feet),
                                      world::quarter_turned(real.facing, portal.turn));
                              }),
                              std::back_inserter(things));
        }
        through.view = view_beyond(meshes_, plane, far_target, view, things);
        through.view.doorways = portal_instances(view);
        return through;
    }

    // How the player looks at the world now: as their cameras have it; or
    // in a recording played, as they looked then.
    [[nodiscard]] Look looked() const {
        if (shown_) {
            return *shown_;
        }
        Look look{
            .seat = seat_,
            .eye = focus_,
            .aim = focus_,
            .wider = 0.0F,
            .facing = flying_facing_,
            .flying = flying_,
            .behind = behind_.has_value(),
            .jumped = jumped_,
        };
        if (flying_) {
            OrbitCamera camera = flying_camera_;
            camera.target = {};
            const render::Vec3 from = camera.camera().position;
            look.eye = world::moved(focus_, {from.x, from.y, from.z});
        } else {
            const FollowCamera::Shot shot = camera_.shot();
            look.eye = shot.eye;
            look.aim = shot.aim;
            look.wider = shot.wider;
        }
        return look;
    }

    // In a recording played: how the player looked in the frame that is
    // about to be played. Whether they fly is so from before its ticks, as
    // it was then.
    void show(const Look& look) {
        if (look.flying && !flying_ && reach_->simulation().has(who_)) {
            keys_lifted_ = reach_->simulation().keys(who_).size();
            out_lifted_ = reach_->simulation().portals(who_) > 0;
        }
        flying_ = look.flying;
        shown_ = look;
    }

    [[nodiscard]] std::vector<std::string> status() const {
        const world::Position feet = feet_now();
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
        if (flying_) {
            status.emplace_back("flying");
        }
        // Flying, the character is out of the simulation: it holds what it
        // held as it took off.
        const sim::Simulation& simulation = reach_->simulation();
        const bool in = !flying_ && simulation.has(who_);
        const std::size_t held = in ? simulation.keys(who_).size() : keys_lifted_;
        const bool out = in ? simulation.portals(who_) > 0 : out_lifted_;
        const std::string keys = "keys held: " + std::to_string(held);
        if (going_) {
            status.push_back(going_->site ? "going to site " + std::to_string(*going_->site) +
                                                ", " + std::to_string(going_->done) + " done"
                                          : "nowhere to go");
            status.push_back(keys);
        } else {
            if (out) {
                status.emplace_back("out by the way out: done");
            }
            if (!level_.locks.empty()) {
                status.push_back(keys + " of " + std::to_string(level_.locks.size()));
            }
        }
        return status;
    }

    void show_wires(bool shown) {
        wires_ = shown;
    }

    void look(float yaw, float pitch, float distance) {
        camera_.look(yaw, pitch, distance);
        cut_camera();
    }

    // Where the player's way through the world has got to.
    void going(const host::Going& going) {
        going_ = going;
    }

    // Puts the sites that have been placed and are not among the seat's
    // meshes yet among them, to be drawn. They come into view over kFadeIn
    // if they are to `fade`, or at once.
    void show_sites(bool fade) {
        const std::size_t first = meshes_.pieces.size();
        for (std::size_t piece = first; piece < shared_.pieces.pieces.size(); ++piece) {
            meshes_.pieces.push_back(shared_.pieces.pieces.at(piece));
        }
        for (std::size_t piece = meshes_.buried.size(); piece < shared_.pieces.buried.size();
             ++piece) {
            meshes_.buried.push_back(shared_.pieces.buried.at(piece));
        }
        if (meshes_.pieces.size() == first) {
            return;
        }
        for (std::size_t piece = first; fade && piece < meshes_.pieces.size(); ++piece) {
            meshes_.pieces.at(piece).shown = 0.0F;
            appearing_.push_back({.piece = piece, .along = 0.0F});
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
        // And those of players on other machines, part of the way from
        // where the tick before left them to where the last did.
        for (const Shared::Stranger& stranger : shared_.strangers) {
            const world::Vec3 step = world::from_to(stranger.last.feet, stranger.latest.feet);
            const bool far = std::hypot(step.x, step.y, step.z) > kFurthestStep;
            const world::Position feet =
                far ? stranger.latest.feet
                    : world::moved(stranger.last.feet, step * std::min(between_, 1.0F));
            std::ranges::move(body_instances(view, feet, stranger.latest.facing),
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
        if (!flying_ && arrived()) {
            latest_ = reach_->simulation().character(who_);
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

    // Where the character's feet are: where the world has them, or flying,
    // under the point the camera looks at.
    [[nodiscard]] world::Position feet_now() const {
        return flying_ ? world::moved(focus_, {0.0F, -kFocusHeight, 0.0F}) : latest_.feet;
    }

    // Flying. The character leaves the world for as long as it flies: the
    // host takes it out of the simulation, where it is in nobody's way, and
    // the world does not tick unless another player is on the ground. What
    // moves is the point the camera looks at, with the character drawn
    // under it, for the others to see too. Nothing stops it. It is a way of
    // getting about and of looking at things, not part of the game, and is
    // not in what the world keeps of what happened.
    void fly(float seconds) {
        const auto held = [&](SDL_Scancode key, SDL_GamepadButton button) {
            return devices_.held(key) || devices_.held(button) ? 1.0F : 0.0F;
        };
        const float up = held(SDL_SCANCODE_SPACE, SDL_GAMEPAD_BUTTON_SOUTH) -
                         held(SDL_SCANCODE_C, SDL_GAMEPAD_BUTTON_EAST);
        const bool hurry = devices_.held(SDL_SCANCODE_LSHIFT) ||
                           devices_.held(SDL_SCANCODE_RSHIFT) ||
                           devices_.axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 0.5F;
        const float speed =
            std::max(flying_camera_.distance, kFlySlowest) * (hurry ? kFlyHurry : 1.0F);
        const world::Vec3 along = heading(pushed());
        focus_ = world::moved(focus_, (along + world::Vec3(0.0F, up, 0.0F)) * (speed * seconds));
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
        start_again(start_);
    }

    // Takes the character off the ground to fly, the camera looking the way
    // it looked.
    void take_off() {
        // The host takes the character out of the world: it is in nobody's
        // way while it flies.
        if (reach_->simulation().has(who_)) {
            keys_lifted_ = reach_->simulation().keys(who_).size();
            out_lifted_ = reach_->simulation().portals(who_) > 0;
        }
        reach_->ask(host::Lift{.seat = seat_});
        placing_.reset();
        flying_ = true;
        jump_ = true;
        steering_ = {};
        const sim::CharacterView character = drawn();
        flying_facing_ = character.facing;
        focus_ = world::moved(character.feet, {0.0F, kFocusHeight, 0.0F});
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
        if (!level_.land) {
            if (!world::inside(level_.sky, feet) &&
                std::ranges::none_of(level_.spaces, [&](const world::Space& space) {
                    return world::inside(space, feet);
                })) {
                start_again(latest_.feet);
                return;
            }
        } else if (const world::Cell cell = world::cell_of(feet);
                   world::in_ground(*level_.land, cell, feet) &&
                   std::ranges::none_of(level_.spaces, [&](const world::Space& space) {
                       return world::inside(space, feet);
                   })) {
            // Straight up to the top of the ground there, and half a metre
            // over.
            const float top = static_cast<float>(world::land_top(*level_.land, feet)) /
                              static_cast<float>(world::kStepsPerMetre);
            const float height = world::from_to(world::position_of({cell.x, 0, cell.z}), feet).y;
            feet = world::moved(feet, {0.0F, top + 0.5F - height, 0.0F});
        }
        start_again(feet);
    }

    // Has the host put the character down at `feet`, as one new to the
    // world there.
    void start_again(const world::Position& feet) {
        reach_->ask(host::Place{.seat = seat_, .feet = feet});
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
        const sim::Simulation& simulation = reach_->simulation();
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
        const world::Position eye = camera_.shot().eye;
        const FollowCamera::Subject followed = subject();
        camera_.step(followed, seconds);
        if (behind_) {
            const world::Position now = camera_.shot().eye;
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
                camera_.carry(*behind_);
                behind_.reset();
                jump_ = true;
            }
        }
        focus_ = camera_.shot().aim;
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
        camera_.cut(subject());
        focus_ = camera_.shot().aim;
        here_ = place_of(focus_);
        camera_.cut(subject());
        focus_ = camera_.shot().aim;
    }

    // Brings what is coming into view `seconds` further into it.
    void fade_in(float seconds) {
        for (Appearing& appearing : appearing_) {
            appearing.along = ease::toward(appearing.along, 1.0F, seconds / kFadeIn);
            meshes_.pieces.at(appearing.piece).shown = ease::slow_ends(appearing.along);
        }
        std::erase_if(appearing_,
                      [](const Appearing& appearing) { return appearing.along >= 1.0F; });
    }

    // The doors that are shut and the keys that lie where they were put: a
    // slab for a door and a small block for a key, off the floor, each lock
    // in a colour of its own so that a key can be told for its door.
    [[nodiscard]] std::vector<render::Instance> lock_instances(const world::Position& view) const {
        std::vector<render::Instance> instances;
        const sim::Simulation& simulation = reach_->simulation();
        for (const world::Lock& made : locks_) {
            // Coloured by which of its dungeon's locks it is.
            const render::Color color = kLockColours.at((made.id & 0xffffU) % kLockColours.size());
            if (!simulation.opened(made.id)) {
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
            if (!simulation.taken(made.id)) {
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
        std::vector<render::Instance> instances;
        instances.reserve(portals_.size());
        const render::Vec3 half(kDoorwayThick * 0.5F, world::kPortalHigh * 0.5F,
                                world::kPortalWide * 0.5F);
        for (const world::Portal& portal : portals_) {
            // Turned about the upright so that its thin side, along east to
            // begin with, faces the way it faces.
            const float turn =
                static_cast<float>(portal.facing) * -0.5F * std::numbers::pi_v<float>;
            const world::Position middle =
                world::moved(portal.at, {0.0F, world::kPortalHigh * 0.5F, 0.0F});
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
        // Flying, there is no world under the character to cast it on.
        constexpr float kFrom = 0.3F;
        const world::Position knee = world::moved(character.feet, {0.0F, kFrom, 0.0F});
        if (const std::optional<float> drop =
                flying_ || !reach_->simulation().has(who_)
                    ? std::nullopt
                    : reach_->simulation().ground_below(who_, knee, 24.0F)) {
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
        const auto down = [this](SDL_Scancode a, SDL_Scancode b) {
            return devices_.held(a) || devices_.held(b) ? 1.0F : 0.0F;
        };
        Push push = stick(devices_, SDL_GAMEPAD_AXIS_LEFTX, SDL_GAMEPAD_AXIS_LEFTY);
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
        const world::Vec3 move = heading(pushed());

        sim::Input input;
        input.move_x = static_cast<std::int8_t>(std::lround(move.x * 127.0F));
        input.move_z = static_cast<std::int8_t>(std::lround(move.z * 127.0F));
        const bool jump =
            devices_.held(SDL_SCANCODE_SPACE) || devices_.held(SDL_GAMEPAD_BUTTON_SOUTH);
        input.buttons = jump ? sim::kJump : 0;
        return input;
    }

    // The members are in an order that packs them closely. What the seats
    // share, first.
    Shared& shared_;
    render::Renderer& renderer_;
    Reach* reach_;
    // Where the character has been asked to be put, until the simulation
    // has it there.
    std::optional<world::Position> placing_;
    // Whether the simulation has not had the character since the seat was
    // made.
    bool unseen_ = false;
    // What the host has told: which character the player plays; the level,
    // its portals and its locks, which the seats share; in a world, where
    // the player's way has got to; the seat, and which character of the
    // simulation is the player's; and where going back takes it.
    std::uint64_t number_;
    // What the character is called, where characters have names.
    std::string name_;
    const world::Dungeon& level_;
    const std::deque<world::Portal>& portals_;
    const std::deque<world::Lock>& locks_;
    // The device the player plays with, once they have one.
    std::optional<Device> device_;
    std::optional<host::Going> going_;
    host::Seat seat_;
    sim::CharacterId who_;
    // How many portals the character had gone through, and where its feet
    // were, as the tick being taken began.
    std::uint32_t portals_before_ = 0;
    bool steady_;
    bool bot_;
    world::Position start_;
    world::Position feet_before_;
    // The meshes of pieces coming into view, and how far along they are,
    // from 0 to 1.
    struct Appearing {
        std::size_t piece = 0;
        float along = 0.0F;
    };
    std::vector<Appearing> appearing_;
    // Whether the edges of the world's triangles are drawn over it.
    bool wires_ = false;
    // Whether the character is flying, and which way it faces as it does.
    bool flying_ = false;
    world::Vec3 flying_facing_{1.0F, 0.0F, 0.0F};
    // The character as the tick before the last and the last left it, and
    // how far between them it is drawn: see drawn().
    sim::CharacterView last_;
    sim::CharacterView latest_;
    float between_ = 1.0F;
    // The character as drawn this frame and the one before, where it flies
    // when it does, and measured on the far side of a portal once it has
    // gone through; and whether the camera
    // has jumped since the frame before, and since the last frame began.
    sim::CharacterView drawn_now_;
    sim::CharacterView drawn_before_;
    bool jumped_ = false;
    bool jump_ = false;
    // In a recording played, how the player looked in the frame.
    std::optional<Look> shown_;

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
    // What the keyboard and the gamepad hold, and for how long the leave
    // button has been held.
    Devices devices_;
    float leave_held_ = 0.0F;
    // How many keys the character held, and whether it had gone out by the
    // way out, as it last took off.
    std::size_t keys_lifted_ = 0;
    bool out_lifted_ = false;
    // Whether the player may fly, and be put somewhere.
    bool may_fly_;

    // Which place the camera looks into.
    view::Place here_;

    render::MeshId capsule_;
    render::MeshId cube_;
    render::MeshId sphere_;
    // The level's meshes as this seat draws them: the pieces every seat
    // draws, and the land round where its own camera looks.
    view::DungeonMeshes meshes_;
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

class DungeonStage final : public Stage {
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
    DungeonStage(render::Renderer& renderer, std::unique_ptr<Reach> reach, Who who,
                 std::optional<std::filesystem::path> own, bool bot, bool steady, bool replayed)
        : shared_{
              .renderer = renderer,
              .steady = steady,
              .bot = bot,
              .reach = std::move(reach),
              .level = {},
              .portals = {},
              .locks = {},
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
        told_ = shared_.reach->told();
        if (told_.empty() || !std::holds_alternative<host::World>(told_.front())) {
            std::fprintf(stderr, "ersatsz: the host did not tell the world\n");
            return;
        }
        shared_.level = std::get<host::World>(std::move(told_.front())).level;
        told_.erase(told_.begin());
        shared_.portals.assign(shared_.level.portals.begin(), shared_.level.portals.end());
        shared_.locks.assign(shared_.level.locks.begin(), shared_.level.locks.end());
        shared_.pieces = view::add_piece_meshes(renderer, shared_.level);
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
    // player who plays with it. A seat with no device yet takes the first
    // on which anything is pressed. On a device nobody plays with, its join
    // button has someone begin to join, one at a time: on a host that keeps
    // accounts what they do then is the interface's to hear, which asks for
    // what they choose (see request). A gamepad that is taken away takes
    // its player with it, unless they are the only one.
    void handle(const SDL_Event& event) override {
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
        Seat* seat = seat_with(*device);
        if (seat == nullptr && pressed(event)) {
            const auto free = std::ranges::find_if(
                seats_, [](const auto& each) { return !each->device().has_value(); });
            if (free != seats_.end()) {
                seat = free->get();
                seat->play_with(device);
            }
        }
        if (seat == nullptr) {
            if (joins(event) && !shared_.bot && !choosing_ &&
                seats_.size() + joining_.size() < render::kMostPanes) {
                drop_in(*device);
            }
            return;
        }
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED && seats_.size() > 1) {
            leave(*seat);
            return;
        }
        seat->handle(event);
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            seat->play_with(std::nullopt);
        }
    }

    // How things stand: with one player, for them; with more, the same for
    // each, said to be theirs; and how things stand with a host some way
    // off. And whoever is saying who they are and choosing a character.
    void tell(interface::Facts& facts) const override {
        if (seats_.size() == 1) {
            facts.status = seats_.front()->status();
        } else {
            for (const std::unique_ptr<Seat>& seat : seats_) {
                for (const std::string& line : seat->status()) {
                    facts.status.push_back(seat->called() + ": " + line);
                }
            }
        }
        std::ranges::copy(shared_.reach->status(), std::back_inserter(facts.status));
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
        for (const host::Character& character : choosing.characters) {
            joining.characters.push_back({
                .number = character.number,
                .name = character.name,
                .done = character.done,
                .played = character.played,
                .playing = character.playing,
            });
        }
    }

    [[nodiscard]] bool interface_may_take(const SDL_Event& event) const override {
        if (!choosing_ || !choosing_->device) {
            return true;
        }
        // Whoever is choosing types on the keyboard, whatever they play with.
        const bool typing = choosing_->page == Page::Login || choosing_->page == Page::Name;
        const std::optional<Device> from = device_of(event);
        return from == choosing_->device || (typing && from == kKeyboard);
    }

    // What whoever is choosing asks.
    void request(const interface::Request& asked) override {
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

    [[nodiscard]] bool over() const override {
        return over_;
    }

    [[nodiscard]] std::optional<std::string> taped() override {
        return shared_.reach->taped();
    }

    [[nodiscard]] std::vector<Look> looks() const override {
        std::vector<Look> looks;
        looks.reserve(seats_.size());
        for (const std::unique_ptr<Seat>& seat : seats_) {
            looks.push_back(seat->looked());
        }
        return looks;
    }

    // A frame of a recording: what the host told in it is there to be
    // taken as its ticks are; whoever was told they were in before its
    // first tick is; whoever has no look in it has left; and each looks
    // as they looked in it.
    void play(std::string_view taped, const std::vector<Look>& looks) override {
        shared_.reach->play(taped);
        listen(true);
        const auto gone = [&](const std::unique_ptr<Seat>& seat) {
            return std::ranges::find(looks, seat->seat(), &Look::seat) == looks.end();
        };
        if (std::erase_if(seats_, gone) > 0) {
            seated();
        }
        for (const Look& look : looks) {
            const auto seat = std::ranges::find_if(
                seats_, [&](const auto& each) { return each->seat() == look.seat; });
            if (seat != seats_.end()) {
                (*seat)->show(look);
            }
        }
    }

    // Has a tick taken, with what each player asks of their character:
    // the host is this program's own, and goes on as the stage does. With
    // every player flying, a host right here waits: their characters have
    // left the world. One made out to be some way off goes on, as one
    // that really was would.
    void tick() override {
        proved();
        const bool ticks =
            shared_.reach->goes_on() ||
            std::ranges::any_of(seats_, [](const auto& seat) { return !seat->flying(); });
        if (ticks) {
            std::map<host::Seat, sim::Input> asked;
            for (const std::unique_ptr<Seat>& seat : seats_) {
                if (const std::optional<sim::Input> input = seat->before_tick()) {
                    asked[seat->seat()] = *input;
                }
            }
            shared_.reach->tick(asked);
        }
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->after_tick(ticks);
        }
        if (ticks) {
            meet_strangers();
        }
        listen(true);
    }

    void frame(float seconds, float between) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->frame(seconds, between);
        }
        // A player who has asked to leave does, unless they are the only
        // one playing.
        const auto leaver =
            std::ranges::find_if(seats_, [](const auto& seat) { return seat->leaving(); });
        if (leaver != seats_.end() && seats_.size() > 1 && !shared_.bot) {
            leave(**leaver);
        }
    }

    [[nodiscard]] std::vector<render::Pane> panes() const override {
        std::vector<render::Pane> panes = laid_out(seats_.size());
        for (std::size_t seat = 0; seat < seats_.size(); ++seat) {
            panes.at(seat).scene = seats_.at(seat)->scene();
        }
        return panes;
    }

    void show_wires(bool shown) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->show_wires(shown);
        }
        wires_ = shown;
    }

    void look(float yaw, float pitch, float distance) override {
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->look(yaw, pitch, distance);
        }
    }

private:
    // Whether an event is something pressed, which gives a seat with no
    // device the one it is pressed on.
    [[nodiscard]] static bool pressed(const SDL_Event& event) {
        return (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) ||
               event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
               event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN;
    }

    // Whether an event is a device's join button pressed: Return on the
    // keyboard, the bottom face button on a gamepad.
    [[nodiscard]] static bool joins(const SDL_Event& event) {
        return (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_RETURN &&
                !event.key.repeat) ||
               (event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN &&
                event.gbutton.button == SDL_GAMEPAD_BUTTON_SOUTH);
    }

    // Takes the characters of players on other machines as the tick left
    // them: every character in the simulation that is no seat's.
    void meet_strangers() {
        const sim::Simulation& simulation = shared_.reach->simulation();
        std::vector<Shared::Stranger> now;
        for (const sim::CharacterId id : simulation.characters()) {
            if (std::ranges::any_of(seats_, [&](const auto& seat) { return seat->who() == id; })) {
                continue;
            }
            const sim::CharacterView latest = simulation.character(id);
            const auto known = std::ranges::find(shared_.strangers, id, &Shared::Stranger::id);
            now.push_back({
                .id = id,
                .last = known == shared_.strangers.end() ? latest : known->latest,
                .latest = latest,
            });
        }
        shared_.strangers = std::move(now);
    }

    // The pages of the window a player says who they are and chooses a
    // character in: see interface::Joining.
    enum class Page : std::uint8_t { Accounts, Login, Characters, Name };
    [[nodiscard]] static const char* page_name(Page page) {
        switch (page) {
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
        host::Seat seat = 0;
        Page page = Page::Accounts;
        std::vector<Page> behind;
        std::string told;
        std::string account;
        std::string name;
        std::future<account::Proof> working;
        std::string proving;
        bool remember = false;
        std::vector<SavedLogin> saved;
        std::vector<host::Character> characters;
    };

    // Has ticks taken until something is so, for what the host is asked
    // before anything is drawn: with a host some way off, an answer takes
    // the way there and back. Whether it came to be so.
    template <typename Done> bool await(Done done) {
        constexpr int kLongest = 600;
        listen(false);
        for (int tick = 0; tick < kLongest && !done(); ++tick) {
            shared_.reach->tick({});
            shared_.reach->wait();
            listen(false);
        }
        return done();
    }

    // The lowest seat nobody is in, has asked for or is choosing for.
    [[nodiscard]] host::Seat free_seat() const {
        host::Seat seat = 1;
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
        if (why == host::Refused::kPlaying) {
            return "That character is being played.";
        }
        if (why == host::Refused::kNoName) {
            return "A name is 2 to 16 letters.";
        }
        return why == host::Refused::kNameTaken ? "That name is taken."
                                                : "That character can't join now.";
    }

    // Whether the player in a seat may fly: on a host that keeps accounts
    // and is not this program's own, only one whose account is let to.
    [[nodiscard]] bool may_fly(host::Seat seat) const {
        if (!accounts_.kept || shared_.reach->runs_host()) {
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
            std::fprintf(stderr, "ersatsz: the host did not say whether it keeps accounts\n");
            return;
        }
        if (!accounts_.kept) {
            join(std::nullopt, free_seat(), std::nullopt, {});
            static_cast<void>(await([&] { return !seats_.empty() || joining_.empty(); }));
            if (seats_.empty()) {
                std::fprintf(stderr, "ersatsz: the player could not join the world\n");
            }
        } else if (who_.first.login) {
            first_as_said(*who_.first.login);
        } else if (who_.asks) {
            static_cast<void>(choose(std::nullopt));
        } else {
            std::fprintf(stderr, "ersatsz: the world keeps accounts: --login NAME says who "
                                 "plays, and --character NAME as whom\n");
        }
    }

    // Says who the player in a seat is, and waits for the host's answer:
    // whether they are.
    [[nodiscard]] bool logs_in(host::Seat seat, const std::string& name,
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
    [[nodiscard]] Known know_first(host::Seat seat, const std::string& name) {
        Known known;
        const std::vector<SavedLogin> saved = saved_logins(own_, accounts_.realm);
        const auto kept = std::ranges::find(saved, name, &SavedLogin::name);
        if (kept != saved.end()) {
            known = {.in = logs_in(seat, name, kept->proof), .tried = true};
            if (!known.in) {
                forget_login(own_, accounts_.realm, name);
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
            std::fprintf(stderr,
                         "ersatsz: %s is not a name an account can have: three to twenty-four "
                         "letters, digits, hyphens and underlines\n",
                         login.c_str());
            return;
        }
        const host::Seat seat = free_seat();
        const Known known = know_first(seat, *name);
        if (known.in) {
            join_first(seat, *name);
        } else if (who_.asks) {
            Choosing& choosing = choose(std::nullopt);
            if (choosing.page != Page::Login) {
                turn(choosing, Page::Login);
            }
            choosing.name = *name;
            choosing.told = known.tried ? "That's not the right password." : "";
        } else {
            std::fprintf(stderr, "ersatsz: %s\n",
                         known.tried
                             ? "that is not the account's password"
                             : "the world keeps accounts: the password is wanted, a line of "
                               "what the program is given to read");
        }
    }

    // The first player, known to the host, joins: as the character said,
    // if the account has it; or its first; or a new one, called as was
    // said or as the account is.
    void join_first(host::Seat seat, const std::string& account_name) {
        const std::optional<std::string>& asked = who_.first.character;
        shared_.reach->ask(host::List{.seat = seat});
        static_cast<void>(await([&] { return listed_.has_value(); }));
        const std::vector<host::Character> theirs = std::exchange(listed_, {}).value_or({});
        auto as = theirs.begin();
        if (asked) {
            as = std::ranges::find_if(theirs, [&](const host::Character& each) {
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
            std::fprintf(stderr, "ersatsz: the player could not join the world as %s: %s\n",
                         called.c_str(), why_refused_.c_str());
        }
    }

    // Someone begins to join, to play with `device`: at once, on a host
    // that keeps no accounts.
    void drop_in(Device device) {
        if (accounts_.kept) {
            static_cast<void>(choose(device));
        } else {
            join(device, free_seat(), std::nullopt, {});
        }
    }

    // Someone begins to say who they are, to play with `device` if they
    // have one yet: from the accounts remembered here, if there are any.
    Choosing& choose(std::optional<Device> device) {
        Choosing& choosing = choosing_.emplace();
        choosing.device = device;
        choosing.seat = free_seat();
        choosing.saved = saved_logins(own_, accounts_.realm);
        choosing.page = choosing.saved.empty() ? Page::Login : Page::Accounts;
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
        if (choosing_->working.valid()) {
            unwanted_.push_back(std::move(choosing_->working));
        }
        joining_.erase(choosing_->seat);
        if (logging_ && logging_->seat == choosing_->seat) {
            logging_.reset();
        }
        shared_.reach->ask(host::Leave{.seat = choosing_->seat});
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
        if (choosing.page != Page::Characters && !choosing.account.empty()) {
            choosing.account.clear();
            shared_.reach->ask(host::Leave{.seat = choosing.seat});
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
                std::async(std::launch::async,
                           [realm = accounts_.realm, name = *name, password = login.password] {
                               return account::proof_of(realm, name, password);
                           });
        }
    }

    // Once the proof of a password has been made, it is sent.
    void proved() {
        std::erase_if(unwanted_, [](const std::future<account::Proof>& each) {
            return each.wait_for(std::chrono::seconds(0)) == std::future_status::ready;
        });
        if (!choosing_) {
            return;
        }
        Choosing& choosing = *choosing_;
        if (choosing.working.valid() &&
            choosing.working.wait_for(std::chrono::seconds(0)) == std::future_status::ready) {
            ask_login(choosing.seat, choosing.proving, choosing.working.get(), false,
                      choosing.remember);
        }
    }

    // A seat saying who its player is, until the host answers: the proof
    // sent, whether it was one remembered here, and whether it is to be.
    struct Asking {
        host::Seat seat = 0;
        std::string name;
        account::Proof proof{};
        bool saved = false;
        bool remember = false;
    };

    void ask_login(host::Seat seat, const std::string& name, const account::Proof& proof,
                   bool saved, bool remember) {
        logging_ = Asking{
            .seat = seat,
            .name = name,
            .proof = proof,
            .saved = saved,
            .remember = remember,
        };
        shared_.reach->ask(host::Login{.seat = seat, .name = name, .proof = proof});
        listen(true);
    }

    // The host has said whether a seat's player is who they said.
    void login_answered(host::Seat seat, bool in) {
        if (!logging_ || logging_->seat != seat) {
            return;
        }
        const Asking asked = *logging_;
        logging_.reset();
        answered_ = in;
        if (!choosing_ || choosing_->seat != seat) {
            return;
        }
        Choosing& choosing = *choosing_;
        if (in) {
            // Remembered only if they asked to be.
            if (asked.remember) {
                remember_login(own_, accounts_.realm, asked.name, asked.proof);
            }
            choosing.account = asked.name;
            if (choosing.page != Page::Characters) {
                turn(choosing, Page::Characters);
            }
            choosing.told.clear();
            choosing.characters.clear();
            shared_.reach->ask(host::List{.seat = seat});
            return;
        }
        if (asked.saved) {
            // One remembered that is not right any more is not kept.
            forget_login(own_, accounts_.realm, asked.name);
            std::erase_if(choosing.saved,
                          [&](const SavedLogin& each) { return each.name == asked.name; });
        }
        if (choosing.saved.empty()) {
            // There is no page of those remembered to go back to.
            choosing.behind.clear();
            choosing.page = Page::Login;
        } else if (choosing.page != Page::Login) {
            turn(choosing, Page::Login);
        }
        choosing.account.clear();
        choosing.name = asked.name;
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
    void join(std::optional<Device> device, host::Seat seat, std::optional<std::uint64_t> character,
              std::string name) {
        joining_[seat] = device;
        shared_.reach->ask(
            host::Join{.seat = seat, .character = character, .name = std::move(name)});
        listen(true);
    }

    // The host has let a player in: they have a seat, with the device
    // they asked from, and whoever was choosing with it has chosen.
    void welcomed(const host::Welcome& welcome) {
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
    void refused(const host::Refused& no) {
        if (joining_.erase(no.seat) == 0) {
            return;
        }
        why_refused_ = said_of(no.why);
        if (choosing_ && choosing_->seat == no.seat) {
            choosing_->told = why_refused_;
            if (choosing_->page == Page::Characters) {
                shared_.reach->ask(host::List{.seat = no.seat});
            }
        }
    }

    void leave(Seat& seat) {
        seat.land();
        shared_.reach->ask(host::Leave{.seat = seat.seat()});
        std::erase_if(seats_, [&](const auto& each) { return each.get() == &seat; });
        seated();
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
    // the level, to be drawn and to be looked into, with its portals and its
    // locks: the land's surface is taken away over its cutting. It comes
    // into view over kFadeIn if it is to `fade`, or at once.
    void listen(bool fade) {
        // With a host right here, hearing a refusal asks for the characters
        // again, which are told at once: so until nothing more is told.
        std::vector<world::Box> holes;
        for (std::vector<host::Told> told = take_told(); !told.empty(); told = take_told()) {
            hear(told, holes);
        }
        show_holes(holes, fade);
    }

    // What the host has told and the stage has not taken, in order.
    [[nodiscard]] std::vector<host::Told> take_told() {
        std::vector<host::Told> told = std::exchange(told_, {});
        std::ranges::move(shared_.reach->told(), std::back_inserter(told));
        return told;
    }

    void hear(const std::vector<host::Told>& told, std::vector<world::Box>& holes) {
        for (const host::Told& each : told) {
            if (const auto* going = std::get_if<host::Going>(&each)) {
                goings_.push_back(*going);
            } else if (const auto* welcome = std::get_if<host::Welcome>(&each)) {
                welcomed(*welcome);
            } else if (const auto* no = std::get_if<host::Refused>(&each)) {
                refused(*no);
            } else if (const auto* list = std::get_if<host::Characters>(&each)) {
                listed_ = list->characters;
                if (choosing_ && choosing_->seat == list->seat) {
                    choosing_->characters = list->characters;
                }
            } else if (const auto* accounts = std::get_if<host::Accounts>(&each)) {
                accounts_ = *accounts;
                accounts_told_ = true;
            } else if (const auto* in = std::get_if<host::LoggedIn>(&each)) {
                flags_[in->seat] = in->flags;
                login_answered(in->seat, true);
            } else if (const auto* denied = std::get_if<host::Denied>(&each)) {
                login_answered(denied->seat, false);
            } else if (const auto* site = std::get_if<host::Placed>(&each)) {
                world::Dungeon& level = shared_.level;
                if (level.land) {
                    level.land->holes.push_back(site->site.hole);
                }
                world::add_spaces(level, site->site.dungeon);
                std::ranges::copy(site->site.dungeon.portals, std::back_inserter(shared_.portals));
                std::ranges::copy(site->site.dungeon.locks, std::back_inserter(shared_.locks));
                view::add_site_pieces(shared_.renderer, level, shared_.pieces, site->site.dungeon);
                holes.push_back(site->site.hole);
            }
        }
    }

    // The sites newly told come into view, with the land's surface taken
    // away over their cuttings; and what was told of players' ways is
    // given to their seats.
    void show_holes(const std::vector<world::Box>& holes, bool fade) {
        if (!holes.empty()) {
            // Every seat draws the new sites, and the land with their
            // cuttings in it.
            std::vector<view::DungeonMeshes*> views;
            for (const std::unique_ptr<Seat>& seat : seats_) {
                seat->show_sites(fade);
                views.push_back(&seat->meshes());
            }
            for (const world::Box& hole : holes) {
                view::remake_land(shared_.renderer, shared_.level, views, hole);
            }
        }
        // Where a player's way has got to may be told before their seat is
        // made: it is given to them once it is.
        std::erase_if(goings_, [&](const host::Going& going) {
            const auto seat = std::ranges::find_if(
                seats_, [&](const auto& each) { return each->seat() == going.seat; });
            if (seat != seats_.end()) {
                (*seat)->going(going);
            }
            return seat != seats_.end();
        });
    }

    Shared shared_;
    // The players' seats, in the order of their numbers, which is the order
    // of their panes.
    std::vector<std::unique_ptr<Seat>> seats_;
    // Who the first player is, if that was said; and the folder what
    // players have asked to be remembered of who they are is kept in.
    Who who_;
    std::optional<std::filesystem::path> own_;
    // Whether this is a recording being played.
    bool replayed_ = false;
    // Whether the host keeps accounts, and its realm, once it has said;
    // and what each seat's account is let do, as the host said when the
    // seat said whose it was.
    host::Accounts accounts_;
    bool accounts_told_ = false;
    std::map<host::Seat, std::vector<std::string>> flags_;
    // A player who is saying who they are and choosing a character to
    // join as, if one is.
    std::optional<Choosing> choosing_;
    // Proofs still being made for those who stayed out after all.
    std::vector<std::future<account::Proof>> unwanted_;
    // A seat that is saying who its player is, until the host answers; and
    // for whoever waits for one, the last answer, the characters last
    // listed, and why a player was last not let in.
    std::optional<Asking> logging_;
    std::optional<bool> answered_;
    std::optional<std::vector<host::Character>> listed_;
    std::string why_refused_;
    // Whether the stage is done with: the first player did not join after
    // all.
    bool over_ = false;
    // The players who have asked to join and have not been answered, by
    // the seat asked for, each with the device they are to play with; what
    // the host has told that has not been taken; and what it has told of
    // players' ways that no seat has taken yet.
    std::map<host::Seat, std::optional<Device>> joining_;
    std::vector<host::Told> told_;
    std::vector<host::Going> goings_;
    bool wires_ = false;
};

} // namespace

namespace {

// The stage of the client of a host, reached by `reach`. Nothing if there
// is no way to the host, or its first player was said and is not let in.
std::unique_ptr<Stage> stage_of(render::Renderer& renderer, std::unique_ptr<Reach> reach,
                                const Who& who, std::optional<std::filesystem::path> own, bool bot,
                                bool steady, bool replayed = false) {
    if (!reach) {
        return nullptr;
    }
    auto stage = std::make_unique<DungeonStage>(renderer, std::move(reach), who, std::move(own),
                                                bot, steady, replayed);
    if (!stage->begun()) {
        return nullptr;
    }
    return stage;
}

// A stage of a level on its own, with no world round it, made from a
// recipe. Nothing if nothing makes a level from that.
std::unique_ptr<Stage> level_stage(render::Renderer& renderer, const host::Recipe& recipe,
                                   const Reaching& how, bool bot, bool steady) {
    std::unique_ptr<host::Host> host = level_host(recipe, bot);
    if (!host) {
        return nullptr;
    }
    return stage_of(renderer, reach_to(std::move(host), how), {}, how.own, bot, steady);
}

} // namespace

std::unique_ptr<Stage> make_dungeon_stage(render::Renderer& renderer, bool bot,
                                          const Reaching& how) {
    return level_stage(renderer, host::first_dungeon_recipe(), how, bot, true);
}

std::unique_ptr<Stage> make_made_stage(render::Renderer& renderer, std::uint64_t seed,
                                       world::Cell shape, bool bot, const Reaching& how) {
    return level_stage(renderer, host::made_dungeon_recipe(seed, shape), how, bot, true);
}

std::unique_ptr<Stage> make_land_stage(render::Renderer& renderer, int levels, bool steady,
                                       const Reaching& how) {
    return level_stage(renderer, host::trial_land_recipe(levels), how, false, steady);
}

std::unique_ptr<Stage> make_world_stage(render::Renderer& renderer, const WorldSetup& setup) {
    std::unique_ptr<host::Host> host = world_host(setup);
    if (!host) {
        return nullptr;
    }
    return stage_of(renderer, reach_to(std::move(host), setup.how), setup.who, setup.how.own,
                    setup.bot, setup.steady);
}

std::unique_ptr<Stage> make_reached_stage(render::Renderer& renderer, std::unique_ptr<Reach> reach,
                                          const Who& who, std::optional<std::filesystem::path> own,
                                          bool steady) {
    return stage_of(renderer, std::move(reach), who, std::move(own), false, steady);
}

std::unique_ptr<Stage> make_replay_stage(render::Renderer& renderer, std::string_view before,
                                         const std::string& map, bool steady) {
    return stage_of(renderer, reach_replayed(before, map), {}, std::nullopt, false, steady, true);
}

std::unique_ptr<Stage> make_joined_stage(render::Renderer& renderer, const JoinSetup& setup) {
    return make_reached_stage(renderer, reach_joined(setup), setup.who, setup.own, setup.steady);
}

} // namespace client
