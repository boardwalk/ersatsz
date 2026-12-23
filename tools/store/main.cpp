// Looks into a store and changes it, as text: the world and the players a
// host keeps, or any other.
//
//   ersatsz-store dump FOLDER [PREFIX]   every key that begins with PREFIX,
//                                        or every key, with its value
//   ersatsz-store load FOLDER [FILE]     gives the store every key and value
//                                        of a dump, read from FILE or from
//                                        what the program is given to read;
//                                        the store is made if there is none
//   ersatsz-store get FOLDER KEY         the value of a key
//   ersatsz-store put FOLDER KEY VALUE   gives a key a value, written as text
//   ersatsz-store erase FOLDER KEY       takes a key out
//
// And for the accounts a host keeps with its world (account/account.h):
//
//   ersatsz-store account FOLDER                  every account: its name,
//                                                 what it is let do, and
//                                                 its characters, by name
//                                                 and number
//   ersatsz-store account FOLDER NAME             one account, the same
//   ersatsz-store account FOLDER NAME flag WORD   lets the account do
//                                                 something others may not:
//                                                 admin is everything
//   ersatsz-store account FOLDER NAME unflag WORD no longer
//   ersatsz-store account FOLDER NAME password    gives the account another
//                                                 password: a line read
//                                                 from what the program is
//                                                 given to read
//
// A password is worked with the key the host shows, which is of the keys
// the host keeps beside the world's folder (identity.key): they are read
// from there.
//
// What is changed of an account while a host has the world open, the host
// may write over when the account next has a new character.
//
// FOLDER is the folder the store is in: where a host keeps a world, the
// folder called world in the folder it keeps things in. Values are shown
// and written as record/text.h has them, and a dump as store/dump.h has it.
// A store may be looked into while a game has it open; what is changed in
// it then, the game does not see, and may write over.

#include "account/account.h"
#include "files/files.h"
#include "net/noise.h"
#include "record/cbor.h"
#include "record/fields.h"
#include "record/text.h"
#include "record/value.h"
#include "store/dump.h"
#include "store/store.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <format>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

int usage() {
    std::fprintf(stderr, "usage: ersatsz-store dump FOLDER [PREFIX]\n"
                         "       ersatsz-store load FOLDER [FILE]\n"
                         "       ersatsz-store get FOLDER KEY\n"
                         "       ersatsz-store put FOLDER KEY VALUE\n"
                         "       ersatsz-store erase FOLDER KEY\n"
                         "       ersatsz-store account FOLDER [NAME]\n"
                         "       ersatsz-store account FOLDER NAME flag|unflag WORD\n"
                         "       ersatsz-store account FOLDER NAME password\n");
    return 2;
}

// The store in a folder: one that is there already, unless it may be made.
std::unique_ptr<store::Store> opened(const std::filesystem::path& folder, bool make) {
    if (!make && !std::filesystem::exists(folder / "data.mdb")) {
        std::fprintf(stderr, "ersatsz-store: there is no store in %s\n", folder.string().c_str());
        return nullptr;
    }
    std::string why;
    std::unique_ptr<store::Store> store = store::Store::open(folder, &why);
    if (!store) {
        std::fprintf(stderr, "ersatsz-store: the store in %s cannot be opened: %s\n",
                     folder.string().c_str(), why.c_str());
    }
    return store;
}

int written(store::Store& store) {
    return store.flush() ? 0 : 1;
}

int dump(const std::filesystem::path& folder, std::string_view prefix) {
    const std::unique_ptr<store::Store> store = opened(folder, false);
    if (!store) {
        return 1;
    }
    const std::string text = store::make_dump(*store, prefix);
    std::fwrite(text.data(), 1, text.size(), stdout);
    return 0;
}

// From a file, or with none named from what the program is given to read.
int load(const std::filesystem::path& folder, std::optional<std::string_view> from) {
    std::string text;
    if (from) {
        std::optional<std::string> read = files::read(std::filesystem::path(*from));
        if (!read) {
            std::fprintf(stderr, "ersatsz-store: %s cannot be read\n", std::string(*from).c_str());
            return 1;
        }
        text = std::move(*read);
    } else {
        text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    }
    const std::unique_ptr<store::Store> store = opened(folder, true);
    if (!store) {
        return 1;
    }
    std::string why;
    if (!store::load_dump(*store, text, &why)) {
        std::fprintf(stderr, "ersatsz-store: that is not a dump: %s\n", why.c_str());
        return 1;
    }
    return written(*store);
}

int get(const std::filesystem::path& folder, std::string_view key) {
    const std::unique_ptr<store::Store> store = opened(folder, false);
    if (!store) {
        return 1;
    }
    const std::optional<std::string> value = store->get(key);
    if (!value) {
        std::fprintf(stderr, "ersatsz-store: there is no such key\n");
        return 1;
    }
    std::printf("%s\n", store::format_value(*value).c_str());
    return 0;
}

int put(const std::filesystem::path& folder, std::string_view key, std::string_view text) {
    const std::optional<record::Value> value = record::read_text(text);
    if (!value || key.empty() || key.size() > store::kMaxKeySize) {
        std::fprintf(stderr, "ersatsz-store: that is not a key and a value\n");
        return 1;
    }
    const std::unique_ptr<store::Store> store = opened(folder, true);
    if (!store) {
        return 1;
    }
    store::Batch batch;
    batch.put(std::string(key), record::write_cbor(*value));
    store->write(std::move(batch));
    return written(*store);
}

