#include "command_checks.h"

#include "account/account.h"
#include "admin.h"
#include "common/check.h"
#include "common/scripts.h"
#include "game/commands.h"
#include "game/host.h"
#include "game/messages.h"
#include "heard.h"
#include "net/noise.h"
#include "record/text.h"
#include "record/value.h"
#include "session/link.h"
#include "session/server.h"
#include "timing/tick_rate.h"

#include <algorithm>
#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace hostcheck {

namespace {

using check::expect;

// Logs a client in.
void log_in(session::Server& host, session::Link& link, const std::string& name) {
    link.to_host.emplace_back(game::Login{.seat = {1}, .name = name, .proof = {1, 2, 3}});
    host.receive_messages();
    link.to_client.clear();
}

// Returns the answers as text, or "error" for one.
std::string take_answers(session::Link& link) {
    std::string all;
    for (; !link.to_client.empty(); link.to_client.pop_front()) {
        const auto* answer = std::get_if<game::CommandAnswer>(&link.to_client.front());
        if (answer != nullptr && answer->number == 7) {
            all += answer->error.empty() ? record::write_text(answer->value) : "error";
        }
    }
    return all;
}

std::string send_command(session::Server& host, session::Link& link, std::string_view text) {
    link.to_host.emplace_back(game::Command{
        .seat = {1},
        .number = 7,
        .value = record::read_text(text).value_or(record::Value()),
    });
    host.receive_messages();
    return take_answers(link);
}

// Hashing a password takes a while. Returns "none" if there is no answer in five seconds.
std::string send_slow_command(session::Server& host, session::Link& link, std::string_view text) {
    std::string answer = send_command(host, link, text);
    for (int tries = 0; tries < 500 && answer.empty(); ++tries) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        host.run_tick();
        answer = take_answers(link);
    }
    return answer.empty() ? "none" : answer;
}

// Returns whether the password is right. A client on another machine asks.
bool is_password(session::Server& host, const account::Realm& realm, std::string_view password) {
    const std::shared_ptr<session::Link> link = host.connect();
    link->to_host.emplace_back(game::Login{
        .seat = {1},
        .name = "dora",
        .proof = account::make_proof(realm, "dora", password),
    });
    host.receive_messages();
    return std::ranges::any_of(link->to_client, [](const session::HostMessage& each) {
        return std::holds_alternative<game::LoginAccepted>(each);
    });
}

void check_passwords(session::Server& host, session::Link& admin, session::Link& service,
                     const account::Realm& realm) {
    const auto create = [&](std::string_view password) {
        return send_slow_command(host, service,
                                 std::format(R"(["create_account", {{"account": "Dora", )"
                                             R"("password": "{}"}}])",
                                             password));
    };
    expect(send_command(host, service,
                        R"(["create_account", {"account": "dora", )"
                        R"("password": "seven brown foxes"}])") == "error",
           "an account without a flag cannot create accounts");
    static_cast<void>(
        send_command(host, admin, R"(["set_flag", {"account": "bob", "flag": "accounts"}])"));
    expect(create("password1") == "error" && create("dora1234") == "error" &&
               !is_password(host, realm, "password1"),
           "an account is not created with a password that is easy to guess");
    expect(create("seven brown foxes") == R"({"account": "dora"})" &&
               is_password(host, realm, "seven brown foxes") &&
               create("eight brown foxes") == "error" &&
               !is_password(host, realm, "eight brown foxes"),
           "the flag for accounts allows to create one, which can log in, but not twice");
    expect(send_slow_command(host, service,
                             R"(["set_password", {"account": "dora", )"
                             R"("password": "nine green hats"}])") == R"({"account": "dora"})" &&
               is_password(host, realm, "nine green hats"),
           "the flag for accounts allows to set a password");
    expect(send_command(host, service,
                        R"(["set_password", {"account": "ann", )"
                        R"("password": "nine green hats"}])") == "error" &&
               send_command(host, service,
                            R"(["set_flag", {"account": "bob", )"
                            R"("flag": "admin"}])") == "error",
           "the flag for accounts does not lead to the rights of an admin");
    static_cast<void>(
        send_command(host, admin, R"(["remove_flag", {"account": "bob", "flag": "accounts"}])"));
}

} // namespace

void check_commands(const std::shared_ptr<const land::MapLand>& map,
                    const std::filesystem::path& folder) {
    std::optional<game::OpenedWorld> opened =
        game::open_world(map, {.start = {}, .save_folder = folder, .block = 4, .levels = 11});
    if (!opened) {
        expect(false, "a world is made to send commands to");
        return;
    }
    make_admin(*opened->state.store, "ann");
    const account::HostKey key = net::make_key_pair(opened->state.host_secret).public_key;
    const account::Realm realm = account::make_client_realm(opened->state.realm, key);
    session::Server host(game::create_host(std::move(opened->level), std::move(opened->state),
                                           check::get_scripts(), false));
    const std::shared_ptr<session::Link> stranger = host.connect();
    const std::shared_ptr<session::Link> ann = host.connect();
    const std::shared_ptr<session::Link> bob = host.connect();
    // The host's own client.
    const std::shared_ptr<session::Link> cat = host.get_link();
    hostcheck::create_account(host, "bob");
    hostcheck::create_account(host, "cat");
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

    check_passwords(host, *ann, *bob, realm);

    expect(send_command(host, *ann, R"(["set_flag", {"account": "Bob", "flag": "admin"}])") ==
               R"({"flags": ["admin"], "account": "bob"})",
           "an admin can make another account an admin");
    static_cast<void>(
        send_command(host, *bob, R"(["remove_flag", {"account": "ann", "flag": "admin"}])"));
    expect(send_command(host, *ann, kSlower) == "error",
           "an admin can be unmade, and at once cannot send commands");
}

} // namespace hostcheck
