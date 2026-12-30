// The game client: starts the program, opens the window, and runs the frame
// loop. The options and default controls are in docs/running.md.

#include "assets/assets.h"
#include "bindings/bindings.h"
#include "bindings/editor.h"
#include "client/client_fonts.h"
#include "client/client_settings.h"
#include "client/controls.h"
#include "client/dated.h"
#include "client/elapsed.h"
#include "client/game_actions.h"
#include "client/hosts.h"
#include "client/interface_events.h"
#include "client/recording.h"
#include "client/stage.h"
#include "client/startup.h"
#include "client/window.h"
#include "fault/fault.h"
#include "fetch/fetch.h"
#include "image/png.h"
#include "logging/logging.h"
#include "render/renderer.h"
#include "session/transport.h"
#include "settings/settings.h"
#include "timing/timing.h"
#include "tracy/Tracy.hpp"
#include "user/folder.h"
#include "work/work.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

const logging::Tag kLog("client");

// FSR 3 gathers the picture over several frames, so a headless run draws the
// last few. Its jitter pattern repeats after this many at full size.
constexpr Uint64 kHeadlessFramesDrawn = 8;
// After a long stall, catch up by at most this much.
constexpr timing::Duration kMaxCatchUp = std::chrono::milliseconds(250);
constexpr std::size_t kMaxRecordings = 20;
constexpr std::size_t kMaxLogs = 20;

// The interface, and what it needs each frame.
struct Interface {
    client::ClientFonts fonts;
    std::optional<client::Interfaces> running;
    // The set of the world's scripts when the interface's were last read.
    script::Version scripts_version;
    interface::Facts facts;
    // Pixels per window unit.
    float density = 1.0F;
};

bool save_frame(render::Renderer& renderer, const char* path) {
    const render::Image frame = renderer.read_pixels();
    return image::save_png(frame.size.width, frame.size.height, frame.rgba, image::Layout::Rgba,
                           path);
}

// Saves to the next free screenshots/ersatsz-NNNN.png in the user's folder.
void save_screenshot(render::Renderer& renderer) {
    ZoneScopedN("screenshot");
    const std::optional<std::filesystem::path> user_folder = user::get_user_folder();
    if (!user_folder) {
        logging::log_error(kLog, "could not find the user's folder for screenshots");
        return;
    }
    const std::filesystem::path screenshots = *user_folder / "screenshots";
    std::error_code error;
    std::filesystem::create_directories(screenshots, error);
    for (int number = 1; number < 10000; ++number) {
        std::string digits = std::to_string(number);
        digits.insert(0, 4 - std::min<std::size_t>(digits.size(), 4), '0');
        const std::filesystem::path file = screenshots / ("ersatsz-" + digits + ".png");
        if (std::filesystem::exists(file, error)) {
            continue;
        }
        const std::string path = std::filesystem::absolute(file, error).string();
        if (save_frame(renderer, path.c_str())) {
            logging::log_info(kLog, "saved {}", path);
        } else {
            logging::log_error(kLog, "could not save {}", path);
        }
        return;
    }
}

struct TickTimer {
    timing::Duration spent{};
    Uint64 ticks = 0;

    void add(const TickTimer& more) {
        spent += more.spent;
        ticks += more.ticks;
    }
};

double get_mean_milliseconds(const TickTimer& timer) {
    if (timer.ticks == 0) {
        return 0.0;
    }
    return timing::convert_to_milliseconds(timer.spent) / static_cast<double>(timer.ticks);
}

void run_timed_tick(client::Stage& stage, TickTimer& timer) {
    const timing::Stopwatch stopwatch;
    stage.run_tick();
    timer.spent += stopwatch.get_elapsed();
    timer.ticks += 1;
}

// Totals since the readout was last updated.
struct FrameTimer {
    timing::Time start;
    Uint64 frames = 0;
    timing::Duration drawing{};
    render::WaitTimes waited;
    TickTimer ticks;
};

// Averages over kReadoutEvery.
struct Readout {
    double fps = 0.0;
    double drawing_ms = 0.0;
    double gpu_ms = 0.0;
    double screen_ms = 0.0;
    double tick_ms = 0.0;
};

constexpr timing::Duration kReadoutEvery = std::chrono::milliseconds(500);