int erase(const std::filesystem::path& folder, std::string_view key) {
    const std::unique_ptr<store::Store> store = opened(folder, false);
    if (!store) {
        return 1;
    }
    store::Batch batch;
    batch.erase(std::string(key));
    store->write(std::move(batch));
    return written(*store);
}

template <typename T> bool read_kept(store::Store& store, std::string_view key, T& thing) {
    const std::optional<std::string> bytes = store.get(key);
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    return value && record::read_value(*value, thing);
}

// What the character kept under a number is called, with the number.
std::string called(store::Store& store, std::uint64_t number) {
    const std::optional<std::string> bytes = store.get(std::format("player/{:010}", number));
    const std::optional<record::Value> value = bytes ? record::read_cbor(*bytes) : std::nullopt;
    const record::Map* kept = value ? value->get_if<record::Map>() : nullptr;
    const record::Value* name = kept != nullptr ? kept->find("name") : nullptr;
    const std::string* text = name != nullptr ? name->get_if<std::string>() : nullptr;
    const std::string numbered = "(" + std::to_string(number) + ")";
    return text != nullptr && !text->empty() ? *text + " " + numbered : numbered;
}

void show(store::Store& store, const account::Account& account) {
    std::string flags;
    for (const std::string& flag : account.flags) {
        flags += " " + flag;
    }
    std::string characters;
    for (const std::uint64_t number : account.characters) {
        characters += (characters.empty() ? " " : ", ") + called(store, number);
    }
    std::printf("%s: let do:%s; characters:%s%s\n", account.name.c_str(),
                flags.empty() ? " nothing more" : flags.c_str(),
                characters.empty() ? " none" : characters.c_str(),
                account.proof_hash.bytes.empty() ? "; no password" : "");
}

// Shows every account a store keeps.
void show_all(store::Store& store) {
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
        show(store, each);
    }
}

// The password to give an account: a line of what the program is given to
// read.
std::optional<std::string> new_password() {
    std::string line;
    return std::getline(std::cin, line) && !line.empty() ? std::optional(line) : std::nullopt;
}

// The key that the host that keeps a world shows: of the keys kept beside
// the world's folder.
std::optional<account::HostKey> host_key(const std::filesystem::path& folder) {
    std::istringstream in(files::read(folder / ".." / "identity.key").value_or(""));
    std::string kept;
    const std::optional<net::Key> secret =
        std::getline(in, kept) ? net::parse_key(kept) : std::nullopt;
    return secret ? std::optional(net::make_key_pair(*secret).public_key) : std::nullopt;
}

int accounts(const std::filesystem::path& folder, std::span<const std::string_view> rest) {
    const std::unique_ptr<store::Store> store = opened(folder, false);
    if (!store) {
        return 1;
    }
    if (rest.empty()) {
        show_all(*store);
        return 0;
    }
    const std::optional<std::string> name = account::normalize_name(rest[0]);
    account::Account account;
    if (!name || !read_kept(*store, account::make_key(*name), account)) {
        std::fprintf(stderr, "ersatsz-store: there is no such account\n");
        return 1;
    }
    if (rest.size() == 1) {
        show(*store, account);
        return 0;
    }
    const std::string_view what = rest[1];
    if ((what == "flag" || what == "unflag") && rest.size() == 3) {
        std::erase(account.flags, std::string(rest[2]));
        if (what == "flag") {
            account.flags.emplace_back(rest[2]);
        }
    } else if (what == "password" && rest.size() == 2) {
        record::Bytes kept_realm;
        const std::optional<account::Realm> realm =
            read_kept(*store, account::kRealmKey, kept_realm) ? account::read_realm(kept_realm)
                                                              : std::nullopt;
        const std::optional<account::HostKey> host = host_key(folder);
        if (!realm || !host) {
            std::fprintf(stderr, "ersatsz-store: %s\n",
                         realm ? "the host's keys are not beside the store, in identity.key: a "
                                 "password cannot be worked for it"
                               : "the store has no realm: it is not a world's");
            return 1;
        }
        const std::optional<std::string> password = new_password();
        if (!password) {
            std::fprintf(stderr, "ersatsz-store: there is no password to give it\n");
            return 1;
        }
        const account::ProofHash kept = account::hash_proof(account::make_proof(
            account::make_client_realm(*realm, *host), account.name, *password));
        account.proof_hash.bytes.assign(kept.begin(), kept.end());
    } else {
        return usage();
    }
    store::Batch batch;
    batch.put(account::make_key(account.name), record::write_cbor(record::make_value(account)));
    store->write(std::move(batch));
    show(*store, account);
    return written(*store);
}

int run(std::span<const std::string_view> arguments) {
    if (arguments.size() < 2) {
        return usage();
    }
    const std::string_view command = arguments[0];
    const std::filesystem::path folder(arguments[1]);
    const std::span<const std::string_view> rest = arguments.subspan(2);
    if (command == "dump" && rest.size() <= 1) {
        return dump(folder, rest.empty() ? std::string_view() : rest[0]);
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
        return accounts(folder, rest);
    }
    return usage();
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
        std::fprintf(stderr, "ersatsz-store: %s\n", error.what());
        return 1;
    }
}
