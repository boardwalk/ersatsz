// The part of the host that logs players in, and reads and writes their accounts.

#include "account/account.h"
#include "game/host.h"
#include "game/messages.h"
#include "logging/logging.h"
#include "record/struct_cbor.h"
#include "session/server.h"
#include "store/store.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace game {

namespace {

const logging::Tag kLog("game");

} // namespace

std::optional<account::Account> Host::load_account(std::string_view name) const {
    if (!world_ || !world_->store) {
        return std::nullopt;
    }
    account::Account account;
    const std::optional<std::string> bytes = world_->store->get(account::make_key(name));
    return bytes && record::decode_cbor(*bytes, account) ? std::optional(std::move(account))
                                                         : std::nullopt;
}

// Read again each time, since two seats may use the same account.
std::optional<account::Account> Host::get_account(session::ClientId client, Seat seat) const {
    const auto client_info = clients_.find(client);
    if (client_info == clients_.end()) {
        return std::nullopt;
    }
    const auto entry = client_info->second.accounts.find(seat);
    return entry == client_info->second.accounts.end() ? std::nullopt : load_account(entry->second);
}

bool Host::has_permission(session::ClientId client, Seat seat, std::string_view flag) const {
    if (!has_accounts()) {
        return true;
    }
    const std::optional<account::Account> account = get_account(client, seat);
    return account && account->has_flag(flag);
}

void Host::set_account_flags(sim::CharacterObjects& character, session::ClientId client,
                             Seat seat) const {
    std::string flags(has_accounts() ? "" : account::kAdmin);
    if (const std::optional<account::Account> account = get_account(client, seat)) {
        for (const std::string& flag : account->flags) {
            flags += (flags.empty() ? "" : ",") + flag;
        }
    }
    sim::set_value(character.character.values, sim::kAccountFlags,
                   flags.empty() ? sim::Value() : sim::Value(std::move(flags)));
}

void Host::limit_logins(const std::string& name) {
    constexpr double kFirstWait = 1.0; // seconds
    constexpr double kLongestWait = 60.0;
    constexpr std::size_t kMostDelays = 10'000;
    const double now = simulation_->get_world_time();
    // Anyone can make up names.
    if (login_delays_.size() >= kMostDelays) {
        std::erase_if(login_delays_, [&](const auto& each) { return each.second.until < now; });
    }
    LoginDelay& delay = login_delays_[name];
    delay.failures += 1;
    if (delay.failures == 2) {
        logging::log_warning(
            kLog, "wrong passwords for the account {}; its logins now have to wait", name);
    }
    if (delay.failures >= 2) {
        const int doubled = static_cast<int>(std::min<std::uint64_t>(delay.failures - 2, 6));
        delay.until = now + std::min(std::ldexp(kFirstWait, doubled), kLongestWait);
    }
}

// A stranger gets the same answers for an unknown name as for a wrong password.
void Host::handle(session::ClientId client, const Login& login) {
    constexpr int kMostDenied = 5;
    ClientInfo& info = clients_[client];
    const auto deny = [&] {
        info.failed_logins += server_->is_trusted(client) ? 0 : 1;
        const bool has_tries = info.failed_logins < kMostDenied;
        server_->send(client, LoginDenied{
                                  .seat = login.seat,
                                  .reason = std::string(has_tries ? LoginDenied::kWrong
                                                                  : LoginDenied::kTooMany),
                              });
    };
    // A seat that is playing cannot change accounts.
    if (find_player_in_seat(client, login.seat) != nullptr) {
        deny();
        return;
    }
    info.accounts.erase(login.seat);
    const std::optional<std::string> name = account::normalize_name(login.name);
    if (!world_ || !world_->store || !name || info.failed_logins >= kMostDenied ||
        info.accounts.size() >= kMaxSeats) {
        deny();
        return;
    }
    const std::optional<account::Account> saved = load_account(*name);
    if (!saved && world_->store->get(account::make_key(*name))) {
        // A new account would overwrite it.
        logging::log_error(kLog, "could not read the saved account {}", *name);
        deny();
        return;
    }
    const bool trusted = server_->is_trusted(client);
    if (const auto delay = login_delays_.find(*name);
        !trusted && delay != login_delays_.end() &&
        simulation_->get_world_time() < delay->second.until) {
        server_->send(client, LoginDenied{
                                  .seat = login.seat,
                                  .reason = std::string(LoginDenied::kWait),
                              });
        return;
    }
    account::Account account = saved.value_or(account::Account());
    if (!saved && trusted && login.create) {
        account.name = *name;
        account.proof_hash = account::hash_proof(login.proof);
        save_account(account);
        logging::log_info(kLog, "client {} created the account {}", client, *name);
    } else if (!saved && trusted) {
        server_->send(client, LoginDenied{
                                  .seat = login.seat,
                                  .reason = std::string(LoginDenied::kUnknown),
                              });
        return;
    } else if (!account::is_correct_proof(login.proof, account.proof_hash) || !saved) {
        if (!trusted) {
            limit_logins(*name);
        }
        deny();
        return;
    }
    login_delays_.erase(*name);
    logging::log_info(kLog, "client {} logged in as {}", client, account.name);
    server_->send(client, LoginAccepted{
                              .seat = login.seat,
                              .name = account.name,
                          });
    info.accounts[login.seat] = account.name;
}

void Host::save_account(const account::Account& account) {
    if (!world_ || !world_->store) {
        return;
    }
    store::Batch batch;
    batch.put(account::make_key(account.name), record::encode_cbor(account));
    world_->store->write(std::move(batch));
}

} // namespace game