void update_readout(timing::Time now, FrameTimer& frames, std::optional<Readout>& readout) {
    if (now - frames.start < kReadoutEvery || frames.frames == 0) {
        return;
    }
    const auto count = static_cast<double>(frames.frames);
    const auto get_average = [&](timing::Duration total) {
        return timing::convert_to_milliseconds(total) / count;
    };
    readout = Readout{
        .fps = count / timing::convert_to_seconds(now - frames.start),
        .drawing_ms = get_average(frames.drawing),
        .gpu_ms = get_average(frames.waited.gpu),
        .screen_ms = get_average(frames.waited.screen),
        .tick_ms = get_mean_milliseconds(frames.ticks),
    };
    frames = {.start = now, .frames = 0, .drawing = {}, .waited = {}, .ticks = {}};
}

interface::Facts gather_facts(const client::Stage& stage, const std::optional<Readout>& readout,
                              Uint64 frame) {
    interface::Facts facts;
    facts.frame = frame;
    stage.fill_facts(facts);
    if (readout) {
        facts.timing = interface::Timing{
            .fps = readout->fps,
            .drawing_ms = readout->drawing_ms,
            .gpu_ms = readout->gpu_ms,
            .screen_ms = readout->screen_ms,
            .tick_ms = readout->tick_ms,
        };
    }
    return facts;
}

// `unsimulated` is the time not yet covered by a tick.
struct Clock {
    timing::Time previous;
    timing::Duration unsimulated{};
};

struct Frame {
    timing::Time now;
    std::uint32_t ticks = 0;
    client::Elapsed elapsed;
    float tick_fraction = 1.0F;
    std::vector<SDL_Event> events;
    std::vector<interface::Request> requests;
    const client::RecordedFrame* recorded = nullptr;
};

// Returns the ticks that are due, and how far the time left over reaches into
// the next one. `speed` is 1 for real time.
Frame advance_clock(Clock& clock, timing::Time now, timing::TickRate tick_rate, float speed) {
    const timing::Duration tick = tick_rate.get_length();
    const timing::Duration elapsed = std::min(now - clock.previous, kMaxCatchUp);
    const auto played =
        std::chrono::duration_cast<timing::Duration>(elapsed * static_cast<double>(speed));
    clock.previous = now;
    clock.unsimulated = std::min(clock.unsimulated + played, kMaxCatchUp);
    const auto ticks = clock.unsimulated / tick;
    clock.unsimulated -= ticks * tick;
    return {
        .now = now,
        .ticks = static_cast<std::uint32_t>(ticks),
        .elapsed =
            {
                .game = static_cast<float>(timing::convert_to_seconds(played)),
                .real = static_cast<float>(timing::convert_to_seconds(elapsed)),
            },
        .tick_fraction = static_cast<float>(timing::convert_to_seconds(clock.unsimulated) /
                                            timing::convert_to_seconds(tick)),
        .events = {},
        .requests = {},
        .recorded = nullptr,
    };
}

// `recorder` is null if the session is not recorded, and `replay` unless it is
// one.
struct Session {
    client::Recorder* recorder = nullptr;
    std::filesystem::path recording_path;
    const client::Recording* replay = nullptr;
    bool from_menu = false;
};

// Returns nothing at the end of a replay.
std::optional<Frame> prepare_frame(const client::Options& options, const Session& session,
                                   Clock& clock, timing::Time now, timing::TickRate tick_rate,
                                   float speed, Uint64 frame, std::vector<SDL_Event> events,
                                   std::vector<interface::Request> requests) {
    if (session.replay != nullptr) {
        if (frame >= session.replay->frames.size()) {
            return std::nullopt;
        }
        const client::RecordedFrame& recorded = session.replay->frames[frame];
        return Frame{
            .now = now,
            .ticks = recorded.ticks,
            .elapsed = {.game = recorded.seconds, .real = recorded.seconds},
            .tick_fraction = recorded.tick_fraction,
            .events = {},
            .requests = {},
            .recorded = &recorded,
        };
    }
    // A headless run has exactly one tick per frame.
    Frame next = advance_clock(clock, now, tick_rate, speed);
    if (options.headless) {
        next.ticks = 1;
        const auto seconds = static_cast<float>(tick_rate.get_seconds());
        next.elapsed = {.game = seconds, .real = seconds};
        next.tick_fraction = 1.0F;
    }
    next.events = std::move(events);
    next.requests = std::move(requests);
    return next;
}

