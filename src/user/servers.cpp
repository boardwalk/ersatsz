#include "user/servers.h"

#include "files/files.h"
#include "logging/logging.h"

#include <charconv>
#include <cstddef>
#include <sstream>
#include <system_error>

namespace user {

namespace {

const logging::Tag kLog("user.servers");

std::filesystem::path get_hosts_path(const std::filesystem::path& user_folder) {
    return user_folder / "hosts.txt";
}

} // namespace

ServerAddress parse_server_address(std::string_view text, std::uint16_t default_port) {
    const std::size_t colon = text.rfind(':');
    ServerAddress address{.host = std::string(text.substr(0, colon)), .port = default_port};
    if (colon != std::string_view::npos) {
        const std::string port(text.substr(colon + 1));
        const char* const end = port.data() + port.size();
        std::uint16_t number = 0;
        const std::from_chars_result read = std::from_chars(port.data(), end, number);
        if (read.ec == std::errc() && read.ptr == end) {
            address.port = number;
        }
    }
    return address;
}

std::optional<net::Key> find_known_key(const std::optional<std::filesystem::path>& user_folder,
                                       const std::string& where) {
    if (!user_folder) {
        return std::nullopt;
    }
    std::istringstream in(files::read(get_hosts_path(*user_folder)).value_or(""));
    std::string at;
    std::string key;
    while (in >> at >> key) {
        if (at == where) {
            return net::parse_key(key);
        }
    }
    return std::nullopt;
}

void save_known_key(const std::optional<std::filesystem::path>& user_folder,
                    const std::string& where, const net::Key& key) {
    if (!user_folder) {
        return;
    }
    if (!files::append(get_hosts_path(*user_folder), where + ' ' + net::format_key(key) + '\n')) {
        logging::log_warning(kLog, "could not save the key of {}", where);
    }
}

std::string_view get_refusal_reason(net::Refusal refusal) {
    switch (refusal) {
    case net::Refusal::Protocol:
    case net::Refusal::Build:
        return "the server is running a different build of the game";
    case net::Refusal::Full:
        return "the server is full";
    case net::Refusal::WrongKey:
        return "this is not the server you met before: its key has changed. If that is "
               "expected, delete its line from hosts.txt in the game's own folder";
    case net::Refusal::None:
        break;
    }
    return {};
}

} // namespace user
