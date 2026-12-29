#pragma once

#include "account/account.h"
#include "bindings/bindings.h"
#include "client/stage.h"
#include "client/stage_state.h"
#include "game/messages.h"
#include "interface/facts.h"
#include "interface/requests.h"
#include "user/logins.h"
#include "work/work.h"

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace client {

// Logs players in and asks the host to let them join. Runs the join window,
// where one player at a time chooses a device, an account and a character.
class Joining {
public:
    // Handles everything the host has sent. `fade` fades in new places.
    using ProcessMessages = std::function<void(bool fade)>;

    Joining(StageState& state, PlayerSetup players,
            std::optional<std::filesystem::path> user_folder, ProcessMessages process_messages);

    // Lets the first player in, logs them in as requested at startup, or asks
    // who they are.
    void start_first_player();

    [[nodiscard]] bool is_window_open() const {
        return joiner_.has_value();
    }
    // Also true while the host has not answered yet.
    [[nodiscard]] bool is_anyone_joining() const {
        return is_window_open() || !pending_joins_.empty();
    }
    // Set if the first player cancels.
    [[nodiscard]] bool is_finished() const {
        return finished_;
    }
    [[nodiscard]] bool can_add_player() const;
    void add_player();

    // Returns whether the event was for the player in the window.
    bool handle_event(const SDL_Event& event, bindings::Device device);
    void handle_request(const interface::Request& request);
    void handle_message(const session::HostMessage& message);
    void fill_facts(interface::Facts& facts) const;
    // Only while the window is open.
    [[nodiscard]] bool can_interface_take(const SDL_Event& event) const;

    // Call every tick. Proofs are made on another thread.
    void send_finished_proof();

    // True while the host has not answered for a player with this device.
    [[nodiscard]] bool is_waiting_with(bindings::Device device) const;
    [[nodiscard]] bool is_expected(session::Seat seat) const;
    // Call when the host has let the player in. Returns their device.
    std::optional<bindings::Device> finish_joining(session::Seat seat);
    [[nodiscard]] bool can_fly(session::Seat seat) const;

private:
    // The pages of the join window (interface::Joining).
    enum class Page : std::uint8_t { Device, Accounts, Login, Create, Characters, Name };

    // A player who is logging in or choosing a character.
    struct Joiner {
        std::optional<bindings::Device> device;
        session::Seat seat;
        Page page = Page::Accounts;
        std::vector<Page> previous_pages;
        std::string message;
        std::string account;
        std::string name;
        work::Task<account::Proof> pending_proof;
        std::string pending_name;
        std::string pending_password;
        // From a login with an unknown name, for the page that creates it.
        account::Proof proof{};
        bool remember = false;
        std::vector<user::SavedLogin> saved_logins;
        std::vector<game::CharacterInfo> characters;
        bool awaits_characters = false;
    };

    struct LoginResult {
        bool succeeded = false;
        bool attempted = false;
    };

    // A login sent to the host and not answered yet.
    struct LoginAttempt {
        session::Seat seat;
        std::string name;
        account::Proof proof{};
        bool was_saved = false;
        bool remember = false;
        bool create = false;
    };

    [[nodiscard]] static const char* get_page_name(Page page);
    [[nodiscard]] static Page get_first_page(const Joiner& joiner);
    static void open_page(Joiner& joiner, Page page);

    template <typename Done> bool run_ticks_until(Done done);
    [[nodiscard]] session::Seat find_free_seat() const;
    [[nodiscard]] bool log_in_and_wait(session::Seat seat, const std::string& name,
                                       const account::Proof& proof, bool create);
    [[nodiscard]] LoginResult log_in_first_player(session::Seat seat, const std::string& name);
    void join_as_requested(const std::string& login);
    void join_first_player(session::Seat seat, const std::string& account_name);

    Joiner& start_joiner(std::optional<bindings::Device> device);
    void set_joiner_device(Joiner& joiner, bindings::Device device);
    [[nodiscard]] bool is_waiting() const;
    void cancel_join();
    void close_page(Joiner& joiner);
    void handle_account_request(Joiner& joiner, const interface::Request& request);
    void ask_to_join(std::optional<bindings::Device> device, session::Seat seat,
                     std::optional<sim::CharacterId> character, std::string name);
    void ask_for_characters(Joiner& joiner) const;
    void handle_refusal(const game::JoinRefused& refusal);

    void log_in_with_saved(const Joiner& joiner, std::string_view name);
    void start_login(Joiner& joiner, const interface::LogIn& login) const;
    void create_account(Joiner& joiner, const std::string& password);
    void send_login(const LoginAttempt& attempt);
    // `denied` is null if the host accepted it.
    void handle_login_answer(session::Seat seat, const game::LoginDenied* denied);

    StageState& state_;
    PlayerSetup player_setup_;
    std::optional<std::filesystem::path> user_folder_;
    ProcessMessages process_messages_;
    // The realm is mixed with the host's key (account::make_client_realm).
    game::AccountsInfo accounts_;
    bool accounts_received_ = false;
    std::map<session::Seat, std::vector<std::string>> account_flags_;
    std::optional<Joiner> joiner_;
    // Work that was cancelled but has not finished.
    std::vector<work::Task<account::Proof>> abandoned_proofs_;
    // The latest answers from the host.
    std::optional<LoginAttempt> login_attempt_;
    std::optional<bool> login_answer_;
    // The host limits how often it checks passwords.
    bool told_to_wait_ = false;
    bool told_unknown_ = false;
    std::optional<std::vector<game::CharacterInfo>> received_characters_;
    std::string refusal_message_;
    bool finished_ = false;
    // Players waiting for the host to let them in, and their devices.
    std::map<session::Seat, std::optional<bindings::Device>> pending_joins_;
};

} // namespace client
