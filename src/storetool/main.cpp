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
// FOLDER is the folder the store is in: where a host keeps a world, the
// folder called world in the folder it keeps things in. Values are shown
// and written as record/text.h has them, and a dump as store/dump.h has it.
// A store may be looked into while a game has it open; what is changed in
// it then, the game does not see, and may write over.

#include "record/cbor.h"
#include "record/text.h"
#include "record/value.h"
#include "store/dump.h"
#include "store/store.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <memory>
#include <optional>
#include <span>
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
                         "       ersatsz-store erase FOLDER KEY\n");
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
    const std::string text = store::dump(*store, prefix);
    std::fwrite(text.data(), 1, text.size(), stdout);
    return 0;
}

// From a file, or with none named from what the program is given to read.
int load(const std::filesystem::path& folder, std::optional<std::string_view> from) {
    std::string text;
    if (from) {
        std::ifstream file(std::filesystem::path(*from), std::ios::binary);
        if (!file) {
            std::fprintf(stderr, "ersatsz-store: %s cannot be read\n", std::string(*from).c_str());
            return 1;
        }
        text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
    } else {
        text.assign(std::istreambuf_iterator<char>(std::cin), std::istreambuf_iterator<char>());
    }
    const std::unique_ptr<store::Store> store = opened(folder, true);
    if (!store) {
        return 1;
    }
    std::string why;
    if (!store::load(*store, text, &why)) {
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
    std::printf("%s\n", store::shown(*value).c_str());
    return 0;
}

int put(const std::filesystem::path& folder, std::string_view key, std::string_view text) {
    const std::optional<record::Value> value = record::value_of_text(text);
    if (!value || key.empty() || key.size() > store::kLongestKey) {
        std::fprintf(stderr, "ersatsz-store: that is not a key and a value\n");
        return 1;
    }
    const std::unique_ptr<store::Store> store = opened(folder, true);
    if (!store) {
        return 1;
    }
    store::Batch batch;
    batch.put(std::string(key), record::cbor_of(*value));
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