// Returns false if there is a recording to play but it cannot be read.
bool read_replay(const client::Options& options, std::optional<client::Recording>& replay) {
    if (!options.replay) {
        return true;
    }
    replay = client::read_recording(*options.replay);
    if (!replay) {
        logging::log_error(kLog, "could not read the recording {}", *options.replay);
        return false;
    }
    std::string marks;
    for (const auto& [index, frame] : std::views::enumerate(replay->frames)) {
        if (frame.marked) {
            marks += (marks.empty() ? "; marked at frame " : ", ") + std::to_string(index + 1);
        }
    }
    logging::log_info(kLog, "playing {} frames of {}{}", replay->frames.size(), *options.replay,
                      marks);
    return true;
}

// Logs the reason and returns false on failure.
bool draw_frame(render::Renderer& renderer, client::Stage& stage, Interface& interface) {
    ZoneScopedN("drawing");
    render::Picture picture;
    picture.render_scale = client::kRenderScale.get();
    picture.sharpening = client::kSharpening.get();
    if (interface.running) {
        ZoneScopedN("interface");
        interface.running->draw(interface.facts, stage, renderer.get_picture_size(),
                                interface.density * client::kInterfaceScale.get(), picture.overlay);
    }
    picture.panes = stage.get_panes();
    client::upload_glyphs(renderer, interface.fonts.fonts);
    if (!renderer.draw(picture)) {
        logging::log_error(kLog, "{}", renderer.get_error());
        return false;
    }
    return true;
}

// Enforces max_frame_rate, and returns how long it waited. `began` is when the
// last frame started, and is updated.
timing::Duration wait_for_frame_rate(SDL_Window* window, timing::Time& began) {
    const timing::Time start = timing::get_time();
    const float max_rate = client::kMaxFrameRate.get();
    double period = max_rate > 0.0F ? 1000.0 / static_cast<double>(max_rate) : 0.0;
    // Nothing is drawn while it cannot be seen, so the screen does not hold frames back.
    if (client::is_hidden(window)) {
        constexpr double kUsualPeriod = 1000.0 / 60.0;
        period = std::max({period, client::get_display_period(window), kUsualPeriod});
    }
    if (period > 0.0) {
        const std::chrono::duration<double, std::milli> gap(period);
        const auto left = std::chrono::duration_cast<std::chrono::nanoseconds>(began + gap - start);
        if (left.count() > 0) {
            SDL_DelayPrecise(static_cast<Uint64>(left.count()));
        }
    }
    began = timing::get_time();
    return began - start;
}

bool draw_timed_frame(render::Renderer& renderer, client::Stage& stage, Interface& interface,
                      FrameTimer& frames) {
    const timing::Stopwatch stopwatch;
    const bool drew = draw_frame(renderer, stage, interface);
    frames.drawing += stopwatch.get_elapsed();
    const render::WaitTimes waited = renderer.get_wait_times();
    frames.waited.gpu += waited.gpu;
    frames.waited.screen += waited.screen;
    frames.frames += 1;
    return drew;
}

// In milliseconds.
double get_frame_period(double display_period) {
    const float max_rate = client::kMaxFrameRate.get();
    return max_rate > 0.0F ? std::max(display_period, 1000.0 / static_cast<double>(max_rate))
                           : display_period;
}

// Tells work/work.h how much of each frame is spare. Does nothing without a
// window.
struct FrameMeasure {
    SDL_Window* window = nullptr;
    double display_period = 0.0;
    timing::Time frame_start;
};

FrameMeasure start_measuring(SDL_Window* window, timing::Time now) {
    work::set_paced(window != nullptr);
    return {
        .window = window,
        .display_period = client::get_display_period(window),
        .frame_start = now,
    };
}

// `held` is how long the frame rate limit waited, and `ticked` how long the
// ticks took.
void measure_frame(FrameMeasure& measure, const render::Renderer& renderer,
                   const client::WindowRequests& requests, Uint64 frame, timing::Duration held,
                   timing::Duration ticked) {
    ZoneScopedN("measuring");
    if (measure.window == nullptr) {
        return;
    }
    if (requests.display_changed) {
        measure.display_period = client::get_display_period(measure.window);
    }
    const timing::Time ended = timing::get_time();
    const render::WaitTimes waited = renderer.get_wait_times();
    work::finish_frame({
        .number = frame,
        .length = timing::convert_to_milliseconds(ended - measure.frame_start),
        .waiting = timing::convert_to_milliseconds(held + waited.gpu + waited.screen),
        .ticks = timing::convert_to_milliseconds(ticked),
        .period = get_frame_period(measure.display_period),
    });
    measure.frame_start = ended;
}

