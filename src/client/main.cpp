// The game as a player runs it: a window, input, and a world ticking at a
// fixed rate. For now the world is the physics test scene from src/tumble.
//
//   ersatsz [--frames N] [--screenshot FILE.png] [--headless] [--size WxH]
//           [--validate] [--gpu NAME]
//
//   --frames N      exit after N frames
//   --screenshot F  save the last frame as a PNG
//   --headless      no window: draw off screen, one tick for every frame, so
//                   the same frame number always shows the same thing
//   --size WxH      the size of the picture when there is no window
//   --validate      have Vulkan's validation layers check every call, and
//                   fail if they report anything
//   --gpu NAME      use the graphics device whose name contains NAME
//
// Drag with the left mouse button to turn the camera; the wheel moves it in
// and out. Together these options let the client be checked without anyone at
// the keyboard.

#include "client/png.h"
#include "client/tumble_view.h"
#include "render/renderer.h"
#include "render/shapes.h"
#include "tumble/world.h"

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <memory>
#include <string>
#include <string_view>

namespace {

constexpr Uint64 kNanosecondsPerSecond = 1'000'000'000;
constexpr Uint64 kTickNanoseconds = kNanosecondsPerSecond / 60;
// After a long stall, catch up by at most this much instead of freezing to replay it all.
constexpr Uint64 kMaxCatchUpNanoseconds = kNanosecondsPerSecond / 4;
constexpr int kPhysicsThreads = 3;

struct Options {
    Uint64 frame_limit = 0; // zero means run until the window is closed
    const char* screenshot_path = nullptr;
    bool headless = false;
    bool validate = false;
    std::string gpu;
    render::Extent size{.width = 1280, .height = 720};
};

// Reads a size written like 1280x720. False if it is not one.
bool parse_size(const std::string& text, render::Extent& size) {
    constexpr unsigned long kLargest = 16384;
    const std::size_t separator = text.find('x');
    if (separator == std::string::npos) {
        return false;
    }
    const unsigned long width = std::strtoul(text.substr(0, separator).c_str(), nullptr, 10);
    const unsigned long height = std::strtoul(text.substr(separator + 1).c_str(), nullptr, 10);
    if (width == 0 || height == 0 || width > kLargest || height > kLargest) {
        return false;
    }
    size = {
        .width = static_cast<std::uint32_t>(width),
        .height = static_cast<std::uint32_t>(height),
    };
    return true;
}

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const std::string_view name = argv[i];
        const char* value = i + 1 < argc ? argv[i + 1] : nullptr;
        if (name == "--headless") {
            options.headless = true;
        } else if (name == "--validate") {
            options.validate = true;
        } else if (name == "--frames" && value != nullptr) {
            options.frame_limit = std::strtoull(value, nullptr, 10);
            ++i;
        } else if (name == "--screenshot" && value != nullptr) {
            options.screenshot_path = value;
            ++i;
        } else if (name == "--gpu" && value != nullptr) {
            options.gpu = value;
            ++i;
        } else if (name == "--size" && value != nullptr && parse_size(value, options.size)) {
            ++i;
        } else {
            std::fprintf(stderr, "ersatsz: unknown option %s\n", argv[i]);
            std::exit(2);
        }
    }
    return options;
}

// How the renderer reaches the window, without knowing SDL.
render::Window describe(SDL_Window* window) {
    render::Window described;
    Uint32 count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&count);
    for (Uint32 i = 0; i < count; ++i) {
        described.instance_extensions.emplace_back(extensions[i]);
    }
    described.create_surface = [window](VkInstance_T* instance) -> VkSurfaceKHR_T* {
        VkSurfaceKHR_T* surface = nullptr;
        if (!SDL_Vulkan_CreateSurface(window, instance, nullptr, &surface)) {
            return nullptr;
        }
        return surface;
    };
    described.size_in_pixels = [window]() -> render::Extent {
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        return {
            .width = static_cast<std::uint32_t>(width),
            .height = static_cast<std::uint32_t>(height),
        };
    };
    return described;
}

// False once the player has asked to quit.
bool handle_events(client::OrbitCamera& camera) {
    bool keep_running = true;
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        if (event.type == SDL_EVENT_QUIT ||
            (event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_ESCAPE)) {
            keep_running = false;
        } else if (event.type == SDL_EVENT_MOUSE_MOTION &&
                   (event.motion.state & SDL_BUTTON_LMASK) != 0) {
            camera.yaw -= event.motion.xrel * 0.005F;
            camera.pitch = std::clamp(camera.pitch + (event.motion.yrel * 0.005F), 0.05F, 1.5F);
        } else if (event.type == SDL_EVENT_MOUSE_WHEEL) {
            camera.distance =
                std::clamp(camera.distance * std::pow(0.9F, event.wheel.y), 3.0F, 120.0F);
        }
    }
    return keep_running;
}

