#include "script_checks.h"

#include "common/check.h"
#include "common/scripts.h"
#include "game/host.h"
#include "game/level.h"
#include "game/messages.h"
#include "session/server.h"
#include "session/wire.h"

#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace hostcheck {

using check::expect;

// The host has a script that a client does not have in its own files.
void check_scripts_sent() {
    script::Scripts scripts = *check::get_scripts();
    scripts["kinds/shared/only_here"] = "return 1";
    const auto all = std::make_shared<const script::Scripts>(scripts);
    const game::Recipe recipe = game::make_first_dungeon_recipe();
    std::optional<game::Level> made = game::make_level(recipe, {}, all);
    if (!made) {
        expect(false, "the first dungeon is generated, to send scripts with");
        return;
    }
    session::Server host(
        game::create_host(std::move(made->level), std::nullopt, nullptr, all, false, recipe));
    const std::shared_ptr<session::Link> link = host.connect();
    const std::string bytes = session::encode_message(link->to_client.front());
    const std::optional<session::HostMessage> back = session::MessageReader("").decode(bytes);
    const auto* world = back ? std::get_if<game::WorldInfo>(&*back) : nullptr;
    scripts.erase("planner");
    expect(world != nullptr && *world->scripts == scripts,
           "a client is sent all scripts of the host, except the planner");
}

} // namespace hostcheck
