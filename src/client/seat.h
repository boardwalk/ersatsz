#pragma once

#include "bindings/bindings.h"
#include "client/camera.h"
#include "client/elapsed.h"
#include "client/stage_state.h"
#include "interface/facts.h"
#include "render/renderer.h"
#include "sim/sim.h"
#include "timing/timing.h"
#include "view/level_view.h"
#include "world/level.h"
#include "world/position.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace client {

// A local player: their character, camera, pane and device.
class Seat {
public:
    // If the host is remote, the simulation may not have the character yet.
    // `can_fly` is asked each time, because an admin can change it.
    Seat(StageState& state, const game::Welcome& welcome, std::function<bool()> can_fly);

    ~Seat();
    Seat(const Seat&) = delete;
    Seat& operator=(const Seat&) = delete;
    Seat(Seat&&) = delete;
    Seat& operator=(Seat&&) = delete;
    [[nodiscard]] session::Seat get_seat() const {
        return seat_;
    }
    [[nodiscard]] sim::CharacterId get_character_id() const {
        return character_id_;
    }
    [[nodiscard]] std::string get_display_name() const;

    // With one player every device is theirs, and this is the last one used.
    [[nodiscard]] const std::optional<bindings::Device>& get_device() const {
        return device_;
    }

    void set_device(std::optional<bindings::Device> device) {
        device_ = device;
        device_before_.reset();
    }
    // For a player alone, who has used this one.
    void use_device(bindings::Device device);
    // Gives it to another player. This one goes back to the device used before it, if any.
    void release_device(bindings::Device device);
    // The bits of the views that show the world, not the map.
    [[nodiscard]] std::uint32_t get_world_view_mask() const;
    [[nodiscard]] view::LevelMeshes& get_meshes() {
        return meshes_;
    }
    void set_camera_jumped() {
        jump_pending_ = true;
    }

    // True once per request.
    [[nodiscard]] bool take_leave_request();

    // Asks the character's script for something.
    void send_request(std::string name, sim::Values values);
    [[nodiscard]] bool is_capturing_mouse() const;

    // The player stays until the host confirms.
    void set_leave_requested() {
        leave_requested_ = true;
    }

    void handle_event(const SDL_Event& event);

    // Returns the input for the next tick, or nothing if a bot plays or the
    // character has not arrived.
    [[nodiscard]] std::optional<sim::Input> begin_tick();

    void finish_tick();
    void update_frame(const Elapsed& elapsed, float tick_fraction, timing::Time now);
    [[nodiscard]] render::Scene build_scene() const;

    // The view to send to the host with the next tick.
    [[nodiscard]] Look take_look();

    [[nodiscard]] std::vector<std::string> get_status() const;
    void set_camera(float yaw, float pitch, float distance);
    void open_map();

    // Until the character is in the simulation.
    [[nodiscard]] bool is_arriving() const {
        return awaiting_character_;
    }

    // Draws the current places. `fade` fades in the ones that were not drawn
    // before.
    void show_places(bool fade);

    [[nodiscard]] std::vector<render::Instance>
    create_instances_for_others(const world::Position& view) const;

    [[nodiscard]] bool is_showing_map() const;

