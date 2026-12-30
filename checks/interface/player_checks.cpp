#include "player_checks.h"

#include "assets/assets.h"
#include "common/check.h"
#include "interface/facts.h"
#include "interface/host.h"
#include "interface/objects.h"
#include "interface/requests.h"
#include "render/scene.h"
#include "sim/ids.h"

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using check::expect;

constexpr interface::Area kWindow{.left = 0.0F, .top = 0.0F, .width = 640.0F, .height = 360.0F};

// Character 7 holds some balls. It can use a gate.
class Holder : public interface::ObjectSource {
public:
    explicit Holder(std::vector<sim::ObjectId> held) : held_(std::move(held)) {}

    [[nodiscard]] interface::ObjectValue read_object(sim::ObjectId object,
                                                     std::string_view name) const override {
        if (name == "usable" && object == sim::ObjectId{7}) {
            return sim::ObjectId{9};
        }
        if (name == "kind") {
            return std::string(object == sim::ObjectId{9} ? "gate" : "ball");
        }
        return {};
    }
    [[nodiscard]] interface::ObjectValues read_values(sim::ObjectId /*object*/) const override {
        return {{"size", 2.0}, {"is_round", true}};
    }
    [[nodiscard]] std::vector<sim::ObjectId>
    find_held_objects(sim::ObjectId holder) const override {
        return holder == sim::ObjectId{7} ? held_ : std::vector<sim::ObjectId>();
    }

private:
    std::vector<sim::ObjectId> held_;
};

std::vector<render::Quad> draw_player(interface::Host& host, const interface::ObjectSource& objects,
                                      const interface::Area& area, bool is_map_open = false) {
    interface::PlayerFacts facts;
    facts.is_map_open = is_map_open;
    std::vector<render::Quad> drawn;
    host.draw(facts, objects, area, 1.0F, drawn);
    return drawn;
}

} // namespace

void check_player_interface(text::Fonts& fonts, text::FaceId face) {
    const std::filesystem::path folder = assets::find("interface");
    interface::Host player(folder, "player", fonts, face, sim::ObjectId{7});
    interface::Host other(folder, "player", fonts, face, sim::ObjectId{8});
    const Holder empty({});
    const Holder full({{70}, {71}});
    const auto press = [&](const char* button) {
        static_cast<void>(player.handle_event({.kind = "pad_down", .name = button, .text = ""}));
    };
    // Returns whether the script asked for this of the object, for character 7.
    const auto has_asked = [&](const char* what, sim::ObjectId object) {
        static_cast<void>(player.take_requests());
        static_cast<void>(player.handle_event({.kind = "action", .name = "select", .text = ""}));
        const std::vector<interface::Request> requests = player.take_requests();
        const auto* asked = requests.size() == 1
                                ? std::get_if<interface::CharacterRequest>(&requests.front())
                                : nullptr;
        return asked != nullptr && asked->character == sim::ObjectId{7} && asked->name == what &&
               asked->values.size() == 1 && asked->values.front().first == "object" &&
               std::get<sim::ObjectId>(asked->values.front().second) == object;
    };
    const auto toggle = [&] {
        return player.handle_event({.kind = "action", .name = "toggle_inventory", .text = ""});
    };
    expect(draw_player(player, full, kWindow).empty() && toggle(),
           "a button opens the player's inventory");
    const std::size_t nothing = draw_player(player, empty, kWindow).size();
    expect(player.get_error().empty() && nothing > 0, "player.luau shows an empty inventory");
    static_cast<void>(draw_player(player, full, kWindow));
    expect(player.get_error().empty() && draw_player(player, full, kWindow).size() > nothing + 20,
           "the inventory lists each object, with its values");
    press("dpad_down");
    expect(has_asked("use", {70}), "the first object can be used");
    press("dpad_right");
    press("dpad_down");
    expect(has_asked("drop", {71}), "another object can be put down");
    expect(draw_player(other, full, kWindow).empty(), "another player's inventory stays closed");
    constexpr interface::Area kRight{
        .left = 320.0F,
        .top = 0.0F,
        .width = 320.0F,
        .height = 360.0F,
    };
    const std::vector<render::Quad> drawn = draw_player(player, full, kRight);
    expect(!drawn.empty() && std::ranges::all_of(drawn,
                                                 [](const render::Quad& quad) {
                                                     return quad.left >= 320.0F &&
                                                            quad.right <= 640.0F;
                                                 }),
           "a player's interface stays in their part of the window");
    expect(toggle() && draw_player(player, full, kWindow).empty(),
           "the button that opens the inventory closes it");
    static_cast<void>(toggle());
    expect(draw_player(player, full, kWindow, true).empty() && !toggle(),
           "the inventory cannot be open over the map");
}