void run_frame(client::Stage& stage, TickTimer& timer, const Frame& frame) {
    if (frame.recorded != nullptr) {
        stage.replay_frame(frame.recorded->tape);
    }
    for (const SDL_Event& event : frame.events) {
        stage.handle_event(event);
    }
    for (const interface::Request& request : frame.requests) {
        stage.handle_request(request);
    }
    for (std::uint32_t i = 0; i < frame.ticks; ++i) {
        run_timed_tick(stage, timer);
    }
    stage.update_frame(frame.elapsed, frame.tick_fraction, frame.now);
}

// Returns nothing once a replay is over.
std::optional<Frame> play_next_frame(const client::Options& options, const Session& session,
                                     client::Stage& stage, TickTimer& timer, Clock& clock,
                                     timing::Time now, Uint64& frame, bool& over,
                                     std::vector<SDL_Event> events,
                                     std::vector<interface::Request> requests) {
    ZoneScopedN("ticks");
    if (over) {
        return std::nullopt;
    }
    const float speed = stage.can_slow_down() ? client::kGameSpeed.get() : 1.0F;
    std::optional<Frame> next = prepare_frame(options, session, clock, now, stage.get_tick_rate(),
                                              speed, frame, std::move(events), std::move(requests));
    if (!next) {
        logging::log_info(kLog, "the recording ended at frame {}", frame);
        over = true;
        return std::nullopt;
    }
    run_frame(stage, timer, *next);
    frame += 1;
    return next;
}

// A screenshot also marks its frame in the recording.
void add_to_recording(const Session& session, const client::WindowRequests& requests,
                      const Frame& played, client::Stage& stage, Uint64 frame) {
    ZoneScopedN("recording");
    if (session.recorder == nullptr) {
        if (requests.screenshot) {
            logging::log_info(kLog, "this is frame {}", frame);
        }
        return;
    }
    const client::RecordedFrame recorded{
        .ticks = played.ticks,
        .seconds = played.elapsed.game,
        .tick_fraction = played.tick_fraction,
        .marked = requests.screenshot,
        .tape = stage.take_tape().value_or(std::string()),
    };
    session.recorder->add_frame(recorded);
    // Counted from the start of the recording, so without any frames of the
    // menu.
    if (recorded.marked) {
        logging::log_info(kLog, "marked frame {} of {}", session.recorder->get_frame_count(),
                          session.recording_path.string());
    }
}

// Takes out the requests to quit or to return to the menu.
void take_program_requests(std::vector<interface::Request>& requests,
                           client::WindowRequests& program_requests) {
    std::erase_if(requests, [&](const interface::Request& each) {
        const bool quit = std::holds_alternative<interface::Quit>(each);
        const bool leave = std::holds_alternative<interface::LeaveGame>(each);
        program_requests.quit = program_requests.quit || quit;
        program_requests.leave = program_requests.leave || leave;
        return quit || leave;
    });
}

// Returns the requests meant for the stage. Input is ignored in a replay.
std::vector<interface::Request> take_stage_requests(Interface& interface, bindings::Editor& editor,
                                                    const Session& session, timing::Time now,
                                                    client::WindowRequests& leaving) {
    if (!interface.running) {
        return {};
    }
    std::vector<interface::Request> requests = interface.running->take_requests();
    take_program_requests(requests, leaving);
    std::erase_if(requests, [&](const interface::Request& asked) {
        return editor.handle_request(asked, now);
    });
    if (session.replay != nullptr) {
        requests.clear();
    }
    return requests;
}

// A headless run draws no interface unless one was asked for.
bool start_interface(const client::Options& options, const client::Stage& stage,
                     Interface& interface) {
    if (!client::load_fonts(interface.fonts)) {
        logging::log_error(kLog, "could not read the interface's font");
        return false;
    }
    interface.scripts_version = stage.get_scripts_version();
    if (!options.headless || options.interface) {
        interface.running.emplace(assets::find("interface"), options.interface.value_or("main"),
                                  interface.fonts);
    }
    return true;
}

