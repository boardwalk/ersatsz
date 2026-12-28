#include "command_checks.h"

#include "admin.h"
#include "common/check.h"
#include "common/scripts.h"
#include "game/commands.h"
#include "game/host.h"
#include "game/messages.h"
#include "record/text.h"
#include "record/value.h"
#include "session/link.h"
#include "session/server.h"
#include "timing/tick_rate.h"

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace hostcheck {

namespace {

using check::expect;

// Logs a client in, as a new account if there is none with the name.
void log_in(session::Server& host, session::Link& link, const std::string& name) {
    link.to_host.emplace_back(game::Login{.seat = {1}, .name = name, .proof = {1, 2, 3}});
    host.receive_messages();
    link.to_client.clear();
}

// Returns the answer as text, or "error".
std::string send_command(session::Server& host, session::Link& link, std::string_view text) {
    link.to_host.emplace_back(game::Command{
        .seat = {1},
        .number = 7,
        .value = record::read_text(text).value_or(record::Value()),
    });
    host.receive_messages();
    std::string all;
    for (; !link.to_client.empty(); link.to_client.pop_front()) {
        const auto* answer = std::get_if<game::CommandAnswer>(&link.to_client.front());
        if (answer != nullptr && answer->number == 7) {
            all += answer->error.empty() ? record::write_text(answer->value) : "error";
        }
    }
    return all;
}

} // namespace

void check_commands(const std::shared_ptr<const land::MapLand>& map,
                    const std::filesystem::path& folder) {
    std::optional<game::OpenedWorld> opened =
        game::open_world(*map, {.start = {}, .save_folder = folder, .block = 4, .levels = 11});
    if (!opened) {
        expect(false, "a world is made to send commands to");
        return;
    }
    make_admin(*opened->state.store, "ann");
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state), map,
                                           check::get_scripts(), false));
    const std::shared_ptr<session::Link> stranger = host.connect();
    const std::shared_ptr<session::Link> ann = host.connect();
    const std::shared_ptr<session::Link> bob = host.connect();
    // The host's own client.
    const std::shared_ptr<session::Link> cat = host.get_link();
    log_in(host, *ann, "ann");
    log_in(host, *bob, "bob");
    log_in(host, *cat, "cat");
    constexpr std::string_view kSlower = R"(["set_tick_rate", {"per_second": 30}])";
    const auto get_rate = [&] { return host.get_simulation().get_tick_rate(); };
    for (session::Link* each : {stranger.get(), bob.get(), cat.get()}) {
        expect(send_command(host, *each, kSlower) == "error" && get_rate() == timing::TickRate(),
               "nobody who is not an admin can send commands, also in the host's own program");
    }
    expect(send_command(host, *ann, kSlower) == R"({"per_second": 30})" &&
               get_rate() == timing::TickRate(30),
           "an admin can send commands");

    for (const std::string_view wrong : {
             R"(["set_tick_rate", {"per_secnd": 20}])",
             R"(["set_tick_rate", {}])",
             R"(["set_tick_rate", {"per_second": 20, "more": 1}])",
             R"(["set_tick_rate", {"per_second": "20"}])",
             R"(["set_tick_rate", {"per_second": 5}])",
             R"(["set_ticks", {"per_second": 20}])",
             R"("list_commands")",
             "null",
             R"(["set_flag", {"account": "nobody", "flag": "admin"}])",
         }) {
        expect(send_command(host, *ann, wrong) == "error" && get_rate() == timing::TickRate(30),
               "a command with a mistake is answered with an error and does nothing");
    }

    expect(send_command(host, *ann, R"(["set_send_rate", {"per_second": 30}])") ==
                   R"({"per_second": 30})" &&
               host.get_send_rate() == 30 &&
               send_command(host, *ann, R"(["set_send_rate", {"per_second": 2}])") == "error" &&
               host.get_send_rate() == 30,
           "an admin can change how often packets go to clients, within limits");

    const std::string all = send_command(host, *ann, R"(["list_commands", {}])");
    const std::optional<record::Value> listed = record::read_text(all);
    const auto* examples = listed ? listed->get_if<record::List>() : nullptr;
    bool readable = examples != nullptr && !examples->items.empty();
    for (const record::Value& each :
         examples != nullptr ? examples->items : std::vector<record::Value>()) {
        readable = readable && game::read_command(each).has_value();
    }
    expect(readable, "every command in the list can be sent as it is written there");

    expect(send_command(host, *ann, R"(["set_flag", {"account": "Bob", "flag": "admin"}])") ==
               R"({"flags": ["admin"], "account": "bob"})",
           "an admin can make another account an admin");
    static_cast<void>(
        send_command(host, *bob, R"(["remove_flag", {"account": "ann", "flag": "admin"}])"));
    expect(send_command(host, *ann, kSlower) == "error",
           "an admin can be unmade, and at once cannot send commands");
}

} // namespace hostcheck
