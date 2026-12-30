#include "client/stage.h"

#include "bindings/bindings.h"
#include "client/collision_view.h"
#include "client/host_connection.h"
#include "client/joining.h"
#include "client/objects_in_view.h"
#include "client/seat.h"
#include "client/shown_places.h"
#include "client/stage_state.h"
#include "logging/logging.h"
#include "render/shapes.h"
#include "sim/sim.h"
#include "timing/timing.h"
#include "view/level_view.h"
#include "world/level.h"
#include "world/position.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace client {

namespace {

const logging::Tag kLog("client.stage");

using bindings::Device;
using bindings::get_device;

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

sim::BodyView interpolate_other_character(const sim::BodyView& previous,
                                          const sim::BodyView& latest, float tick_fraction,
                                          timing::TickRate tick_rate) {
    sim::BodyView drawn = latest;
    if (!is_jump(previous.feet, latest.feet, tick_rate)) {
        drawn.feet = interpolate_position(previous.feet, latest.feet, tick_fraction, tick_rate);
        drawn.facing = interpolate_facing(previous.facing, latest.facing, tick_fraction);
    }
    return drawn;
}

class LevelStage final : public Stage {
public:
    // `players` may log the first player in. With `replayed`, input is ignored
    // and players come from the recording.
    LevelStage(render::Renderer& renderer, std::unique_ptr<HostConnection> connection,
               PlayerSetup players, std::optional<std::filesystem::path> user_folder, bool bot,
               bool deterministic, bool replayed)
        : state_{
              .renderer = renderer,
              .deterministic = deterministic,
              .bot = bot,
              .replayed = replayed,
              .connection = std::move(connection),
              .level = {},
              .made_places = {},
              .portals = {},
              .level_meshes = {},
              .land_pool = std::make_shared<view::LandPool>(),
              .cube = renderer.add_mesh(render::make_cube()),
              .sphere = renderer.add_mesh(render::make_sphere()),
              .looks = {},
              .bodies = {},
              .lying_objects = {},
              .styled_objects = {},
              .seats = {},
              .other_characters = {},
          },
          places_(state_), joining_(state_, std::move(players), std::move(user_folder),
                                    [this](bool fade) { process_messages(fade); }) {
        // The world is always the first message.
        messages_ = state_.connection->take_messages();
        if (messages_.empty() || !std::holds_alternative<game::WorldInfo>(messages_.front())) {
            logging::log_error(kLog, "the host did not send its world");
            return;
        }
        auto world = std::get<game::WorldInfo>(std::move(messages_.front()));
        state_.level = std::move(world.level);
        state_.made_places = std::move(world.places);
        messages_.erase(messages_.begin());
        state_.level_meshes = view::add_piece_meshes(renderer, state_.level);
        places_.set_base_level();
        places_.use_scripts(world.scripts_version);
        if (replayed) {
            process_messages(false);
        } else {
            joining_.start_first_player();
        }
    }

    // True if a player is in or joining, or this is a replay.
    [[nodiscard]] bool has_started() const {
        return state_.replayed || !seats_.empty() || joining_.is_window_open();
    }

    // Sends the event to the seat that uses the device. With one player that
    // is every device.
    void handle_event(const SDL_Event& event) override {
        const std::optional<Device> device = get_device(event);
        if (!device) {
            return;
        }
        if (joining_.handle_event(event, *device)) {
            return;
        }
        Seat* seat = find_seat_for(*device, is_press(event));
        if (seat == nullptr) {
            return;
        }
        seat->handle_event(event);
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED && seat->get_device() == device) {
            seat->set_device(std::nullopt);
        }
    }

    // Whoever joins may use any device in their window, so nothing counts meanwhile.
    void update_devices(const SDL_Event& event) override {
        const std::optional<Device> device = get_device(event);
        if (device && is_use(event) && seats_.size() == 1 && !joining_.is_anyone_joining()) {
            seats_.front()->use_device(*device);
        }
    }

    [[nodiscard]] std::vector<LocalPlayer> get_players() const override {
        std::vector<LocalPlayer> players;
        for (const auto& [pane, seat] : std::views::zip(create_panes(seats_.size()), seats_)) {
            players.push_back({
                .character = seat->get_character_id(),
                .share =
                    {
                        .left = pane.left,
                        .top = pane.top,
                        .width = pane.width,
                        .height = pane.height,
                    },
                .facts =
                    {
                        .has_device = seats_.size() == 1 || seat->get_device().has_value(),
                        .is_map_open = seat->is_showing_map(),
                    },
            });
        }
        return players;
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
        facts.status.append_range(state_.connection->get_status());
        facts.may_add_player = joining_.can_add_player();
        joining_.fill_facts(facts);
    }