void update_facts(const client::Options& options, const client::Stage& stage, timing::Time now,
                  Uint64 frame, float seconds, FrameTimer& frames, std::optional<Readout>& readout,
                  const bindings::Editor& editor, const Session& session, Interface& interface) {
    ZoneScopedN("updating the interface");
    if (!options.headless) {
        update_readout(now, frames, readout);
    }
    const script::Version version = stage.get_scripts_version();
    if (version != std::exchange(interface.scripts_version, version) && interface.running) {
        interface.running->reload();
    }
    if (interface.running) {
        interface.running->set_players(stage.get_players());
    }
    interface.facts = gather_facts(stage, readout, frame);
    interface.facts.seconds = static_cast<double>(seconds);
    interface.facts.may_leave = session.from_menu;
    interface.facts.controls = editor.describe_controls(now);
}

// Runs frames until something ends the session. A replay in a window stays on
// its last frame. Returns false if drawing fails.
bool play_stage(const client::Options& options, render::Renderer& renderer, client::Stage& stage,
                SDL_Window* window, TickTimer& timer, Uint64& frame, const Session& session,
                client::WindowRequests& window_requests) {
    Interface interface;
    if (!start_interface(options, stage, interface)) {
        return false;
    }
    client::Interfaces* const running_interfaces =
        interface.running ? &*interface.running : nullptr;
    bool fullscreen = client::is_fullscreen(window);
    timing::Time began = timing::get_time();
    Clock clock{.previous = began, .unsimulated = {}};
    FrameTimer frames{.start = began, .frames = 0, .drawing = {}, .waited = {}, .ticks = {}};
    std::optional<Readout> readout;
    bool replay_over = false;
    bool running = true;
    client::StageEventFilter stage_filter;
    client::WindowControls controls;
    bindings::Editor editor(
        {
            &client::kWorldLayer,
            &client::kWindowLayer,
            &client::kMenuLayer,
        },
        client::kWindowLayer, {&client::kToggleMenu, &client::kSelect, &client::kGoBack});
    // Work spread over frames uses the time each frame leaves spare.
    FrameMeasure measure = start_measuring(options.headless ? nullptr : window, began);
    while (running) {
        settings::poll();
        settings::poll(bindings::kBindings);
        window_requests = {};
        std::vector<SDL_Event> events;
        interface.density = client::update_window(window, stage, running_interfaces);
        timing::Duration held{};
        if (!options.headless) {
            held = wait_for_frame_rate(window, began);
            window_requests =
                client::handle_events(running_interfaces, stage, controls, editor, stage_filter,
                                      session.replay == nullptr ? &events : nullptr);
        }
        // After the events, so that none of them is later than the frame.
        const timing::Time now = timing::get_time();
        editor.update(now);
        controls.update(running_interfaces, stage, now, window_requests);
        client::update_fullscreen(window, window_requests, fullscreen);
        stage.show_debug_view(client::kDebugView.get());
        std::vector<interface::Request> requests =
            take_stage_requests(interface, editor, session, now, window_requests);
        TickTimer ticks;
        const std::optional<Frame> played =
            play_next_frame(options, session, stage, ticks, clock, now, frame, replay_over,
                            std::move(events), std::move(requests));
        timer.add(ticks);
        frames.ticks.add(ticks);
        update_facts(options, stage, now, frame, played ? played->elapsed.real : 0.0F, frames,
                     readout, editor, session, interface);
        if (replay_over && options.headless) {
            return draw_frame(renderer, stage, interface);
        }

        const bool last =
            options.max_frames != 0 && frame + kHeadlessFramesDrawn > options.max_frames;
        if ((!options.headless || last) && !draw_timed_frame(renderer, stage, interface, frames)) {
            return false;
        }
        if (window_requests.screenshot) {
            save_screenshot(renderer);
        }
        if (played) {
            add_to_recording(session, window_requests, *played, stage, frame);
        }
        measure_frame(measure, renderer, window_requests, frame, held, ticks.spent);
        running = !window_requests.quit && !window_requests.leave && !stage.is_finished() &&
                  (options.max_frames == 0 || frame < options.max_frames);
        FrameMark;
    }
    return true;
}

