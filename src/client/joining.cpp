#include "client/joining.h"

#include "account/password.h"
#include "client/controls.h"
#include "client/seat.h"
#include "logging/logging.h"
#include "net/noise.h"

#include <algorithm>
#include <cctype>
#include <utility>
#include <variant>

namespace client {

namespace {

// Servers do not tell which of the two is wrong.
constexpr const char* kWrongLogin = "That's not the right name or password.";

const logging::Tag kLog("client.joining");

using bindings::Device;
using bindings::get_device;
using bindings::kKeyboard;

// A button that goes back does not claim its device.
bool can_claim_device(const SDL_Event& event) {
    bindings::Player player;
    player.set_layers({&kMenuLayer});
    return ((event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) ||
            event.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) &&
           !std::ranges::contains(player.handle(event), &kGoBack, &bindings::Press::action);
}

std::string_view get_device_name(std::optional<Device> device) {
    if (!device) {
        return {};
    }
    return device == kKeyboard ? "the keyboard" : "a gamepad";
}

std::string_view get_refusal_message(std::string_view reason) {
    if (reason == game::JoinRefused::kPlaying) {
        return "That character is being played.";
    }
    if (reason == game::JoinRefused::kNoName) {
        return "A name is 2 to 16 letters.";
    }
    return reason == game::JoinRefused::kNameTaken ? "That name is taken."
                                                   : "That character can't join now.";
}

} // namespace

Joining::Joining(StageState& state, PlayerSetup players,
                 std::optional<std::filesystem::path> user_folder, ProcessMessages process_messages)
    : state_(state), player_setup_(std::move(players)), user_folder_(std::move(user_folder)),
      process_messages_(std::move(process_messages)) {}

void Joining::start_first_player() {
    if (!run_ticks_until([&] { return accounts_received_; })) {
        logging::log_error(kLog, "the host did not say whether it keeps accounts");
        return;
    }
    if (!accounts_.enabled) {
        ask_to_join(std::nullopt, find_free_seat(), std::nullopt, {});
        static_cast<void>(
            run_ticks_until([&] { return !state_.seats.empty() || pending_joins_.empty(); }));
        if (state_.seats.empty()) {
            logging::log_error(kLog, "the player could not join");
        }
    } else if (player_setup_.first.account) {
        join_as_requested(*player_setup_.first.account);
    } else if (player_setup_.can_ask) {
        static_cast<void>(start_joiner(std::nullopt));
    } else {
        logging::log_error(kLog, "this world has accounts: use --login NAME, and --character NAME "
                                 "to choose a character");
    }
}

bool Joining::can_add_player() const {
    return !state_.replayed && !state_.bot && !joiner_ && !state_.seats.empty() &&
           state_.seats.size() + pending_joins_.size() < render::kMaxPanes;
}

void Joining::add_player() {
    start_joiner(std::nullopt).page = Page::Device;
}

bool Joining::handle_event(const SDL_Event& event, Device device) {
    if (joiner_ && joiner_->device == device) {
        if (event.type == SDL_EVENT_GAMEPAD_REMOVED) {
            cancel_join();
        }
        return true;
    }
    if (joiner_ && joiner_->page == Page::Device && can_claim_device(event) &&
        (state_.seats.size() == 1 || find_seat_with(state_, device) == nullptr)) {
        set_joiner_device(*joiner_, device);
        return true;
    }
    return false;
}

void Joining::handle_request(const interface::Request& request) {
    if (!joiner_) {
        return;
    }
    if (std::holds_alternative<interface::StayOut>(request)) {
        cancel_join();
        return;
    }
    // Ignore requests until the last one is answered.
    if (is_waiting()) {
        return;
    }
    Joiner& joiner = *joiner_;
    if (std::holds_alternative<interface::GoBack>(request)) {
        close_page(joiner);
    } else if (std::holds_alternative<interface::ShowLoginPage>(request)) {
        open_page(joiner, Page::Login);
    } else if (const auto* saved = std::get_if<interface::UseSavedLogin>(&request)) {
        log_in_with_saved(joiner, saved->name);
    } else if (const auto* login = std::get_if<interface::LogIn>(&request)) {
        start_login(joiner, *login);
    } else if (const auto* create = std::get_if<interface::CreateAccount>(&request)) {
        create_account(joiner, create->password);
    } else if (!joiner.account.empty()) {
        handle_account_request(joiner, request);
    }
}

void Joining::handle_message(const session::HostMessage& message) {
    if (const auto* refusal = std::get_if<game::JoinRefused>(&message)) {
        handle_refusal(*refusal);
    } else if (const auto* list = std::get_if<game::CharacterList>(&message)) {
        received_characters_ = list->characters;
        if (joiner_ && joiner_->seat == list->seat) {
            joiner_->characters = list->characters;
            joiner_->awaits_characters = false;
        }
    } else if (const auto* accounts = std::get_if<game::AccountsInfo>(&message)) {
        // Mix in the host's key, so that a login sent to an impostor is useless on
        // the real host.
        accounts_ = *accounts;
        accounts_.realm = account::make_client_realm(
            accounts->realm, state_.connection->get_host_key().value_or(net::Key()));
        accounts_received_ = true;
    } else if (const auto* in = std::get_if<game::LoginAccepted>(&message)) {
        account_flags_[in->seat] = in->flags;
        handle_login_answer(in->seat, nullptr);
    } else if (const auto* denied = std::get_if<game::LoginDenied>(&message)) {
        handle_login_answer(denied->seat, denied);
    }
}

void Joining::fill_facts(interface::Facts& facts) const {
    if (!joiner_) {
        return;
    }
    const Joiner& joiner = *joiner_;
    interface::Joining& joining = facts.joining.emplace();
    joining.device = get_device_name(joiner.device);
    joining.told = joiner.message;
    joining.page = get_page_name(joiner.page);
    joining.busy = is_waiting();
    joining.account = joiner.account;
    joining.name = joiner.name;
    for (const user::SavedLogin& saved : joiner.saved_logins) {
        joining.accounts.push_back(saved.name);
    }
    for (const game::CharacterInfo& character : joiner.characters) {
        joining.characters.push_back({
            .number = character.number.value,
            .name = character.name,
            .done = character.places_finished,
            .played = character.seconds_played,
            .playing = character.in_use,
        });
    }
}

bool Joining::can_interface_take(const SDL_Event& event) const {
    if (!joiner_) {
        return false;
    }
    if (joiner_->page == Page::Device) {
        return !can_claim_device(event);
    }
    if (!joiner_->device) {
        return true;
    }
    // Typing uses the keyboard, whatever they play with.
    const bool typing = joiner_->page == Page::Login || joiner_->page == Page::Create ||
                        joiner_->page == Page::Name;
    const std::optional<Device> from = get_device(event);
    return from == joiner_->device || (typing && from == kKeyboard);
}

void Joining::send_finished_proof() {
    std::erase_if(abandoned_proofs_,
                  [](const work::Task<account::Proof>& each) { return each.is_ready(); });
    if (!joiner_) {
        return;
    }
    Joiner& joiner = *joiner_;
    if (joiner.pending_proof.is_ready()) {
        send_login({
            .seat = joiner.seat,
            .name = joiner.pending_name,
            .proof = joiner.pending_proof.take(),
            .remember = joiner.remember,
        });
    }
}

bool Joining::is_waiting_with(Device device) const {
    return std::ranges::any_of(pending_joins_,
                               [&](const auto& each) { return each.second == device; });
}

// In a replay, everyone who was let in then is let in.
bool Joining::is_expected(session::Seat seat) const {
    return state_.replayed || pending_joins_.contains(seat);
}

std::optional<Device> Joining::finish_joining(session::Seat seat) {
    std::optional<Device> device;
    if (const auto pending = pending_joins_.find(seat); pending != pending_joins_.end()) {
        device = pending->second;
        pending_joins_.erase(pending);
    }
    if (joiner_ && joiner_->seat == seat) {
        joiner_.reset();
    }
    return device;
}

// The host decides. This is for not trying in vain.
bool Joining::can_fly(session::Seat seat) const {
    if (!accounts_.enabled) {
        return true;
    }
    const auto flags = account_flags_.find(seat);
    return flags != account_flags_.end() &&
           std::ranges::find(flags->second, account::kAdmin) != flags->second.end();
}

const char* Joining::get_page_name(Page page) {
    switch (page) {
    case Page::Device:
        return "device";
    case Page::Accounts:
        return "accounts";
    case Page::Login:
        return "login";
    case Page::Create:
        return "create";
    case Page::Characters:
        return "characters";
    case Page::Name:
        break;
    }
    return "name";
}

Joining::Page Joining::get_first_page(const Joiner& joiner) {
    return joiner.saved_logins.empty() ? Page::Login : Page::Accounts;
}

void Joining::open_page(Joiner& joiner, Page page) {
    joiner.previous_pages.push_back(joiner.page);
    joiner.page = page;
    joiner.message.clear();
}

// Runs ticks until `done` returns true, or gives up after ten seconds.
// Returns whether it did.
template <typename Done> bool Joining::run_ticks_until(Done done) {
    constexpr double kMaxSeconds = 10.0;
    const std::uint64_t most = state_.connection->get_tick_rate().convert_to_ticks(kMaxSeconds);
    process_messages_(false);
    for (std::uint64_t tick = 0; tick < most && !done(); ++tick) {
        state_.connection->run_tick({}, {});
        state_.connection->wait_for_tick();
        process_messages_(false);
    }
    return done();
}

session::Seat Joining::find_free_seat() const {
    session::Seat seat{1};
    while (std::ranges::any_of(state_.seats,
                               [&](const auto& each) { return each->get_seat() == seat; }) ||
           pending_joins_.contains(seat) || (joiner_ && joiner_->seat == seat)) {
        seat.value += 1;
    }
    return seat;
}

// Returns whether the host accepted the login.
bool Joining::log_in_and_wait(session::Seat seat, const std::string& name,
                              const account::Proof& proof, bool create) {
    login_answer_.reset();
    send_login({.seat = seat, .name = name, .proof = proof, .create = create});
    static_cast<void>(run_ticks_until([&] { return login_answer_.has_value(); }));
    login_attempt_.reset();
    return login_answer_.value_or(false);
}

// Tries the saved login, then the password given at startup.
Joining::LoginResult Joining::log_in_first_player(session::Seat seat, const std::string& name) {
    LoginResult known;
    const std::vector<user::SavedLogin> saved = user::load_logins(user_folder_, accounts_.realm);
    const auto kept = std::ranges::find(saved, name, &user::SavedLogin::name);
    if (kept != saved.end()) {
        known = {.succeeded = log_in_and_wait(seat, name, kept->proof, false), .attempted = true};
        // The host may refuse to look at a correct one for a while.
        if (!known.succeeded && !told_to_wait_) {
            user::remove_login(user_folder_, accounts_.realm, name);
        }
    }
    const std::optional<std::string> password = !known.succeeded && player_setup_.first.password
                                                    ? player_setup_.first.password()
                                                    : std::nullopt;
    if (password) {
        const account::Proof proof = account::make_proof(accounts_.realm, name, *password);
        // Here, starting with a new name is enough to ask for the account.
        const bool is_strong = account::is_strong_password(*password, name);
        known = {.succeeded = log_in_and_wait(seat, name, proof, is_strong), .attempted = true};
    }
    return known;
}

// Falls back to asking the player if the login fails.
void Joining::join_as_requested(const std::string& login) {
    const std::optional<std::string> name = account::normalize_name(login);
    if (!name) {
        logging::log_error(kLog,
                           "{} is not a valid account name: use 3 to 24 letters, digits, hyphens "
                           "or underscores",
                           login);
        return;
    }
    const session::Seat seat = find_free_seat();
    const LoginResult known = log_in_first_player(seat, *name);
    if (known.succeeded) {
        join_first_player(seat, *name);
    } else if (player_setup_.can_ask) {
        Joiner& joiner = start_joiner(std::nullopt);
        if (joiner.page != Page::Login) {
            open_page(joiner, Page::Login);
        }
        joiner.name = *name;
        joiner.message = known.attempted ? kWrongLogin : "";
    } else {
        const char* reason = "wrong name or password";
        if (!known.attempted) {
            reason = "this world has accounts: give the password as a line on standard input";
        } else if (told_unknown_) {
            reason = "there is no such account, and the password is too easy to guess to make it";
        }
        logging::log_error(kLog, "{}", reason);
    }
}

// Joins as the requested character, else the account's first, else a new
// one.
void Joining::join_first_player(session::Seat seat, const std::string& account_name) {
    const std::optional<std::string>& wanted_name = player_setup_.first.character;
    state_.connection->ask(game::ListCharacters{.seat = seat});
    static_cast<void>(run_ticks_until([&] { return received_characters_.has_value(); }));
    const std::vector<game::CharacterInfo> characters =
        std::exchange(received_characters_, {}).value_or({});
    auto chosen = characters.begin();
    if (wanted_name) {
        chosen = std::ranges::find_if(characters, [&](const game::CharacterInfo& each) {
            return account::is_same_name(each.name, *wanted_name);
        });
    }
    std::string name = wanted_name.value_or(account_name);
    if (!wanted_name && !name.empty()) {
        name.front() = static_cast<char>(std::toupper(name.front()));
    }
    if (chosen != characters.end()) {
        ask_to_join(std::nullopt, seat, chosen->number, {});
    } else {
        ask_to_join(std::nullopt, seat, std::nullopt, name);
    }
    static_cast<void>(
        run_ticks_until([&] { return !state_.seats.empty() || pending_joins_.empty(); }));
    if (state_.seats.empty()) {
        logging::log_error(kLog, "the player could not join as {}: {}", name, refusal_message_);
    }
}

Joining::Joiner& Joining::start_joiner(std::optional<Device> device) {
    Joiner& joiner = joiner_.emplace();
    joiner.device = device;
    joiner.seat = find_free_seat();
    joiner.saved_logins = user::load_logins(user_folder_, accounts_.realm);
    joiner.page = get_first_page(joiner);
    return joiner;
}

// With no accounts they join at once, otherwise they log in.
void Joining::set_joiner_device(Joiner& joiner, Device device) {
    if (state_.seats.size() == 1) {
        state_.seats.front()->release_device(device);
    }
    if (accounts_.enabled) {
        joiner.device = device;
        open_page(joiner, get_first_page(joiner));
        return;
    }
    const session::Seat seat = joiner.seat;
    joiner_.reset();
    ask_to_join(device, seat, std::nullopt, {});
}

bool Joining::is_waiting() const {
    return joiner_ && (joiner_->pending_proof.is_started() || joiner_->awaits_characters ||
                       (login_attempt_ && login_attempt_->seat == joiner_->seat) ||
                       pending_joins_.contains(joiner_->seat));
}

// Can be called while a request is in progress. The host then forgets the
// login and frees the seat.
void Joining::cancel_join() {
    if (!joiner_) {
        return;
    }
    if (joiner_->page == Page::Device) {
        // The host does not know about them yet.
        joiner_.reset();
        return;
    }
    if (joiner_->pending_proof.is_started()) {
        abandoned_proofs_.push_back(std::move(joiner_->pending_proof));
    }
    pending_joins_.erase(joiner_->seat);
    if (login_attempt_ && login_attempt_->seat == joiner_->seat) {
        login_attempt_.reset();
    }
    state_.connection->ask(game::Leave{.seat = joiner_->seat});
    joiner_.reset();
    finished_ = state_.seats.empty() && pending_joins_.empty();
}

// Closes the window from the first page. Going back from the characters
// logs out.
void Joining::close_page(Joiner& joiner) {
    if (joiner.previous_pages.empty()) {
        cancel_join();
        return;
    }
    joiner.message.clear();
    joiner.page = joiner.previous_pages.back();
    joiner.previous_pages.pop_back();
    if (joiner.page == Page::Device) {
        joiner.device.reset();
    }
    if (joiner.page != Page::Characters && !joiner.account.empty()) {
        joiner.account.clear();
        state_.connection->ask(game::Leave{.seat = joiner.seat});
    }
}

void Joining::handle_account_request(Joiner& joiner, const interface::Request& request) {
    if (const auto* existing = std::get_if<interface::Join>(&request)) {
        ask_to_join(joiner.device, joiner.seat, sim::CharacterId{existing->character}, {});
    } else if (std::holds_alternative<interface::ShowNamePage>(request)) {
        open_page(joiner, Page::Name);
    } else if (const auto* created = std::get_if<interface::JoinNew>(&request)) {
        ask_to_join(joiner.device, joiner.seat, std::nullopt, created->name);
    }
}

// Joins as an existing character, or a new one called `name`.
void Joining::ask_to_join(std::optional<Device> device, session::Seat seat,
                          std::optional<sim::CharacterId> character, std::string name) {
    pending_joins_[seat] = device;
    state_.connection->ask(
        game::Join{.seat = seat, .character = character, .name = std::move(name)});
    process_messages_(true);
}

void Joining::ask_for_characters(Joiner& joiner) const {
    joiner.awaits_characters = true;
    state_.connection->ask(game::ListCharacters{.seat = joiner.seat});
}

void Joining::handle_refusal(const game::JoinRefused& refusal) {
    if (pending_joins_.erase(refusal.seat) == 0) {
        return;
    }
    refusal_message_ = get_refusal_message(refusal.reason);
    if (joiner_ && joiner_->seat == refusal.seat) {
        joiner_->message = refusal_message_;
        if (joiner_->page == Page::Characters) {
            ask_for_characters(*joiner_);
        }
    }
}

void Joining::log_in_with_saved(const Joiner& joiner, std::string_view name) {
    const auto saved_login = std::ranges::find(joiner.saved_logins, name, &user::SavedLogin::name);
    if (saved_login != joiner.saved_logins.end()) {
        send_login({
            .seat = joiner.seat,
            .name = saved_login->name,
            .proof = saved_login->proof,
            .was_saved = true,
        });
    }
}

// Making the proof is slow, so it runs on another thread. The password
// itself is never sent.
void Joining::start_login(Joiner& joiner, const interface::LogIn& login) const {
    joiner.name = login.name;
    const std::optional<std::string> name = account::normalize_name(login.name);
    if (!name) {
        joiner.message = "A name is 3 to 24 letters, digits, hyphens or underscores.";
    } else if (login.password.empty()) {
        joiner.message = "Type a password.";
    } else {
        joiner.message.clear();
        joiner.remember = login.remember;
        joiner.pending_name = *name;
        joiner.pending_password = login.password;
        joiner.pending_proof =
            work::start_task([realm = accounts_.realm, name = *name, password = login.password] {
                return account::make_proof(realm, name, password);
            });
    }
}

void Joining::create_account(Joiner& joiner, const std::string& password) {
    if (joiner.page != Page::Create) {
        return;
    }
    if (password != joiner.pending_password) {
        joiner.message = "That's not the same password.";
    } else {
        joiner.message.clear();
        send_login({
            .seat = joiner.seat,
            .name = joiner.pending_name,
            .proof = joiner.proof,
            .remember = joiner.remember,
            .create = true,
        });
    }
}

void Joining::send_login(const LoginAttempt& attempt) {
    login_attempt_ = attempt;
    state_.connection->ask(game::Login{
        .seat = attempt.seat,
        .name = attempt.name,
        .proof = attempt.proof,
        .create = attempt.create,
    });
    process_messages_(true);
}

void Joining::handle_login_answer(session::Seat seat, const game::LoginDenied* denied) {
    const bool accepted = denied == nullptr;
    const bool wait = denied != nullptr && denied->wait;
    if (!login_attempt_ || login_attempt_->seat != seat) {
        return;
    }
    const LoginAttempt attempt = *login_attempt_;
    login_attempt_.reset();
    login_answer_ = accepted;
    told_to_wait_ = wait;
    told_unknown_ = denied != nullptr && denied->is_unknown;
    if (!joiner_ || joiner_->seat != seat) {
        return;
    }
    Joiner& joiner = *joiner_;
    if (accepted) {
        if (attempt.remember) {
            user::save_login(user_folder_, accounts_.realm, attempt.name, attempt.proof);
        }
        joiner.account = attempt.name;
        joiner.pending_password.clear();
        if (joiner.page == Page::Create) {
            // Going back from the characters leads to the login.
            joiner.page = Page::Login;
            joiner.previous_pages.pop_back();
        }
        if (joiner.page != Page::Characters) {
            open_page(joiner, Page::Characters);
        }
        joiner.message.clear();
        joiner.characters.clear();
        ask_for_characters(joiner);
        return;
    }
    if (told_unknown_ && !attempt.was_saved) {
        if (!account::is_strong_password(joiner.pending_password, attempt.name)) {
            joiner.message =
                "No account called " + attempt.name + ". A new one needs a stronger password.";
            return;
        }
        joiner.proof = attempt.proof;
        joiner.name = attempt.name;
        open_page(joiner, Page::Create);
        return;
    }
    if (attempt.was_saved && !wait) {
        // The password has changed.
        user::remove_login(user_folder_, accounts_.realm, attempt.name);
        std::erase_if(joiner.saved_logins,
                      [&](const user::SavedLogin& each) { return each.name == attempt.name; });
    }
    if (joiner.saved_logins.empty()) {
        // The accounts page would be empty.
        std::erase(joiner.previous_pages, Page::Accounts);
        joiner.page = Page::Login;
    } else if (joiner.page != Page::Login) {
        open_page(joiner, Page::Login);
    }
    joiner.account.clear();
    joiner.name = attempt.name;
    if (wait) {
        joiner.message = "Too many wrong tries. Try again in a minute.";
        return;
    }
    joiner.message = attempt.was_saved ? "The saved password is no longer right. Type the new one."
                                       : kWrongLogin;
}

} // namespace client
