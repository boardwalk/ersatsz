// Reads and changes a store as text, such as a saved world and its accounts.
// docs/saved-world.md and docs/accounts.md explain the commands.

#include "account/account.h"
#include "account/password.h"
#include "files/files.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/struct_cbor.h"
#include "record/text.h"
#include "record/value.h"
#include "store/dump.h"
#include "store/store.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <expected>
#include <filesystem>
#include <format>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <print>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

// Returns the exit code, like the other commands.
int print_usage() {
    std::println(stderr,
                 "usage: ersatsz-store dump FOLDER [PREFIX]\n       ersatsz-store load FOLDER "
                 "[FILE]\n       ersatsz-store get FOLDER KEY\n       ersatsz-store put FOLDER KEY "
                 "VALUE\n       ersatsz-store erase FOLDER KEY\n       ersatsz-store account "
                 "FOLDER [NAME]\n       ersatsz-store account FOLDER NAME flag|unflag WORD\n       "
                 "ersatsz-store account FOLDER NAME create|password");
    return 2;
}

// Prints the reason and returns null on failure. That is also if a host has the world open,
// as it would overwrite the changes.
std::unique_ptr<store::Store> open_store_to_write(const std::filesystem::path& folder) {
    auto store = store::Store::open_to_write(folder);
    if (!store) {
        std::println(stderr, "ersatsz-store: could not open the store in {}: {}", folder.string(),
                     store.error().reason);
        return nullptr;
    }
    return std::move(*store);
}

std::unique_ptr<const store::Store> open_store(const std::filesystem::path& folder) {
    auto store = store::Store::open(folder);
    if (!store) {
        std::println(stderr, "ersatsz-store: could not open the store in {}: {}", folder.string(),
                     store.error().reason);
        return nullptr;
    }
    return std::move(*store);
}

// Prints an error if there is no store, which open_store_to_write would create.
bool has_store(const std::filesystem::path& folder) {
    if (std::filesystem::exists(folder / "data.mdb")) {
        return true;
    }
    std::println(stderr, "ersatsz-store: no store in {}", folder.string());
    return false;
}

// Prints an error if no store can have the key.
bool is_valid_key(std::string_view key) {
    if (!key.empty() && key.size() <= store::kMaxKeySize) {
        return true;
    }
    std::println(stderr, "ersatsz-store: invalid key");
    return false;
}

int print_dump(const std::filesystem::path& folder, std::string_view prefix) {
    const std::unique_ptr<const store::Store> store = open_store(folder);
    if (!store) {
        return 1;
    }
    const std::string text = store::make_dump(*store, prefix);
    std::fwrite(text.data(), 1, text.size(), stdout);
    return 0;
}

// Reads standard input if there is no file.
int load(const std::filesystem::path& folder, std::optional<std::string_view> from) {
    std::string text;
    if (from) {
        std::optional<std::string> read = files::read(std::filesystem::path(*from));
        if (!read) {
            std::println(stderr, "ersatsz-store: could not read {}", *from);
            return 1;
        }
        text = std::move(*read);
    } else {
        text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    }
    const std::unique_ptr<store::Store> store = open_store_to_write(folder);
    if (!store) {
        return 1;
    }
    if (const auto loaded = store::load_dump(*store, text); !loaded) {
        std::println(stderr, "ersatsz-store: not a valid dump: {}", loaded.error());
        return 1;
    }
    store->flush();
    return 0;
}

int get(const std::filesystem::path& folder, std::string_view key) {
    const std::unique_ptr<const store::Store> store =
        is_valid_key(key) ? open_store(folder) : nullptr;
    if (!store) {
        return 1;
    }
    const std::optional<std::string> value = store->get(key);
    if (!value) {
        std::println(stderr, "ersatsz-store: no such key");
        return 1;
    }
    std::println("{}", store::format_value(*value));
    return 0;
}

int put(const std::filesystem::path& folder, std::string_view key, std::string_view text) {
    const std::optional<record::Value> value = record::read_text(text);
    if (!value) {
        std::println(stderr, "ersatsz-store: invalid value");
        return 1;
    }
    const std::unique_ptr<store::Store> store =
        is_valid_key(key) && has_store(folder) ? open_store_to_write(folder) : nullptr;
    if (!store) {
        return 1;
    }
    store::Batch batch;
    batch.put(std::string(key), record::write_cbor(*value));
    store->write(std::move(batch));
    store->flush();
    return 0;
}

int erase(const std::filesystem::path& folder, std::string_view key) {
    const std::unique_ptr<store::Store> store =
        is_valid_key(key) && has_store(folder) ? open_store_to_write(folder) : nullptr;
    if (!store) {
        return 1;
    }
    store::Batch batch;
    batch.erase(std::string(key));
    store->write(std::move(batch));
    store->flush();
    return 0;
}

template <typename T> bool read_stored(const store::Store& store, std::string_view key, T& thing) {
    const std::optional<std::string> bytes = store.get(key);
    return bytes && record::decode_cbor(*bytes, thing);
}

// The character's name and number.
std::string get_character_label(const store::Store& store, sim::CharacterId number) {
    const std::optional<std::string> bytes = store.get(std::format("player/{:010}", number));
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    const record::Map* kept = value ? value->get_if<record::Map>() : nullptr;
    const record::Value* name = kept != nullptr ? kept->find("name") : nullptr;
    const std::string* text = name != nullptr ? name->get_if<std::string>() : nullptr;
    const std::string numbered = "(" + std::to_string(number.value) + ")";
    return text != nullptr && !text->empty() ? *text + " " + numbered : numbered;
}

