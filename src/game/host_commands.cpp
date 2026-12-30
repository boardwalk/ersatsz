// The part of the host that runs the commands of admins.

#include "account/account.h"
#include "account/password.h"
#include "game/commands.h"
#include "game/host.h"
#include "logging/logging.h"
#include "record/fields.h"
#include "record/text.h"
#include "record/variant.h"
#include "session/server.h"
#include "timing/tick_rate.h"
#include "work/work.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace game {

namespace {

const logging::Tag kLog("game.commands");

// `command` is a list of a name and the fields.
std::vector<std::string> get_field_names(const record::Value& command) {
    std::vector<std::string> names;
    const auto* list = command.get_if<record::List>();
    const auto* fields =
        list != nullptr && list->items.size() == 2 ? list->items[1].get_if<record::Map>() : nullptr;
    if (fields != nullptr) {
        names.reserve(fields->get_fields().size());
        for (const auto& [name, value] : fields->get_fields()) {
            names.push_back(name);
        }
    }
    return names;
}

template <std::size_t... Each> record::List make_examples(std::index_sequence<Each...> /*each*/) {
    record::List list;
    (list.items.push_back(record::make_variant_value(AdminCommand(std::in_place_index<Each>))),
     ...);
    return list;
}

} // namespace

std::optional<AdminCommand> read_command(const record::Value& value) {
    AdminCommand command;
    const bool good =
        record::read_variant_value(value, command) &&
        get_field_names(value) == get_field_names(record::make_variant_value(command));
    return good ? std::optional(std::move(command)) : std::nullopt;
}

record::Value make_command_list() {
    return record::Value(
        make_examples(std::make_index_sequence<std::variant_size_v<AdminCommand>>()));
}

void Host::handle(session::ClientId client, const Command& message) {
    const auto send_error = [&](std::string error) {
        send_command_answer(client, message.seat, message.number,
                            std::unexpected(std::move(error)));
    };
    if (!has_permission(client, message.seat, account::kAccounts)) {
        send_error("this account cannot send commands");
        return;
    }
    const std::optional<AdminCommand> command = read_command(message.value);
    if (!command) {
        send_error("this is not a command, or its fields are wrong; [\"list_commands\", {}] lists "
                   "them all");
        return;
    }
    const bool is_admin = has_permission(client, message.seat, account::kAdmin);
    const std::optional<account::Account> sender = get_account(client, message.seat);
    const std::string sent_by =
        std::format("client {} ({})", client, sender ? sender->name : "no account");
    const auto change_password = [&](const std::string& name, const std::string& password,
                                     bool is_new) {
        // Never log the password.
        logging::log_info(kLog, "{} asked to {} the account {}", sent_by,
                          is_new ? "create" : "set the password of", name);
        if (auto error = start_password_change(
                {
                    .client = client,
                    .seat = message.seat,
                    .number = message.number,
                    .name = name,
                    .is_new = is_new,
                    .by_admin = is_admin,
                    .hash = {},
                },
                password)) {
            send_error(*std::move(error));
        }
    };
    std::visit(
        [&]<typename Each>(const Each& each) {
            constexpr bool kCreates = std::is_same_v<Each, CreateAccount>;
            if constexpr (kCreates || std::is_same_v<Each, SetPassword>) {
                change_password(each.account, each.password, kCreates);
            } else if (!is_admin) {
                send_error("only admins can send this command");
            } else {
                logging::log_info(kLog, "{} sent {}", sent_by, record::write_text(message.value));
                send_command_answer(client, message.seat, message.number, run_command(each));
            }
        },
        *command);
}

void Host::send_command_answer(session::ClientId client, Seat seat, std::uint32_t number,
                               const CommandResult& result) {
    server_->send(client, CommandAnswer{
                              .seat = seat,
                              .number = number,
                              .error = result ? std::string() : result.error(),
                              .value = result.value_or(record::Value()),
                          });
}

// Returns the reason if it cannot be done.
std::optional<std::string> Host::check_password_change(const PasswordChange& change) const {
    if (!world_) {
        return "this server has no accounts";
    }
    const std::optional<account::Account> account = load_account(change.name);
    if (change.is_new) {
        return account || world_->store->get(account::make_key(change.name))
                   ? std::optional("there is already an account " + change.name)
                   : std::nullopt;
    }
    if (!account) {
        return "there is no account " + change.name;
    }
    // Otherwise whoever may set passwords could become an admin.
    if (!change.by_admin && !account->flags.empty()) {
        return "only admins can set the password of an account with a flag";
    }
    return std::nullopt;
}