// Records to the given path, or a new file in the user's folder.
void start_recording(const client::Options& options, client::Stage& stage,
                     client::Recorder& recorder, Session& session) {
    session.recorder = nullptr;
    const std::optional<std::string> initial_tape = stage.take_tape();
    const std::optional<std::filesystem::path> user_folder = user::get_user_folder();
    if (!initial_tape || (!options.record && !user_folder)) {
        return;
    }
    const std::filesystem::path path =
        options.record
            ? std::filesystem::path(*options.record)
            : client::prepare_dated_path(*user_folder / "recordings", ".rec", kMaxRecordings);
    if (recorder.start(path, *initial_tape)) {
        session.recorder = &recorder;
        session.recording_path = path;
        logging::log_info(kLog, "recording to {}", path.string());
    } else {
        logging::log_error(kLog, "could not record to {}", path.string());
    }
}

// `already_open` is set if another process has the saved world open.
std::unique_ptr<client::Stage> create_chosen_stage(const client::Options& options,
                                                   render::Renderer& renderer,
                                                   client::MenuStage& menu,
                                                   const std::optional<std::filesystem::path>& keep,
                                                   bool& taken) {
    if (menu.get_choice() == client::MenuStage::Choice::Join) {
        return menu.take_joined();
    }
    const bool is_server = menu.get_choice() == client::MenuStage::Choice::Host;
    return client::create_hosted_stage(
        options, renderer, keep, is_server ? menu.get_listen_address() : options.open, &taken);
}

// Returns the exit code.
int run_server(const client::Options& options, const client::ListenAddress& address) {
    std::unique_ptr<session::Server> host =
        client::create_host(options, client::get_save_folder(options));
    if (!host) {
        return 1;
    }
    return client::run_server(std::move(host), address, client::get_save_folder(options));
}

struct PlayContext {
    const client::Options& options;
    render::Renderer& renderer;
    SDL_Window* window;
    TickTimer& timer;
    Uint64& frame;
};

// Shows the menu until a choice works out, at first with a message. Returns nothing if the player
// quits. `good` is false if drawing failed.
std::unique_ptr<client::Stage>
choose_stage_from_menu(const PlayContext& context,
                       const std::optional<std::filesystem::path>& save_folder,
                       const Session& session, const std::string& message, bool& good) {
    const std::unique_ptr<client::MenuStage> menu =
        client::make_menu_stage(context.renderer, client::make_join_setup(context.options));
    menu->show_error(message);
    std::unique_ptr<client::Stage> stage;
    while (!stage) {
        // The menu is not recorded.
        client::WindowRequests requests;
        good = play_stage(context.options, context.renderer, *menu, context.window, context.timer,
                          context.frame, session, requests);
        if (!good || requests.quit || menu->get_choice() == client::MenuStage::Choice::Nothing) {
            return nullptr;
        }
        bool already_open = false;
        stage = create_chosen_stage(context.options, context.renderer, *menu, save_folder,
                                    already_open);
        if (!stage) {
            menu->show_error(already_open ? "This world is already open."
                                          : "Could not start the world. See the log for details.");
        }
    }
    return stage;
}

// Returns to the menu whenever a session ends.
bool play_from_menu(const PlayContext& context,
                    const std::optional<std::filesystem::path>& save_folder,
                    client::Recorder& recorder, Session& session) {
    session.from_menu = true;
    bool good = true;
    bool return_to_menu = true;
    std::string message;
    while (good && return_to_menu) {
        session.recorder = nullptr;
        // No stage is left that has any.
        context.renderer.remove_all_meshes();
        const std::unique_ptr<client::Stage> stage =
            choose_stage_from_menu(context, save_folder, session, message, good);
        if (!stage) {
            break;
        }
        start_recording(context.options, *stage, recorder, session);
        client::WindowRequests requests;
        good = play_stage(context.options, context.renderer, *stage, context.window, context.timer,
                          context.frame, session, requests);
        return_to_menu = !requests.quit && (requests.leave || stage->is_finished());
        message = stage->get_end_reason();
    }
    return good;
}

// Returns the log file, or nothing if the log goes to the terminal.
std::optional<std::filesystem::path> start_log(const client::Options& options) {
    std::optional<std::filesystem::path> file;
    if (options.log) {
        if (*options.log != "-") {
            file = *options.log;
        }
    } else if (!options.headless) {
        if (const std::optional<std::filesystem::path> user_folder = user::get_user_folder()) {
            file = client::prepare_dated_path(*user_folder / "logs", ".log", kMaxLogs);
        }
    }
    if (file && !logging::write_to_file(*file)) {
        logging::log_error(kLog, "could not write the log to {}", file->string());
        file.reset();
    }
    // Log lines are timed from the start, so record when that was.
    SDL_Time now = 0;
    SDL_DateTime when{};
    if (SDL_GetCurrentTime(&now) && SDL_TimeToDateTime(now, &when, true)) {
        logging::log_info(kLog, "started {:04}-{:02}-{:02} at {:02}:{:02}:{:02}, build {}",
                          when.year, when.month, when.day, when.hour, when.minute, when.second,
                          session::kBuild);
    }
    return file;
}

