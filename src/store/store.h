#pragma once

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The store: keys and their values, kept on disk in the order of the keys.
//
// It is what the world and the players are kept in, by a host. What is in
// play is in memory; the store is written behind it, so nothing that ticks
// waits for the disk. A batch given to be written is taken at once and
// written by a thread of the store's own, whole or not at all, and batches
// are written in the order they were given. If the program or the machine
// stops, the batches that had been written are there and whole, and those
// that had not are not: what was newest may be lost, and nothing that is
// kept is left half written.
//
// The keys and values are bytes, and what they mean is for whoever keeps
// them: see record/record.h for how records are written. A key is from one
// to 500 bytes.
namespace store {

// The longest a key may be.
constexpr std::size_t kLongestKey = 500;

// What is to be written together: keys put with their values and keys
// taken out, in the order asked.
class Batch {
public:
    void put(std::string key, std::string value);
    void erase(std::string key);
    [[nodiscard]] bool empty() const {
        return changes_.empty();
    }

    struct Change {
        std::string key;
        // Nothing for a key that is taken out.
        std::optional<std::string> value;
    };
    [[nodiscard]] const std::vector<Change>& changes() const {
        return changes_;
    }

private:
    std::vector<Change> changes_;
};

class Store {
public:
    // Opens the store kept in a folder, making the folder and the store if
    // there is none. Nothing, and `why` says why if it is given, if it
    // cannot be opened.
    [[nodiscard]] static std::unique_ptr<Store> open(const std::filesystem::path& folder,
                                                     std::string* why = nullptr);
    // Everything given to be written is written before the store goes.
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    Store(Store&&) = delete;
    Store& operator=(Store&&) = delete;

    // Gives a batch to be written, and does not wait for it.
    void write(Batch batch);

    // Waits until everything given to be written has been. False if any of
    // it since the last time could not be written, which is also said on
    // the error stream as it happens.
    bool flush();

    // Whether anything given to be written could not be, since this was
    // last asked. Does not wait: what is still to be written may yet fail.
    [[nodiscard]] bool lost();

    // The value of a key, if it has one. Reading waits for everything given
    // to be written, and so sees it.
    [[nodiscard]] std::optional<std::string> get(std::string_view key);

    // Every key that begins with `prefix`, in order, with its value, until
    // `each` gives false. The key and the value are only for the call.
    void scan(std::string_view prefix,
              const std::function<bool(std::string_view key, std::string_view value)>& each);

private:
    class State;
    explicit Store(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace store