    [[nodiscard]] script::Version get_scripts_version() const override {
        return state_.connection->get_simulation().get_kinds()->version;
    }

    [[nodiscard]] interface::ObjectValue read_object(sim::ObjectId object,
                                                     std::string_view name) const override {
        return client::read_object(state_.connection->get_simulation(), object, name);
    }

    [[nodiscard]] interface::ObjectValues read_values(sim::ObjectId object) const override {
        return read_object_values(state_.connection->get_simulation(), object);
    }

    [[nodiscard]] std::vector<sim::ObjectId>
    find_held_objects(sim::ObjectId holder) const override {
        return client::find_held_objects(state_.connection->get_simulation(), holder);
    }

    [[nodiscard]] std::vector<interface::ObjectInView>
    find_objects_in_view(sim::ObjectId character, float reach, float aspect) const override {
        const Seat* seat = find_seat_of(character);
        return seat != nullptr ? client::find_objects_in_view(state_, *seat, reach, aspect)
                               : std::vector<interface::ObjectInView>();
    }

    void set_styled_objects(const std::vector<interface::StyledObject>& styled) override {
        state_.styled_objects = styled;
    }

    [[nodiscard]] bool is_capturing_mouse() const override {
        return std::ranges::any_of(seats_,
                                   [](const auto& seat) { return seat->is_capturing_mouse(); });
    }

    [[nodiscard]] bool can_shared_interface_take(const SDL_Event& event) const override {
        return !joining_.is_window_open() || joining_.can_interface_take(event);
    }

    [[nodiscard]] sim::ObjectId find_character(const SDL_Event& event) const override {
        const std::optional<Device> device = get_device(event);
        const Seat* seat = device ? find_seat_for(*device, false) : nullptr;
        return seat != nullptr ? seat->get_character_id() : sim::ObjectId();
    }

    void handle_request(const interface::Request& request) override {
        if (std::holds_alternative<interface::AddPlayer>(request)) {
            if (joining_.can_add_player()) {
                joining_.add_player();
            }
            return;
        }
        if (const auto* asked = std::get_if<interface::CharacterRequest>(&request)) {
            if (Seat* seat = find_seat_of(asked->character)) {
                seat->send_request(asked->name, convert_to_sim(asked->values));
            }
            return;
        }
        joining_.handle_request(request);
    }

    [[nodiscard]] bool is_finished() const override {
        return joining_.is_finished() || !get_end_reason().empty();
    }
    [[nodiscard]] std::string get_end_reason() const override {
        return state_.connection->get_loss_reason();
    }

    [[nodiscard]] std::optional<std::string> take_tape() override {
        return state_.connection->take_tape();
    }

    void replay_frame(std::string_view taped) override {
        state_.connection->replay_frame(taped);
        process_messages(true);
    }

    [[nodiscard]] bool has_diverged() const override {
        return state_.connection->has_diverged();
    }

    [[nodiscard]] timing::TickRate get_tick_rate() const override {
        return state_.connection->get_tick_rate();
    }

