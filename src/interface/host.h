#pragma once

#include "interface/facts.h"
#include "interface/requests.h"
#include "record/value.h"
#include "render/scene.h"
#include "text/fonts.h"
#include "text/layout.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

// Runs the Luau scripts that draw the interface. docs/interface.md explains
// the functions they can call and the events they get.
namespace interface {

// An event from the player's devices. The scripts only get the fields that
// belong to its kind.
struct Event {
    std::string kind;
    std::string name;
    std::string text;
    float x = 0.0F;
    float y = 0.0F;
    float value = 0.0F;
    bool repeated = false;
    bool shift = false;
    bool ctrl = false;
    bool alt = false;
    bool pad = false; // from a gamepad
};

// Returns null if the object does not have the value.
using ObjectReader = std::function<record::Value(std::uint64_t object, std::string_view name)>;

class Host {
public:
    // Starts `entry`.luau in `folder`.
    Host(std::filesystem::path folder, std::string entry, text::Fonts& fonts, text::FaceId face);
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;

    // Call every frame. Restarts the scripts if a file has changed, checking
    // twice a second.
    void poll();

    void reload_if_changed();

    // Adds to `overlay`. If the scripts fail, shows the error instead. `scale`
    // is the size of a point in pixels.
    void draw(const Facts& facts, const ObjectReader& read_object, float width, float height,
              float scale, std::vector<render::Quad>& overlay);

    // Returns true if the interface used the event, so the game should not see
    // it.
    bool handle_event(const Event& event);

    [[nodiscard]] bool is_text_wanted() const;

    // Returns the requests since the last call.
    [[nodiscard]] std::vector<Request> take_requests();

    [[nodiscard]] const std::string& get_error() const;

private:
    struct Scripts;
    std::unique_ptr<Scripts> scripts_;

    friend std::string write_host_types();
};

// Luau's type checker and editors use this for require("@host").
std::string write_host_types();

void add_text(const text::Line& line, render::Rgba color, std::vector<render::Quad>& overlay);

// From an sRGB colour value.
float convert_to_linear(float encoded);

} // namespace interface
