// The part of the host that runs the commands of admins.

#include "account/account.h"
#include "game/commands.h"
#include "game/host.h"
#include "logging/logging.h"
#include "record/fields.h"
#include "record/text.h"
#include "record/variant.h"
#include "session/server.h"
#include "timing/tick_rate.h"

#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <optional>
#include <string>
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

void Host::handle_command(session::ClientId client, const Command& message) {
    const auto run = [&] -> CommandResult {
        if (!has_permission(client, message.seat, account::kAdmin)) {
            return std::unexpected("only admins can send commands");
        }
        const std::optional<AdminCommand> command = read_command(message.value);
        if (!command) {
            return std::unexpected("this is not a command, or its fields are wrong; "
                                   "[\"list_commands\", {}] lists them all");
        }
        logging::log_info(kLog, "client {} sent {}", client, record::write_text(message.value));
        return std::visit([this](const auto& each) { return this->run_command(each); }, *command);
    };
    const CommandResult result = run();
    server_->send(client, CommandAnswer{
                              .seat = message.seat,
                              .number = message.number,
                              .error = result ? std::string() : result.error(),
                              .value = result.value_or(record::Value()),
                          });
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
    if (!account || flag.empty()) {
        return std::unexpected(account ? "a flag is a word" : "there is no account " + name);
    }
    std::erase(account->flags, flag);
    if (on) {
        account->flags.push_back(flag);
    }
    save_account(*account);
    record::Map answer;
    answer.set("account", record::make_value(account->name));
    answer.set("flags", record::make_value(account->flags));
    return record::Value(std::move(answer));
}

} // namespace game