void print_account(const store::Store& store, const account::Account& account) {
    std::string flags;
    for (const std::string& flag : account.flags) {
        flags += " " + flag;
    }
    std::string characters;
    for (const sim::CharacterId number : account.characters) {
        characters += (characters.empty() ? " " : ", ") + get_character_label(store, number);
    }
    std::println("{}: flags:{}; characters:{}", account.name,
                 flags.empty() ? " none" : flags.c_str(),
                 characters.empty() ? " none" : characters.c_str());
}

void print_accounts(const store::Store& store) {
    std::vector<account::Account> all;
    store.scan(account::kAccountPrefix, [&](std::string_view, std::string_view bytes) {
        account::Account each;
        if (record::decode_cbor(bytes, each)) {
            all.push_back(std::move(each));
        }
        return true;
    });
    for (const account::Account& each : all) {
        print_account(store, each);
    }
}

// Reads one line of standard input.
std::optional<std::string> read_password() {
    std::string line;
    return std::getline(std::cin, line) && !line.empty() ? std::optional(line) : std::nullopt;
}

// Prints an error if there is none.
std::optional<account::Account> find_account(const store::Store& store, std::string_view name) {
    const std::optional<std::string> normalized = account::normalize_name(name);
    account::Account account;
    if (!normalized || !store.get(account::make_key(*normalized))) {
        std::println(stderr, "ersatsz-store: no such account");
        return std::nullopt;
    }
    if (!read_stored(store, account::make_key(*normalized), account)) {
        std::println(stderr, "ersatsz-store: the account cannot be read");
        return std::nullopt;
    }
    return account;
}

// Prints an error if the name is invalid or taken. The account has no password yet.
std::optional<account::Account> make_account(const store::Store& store, std::string_view name) {
    const std::optional<std::string> normalized = account::normalize_name(name);
    if (!normalized || store.get(account::make_key(*normalized))) {
        std::println(stderr, "ersatsz-store: {}",
                     normalized ? "there is already such an account" : "this is not a valid name");
        return std::nullopt;
    }
    account::Account account;
    account.name = *normalized;
    return account;
}

// Prints one account, or all if there is no name.
int print_chosen_accounts(const std::filesystem::path& folder,
                          std::optional<std::string_view> name) {
    const std::unique_ptr<const store::Store> store = open_store(folder);
    if (!store) {
        return 1;
    }
    if (!name) {
        print_accounts(*store);
        return 0;
    }
    const std::optional<account::Account> account = find_account(*store, *name);
    if (!account) {
        return 1;
    }
    print_account(*store, *account);
    return 0;
}

// `rest` is the name of the account and the change.
int update_account(const std::filesystem::path& folder, std::span<const std::string_view> rest) {
    const std::unique_ptr<store::Store> store =
        has_store(folder) ? open_store_to_write(folder) : nullptr;
    if (!store) {
        return 1;
    }
    const std::string_view what = rest[1];
    std::optional<account::Account> found =
        what == "create" ? make_account(*store, rest[0]) : find_account(*store, rest[0]);
    if (!found) {
        return 1;
    }
    account::Account& account = *found;
    if ((what == "flag" || what == "unflag") && rest.size() == 3) {
        if (!account::set_flag(account, rest[2], what == "flag")) {
            std::println(stderr, "ersatsz-store: there is no flag {}", rest[2]);
            return 1;
        }
    } else if ((what == "password" || what == "create") && rest.size() == 2) {
        account::Realm realm{};
        account::HostKey secret{};
        if (!read_stored(*store, account::kRealmKey, realm) ||
            !read_stored(*store, account::kHostKeyKey, secret)) {
            std::println(stderr, "ersatsz-store: this is not a world's store");
            return 1;
        }
        const std::optional<std::string> password = read_password();
        if (!password) {
            std::println(stderr, "ersatsz-store: no password was given on standard input");
            return 1;
        }
        const std::optional<account::ProofHash> hash =
            account::hash_new_password(realm, secret, account.name, *password);
        if (!hash) {
            std::println(stderr, "ersatsz-store: {}", account::kWeakPassword);
            return 1;
        }
        account.proof_hash = *hash;
    } else {
        return print_usage();
    }
    store::Batch batch;
    batch.put(account::make_key(account.name), record::encode_cbor(account));
    store->write(std::move(batch));
    store->flush();
    print_account(*store, account);
    return 0;
}

int run(std::span<const std::string_view> arguments) {
    if (arguments.size() < 2) {
        return print_usage();
    }
    const std::string_view command = arguments[0];
    const std::filesystem::path folder(arguments[1]);
    const std::span<const std::string_view> rest = arguments.subspan(2);
    if (command == "dump" && rest.size() <= 1) {
        return print_dump(folder, rest.empty() ? std::string_view() : rest[0]);
    }
    if (command == "load" && rest.size() <= 1) {
        return load(folder, rest.empty() ? std::nullopt : std::optional(rest[0]));
    }
    if (command == "get" && rest.size() == 1) {
        return get(folder, rest[0]);
    }
    if (command == "put" && rest.size() == 2) {
        return put(folder, rest[0], rest[1]);
    }
    if (command == "erase" && rest.size() == 1) {
        return erase(folder, rest[0]);
    }
    if (command == "account" && rest.size() <= 3) {
        return rest.size() > 1 ? update_account(folder, rest)
                               : print_chosen_accounts(
                                     folder, rest.empty() ? std::nullopt : std::optional(rest[0]));
    }
    return print_usage();
}

} // namespace

int main(int argc, char** argv) {
    try {
        std::vector<std::string_view> arguments;
        for (int at = 1; at < argc; ++at) {
            arguments.emplace_back(argv[at]);
        }
        return run(arguments);
    } catch (const std::exception& error) {
        // std::println could throw.
        std::fputs("ersatsz-store: ", stderr);
        std::fputs(error.what(), stderr);
        std::fputc('\n', stderr);
        return 1;
    }
}
