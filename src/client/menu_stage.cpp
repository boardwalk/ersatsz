// The menu the game begins with: see MenuStage in stage.h.

#include "client/reach.h"
#include "client/stage.h"
#include "remote/carry.h"

#include <charconv>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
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
        // Where and as whom a host was last joined.
        if (join_.own) {
            std::ifstream last(last_file());
            std::getline(last, address_);
            std::getline(last, name_);
        }
        look_for_kept();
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
            // A password that was kept and was not right is kept no more.
            look_for_kept();
            return;
        }
        finding_.reset();
        joined_ = make_reached_stage(renderer_, std::move(reach), std::nullopt, join_.steady);
        if (!joined_) {
            told_ = "The host did not let you in.";
            return;
        }
        if (join_.own) {
            std::error_code error;
            std::filesystem::create_directories(*join_.own, error);
            std::ofstream last(last_file(), std::ios::trunc);
            last << address_ << '\n' << name_ << '\n';
        }
        chose_ = Chose::Join;
    }

    [[nodiscard]] std::vector<render::Pane> panes() const override {
        return {render::Pane{}};
    }

    [[nodiscard]] std::vector<std::string> status() const override {
        return {};
    }

    [[nodiscard]] std::optional<Stage::Menu> menu() const override {
        return Stage::Menu{
            .told = finding_ ? finding_->doing() + "..." : told_,
            .busy = finding_ != nullptr,
            .address = address_,
            .name = name_,
            .saved = saved_,
        };
    }

    [[nodiscard]] bool over() const override {
        return chose_ != Chose::Nothing;
    }

    void request(std::string_view what, double /*value*/, std::string_view text) override {
        if (what == "cancel") {
            finding_.reset();
            told_.clear();
        } else if (finding_) {
            // One thing at a time.
        } else if (what == "play") {
            chose_ = Chose::Play;
        } else if (what == "quit") {
            chose_ = Chose::Quit;
        } else if (what == "host") {
            if (const std::optional<Listening> where = listening_of(text)) {
                where_ = *where;
                chose_ = Chose::Host;
            } else {
                told_ = "That's not a valid address.";
            }
        } else if (what == "join_at") {
            address_ = text;
            look_for_kept();
        } else if (what == "join_as") {
            name_ = text;
            look_for_kept();
        } else if (what == "join_with") {
            password_ = text;
        } else if (what == "join") {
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

    // How joining is set up for the host and the name there are now.
    [[nodiscard]] JoinSetup setup_now() const {
        JoinSetup setup = join_;
        join_at(address_, remote::kPort, setup);
        setup.login = name_;
        return setup;
    }

    // Whether the password for the host and the name there are now is kept
    // from before.
    void look_for_kept() {
        saved_ = login_kept(setup_now());
    }

    // Begins finding the host that was asked for, as who was said.
    void join() {
        if (address_.empty()) {
            told_ = "Say where the host is.";
            return;
        }
        JoinSetup setup = setup_now();
        // The password is this once's: it goes no further than what the
        // host is shown of it. With none typed, the one kept is gone by.
        setup.password = [password = std::exchange(password_, {})]() -> std::optional<std::string> {
            return password.empty() ? std::nullopt : std::optional(password);
        };
        std::string why;
        finding_ = find_host(setup, why);
        told_ = finding_ ? std::string() : sentence(why);
    }

    render::Renderer& renderer_;
    JoinSetup join_;
    // What the menu has to say; where a host is to be joined, and as whom,
    // with what; a host that is being found; and what was chosen.
    std::string told_;
    std::string address_;
    std::string name_;
    std::string password_;
    bool saved_ = false;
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