std::optional<std::string> Host::start_password_change(PasswordChange change,
                                                       const std::string& password) {
    // Each takes 32 MB for a moment.
    constexpr std::size_t kMostAtOnce = 8;
    const std::optional<std::string> name = account::normalize_name(change.name);
    if (!world_ || !name) {
        return "this is not a valid name for an account";
    }
    change.name = *name;
    if (std::optional<std::string> error = check_password_change(change)) {
        return error;
    }
    if (password_changes_.size() >= kMostAtOnce) {
        return "too many passwords are being set; try again in a second";
    }
    change.hash = work::start_task([realm = world_->realm, secret = world_->host_secret,
                                    name = *name, password = std::string(password)] {
        return account::hash_new_password(realm, secret, name, password);
    });
    password_changes_.push_back(std::move(change));
    return std::nullopt;
}

void Host::finish_password_changes() {
    for (PasswordChange& change : password_changes_) {
        if (!change.hash.is_ready()) {
            continue;
        }
        const std::optional<account::ProofHash> hash = change.hash.take();
        // Another command may have come first.
        std::optional<std::string> error = check_password_change(change);
        if (!error && !hash) {
            error = account::kWeakPassword;
        }
        if (error) {
            send_command_answer(change.client, change.seat, change.number,
                                std::unexpected(*std::move(error)));
            continue;
        }
        account::Account account = load_account(change.name).value_or(account::Account());
        account.name = change.name;
        account.proof_hash = hash.value_or(account::ProofHash());
        save_account(account);
        record::Map answer;
        answer.set("account", record::make_value(change.name));
        send_command_answer(change.client, change.seat, change.number,
                            record::Value(std::move(answer)));
    }
    std::erase_if(password_changes_,
                  [](const PasswordChange& each) { return !each.hash.is_started(); });
}

Host::CommandResult Host::run_command(const ListCommands& /*list*/) {
    return make_command_list();
}

Host::CommandResult Host::run_command(const SetTickRate& set) {
    if (timing::TickRate(set.per_second).get_per_second() != set.per_second) {
        return std::unexpected(std::format("the tick rate must be from {} to {}",
                                           timing::TickRate::kLowest, timing::TickRate::kHighest));
    }
    set_tick_rate(timing::TickRate(set.per_second));
    return record::make_value(set);
}

Host::CommandResult Host::run_command(const SetSendRate& set) {
    if (set.per_second < session::kLowestSendRate || set.per_second > session::kHighestSendRate) {
        return std::unexpected(std::format("the send rate must be from {} to {}",
                                           session::kLowestSendRate, session::kHighestSendRate));
    }
    set_send_rate(set.per_second);
    logging::log_info(kLog, "packets now go to each client {} times a second", set.per_second);
    return record::make_value(set);
}

Host::CommandResult Host::run_command(const ReloadScripts& /*reload*/) {
    if (coming_scripts_) {
        return std::unexpected("the last new scripts are not in use yet; try again in a second");
    }
    // A mistake in the new ones ends the program, which should not cost anyone what they did.
    save(Trails::Everyone);
    if (world_ && world_->store) {
        world_->store->flush();
    }
    const script::Version version = prepare_scripts(*script_source_());
    record::Map answer;
    answer.set("version", record::make_value(version));
    return record::Value(std::move(answer));
}

Host::CommandResult Host::run_command(const SetFlag& set) {
    return update_flag(set.account, set.flag, true);
}

Host::CommandResult Host::run_command(const RemoveFlag& remove) {
    return update_flag(remove.account, remove.flag, false);
}

Host::CommandResult Host::update_flag(const std::string& name, const std::string& flag, bool on) {
    const std::optional<std::string> normalized = account::normalize_name(name);
    std::optional<account::Account> account = normalized ? load_account(*normalized) : std::nullopt;
    if (!account) {
        return std::unexpected("there is no account " + name);
    }
    if (!account::set_flag(*account, flag, on)) {
        return std::unexpected("there is no flag " + flag);
    }
    save_account(*account);
    // The clients that are logged in to it go by its flags.
    for (const auto& [client, info] : clients_) {
        for (const auto& [seat, logged_in] : info.accounts) {
            if (logged_in == account->name) {
                server_->send(client, LoginAccepted{
                                          .seat = seat,
                                          .name = account->name,
                                          .flags = account->flags,
                                      });
            }
        }
    }
    record::Map answer;
    answer.set("account", record::make_value(account->name));
    answer.set("flags", record::make_value(account->flags));
    return record::Value(std::move(answer));
}

} // namespace game
