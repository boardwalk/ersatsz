#pragma once

#include "record/value.h"
#include "timing/tick_rate.h"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

// The commands that an admin can send to a running host. Each arrives as the value of a Command
// message, and Host::run_command() has one overload for each. To add one, add it here and
// there. The program that sends them stays the same. docs/commands.md lists them.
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

using AdminCommand =
    std::variant<ListCommands, SetTickRate, SetSendRate, ReloadScripts, SetFlag, RemoveFlag>;

template <typename Fields> void describe(Fields& /*fields*/, ListCommands& /*list*/) {}
template <typename Fields> void describe(Fields& fields, SetTickRate& set) {
    fields("per_second", set.per_second);
}
template <typename Fields> void describe(Fields& fields, SetSendRate& set) {
    fields("per_second", set.per_second);
}
template <typename Fields> void describe(Fields& /*fields*/, ReloadScripts& /*reload*/) {}
template <typename Fields> void describe(Fields& fields, SetFlag& set) {
    fields("account", set.account);
    fields("flag", set.flag);
}
template <typename Fields> void describe(Fields& fields, RemoveFlag& remove) {
    fields("account", remove.account);
    fields("flag", remove.flag);
}

// Returns nothing unless it is a command with exactly its fields, so that a mistyped one
// is not ignored.
[[nodiscard]] std::optional<AdminCommand> read_command(const record::Value& value);

// Every command with example values, as a list.
[[nodiscard]] record::Value make_command_list();

} // namespace game
