// Sends one command to a running server and prints the answer, as an account that the game
// remembers. It knows none of the commands (src/game/commands.h). docs/commands.md explains
// how to use it.

#include "account/account.h"
#include "game/encoding.h"
#include "game/messages.h"
#include "net/connection.h"
#include "net/noise.h"
#include "net/peer.h"
#include "net/udp.h"
#include "record/cbor.h"
#include "record/text.h"
#include "record/value.h"
#include "record/variant.h"
#include "session/transport.h"
#include "session/wire.h"
#include "timing/tick_rate.h"
#include "user/folder.h"
#include "user/logins.h"
#include "user/servers.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <exception>
#include <expected>
#include <filesystem>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <print>
#include <random>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

namespace {

// The messages that matter here. All others are skipped without building the world.
using Answer =
    std::variant<game::AccountsInfo, game::LoginAccepted, game::LoginDenied, game::CommandAnswer>;

constexpr session::Seat kSeat{1};

using UserFolder = std::optional<std::filesystem::path>;

class Session {
public:
    // With an `expected` key, a server that has another key is refused.
    Session(std::unique_ptr<net::Datagrams> datagrams, const net::Address& server,
            std::optional<net::Key> expected)
        : client_(std::move(datagrams), server, session::kBuild, std::random_device()(),
                  net::make_key_pair(net::generate_random_key()), expected,
                  session::build_wire_dictionary()) {}

    // Returns the reason if there is no answer.
    [[nodiscard]] std::expected<Answer, std::string> wait_for_answer() {
        constexpr double kMaxSeconds = 15.0;
        const timing::TickRate tick_rate;
        for (std::uint64_t left = tick_rate.convert_to_ticks(kMaxSeconds); left > 0; --left) {
            client_.run_tick();
            const std::string_view refusal = user::get_refusal_reason(client_.get_refusal());
            if (!refusal.empty()) {
                return std::unexpected(std::string(refusal));
            }
            if (client_.is_gone()) {
                return std::unexpected("the server closed, or is not answering");
            }
            if (std::optional<Answer> answer = take_answer()) {
                return *std::move(answer);
            }
            std::this_thread::sleep_for(tick_rate.get_length());
        }
        return std::unexpected("the server did not answer");
    }

    // Only after an answer, because it is connected by then.
    void send(const session::ClientMessage& message) {
        if (net::Connection* connection = client_.get_connection()) {
            connection->send(session::encode_message(message));
        }
    }

    [[nodiscard]] net::Key get_host_key() const {
        return client_.get_host_key().value_or(net::Key());
    }

private:
    [[nodiscard]] std::optional<Answer> take_answer() {
        net::Connection* connection = client_.get_connection();
        if (connection == nullptr) {
            return std::nullopt;
        }
        for (std::string& each : connection->take_messages()) {
            waiting_.push_back(std::move(each));
        }
        while (!waiting_.empty()) {
            const std::optional<record::Value> value = record::read_cbor(waiting_.front());
            waiting_.pop_front();
            Answer answer;
            if (value && record::read_variant_value(*value, answer)) {
                return answer;
            }
        }
        return std::nullopt;
    }

    net::Client client_;
    std::deque<std::string> waiting_;
};

// Returns the reason if the server does not accept it.
std::expected<void, std::string> log_in(Session& session, const UserFolder& folder,
                                        const std::string& name) {
    const std::expected<Answer, std::string> first = session.wait_for_answer();
    if (!first) {
        return std::unexpected(first.error());
    }
    const auto* accounts = std::get_if<game::AccountsInfo>(&*first);
    // A server that saves nothing has no accounts, and allows everything.
    if (accounts == nullptr || !accounts->enabled) {
        return {};
    }
    const std::optional<std::string> normalized = account::normalize_name(name);
    if (!normalized) {
        return std::unexpected("this is not a valid name for an account");
    }
    const std::vector<user::SavedLogin> saved = user::load_logins(
        folder, account::make_client_realm(accounts->realm, session.get_host_key()));
    const auto login = std::ranges::find(saved, *normalized, &user::SavedLogin::name);
    if (login == saved.end()) {
        return std::unexpected("no login is saved for " + *normalized +
                               " on this server; log in to it with the game first, and tick "
                               "\"Remember me\"");
    }
    session.send(game::Login{.seat = kSeat, .name = login->name, .proof = login->proof});
    const std::expected<Answer, std::string> answer = session.wait_for_answer();
    if (!answer) {
        return std::unexpected(answer.error());
    }
    if (const auto* denied = std::get_if<game::LoginDenied>(&*answer)) {
        return std::unexpected(denied->reason != game::LoginDenied::kWrong
                                   ? "too many wrong passwords; try again in a minute"
                                   : "the saved login is no longer right; log in with "
                                     "the game again");
    }
    return {};
}

std::expected<record::Value, std::string> run_command(Session& session, const UserFolder& folder,
                                                      const std::string& name,
                                                      record::Value command) {
    if (const auto done = log_in(session, folder, name); !done) {
        return std::unexpected(done.error());
    }
    session.send(game::Command{.seat = kSeat, .number = 1, .value = std::move(command)});
    const std::expected<Answer, std::string> answer = session.wait_for_answer();
    if (!answer) {
        return std::unexpected(answer.error());
    }
    const auto* result = std::get_if<game::CommandAnswer>(&*answer);
    if (result == nullptr) {
        return std::unexpected("the server sent something unexpected");
    }
    return result->error.empty() ? std::expected<record::Value, std::string>(result->value)
                                 : std::unexpected(result->error);
}

int print_error(std::string_view reason) {
    std::println(stderr, "ersatsz-command: {}", reason);
    return 1;
}

int run(std::string_view place, const std::string& name, std::string_view text) {
    std::optional<record::Value> command = record::read_text(text);
    if (!command) {
        return print_error("the command is not a valid value, such as [\"list_commands\", {}]");
    }
    const auto address = user::parse_server_address(place, session::kPort);
    if (!address) {
        return print_error("the port must be a number from 1 to 65535");
    }
    const std::optional<net::Address> server = net::find_address(address->host, address->port);
    if (!server) {
        return print_error("could not find the server");
    }
    auto socket = net::open_udp({.ip = 0, .port = 0});
    if (!socket) {
        return print_error("could not open a socket: " + socket.error());
    }
    const UserFolder folder = user::get_user_folder();
    Session session(std::move(*socket), *server, user::find_known_key(folder, address->format()));
    const auto answer = run_command(session, folder, name, *std::move(command));
    if (!answer) {
        return print_error(answer.error());
    }
    std::println("{}", record::write_text(*answer));
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    try {
        if (argc != 4) {
            std::println(stderr, "usage: ersatsz-command HOST[:PORT] ACCOUNT COMMAND\n       "
                                 "COMMAND can be -, to read it from standard input");
            return 2;
        }
        // The arguments of a program can be seen by others, so a password must not be there.
        std::string command = argv[3];
        if (command == "-") {
            command.assign(std::istreambuf_iterator<char>(std::cin),
                           std::istreambuf_iterator<char>());
        }
        return run(argv[1], argv[2], command);
    } catch (const std::exception& error) {
        // std::println could throw.
        std::fputs("ersatsz-command: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
}
