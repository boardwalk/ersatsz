#include "client/window.h"

#include "bindings/event_time.h"
#include "client/client_settings.h"
#include "client/controls.h"
#include "logging/logging.h"
#include "settings/settings.h"
#include "tracy/Tracy.hpp"

#include <SDL3/SDL_vulkan.h>

#include <cstdint>
#include <optional>
#include <string>

namespace client {

namespace {

const logging::Tag kLog("client");

// While a text field has focus, keys that type do nothing else.
bool is_typing(const interface::Host* host, const SDL_Event& event) {
    if (host == nullptr || !host->is_text_wanted()) {
        return false;
    }
    return event.type == SDL_EVENT_TEXT_INPUT ||
           ((event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP) &&
            event.key.key >= SDLK_SPACE && (event.key.key & SDLK_SCANCODE_MASK) == 0 &&
            event.key.key != SDLK_DELETE);
}

// Scripts can limit the interface to one player.
bool can_interface_take(const interface::Host* host, const Stage& stage, const SDL_Event& event) {
    if (host == nullptr || !stage.can_interface_take(event)) {
        return false;
    }
    const sim::ObjectId from = stage.find_character(event);
    return !from || host->get_input_owner().value_or(from) == from;
}

bindings::MenuPad::Send make_sender(interface::Host* host, const Stage& stage) {
    return [host, &stage](const SDL_Event& event, bool repeated) {
        if (!can_interface_take(host, stage, event)) {
            return false;
        }
        std::optional<interface::Event> given = convert_event(event, 1.0F / kInterfaceScale.get());
        if (!given) {
            return false;
        }
        given->repeated = given->repeated || repeated;
        return host->handle_event(*given);
    };
}

// Saves the setting too.
void set_fullscreen(bool on) {
    if (on == kFullscreen.get()) {
        return;
    }
    if (const std::optional<std::string> error = settings::set(kFullscreen, {on}, true)) {
        logging::log_warning(kLog, "could not save screen.fullscreen: {}", *error);
    }
}

} // namespace

SDL_Window* open_window() {
    // Steam would open its own keyboard over ours for any text field.
    SDL_SetHintWithPriority(SDL_HINT_ENABLE_STEAM_SCREEN_KEYBOARD, "0", SDL_HINT_OVERRIDE);
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        return nullptr;
    }
    if (const char* library = render::find_vulkan_library()) {
        SDL_SetHint(SDL_HINT_VULKAN_LIBRARY, library);
    }
    // The size when not full screen.
    return SDL_CreateWindow("ersatsz", 1280, 720,
                            SDL_WINDOW_RESIZABLE | SDL_WINDOW_VULKAN |
                                SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                (kFullscreen.get() ? SDL_WINDOW_FULLSCREEN : 0));
}

render::Window describe_window(SDL_Window* window) {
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
    described.get_size = [window] -> render::Extent {
        // Windows keeps telling the last size.
        if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0) {
            return {.width = 0, .height = 0};
        }
        int width = 0;
        int height = 0;
        SDL_GetWindowSizeInPixels(window, &width, &height);
        return {
            .width = static_cast<std::uint32_t>(width),
            .height = static_cast<std::uint32_t>(height),
        };
    };
    described.is_hidden = [window] { return is_hidden(window); };
    described.get_hdr = [window] -> render::Hdr {
        const SDL_PropertiesID properties = SDL_GetWindowProperties(window);
        if (!kHdr.get() ||
            !SDL_GetBooleanProperty(properties, SDL_PROP_WINDOW_HDR_ENABLED_BOOLEAN, false)) {
            return {};
        }
        return {
            .enabled = true,
            .white = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_SDR_WHITE_LEVEL_FLOAT, 0.0F),
            .headroom = SDL_GetFloatProperty(properties, SDL_PROP_WINDOW_HDR_HEADROOM_FLOAT, 0.0F),
        };
    };
    return described;
}

bool WindowControls::handle_event(interface::Host* host, const Stage& stage, const SDL_Event& event,
                                  WindowRequests& requests) {
    const std::optional<bindings::Device> from = bindings::get_device(event);
    if (!from) {
        return false;
    }
    DeviceState& state = devices_[*from];
    state.last_event = event;
    // No menu uses Alt, and Alt with Return must not count as Return.
    const bool is_with_alt =
        event.type == SDL_EVENT_KEY_DOWN && (event.key.mod & SDL_KMOD_ALT) != 0;
    const bool taken =
        (!is_with_alt &&
         handle_presses(host, stage, state, state.menu_player.handle(event), requests)) ||
        handle_presses(host, stage, state, state.player.handle(event), requests);
    if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
        devices_.erase(*from);
    }
    return taken;
}

bool WindowControls::send_to_interface(interface::Host* host, const Stage& stage,
                                       const SDL_Event& event, bool taken) {
    return menu_pad_.handle(event, taken, make_sender(host, stage));
}

void WindowControls::update(interface::Host* host, const Stage& stage, timing::Time now,
                            WindowRequests& requests) {
    for (auto& [number, device] : devices_) {
        for (bindings::Player* player : {&device.menu_player, &device.player}) {
            handle_presses(host, stage, device, player->update_holds(now), requests);
            player->finish_tick();
        }
    }
    menu_pad_.update(now, make_sender(host, stage));
}