// Times the world's steps, to show how long one takes.
struct StepTimer {
    Uint64 nanoseconds = 0;
    Uint64 steps = 0;
};

double mean_milliseconds(const StepTimer& timer) {
    if (timer.steps == 0) {
        return 0.0;
    }
    return static_cast<double>(timer.nanoseconds) / 1e6 / static_cast<double>(timer.steps);
}

void step(tumble::World& world, std::uint32_t& tick, StepTimer& timer) {
    tick += 1;
    const Uint64 before = SDL_GetTicksNS();
    world.step(tick);
    timer.nanoseconds += SDL_GetTicksNS() - before;
    timer.steps += 1;
}

// Puts the step time in the window's title, twice a second.
void show_timing(SDL_Window* window, const StepTimer& timer, Uint64 frame) {
    if (frame % 30 != 0) {
        return;
    }
    const std::string title =
        "ersatsz: physics step " + std::to_string(mean_milliseconds(timer)).substr(0, 5) + " ms";
    SDL_SetWindowTitle(window, title.c_str());
}

SDL_Window* open_window() {
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        return nullptr;
    }
    return SDL_CreateWindow("ersatsz", 1280, 720,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN |
                                SDL_WINDOW_HIGH_PIXEL_DENSITY);
}

int run(const Options& options) {
    SDL_Window* window = nullptr;
    render::Options render_options;
    render_options.validation = options.validate;
    render_options.device = options.gpu;
    render_options.size = options.size;
    if (!options.headless) {
        window = open_window();
        if (window == nullptr) {
            std::fprintf(stderr, "ersatsz: could not open a window: %s\n", SDL_GetError());
            return 1;
        }
        render_options.window = describe(window);
    }

    std::string error;
    const std::unique_ptr<render::Renderer> renderer =
        render::Renderer::create(render_options, error);
    if (renderer == nullptr) {
        std::fprintf(stderr, "ersatsz: %s\n", error.c_str());
        return 1;
    }
    const client::TumbleMeshes meshes{
        .cube = renderer->add_mesh(render::cube()),
        .sphere = renderer->add_mesh(render::sphere()),
        .capsule = renderer->add_mesh(
            render::capsule(tumble::kCharacterRadius, tumble::kCharacterHalfHeight)),
    };

    const tumble::Runtime runtime;
    tumble::World world(kPhysicsThreads);
    world.build();

    client::OrbitCamera camera;
    StepTimer timer;
    std::uint32_t tick = 0;
    Uint64 previous = SDL_GetTicksNS();
    Uint64 unsimulated = 0;
    Uint64 frame = 0;
    bool running = true;
    while (running) {
        if (options.headless) {
            step(world, tick, timer);
        } else {
            running = handle_events(camera);
            // The world advances in fixed ticks however long a frame took.
            const Uint64 now = SDL_GetTicksNS();
            unsimulated = SDL_min(unsimulated + (now - previous), kMaxCatchUpNanoseconds);
            previous = now;
            while (unsimulated >= kTickNanoseconds) {
                step(world, tick, timer);
                unsimulated -= kTickNanoseconds;
            }
            show_timing(window, timer, frame);
        }

        if (!renderer->draw(client::tumble_scene(world, meshes, camera))) {
            std::fprintf(stderr, "ersatsz: %s\n", renderer->error().c_str());
            return 1;
        }
        frame += 1;
        if (options.frame_limit != 0 && frame >= options.frame_limit) {
            running = false;
        }
    }

    if (options.screenshot_path != nullptr &&
        !client::save_png(renderer->read_pixels(), options.screenshot_path)) {
        std::fprintf(stderr, "ersatsz: could not save %s\n", options.screenshot_path);
        return 1;
    }
    std::printf("ersatsz: %" SDL_PRIu64 " frames on %s; a physics step took %.3f ms on average"
                "; %" SDL_PRIu64 " validation messages\n",
                frame, renderer->device_name().c_str(), mean_milliseconds(timer),
                renderer->validation_messages());
    if (window != nullptr) {
        SDL_DestroyWindow(window);
    }
    return options.validate && renderer->validation_messages() != 0 ? 1 : 0;
}

} // namespace

int main(int argc, char** argv) {
    int result = 1;
    try {
        result = run(parse_options(argc, argv));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "ersatsz: %s\n", error.what());
    }
    SDL_Quit();
    return result;
}