    void run_tick() override {
        joining_.send_finished_proof();
        std::map<session::Seat, sim::Input> inputs;
        std::map<session::Seat, Look> looks;
        for (const std::unique_ptr<Seat>& seat : seats_) {
            if (const std::optional<sim::Input> input = seat->begin_tick()) {
                inputs[seat->get_seat()] = *input;
            }
            looks[seat->get_seat()] = seat->take_look();
        }
        state_.connection->run_tick(inputs, looks);
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->finish_tick();
        }
        // After the seats, which look for the portal that a character has just
        // gone through. It may be gone by now.
        state_.portals = state_.connection->get_simulation().get_objects().get_portals();
        update_other_characters();
        state_.looks.update(state_.connection->get_simulation());
        state_.lying_objects.update_tick(state_.connection->get_simulation(), state_.looks);
        places_.use_scripts(get_scripts_version());
        process_messages(true);
        update_collisions();
    }

    void update_frame(const Elapsed& elapsed, float tick_fraction, timing::Time now) override {
        // The outlines are not blended between ticks, so nothing else is.
        const float drawn_fraction =
            state_.debug_view == DebugView::Collisions ? 1.0F : tick_fraction;
        for (const std::unique_ptr<Seat>& seat : seats_) {
            seat->update_frame(elapsed, drawn_fraction, now);
        }
        update_bodies(elapsed.game, drawn_fraction);
        state_.lying_objects.update_frame(drawn_fraction, get_tick_rate());
        // The last player cannot leave this way.
        const auto leaver = std::ranges::find_if(
            seats_, [](const auto& seat) { return seat->take_leave_request(); });
        if (leaver != seats_.end() && seats_.size() > 1 && !state_.bot) {
            ask_to_leave(**leaver);
        }
    }

    [[nodiscard]] std::vector<render::Pane> get_panes() const override {
        std::vector<render::Pane> panes = create_panes(seats_.size());
        for (auto&& [pane, seat] : std::views::zip(panes, seats_)) {
            pane.scene = seat->build_scene();
        }
        return panes;
    }

    // Logging in and arriving need ticks, so nobody could finish them in a pause.
    [[nodiscard]] bool can_slow_down() const override {
        return state_.connection->can_slow_down() && !seats_.empty() &&
               !joining_.is_anyone_joining() && !is_anyone_arriving();
    }

    void show_debug_view(DebugView view) override {
        if (view != state_.debug_view) {
            state_.debug_view = view;
            collision_view_.hide();
            update_collisions();
        }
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

    // Also counts a stick, if it is pushed further than it drifts.
    [[nodiscard]] static bool is_use(const SDL_Event& event) {
        constexpr int kPushed = 16000;
        return is_press(event) || (event.type == SDL_EVENT_GAMEPAD_AXIS_MOTION &&
                                   std::abs(int{event.gaxis.value}) > kPushed);
    }

    [[nodiscard]] Seat* find_seat_of(sim::ObjectId character) const {
        const auto found = std::ranges::find_if(
            seats_, [&](const auto& seat) { return seat->get_character_id() == character; });
        return found == seats_.end() ? nullptr : found->get();
    }

    // A press gives the device to a player without one. Returns nothing for
    // the device of a player who is joining.
    [[nodiscard]] Seat* find_seat_for(Device device, bool pressed) const {
        if (joining_.is_waiting_with(device)) {
            return nullptr;
        }
        if (seats_.size() == 1) {
            return seats_.front().get();
        }
        Seat* seat = find_seat_with(state_, device);
        if (seat == nullptr && pressed) {
            const auto free = std::ranges::find_if(
                seats_, [](const auto& each) { return !each->get_device().has_value(); });
            if (free != seats_.end()) {
                seat = free->get();
                seat->set_device(device);
            }
        }
        return seat;
    }

    // Gathers the characters that have no seat, keeping where each was in the
    // last tick.
    void update_other_characters() {
        const sim::Simulation& simulation = state_.connection->get_simulation();
        std::vector<StageState::OtherCharacter> others;
        const auto add = [&](sim::ObjectId id) {
            const sim::BodyView latest = simulation.get_body(id);
            const auto known =
                std::ranges::find(state_.other_characters, id, &StageState::OtherCharacter::id);
            const bool is_new = known == state_.other_characters.end();
            others.push_back({
                .id = id,
                .previous = is_new ? latest : known->latest,
                .latest = latest,
                .drawn = is_new ? latest : known->drawn,
                .previously_drawn = is_new ? latest : known->previously_drawn,
            });
        };
        for (const sim::CharacterId id : simulation.get_characters()) {
            if (std::ranges::none_of(
                    seats_, [&](const auto& seat) { return seat->get_character_id() == id; })) {
                add(id);
            }
        }
        for (const sim::ObjectInfo& object : simulation.get_objects().collect_infos()) {
            if (!sim::is_character(object.id) && simulation.has_body(object.id)) {
                add(object.id);
            }
        }
        state_.other_characters = std::move(others);
    }

    // Moves every character to where it is drawn in this frame.
    void update_bodies(float seconds, float tick_fraction) {
        for (StageState::OtherCharacter& other : state_.other_characters) {
            other.previously_drawn = std::exchange(
                other.drawn, interpolate_other_character(other.previous, other.latest,
                                                         tick_fraction, get_tick_rate()));
            state_.bodies.update(other.id, state_.looks, seconds, get_tick_rate());
        }
        for (const std::unique_ptr<Seat>& seat : seats_) {
            state_.bodies.update(seat->get_character_id(), state_.looks, seconds, get_tick_rate());
        }
        state_.bodies.forget_missing();
    }

    void update_collisions() {
        if (state_.debug_view == DebugView::Collisions) {
            std::uint32_t views = 0;
            for (const std::unique_ptr<Seat>& seat : seats_) {
                views |= seat->get_world_view_mask();
            }
            collision_view_.update(state_.connection->get_simulation(), views);
        }
    }

    [[nodiscard]] bool is_anyone_arriving() const {
        return std::ranges::any_of(seats_, [](const auto& seat) { return seat->is_arriving(); });
    }

    void handle_welcome(const game::Welcome& welcome) {
        if (!joining_.is_expected(welcome.seat)) {
            return;
        }
        const std::optional<Device> device = joining_.finish_joining(welcome.seat);
        // Keep the seats sorted, since that is the order of the panes.
        const auto after = std::ranges::find_if(
            seats_, [&](const auto& each) { return each->get_seat() > welcome.seat; });
        Seat& joined = **seats_.insert(
            after, std::make_unique<Seat>(state_, welcome, [this, seat = welcome.seat] {
                return joining_.can_fly(seat);
            }));
        joined.set_device(device);
        update_seats();
    }

    void ask_to_leave(Seat& seat) {
        seat.set_leave_requested();
        state_.connection->ask(game::Leave{.seat = seat.get_seat()});
        process_messages(true);
    }

    void remove_seat(session::Seat seat) {
        if (std::erase_if(seats_, [&](const auto& each) { return each->get_seat() == seat; }) > 0) {
            update_seats();
        }
    }

    void update_seats() {
        state_.seats.clear();
        for (const std::unique_ptr<Seat>& seat : seats_) {
            state_.seats.push_back(seat.get());
            seat->set_camera_jumped();
        }
    }

    // Handles everything the host has sent. During play, the meshes of new
    // places are built on another thread and added when a frame has time.
    void process_messages(bool fade) {
        const bool aside = fade && !state_.deterministic;
        std::vector<world::Area> holes;
        if (!aside) {
            places_.finish_pending_places(holes, true);
        }
        // Handling a refusal asks a local host for more, which answers at once, so repeat
        // until nothing is left.
        for (std::vector<session::HostMessage> messages = take_messages(); !messages.empty();
             messages = take_messages()) {
            handle_messages(messages, holes, aside);
        }
        places_.finish_pending_places(holes, false);
        update_land_holes(holes, fade);
    }

    [[nodiscard]] std::vector<session::HostMessage> take_messages() {
        std::vector<session::HostMessage> messages = std::exchange(messages_, {});
        messages.append_range(std::views::as_rvalue(state_.connection->take_messages()));
        return messages;
    }

    void handle_messages(const std::vector<session::HostMessage>& messages,
                         std::vector<world::Area>& holes, bool aside) {
        for (const session::HostMessage& each : messages) {
            if (const auto* welcome = std::get_if<game::Welcome>(&each)) {
                handle_welcome(*welcome);
            } else if (const auto* left = std::get_if<session::SeatCleared>(&each)) {
                remove_seat(left->seat);
            } else if (const auto* place = std::get_if<game::PlaceShown>(&each)) {
                // The places around a new character must be there from the start.
                places_.add_place(*place, holes, aside && !is_anyone_arriving());
            } else if (const auto* removed = std::get_if<game::PlaceHidden>(&each)) {
                places_.remove_place(removed->id, holes);
            } else {
                joining_.handle_message(each);
            }
        }
    }

    // Shows new places and rebuilds the land where it was cut.
    void update_land_holes(const std::vector<world::Area>& holes, bool fade) {
        if (!holes.empty()) {
            std::vector<view::LevelMeshes*> views;
            for (const std::unique_ptr<Seat>& seat : seats_) {
                seat->show_places(fade && !seat->is_arriving());
                views.push_back(&seat->get_meshes());
            }
            view::rebuild_land(state_.renderer, state_.level, views, holes);
        }
    }

    StageState state_;
    // Sorted by number, which is the order of the panes.
    std::vector<std::unique_ptr<Seat>> seats_;
    ShownPlaces places_;
    Joining joining_;
    std::vector<session::HostMessage> messages_;
    CollisionView collision_view_{state_.renderer};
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

} // namespace

std::unique_ptr<Stage> make_hosted_stage(render::Renderer& renderer,
                                         std::unique_ptr<session::Server> host,
                                         const HostOptions& options, const PlayerSetup& players,
                                         bool bot, bool deterministic) {
    return create_stage(renderer, connect_to_local_host(std::move(host), options), players,
                        options.user_folder, bot, deterministic);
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
