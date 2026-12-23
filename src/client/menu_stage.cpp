
#include "client/host_connection.h"
#include "client/stage.h"
#include "files/files.h"
#include "session/transport.h"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace client {

std::optional<ListenAddress> parse_listen_address(std::string_view text) {
    const std::size_t colon = text.rfind(':');
    const std::string_view port = colon == std::string_view::npos ? text : text.substr(colon + 1);
    unsigned number = 0;
    const auto read = std::from_chars(port.data(), port.data() + port.size(), number);
    if (port.empty() || read.ec != std::errc() || read.ptr != port.data() + port.size() ||
        number > 65535) {
        return std::nullopt;
    }
    return ListenAddress{
        .address =
            colon == std::string_view::npos ? std::string() : std::string(text.substr(0, colon)),
        .port = static_cast<std::uint16_t>(number),
    };
}

void parse_join_address(std::string_view text, std::uint16_t default_port, JoinSetup& setup) {
    const std::size_t colon = text.rfind(':');
    setup.host = std::string(text.substr(0, colon));
    setup.port = default_port;
    if (colon != std::string_view::npos) {
        const std::string_view port = text.substr(colon + 1);
        unsigned number = 0;
        const auto read = std::from_chars(port.data(), port.data() + port.size(), number);
        if (read.ec == std::errc() && number <= 65535) {
            setup.port = static_cast<std::uint16_t>(number);
        }
    }
}

namespace {

class Menu final : public MenuStage {
public:
    Menu(render::Renderer& renderer, JoinSetup join) : renderer_(renderer), join_(std::move(join)) {
        if (join_.user_folder) {
            std::istringstream last(files::read(get_last_address_path()).value_or(""));
            std::getline(last, address_);
        }
    }

    void handle_event(const SDL_Event& /*event*/) override {}

    void run_tick() override {
        if (!attempt_ || attempt_->step()) {
            return;
        }
        std::unique_ptr<HostConnection> reach = attempt_->take_connection();
        if (!reach) {
            message_ = format_sentence(attempt_->get_error());
            attempt_.reset();
            return;
        }
        attempt_.reset();
        joined_stage_ = make_connected_stage(renderer_, std::move(reach), join_.players,
                                             join_.user_folder, join_.deterministic);
        if (!joined_stage_) {
            message_ = "The server did not let you in.";
            return;
        }
        // Not worth reporting: the player only has to type the address again.
        if (join_.user_folder && !files::write(get_last_address_path(), address_ + '\n')) {
            address_.clear();
        }
        choice_ = Choice::Join;
    }

    [[nodiscard]] std::vector<render::Pane> get_panes() const override {
        return {render::Pane{}};
    }

    void fill_facts(interface::Facts& facts) const override {
        facts.menu = interface::Menu{
            .told = attempt_ ? attempt_->get_description() + "..." : message_,
            .busy = attempt_ != nullptr,
            .address = address_,
        };
    }

    [[nodiscard]] bool is_finished() const override {
        return choice_ != Choice::Nothing;
    }

    void handle_request(const interface::Request& request) override {
        if (std::holds_alternative<interface::Cancel>(request)) {
            attempt_.reset();
            message_.clear();
        } else if (attempt_) {
            // Ignore requests until the attempt finishes.
        } else if (std::holds_alternative<interface::Play>(request)) {
            choice_ = Choice::Play;
        } else if (const auto* host = std::get_if<interface::HostServer>(&request)) {
            if (const std::optional<ListenAddress> where = parse_listen_address(host->address)) {
                listen_address_ = *where;
                choice_ = Choice::Host;
            } else {
                message_ = "That's not a valid address.";
            }
        } else if (const auto* connect = std::get_if<interface::Connect>(&request)) {
            address_ = connect->address;
            start_joining();
        }
    }

    [[nodiscard]] Choice get_choice() const override {
        return choice_;
    }
    [[nodiscard]] ListenAddress get_listen_address() const override {
        return listen_address_;
    }
    [[nodiscard]] std::unique_ptr<Stage> take_joined() override {
        return std::move(joined_stage_);
    }
    void show_error(std::string error) override {
        choice_ = Choice::Nothing;
        message_ = std::move(error);
    }

private:
    [[nodiscard]] std::filesystem::path get_last_address_path() const {
        return join_.user_folder.value_or(std::filesystem::path()) / "joined.txt";
    }

    [[nodiscard]] static std::string format_sentence(std::string text) {
        if (!text.empty() && text.front() >= 'a' && text.front() <= 'z') {
            text.front() = static_cast<char>(text.front() - 'a' + 'A');
        }
        return text.empty() || text.back() == '.' ? text : text + ".";
    }

    void start_joining() {
        if (address_.empty()) {
            message_ = "Type an address.";
            return;
        }
        JoinSetup setup = join_;
        parse_join_address(address_, session::kPort, setup);
        auto started = start_connecting(setup);
        message_ = started ? std::string() : format_sentence(started.error());
        attempt_ = std::move(started).value_or(nullptr);
    }

    render::Renderer& renderer_;
    JoinSetup join_;
    std::string message_;
    std::string address_;
    std::unique_ptr<ConnectionAttempt> attempt_;
    Choice choice_ = Choice::Nothing;
    ListenAddress listen_address_;
    std::unique_ptr<Stage> joined_stage_;
};

} // namespace

std::unique_ptr<MenuStage> make_menu_stage(render::Renderer& renderer, const JoinSetup& join) {
    return std::make_unique<Menu>(renderer, join);
}

} // namespace client
