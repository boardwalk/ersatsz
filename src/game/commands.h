#pragma once

#include "record/value.h"
#include "timing/tick_rate.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

// The commands that an admin can send to a running host. Each arrives as the value of a Command
// message, and Host::run_command() has one overload for each, except for the two that set
// passwords. To add one, add it here and there. The program that sends them stays the same.
// docs/commands.md lists them.
namespace game {

struct ListCommands {
    static constexpr std::string_view kName = "list_commands";
};
struct SetTickRate {
    static constexpr std::string_view kName = "set_tick_rate";
    std::uint32_t per_second = timing::TickRate::kDefault;
};
struct SetSendRate {
    static constexpr std::string_view kName = "set_send_rate";
    std::uint32_t per_second = 0;
};
struct ReloadScripts {
    static constexpr std::string_view kName = "reload_scripts";
};
struct SetFlag {
    static constexpr std::string_view kName = "set_flag";
    std::string account;
    std::string flag;
};
struct RemoveFlag {
    static constexpr std::string_view kName = "remove_flag";
    std::string account;
    std::string flag;
};

// Hashing the password takes a moment, so these two are answered a few ticks later.
struct CreateAccount {
    static constexpr std::string_view kName = "create_account";
    std::string account;
    std::string password;
};
struct SetPassword {
    static constexpr std::string_view kName = "set_password";
    std::string account;
    std::string password;
};

using AdminCommand = std::variant<ListCommands, SetTickRate, SetSendRate, ReloadScripts, SetFlag,
                                  RemoveFlag, CreateAccount, SetPassword>;

template <typename Fields> void describe(Fields& fields, SetTickRate& set) {
    fields("per_second", set.per_second);
}
template <typename Fields> void describe(Fields& fields, SetSendRate& set) {
    fields("per_second", set.per_second);
}
template <typename Fields> void describe(Fields& fields, SetFlag& set) {
    fields("account", set.account);
    fields("flag", set.flag);
}
template <typename Fields> void describe(Fields& fields, RemoveFlag& remove) {
    fields("account", remove.account);
    fields("flag", remove.flag);
}

template <typename Fields> void describe(Fields& fields, CreateAccount& create) {
    fields("account", create.account);
    fields("password", create.password);
}
template <typename Fields> void describe(Fields& fields, SetPassword& set) {
    fields("account", set.account);
    fields("password", set.password);
}

// Returns nothing unless it is a command with exactly its fields, so that a mistyped one
// is not ignored.
[[nodiscard]] std::optional<AdminCommand> read_command(const record::Value& value);

// Every command with example values, as a list.
[[nodiscard]] record::Value make_command_list();

} // namespace game