bool WindowControls::handle_presses(interface::Host* host, const Stage& stage,
                                    const DeviceState& device,
                                    const std::vector<bindings::Press>& presses,
                                    WindowRequests& requests) {
    bool used = false;
    for (const bindings::Press& press : presses) {
        if (press.count == 0 || is_typing(host, device.last_event)) {
            continue;
        }
        if (press.action == &kTakeScreenshot) {
            requests.screenshot = true;
            used = true;
        } else if (press.action == &kToggleFullscreen) {
            requests.toggle_fullscreen = true;
            used = true;
        } else if ((press.action == &kSelect || press.action == &kGoBack ||
                    press.action == &kToggleMenu || press.action == &kToggleInventory) &&
                   can_interface_take(host, stage, device.last_event)) {
            used = host->handle_event({
                       .kind = "action",
                       .name = press.action->get_key(),
                       .text = "",
                       .pad = bindings::get_device(device.last_event) != bindings::kKeyboard,
                       .character = stage.find_character(device.last_event),
                   }) ||
                   used;
        }
    }
    return used;
}

WindowControls::DeviceState::DeviceState() {
    menu_player.set_layers({&kMenuLayer});
    player.set_layers({
        &kWorldLayer,
        &kWindowLayer,
    });
}

WindowRequests handle_events(interface::Host* host, const Stage& stage, WindowControls& controls,
                             bindings::Editor& editor, StageEventFilter& stage_filter,
                             std::vector<SDL_Event>* stage_events) {
    ZoneScopedN("events");
    WindowRequests requests;
    const timing::Duration clock_offset = bindings::measure_clock_offset();
    SDL_Event event;
    while (SDL_PollEvent(&event)) {
        bindings::convert_event_time(event, clock_offset);
        const bool taken =
            editor.handle(event) || controls.handle_event(host, stage, event, requests);
        const bool used = controls.send_to_interface(host, stage, event, taken);
        if (event.type == SDL_EVENT_WINDOW_DISPLAY_CHANGED ||
            event.type == SDL_EVENT_DISPLAY_CURRENT_MODE_CHANGED) {
            requests.display_changed = true;
        }
        if (event.type == SDL_EVENT_WINDOW_ENTER_FULLSCREEN ||
            event.type == SDL_EVENT_WINDOW_LEAVE_FULLSCREEN) {
            requests.fullscreen_changed = true;
        }
        if (event.type == SDL_EVENT_QUIT) {
            requests.quit = true;
        }
        // A gamepad sends nothing until it is opened.
        if (event.type == SDL_EVENT_GAMEPAD_ADDED) {
            SDL_OpenGamepad(event.gdevice.which);
        } else if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            SDL_CloseGamepad(SDL_GetGamepadFromID(event.gdevice.which));
        }
        const std::optional<SDL_Event> kept = stage_filter.filter(event, used);
        if (stage_events != nullptr && kept) {
            stage_events->push_back(*kept);
        }
    }
    return requests;
}

float update_window(SDL_Window* window, const Stage& stage, const interface::Host* host) {
    if (window == nullptr) {
        return 1.0F;
    }
    if (stage.is_capturing_mouse() != SDL_GetWindowRelativeMouseMode(window)) {
        SDL_SetWindowRelativeMouseMode(window, stage.is_capturing_mouse());
    }
    const bool wanted = host != nullptr && host->is_text_wanted();
    if (wanted != SDL_TextInputActive(window)) {
        if (wanted) {
            SDL_StartTextInput(window);
        } else {
            SDL_StopTextInput(window);
        }
    }
    const float density = SDL_GetWindowPixelDensity(window);
    return density > 0.0F ? density : 1.0F;
}

double get_display_period(SDL_Window* window) {
    if (window == nullptr) {
        return 0.0;
    }
    const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    return mode != nullptr && mode->refresh_rate > 0.0F
               ? 1000.0 / static_cast<double>(mode->refresh_rate)
               : 0.0;
}

bool is_hidden(SDL_Window* window) {
    constexpr SDL_WindowFlags kHidden =
        SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN | SDL_WINDOW_OCCLUDED;
    return window != nullptr && (SDL_GetWindowFlags(window) & kHidden) != 0;
}

bool is_fullscreen(SDL_Window* window) {
    return window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void update_fullscreen(SDL_Window* window, const WindowRequests& requests, bool& fullscreen) {
    if (window == nullptr) {
        return;
    }
    if (requests.fullscreen_changed) {
        fullscreen = is_fullscreen(window);
        set_fullscreen(fullscreen);
    }
    if (requests.toggle_fullscreen) {
        set_fullscreen(!kFullscreen.get());
    }
    if (kFullscreen.get() != fullscreen) {
        fullscreen = kFullscreen.get();
        if (!SDL_SetWindowFullscreen(window, fullscreen)) {
            logging::log_warning(kLog, "could not {} the screen: {}",
                                 fullscreen ? "fill" : "stop filling", SDL_GetError());
        }
    }
}

} // namespace client
