// The menu the game begins with: see MenuStage in stage.h.

#include "client/reach.h"
#include "client/stage.h"
#include "files/files.h"
#include "session/carry.h"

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

std::optional<Listening> listening_of(std::string_view written) {
    const std::size_t colon = written.rfind(':');
    const std::string_view port =
        colon == std::string_view::npos ? written : written.substr(colon + 1);
    unsigned number = 0;
    const auto read = std::from_chars(port.data(), port.data() + port.size(), number);
    if (port.empty() || read.ec != std::errc() || read.ptr != port.data() + port.size() ||
        number > 65535) {
        return std::nullopt;
    }
    return Listening{
        .address =
            colon == std::string_view::npos ? std::string() : std::string(written.substr(0, colon)),
        .port = static_cast<std::uint16_t>(number),
    };
}

void join_at(std::string_view written, std::uint16_t usual, JoinSetup& setup) {
    const std::size_t colon = written.rfind(':');
    setup.host = std::string(written.substr(0, colon));
    setup.port = usual;
    if (colon != std::string_view::npos) {
        const std::string_view port = written.substr(colon + 1);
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
        // Where a host was last joined.
        if (join_.own) {
            std::istringstream last(files::read(last_file()).value_or(""));
            std::getline(last, address_);
        }
    }

    void handle(const SDL_Event& /*event*/) override {}

    // A host that is being found is a tick nearer.
    void tick() override {
        if (!finding_ || finding_->step()) {
            return;
        }
        std::unique_ptr<Reach> reach = finding_->take();
        if (!reach) {
            told_ = sentence(finding_->why());
            finding_.reset();
            return;
        }
        finding_.reset();
        joined_ =
            make_reached_stage(renderer_, std::move(reach), join_.who, join_.own, join_.steady);
        if (!joined_) {
            told_ = "The server did not let you in.";
            return;
        }
        // Only a convenience: if it cannot be kept, the address is asked for again.
        if (join_.own && !files::write(last_file(), address_ + '\n')) {
            address_.clear();
        }
        chose_ = Chose::Join;
    }

    [[nodiscard]] std::vector<render::Pane> panes() const override {
        return {render::Pane{}};
    }

    void tell(interface::Facts& facts) const override {
        facts.menu = interface::Menu{
            .told = finding_ ? finding_->doing() + "..." : told_,
            .busy = finding_ != nullptr,
            .address = address_,
        };
    }

    [[nodiscard]] bool over() const override {
        return chose_ != Chose::Nothing;
    }

    void request(const interface::Request& asked) override {
        if (std::holds_alternative<interface::Cancel>(asked)) {
            finding_.reset();
            told_.clear();
        } else if (finding_) {
            // One thing at a time.
        } else if (std::holds_alternative<interface::Play>(asked)) {
            chose_ = Chose::Play;
        } else if (std::holds_alternative<interface::Quit>(asked)) {
            chose_ = Chose::Quit;
        } else if (const auto* host = std::get_if<interface::HostServer>(&asked)) {
            if (const std::optional<Listening> where = listening_of(host->address)) {
                where_ = *where;
                chose_ = Chose::Host;
            } else {
                told_ = "That's not a valid address.";
            }
        } else if (const auto* connect = std::get_if<interface::Connect>(&asked)) {
            address_ = connect->address;
            join();
        }
    }

    [[nodiscard]] Chose chose() const override {
        return chose_;
    }
    [[nodiscard]] Listening where() const override {
        return where_;
    }
    [[nodiscard]] std::unique_ptr<Stage> take_joined() override {
        return std::move(joined_);
    }
    void came_to_nothing(std::string why) override {
        chose_ = Chose::Nothing;
        told_ = std::move(why);
    }

private:
    [[nodiscard]] std::filesystem::path last_file() const {
        return join_.own.value_or(std::filesystem::path()) / "joined.txt";
    }

    // What the program says of itself, as a sentence to show.
    [[nodiscard]] static std::string sentence(std::string said) {
        if (!said.empty() && said.front() >= 'a' && said.front() <= 'z') {
            said.front() = static_cast<char>(said.front() - 'a' + 'A');
        }
        return said.empty() || said.back() == '.' ? said : said + ".";
    }

    // Begins finding the host that was asked for.
    void join() {
        if (address_.empty()) {
            told_ = "Type an address.";
            return;
        }
        JoinSetup setup = join_;
        join_at(address_, session::kPort, setup);
        std::string why;
        finding_ = find_host(setup, why);
        told_ = finding_ ? std::string() : sentence(why);
    }

    render::Renderer& renderer_;
    JoinSetup join_;
    // What the menu has to say; where a host is to be joined; a host that
    // is being found; and what was chosen.
    std::string told_;
    std::string address_;
    std::unique_ptr<Finding> finding_;
    Chose chose_ = Chose::Nothing;
    Listening where_;
    std::unique_ptr<Stage> joined_;
};

} // namespace

std::unique_ptr<MenuStage> make_menu_stage(render::Renderer& renderer, const JoinSetup& join) {
    return std::make_unique<Menu>(renderer, join);
}

} // namespace client
