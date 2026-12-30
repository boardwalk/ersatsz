#pragma once

#include "client/client_settings.h"
#include "client/elapsed.h"
#include "interface/facts.h"
#include "interface/host.h"
#include "interface/objects.h"
#include "interface/requests.h"
#include "land/land.h"
#include "render/renderer.h"
#include "render/scene.h"
#include "script/scripts.h"
#include "timing/tick_rate.h"
#include "timing/timing.h"
#include "user/servers.h"
#include "world/position.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace session {
class Server;
}

namespace client {

// A player at this machine. `share` is their part of the window, which is 1 wide and 1 high.
struct LocalPlayer {
    sim::ObjectId character;
    interface::Area share;
    interface::PlayerFacts facts;
};

// Something the client can run and show, such as a world or the menu. Each
// frame calls handle_event, run_tick as often as due, then update_frame.
class Stage : public interface::ObjectSource {
public:
    Stage() = default;
    ~Stage() override = default;
    Stage(const Stage&) = delete;
    Stage& operator=(const Stage&) = delete;

    virtual void handle_event(const SDL_Event& event) = 0;

    // Gets every event, also those that the interface takes, to know who uses which device.
    virtual void update_devices(const SDL_Event& /*event*/) {}

    virtual void run_tick() = 0;
    [[nodiscard]] virtual timing::TickRate get_tick_rate() const {
        return {};
    }

    // Advances anything visual only, such as the camera. `tick_fraction` is
    // the point between the last two ticks to draw, where 1 is the last.
    virtual void update_frame(const Elapsed& /*elapsed*/, float /*tick_fraction*/,
                              timing::Time /*now*/) {}

    // Can the game run slower than real time, or pause?
    [[nodiscard]] virtual bool can_slow_down() const {
        return false;
    }

    // One pane for each player's view, together filling the window.
    [[nodiscard]] virtual std::vector<render::Pane> get_panes() const = 0;

    // Hides the mouse and holds it in place.
    [[nodiscard]] virtual bool is_capturing_mouse() const {
        return false;
    }

    // While someone joins in split screen, only they may use the interface that all share,
    // though any keyboard may type into it.
    [[nodiscard]] virtual bool can_shared_interface_take(const SDL_Event& /*event*/) const {
        return true;
    }

    // Returns the character of the player whose device it came from, or zero.
    [[nodiscard]] virtual sim::ObjectId find_character(const SDL_Event& /*event*/) const {
        return {};
    }

    [[nodiscard]] virtual std::vector<LocalPlayer> get_players() const {
        return {};
    }

    virtual void fill_facts(interface::Facts& /*facts*/) const {}

    // The interface's scripts are read again when this changes.
    [[nodiscard]] virtual script::Version get_scripts_version() const {
        return {};
    }

    virtual void handle_request(const interface::Request& /*request*/) {}

    // Replaces those of the last frame. Call before get_panes.
    virtual void set_styled_objects(const std::vector<interface::StyledObject>& /*styled*/) {}

    [[nodiscard]] virtual bool is_finished() const {
        return false;
    }
    // For the player, or empty if they ended it themselves.
    [[nodiscard]] virtual std::string get_end_reason() const {
        return {};
    }

    // Returns what was recorded since the last call.
    [[nodiscard]] virtual std::optional<std::string> take_tape() {
        return std::nullopt;
    }

    // Supplies a recorded frame before its ticks. has_diverged is true if the
    // replay came out differently or could not be read.
    virtual void replay_frame(std::string_view /*tape*/) {}
    [[nodiscard]] virtual bool has_diverged() const {
        return false;
    }

    // Called every frame.
    virtual void show_debug_view(DebugView /*view*/) {}

    // For screenshots. Angles are in radians and the distance in metres.
    virtual void set_camera(float /*yaw*/, float /*pitch*/, float /*distance*/) {}

    virtual void open_map() {}
};

// Simulates network conditions to a local host (session::Lag). Times are in
// seconds, and `loss` is the share of packets lost.
struct SimulatedLag {
    double delay = 0.0;
    double jitter = 0.0;
    float loss = 0.0F;
    std::string map;
};

// An empty address means all of this machine's.
struct ListenAddress {
    std::string address;
    std::uint16_t port = 0;
};

// For a host in this program. `listen` lets other machines join.
struct HostOptions {
    std::optional<SimulatedLag> lag;
    std::optional<ListenAddress> listen;
    bool keep_time = false;
    bool record = false;
    std::optional<std::filesystem::path> user_folder;
};

// Set if given at startup.
struct FirstPlayer {
    std::optional<std::string> account;
    std::function<std::optional<std::string>()> password;
    std::optional<std::string> character;
};

struct PlayerSetup {
    FirstPlayer first;
    bool can_ask = true;
};

// On failure, the functions below log the reason and return nothing.

// `deterministic` waits for terrain meshes, so that the same frame always looks the same.
std::unique_ptr<Stage> make_hosted_stage(render::Renderer& renderer,
                                         std::unique_ptr<session::Server> host,
                                         const HostOptions& options, const PlayerSetup& players,
                                         bool bot, bool deterministic);

// Any host is trusted if there is no `user_folder`.
struct JoinSetup {
    user::ServerAddress server;
    std::string map;
    PlayerSetup players;
    bool deterministic = false;
    bool keep_time = false;
    bool record = false;
    std::optional<std::filesystem::path> user_folder;
};

std::unique_ptr<Stage> make_joined_stage(render::Renderer& renderer, const JoinSetup& setup);

class HostConnection;

[[nodiscard]] std::unique_ptr<Stage>
make_connected_stage(render::Renderer& renderer, std::unique_ptr<HostConnection> connection,
                     const PlayerSetup& players, std::optional<std::filesystem::path> user_folder,
                     bool deterministic);

// Accepts "port" or "address:port".
[[nodiscard]] std::optional<ListenAddress> parse_listen_address(std::string_view text);

class MenuStage : public Stage {
public:
    enum class Choice : std::uint8_t { Nothing, Play, Host, Join };
    [[nodiscard]] virtual Choice get_choice() const = 0;
    [[nodiscard]] virtual ListenAddress get_listen_address() const = 0;
    [[nodiscard]] virtual std::unique_ptr<Stage> take_joined() = 0;
    virtual void show_error(std::string why) = 0;
};

// `join` holds everything but the address, which the menu asks for.
std::unique_ptr<MenuStage> make_menu_stage(render::Renderer& renderer, const JoinSetup& join);

// `initial_tape` is the tape from before the first frame.
std::unique_ptr<Stage> make_replay_stage(render::Renderer& renderer, std::string_view initial_tape,
                                         const std::string& map, bool deterministic);

} // namespace client
