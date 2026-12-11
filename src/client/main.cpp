// The game as a player runs it: a window, input, and the simulation ticking at a fixed rate.
//
//   ersatsz [--frames N] [--screenshot FILE.bmp]
//
// --frames exits after N frames and --screenshot saves the last one. Both exist
// so the client can be checked without anyone at the keyboard.

#include "sim/sim.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <cinttypes>
#include <cstdlib>
#include <string_view>

namespace {

constexpr Uint64 kNanosecondsPerSecond = 1'000'000'000;
constexpr Uint64 kTickNanoseconds = kNanosecondsPerSecond / 60;
// After a long stall, catch up by at most this much instead of freezing to replay it all.
constexpr Uint64 kMaxCatchUpNanoseconds = kNanosecondsPerSecond / 4;

struct Options {
    Uint64 frame_limit = 0; // zero means run until the window is closed
    const char* screenshot_path = nullptr;
};

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string_view name = argv[i];
        if (name == "--frames") {
            options.frame_limit = std::strtoull(argv[i + 1], nullptr, 10);
        } else if (name == "--screenshot") {
            options.screenshot_path = argv[i + 1];
        }
    }
    return options;
}

// False once the player has asked to quit.
bool handle_events() {
    bool keep_running = true;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT ||
            (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
            keep_running = false;
        }
    }
    return keep_running;
}

void draw(SDL_Renderer* renderer, const sim::World& world) {
    SDL_SetRenderDrawColor(renderer, 24, 26, 32, SDL_ALPHA_OPAQUE);
    SDL_RenderClear(renderer);
    SDL_SetRenderDrawColor(renderer, 235, 235, 235, SDL_ALPHA_OPAQUE);
    SDL_SetRenderScale(renderer, 2.0F, 2.0F);
    SDL_RenderDebugText(renderer, 16, 16, "hello from ersatsz");
    SDL_RenderDebugTextFormat(renderer, 16, 32, "tick %" PRIu64 "  checksum %016" PRIx64,
                              world.tick, sim::checksum(world));
    SDL_SetRenderScale(renderer, 1.0F, 1.0F);
}

// Saves what has been drawn this frame. Call before presenting it.
bool save_screenshot(SDL_Renderer* renderer, const char* path) {
    SDL_Surface* pixels = SDL_RenderReadPixels(renderer, nullptr);
    const bool saved = pixels != nullptr && SDL_SaveBMP(pixels, path);
    SDL_DestroySurface(pixels);
    return saved;
}

int fail(const char* what) {
    SDL_Log("%s: %s", what, SDL_GetError());
    SDL_Quit();
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    const Options options = parse_options(argc, argv);

    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return fail("SDL_Init");
    }
    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    if (!SDL_CreateWindowAndRenderer("ersatsz", 960, 540, SDL_WINDOW_RESIZABLE, &window,
                                     &renderer)) {
        return fail("SDL_CreateWindowAndRenderer");
    }
    SDL_SetRenderVSync(renderer, 1);

    sim::World world;
    const sim::Input input;
    Uint64 previous = SDL_GetTicksNS();
    Uint64 unsimulated = 0;
    Uint64 frame = 0;
    bool running = true;
    while (running) {
        running = handle_events();

        // The simulation advances in fixed ticks however long a frame took.
        const Uint64 now = SDL_GetTicksNS();
        unsimulated = SDL_min(unsimulated + (now - previous), kMaxCatchUpNanoseconds);
        previous = now;
        while (unsimulated >= kTickNanoseconds) {
            sim::step(world, input);
            unsimulated -= kTickNanoseconds;
        }

        draw(renderer, world);
        frame += 1;
        if (options.frame_limit != 0 && frame >= options.frame_limit) {
            running = false;
            if (options.screenshot_path != nullptr &&
                !save_screenshot(renderer, options.screenshot_path)) {
                return fail("screenshot");
            }
        }
        SDL_RenderPresent(renderer);
    }

    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(window);
    SDL_Quit();
    return 0;
}