    struct ViewPoint {
        world::Position eye;
        world::Position aim;
        float extra_fov = 0.0F;
    };
    // `feet` are the character's, as seen from the camera. `is_crossing` is set while only
    // the character has gone through a portal.
    struct Sight {
        ViewPoint camera;
        world::Position feet;
        bool is_crossing = false;
    };
    // Returns nothing for the map, or without a character.
    [[nodiscard]] std::optional<Sight> get_sight() const;
    [[nodiscard]] const world::Position& get_drawn_feet() const {
        return drawn_.feet;
    }

private:
    [[nodiscard]] bool is_roofed(const world::Position& feet) const;
    [[nodiscard]] std::optional<world::Portal>
    find_visible_doorway(const world::Position& eye, const world::Position& target) const;
    [[nodiscard]] render::DoorwayView build_doorway_view(const world::Portal& portal,
                                                         const render::Camera& camera,
                                                         const world::Position& measured_from,
                                                         const world::Position& eye,
                                                         const world::Position& target) const;
    [[nodiscard]] ViewPoint get_view_point() const;
    [[nodiscard]] std::vector<render::Instance>
    create_other_characters(const world::Position& view) const;
    [[nodiscard]] view::Place find_place(const world::Position& point) const;
    void snap_to_simulation();
    [[nodiscard]] sim::BodyView interpolate_character() const;
    void reset_to_start();
    void toggle_map();
    void toggle_flying();
    void request_placement(const world::Position& feet);
    [[nodiscard]] bool has_arrived();
    [[nodiscard]] FollowCamera::Subject get_camera_subject() const;
    [[nodiscard]] const world::Portal* find_doorway_ahead(const sim::BodyView& character) const;
    void follow_character(const Elapsed& elapsed);
    void handle_travel(const world::Position& feet_before);
    void reset_camera();
    [[nodiscard]] world::Position find_pass_goal(const world::Portal& portal,
                                                 const world::Position& eye) const;
    void move_camera(const FollowCamera::Subject& followed, float seconds);
    void update_fades(float seconds);
    [[nodiscard]] std::vector<render::Instance>
    create_object_instances(const world::Position& view) const;
    [[nodiscard]] std::vector<world::Portal> find_doorways() const;
    [[nodiscard]] std::vector<render::Instance>
    create_portal_instances(const world::Position& view) const;
    [[nodiscard]] std::vector<render::Instance> create_body_instances(const world::Position& view,
                                                                      const world::Position& feet,
                                                                      world::Vec3 facing,
                                                                      Frame frame) const;
    template <typename Parts>
    [[nodiscard]] std::vector<render::Instance> create_moving_instances(const Parts& parts) const;
    [[nodiscard]] float get_opacity_from(const world::Position& eye) const;
    [[nodiscard]] std::vector<render::Instance>
    create_character_instances(const world::Position& view) const;
    [[nodiscard]] std::vector<render::Instance>
    create_character_parts(const world::Position& view, const sim::BodyView& character,
                           Frame frame) const;
    void handle_press(const bindings::Press& press);
    // Does nothing while the player looks at the map.
    void apply_styles(std::vector<render::Instance>& instances, sim::ObjectId object) const;
    [[nodiscard]] sim::Input read_player_input();

    StageState& state_;
    render::Renderer& renderer_;
    HostConnection* connection_;
    // Set until the simulation has the character there.
    std::optional<world::Position> requested_feet_;
    // Set until the simulation first has the character.
    bool awaiting_character_ = false;
    sim::CharacterId character_number_;
    std::string name_;
    const world::Level& level_;
    const std::vector<world::Portal>& portals_;
    std::optional<bindings::Device> device_;
    std::optional<bindings::Device> device_before_;
    session::Seat seat_;
    sim::CharacterId character_id_;
    // As the current tick began.
    std::uint32_t travels_before_ = 0;
    bool deterministic_;
    bool bot_;
    // Requests for the next tick.
    world::Position start_;
    world::Position feet_before_;
    // `progress` goes from 0 to 1.
    struct FadingPlace {
        sim::ObjectId id;
        float progress = 0.0F;
    };
    std::vector<FadingPlace> fading_places_;
    // The character after the last two ticks.
    sim::BodyView previous_;
    sim::BodyView latest_;
    float tick_fraction_ = 1.0F;
    // As drawn this frame and the last. Already moved through any portal the
    // character has crossed.
    sim::BodyView drawn_;
    sim::BodyView previously_drawn_;
    bool frame_jumped_ = false;
    bool jump_pending_ = false;
    // The camera has jumped since the last take_look.
    bool look_jumped_ = false;
    bool leave_requested_ = false;
    // The recorded looks of the last two ticks, in a replay.
    std::optional<Look> previous_look_;
    std::optional<Look> latest_look_;
    bool replay_jumped_ = false;

    world::Position focus_;
    FollowCamera camera_;
    bool map_open_ = false;
    MapCamera map_camera_;
    // Set while the character has gone through a portal and the camera has
    // not.
    std::optional<world::Portal> crossed_portal_;
    world::Vec3 crossing_direction_;
    bindings::Player controls_;
    bool wants_to_leave_ = false;
    std::function<bool()> can_fly_;

    view::Place current_place_;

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

[[nodiscard]] Seat* find_seat_with(const StageState& state, bindings::Device device);

} // namespace client
