#include "client/game_actions.h"

#include "assets/assets.h"
#include "client/controls.h"
#include "logging/logging.h"
#include "script/compiled_scripts.h"
#include "script/machine.h"
#include "script/reader.h"
#include "script/scripts.h"
#include "sim/input.h"

#include <algorithm>
#include <deque>
#include <format>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace client {

namespace {

const logging::Tag kLog("client.actions");

constexpr const char* kScript = "actions";

// Settings only point to their names, and are never removed.
struct GameAction {
    std::string name;
    std::string help;
    std::unique_ptr<const bindings::Action> action;
};

std::deque<GameAction>& get_stored() {
    static std::deque<GameAction> stored;
    return stored;
}

std::vector<const bindings::Action*>& get_list() {
    static std::vector<const bindings::Action*> list;
    return list;
}

bool is_taken(std::string_view name) {
    return std::ranges::any_of(kWorldLayer.get_actions(), [&](const bindings::Action* action) {
        return action->get_key() == name;
    });
}

void read_action(const script::Reader& reader) {
    const auto read_text = [&] { return reader.read_text(); };
    std::string name = reader.read_field("name", [&] {
        std::string text = reader.read_text();
        if (text.size() > sim::kMaxControlName) {
            reader.stop(std::format("is over {} letters", sim::kMaxControlName));
        }
        if (is_taken(text)) {
            reader.stop("is the name of another action");
        }
        return text;
    });
    const auto kind = reader.read_field("kind", [&] {
        const std::string text = reader.is_nil() ? "button" : reader.read_text();
        if (text != "button" && text != "direction") {
            reader.stop(R"(is not "button" or "direction")");
        }
        return text == "button" ? bindings::Kind::Button : bindings::Kind::Direction;
    });
    std::vector<std::string> keys = reader.read_field("keys", [&] {
        return reader.read_list([&] {
            std::string text = reader.read_text();
            if (!bindings::can_bind(kind, text)) {
                reader.stop(std::format("cannot be \"{}\" for this kind of action", text));
            }
            return text;
        });
    });
    std::string help = reader.read_field("help", read_text);
    GameAction& made = get_stored().emplace_back(std::move(name), std::move(help), nullptr);
    made.action = std::make_unique<const bindings::Action>(kWorldLayer, made.name.c_str(), kind,
                                                           std::move(keys), made.help.c_str());
    get_list().push_back(made.action.get());
}

} // namespace

void load_game_actions() {
    script::Scripts scripts;
    script::add_scripts(scripts, assets::find(std::string(kScript) + ".luau"));
    const script::Machine machine(kLog,
                                  std::make_shared<const script::CompiledScripts>(
                                      std::make_shared<const script::Scripts>(std::move(scripts))),
                                  {});
    machine.run(kScript);
    const script::Reader reader(machine, kScript, "the script");
    static_cast<void>(reader.read_list([&] {
        read_action(reader);
        return true;
    }));
}

const std::vector<const bindings::Action*>& get_game_actions() {
    return get_list();
}

} // namespace client