int run(const client::Options& options) {
    std::optional<client::Recording> replay;
    if (!read_replay(options, replay)) {
        return 1;
    }
    if (client::is_save_folder_missing(options)) {
        return 1;
    }
    // The files of the player would lose what they say about actions that nobody has yet.
    client::load_game_actions();
    settings::load(client::get_config_path(options, options.settings, "settings.luau"));
    settings::load(client::get_config_path(options, options.bindings, "bindings.luau"),
                   bindings::kBindings);
    // Download any assets that are missing.
    if (!fetch::update_cache()) {
        return 1;
    }
    if (options.serve) {
        return run_server(options, *options.serve);
    }
    SDL_Window* window = nullptr;
    render::Options render_options;
    render_options.validation = options.validate;
    render_options.size = options.size;
    if (!options.headless) {
        window = client::open_window();
        if (window == nullptr) {
            logging::log_error(kLog, "could not open a window: {}", SDL_GetError());
            return 1;
        }
        render_options.window = client::describe_window(window);
    }

    const auto created = render::Renderer::create(render_options);
    if (!created) {
        logging::log_error(kLog, "{}", created.error());
        return 1;
    }
    const std::unique_ptr<render::Renderer>& renderer = *created;
    const std::optional<std::filesystem::path> save_folder = client::get_save_folder(options);
    client::Recorder recorder;
    Session session;
    if (replay) {
        session.replay = &*replay;
    }
    TickTimer timer;
    Uint64 frame = 0;
    const PlayContext context{
        .options = options,
        .renderer = *renderer,
        .window = window,
        .timer = timer,
        .frame = frame,
    };
    bool good = true;
    if (client::should_show_menu(options)) {
        good = play_from_menu(context, save_folder, recorder, session);
    } else {
        const std::unique_ptr<client::Stage> stage =
            replay ? client::make_replay_stage(*renderer, replay->initial_tape,
                                               client::get_map_path(), options.headless)
                   : client::create_configured_stage(options, *renderer, save_folder);
        if (stage == nullptr) {
            return 2;
        }
        start_recording(options, *stage, recorder, session);
        client::WindowRequests requests;
        good = play_stage(options, *renderer, *stage, window, timer, frame, session, requests);
        if (const std::string reason = stage->get_end_reason(); !reason.empty()) {
            logging::log_error(kLog, "{}", reason);
            good = false;
        }
        if (good && stage->has_diverged()) {
            logging::log_error(kLog,
                               "the replay differs from the recording: it was made by another "
                               "build, or is incomplete");
            good = false;
        }
    }
    if (!good) {
        return 1;
    }

    if (options.screenshot_path != nullptr && !save_frame(*renderer, options.screenshot_path)) {
        logging::log_error(kLog, "could not save {}", options.screenshot_path);
        return 1;
    }
    logging::log_info(kLog,
                      "{} frames on {}; a tick took {:.3f} ms on average; {} validation messages",
                      frame, renderer->get_device_name(), get_mean_milliseconds(timer),
                      renderer->count_validation_messages());
    return options.validate && renderer->count_validation_messages() != 0 ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    fault::install_crash_handlers();
    int result = 1;
    std::string log;
    try {
        const client::Options options = client::parse_options(argc, argv);
        if (options.game) {
            assets::use_game(*options.game);
        }
        if (const std::optional<std::filesystem::path> file = start_log(options)) {
            log = file->string();
        }
        result = run(options);
    } catch (const std::exception& error) {
        logging::log_error(kLog, "{}", error.what());
    }
    if (result != 0 && !log.empty()) {
        // Tell anyone at a terminal where to look.
        static_cast<void>(
            std::fprintf(stderr, "ersatsz: stopped on an error: see %s\n", log.c_str()));
    }
    // This closes the window, which must outlive the renderer.
    SDL_Quit();
    return result;
}
