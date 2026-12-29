// Reads and changes a store as text, such as a saved world and its accounts.
// docs/saved-world.md and docs/accounts.md explain the commands.

#include "account/account.h"
#include "files/files.h"
#include "net/noise.h"
#include "record/cbor.h"
#include "record/fields.h"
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
#include <sstream>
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
                 "ersatsz-store account FOLDER NAME password");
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
        is_valid_key(key) ? open_store_to_write(folder) : nullptr;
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
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    return value && record::read_value(*value, thing);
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
    std::println("{}: flags:{}; characters:{}{}", account.name,
                 flags.empty() ? " none" : flags.c_str(),
                 characters.empty() ? " none" : characters.c_str(),
                 account.proof_hash.bytes.empty() ? "; no password" : "");
}

void print_accounts(const store::Store& store) {
    std::vector<account::Account> all;
    store.scan(account::kAccountPrefix, [&](std::string_view, std::string_view bytes) {
        account::Account each;
        const std::optional<record::Value> value = record::read_cbor(bytes);
        if (value && record::read_value(*value, each)) {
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

// A world's host keeps its keys next to the folder of the world.
std::optional<account::HostKey> read_host_key(const std::filesystem::path& folder) {
    std::istringstream in(files::read(folder / ".." / "identity.key").value_or(""));
    std::string kept;
    const std::optional<net::Key> secret =
        std::getline(in, kept) ? net::parse_key(kept) : std::nullopt;
    return secret ? std::optional(net::make_key_pair(*secret).public_key) : std::nullopt;
}

// Prints an error if there is none.
std::optional<account::Account> find_account(const store::Store& store, std::string_view name) {
    const std::optional<std::string> normalized = account::normalize_name(name);
    account::Account account;
    if (!normalized || !read_stored(store, account::make_key(*normalized), account)) {
        std::println(stderr, "ersatsz-store: no such account");
        return std::nullopt;
    }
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
    std::optional<account::Account> found = find_account(*store, rest[0]);
    if (!found) {
        return 1;
    }
    account::Account& account = *found;
    const std::string_view what = rest[1];
    if ((what == "flag" || what == "unflag") && rest.size() == 3) {
        std::erase(account.flags, std::string(rest[2]));
        if (what == "flag") {
            account.flags.emplace_back(rest[2]);
        }
    } else if (what == "password" && rest.size() == 2) {
        record::Bytes kept_realm;
        const std::optional<account::Realm> realm =
            read_stored(*store, account::kRealmKey, kept_realm) ? account::read_realm(kept_realm)
                                                                : std::nullopt;
        const std::optional<account::HostKey> host = read_host_key(folder);
        if (!realm || !host) {
            std::println(stderr, "ersatsz-store: {}",
                         realm ? "could not read identity.key, which must be next to the store's "
                                 "folder, so the password cannot be set"
                               : "the store has no realm, so it is not a world's store");
            return 1;
        }
        const std::optional<std::string> password = read_password();
        if (!password) {
            std::println(stderr, "ersatsz-store: no password was given on standard input");
            return 1;
        }
        const account::ProofHash kept = account::hash_proof(account::make_proof(
            account::make_client_realm(*realm, *host), account.name, *password));
        account.proof_hash.bytes.assign(kept.begin(), kept.end());
    } else {
        return print_usage();
    }
    store::Batch batch;
    batch.put(account::make_key(account.name), record::write_cbor(record::make_value(account)));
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
