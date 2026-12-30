#pragma once

#include "interface/events.h"
#include "interface/facts.h"
#include "interface/objects.h"
#include "interface/requests.h"
#include "render/scene.h"
#include "text/fonts.h"
#include "text/layout.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// Runs the Luau scripts that draw the interface. docs/interface.md explains
// the functions they can call and the events they get.
namespace interface {

struct Area {
    float left = 0.0F;
    float top = 0.0F;
    float width = 1.0F;
    float height = 1.0F;
};

class Host {
public:
    // Starts `entry`.luau in `folder`. With a `character`, it is the interface of that
    // character's player.
    Host(std::filesystem::path folder, std::string entry, text::Fonts& fonts, text::FaceId face,
         std::optional<sim::ObjectId> character = std::nullopt);
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;
    Host(Host&&) = delete;
    Host& operator=(Host&&) = delete;

    // Reads all scripts again and starts them. Nothing is kept.
    void reload();

    // Adds to `overlay`, inside `area`, which is in pixels. If the scripts fail, shows the error
    // instead. `scale` is the size of a point in pixels.
    void draw(const Facts& facts, const ObjectSource& objects, const Area& area, float scale,
              std::vector<render::Quad>& overlay);
    void draw(const PlayerFacts& facts, const ObjectSource& objects, const Area& area, float scale,
              std::vector<render::Quad>& overlay);

    // Returns what the last call of `draw` styled, in order.
    [[nodiscard]] const std::vector<StyledObject>& get_styled_objects() const;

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
