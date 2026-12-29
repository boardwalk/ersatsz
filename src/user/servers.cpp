#include "user/servers.h"

#include "files/files.h"
#include "logging/logging.h"

#include <algorithm>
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

// Names of machines do not depend on capitals.
char make_small(char letter) {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter - 'A' + 'a') : letter;
}

// Returns the first word of a line.
std::string read_address(const std::string& line) {
    std::string address;
    std::istringstream(line) >> address;
    std::ranges::transform(address, address.begin(), make_small);
    return address;
}

} // namespace

std::string ServerAddress::format() const {
    std::string text = host + ":" + std::to_string(port);
    std::ranges::transform(text, text.begin(), make_small);
    return text;
}

std::optional<ServerAddress> parse_server_address(std::string_view text,
                                                  std::uint16_t default_port) {
    const std::size_t colon = text.rfind(':');
    ServerAddress address{.host = std::string(text.substr(0, colon)), .port = default_port};
    if (colon != std::string_view::npos) {
        const std::string port(text.substr(colon + 1));
        const char* const end = port.data() + port.size();
        const std::from_chars_result read = std::from_chars(port.data(), end, address.port);
        if (read.ec != std::errc() || read.ptr != end || address.port == 0) {
            return std::nullopt;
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
    std::optional<net::Key> known;
    for (std::string line; std::getline(in, line);) {
        if (read_address(line) != where) {
            continue;
        }
        std::istringstream words(line);
        std::string address;
        std::string key;
        std::string more;
        words >> address >> key;
        const std::optional<net::Key> read = words >> more ? std::nullopt : net::parse_key(key);
        if (read) {
            known = read;
        } else {
            logging::log_warning(kLog, "the line of {} in hosts.txt is damaged", where);
        }
    }
    return known;
}

void save_known_key(const std::optional<std::filesystem::path>& user_folder,
                    const std::string& where, const net::Key& key) {
    if (!user_folder) {
        return;
    }
    // Keeps all lines of others as they are.
    std::istringstream in(files::read(get_hosts_path(*user_folder)).value_or(""));
    std::string text;
    for (std::string line; std::getline(in, line);) {
        if (read_address(line) != where) {
            text += line + '\n';
        }
    }
    text += where + ' ' + net::format_key(key) + '\n';
    if (!files::write(get_hosts_path(*user_folder), text)) {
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
