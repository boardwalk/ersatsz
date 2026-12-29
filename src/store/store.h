#pragma once

#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Keys and values on disk, sorted by key. A failed read or write is logged and ends the
// program. docs/saved-world.md has what is guaranteed when it stops.
namespace store {

// In bytes. Keys cannot be empty.
constexpr std::size_t kMaxKeySize = 500;

class Batch {
public:
    void put(std::string key, std::string value);
    void erase(std::string key);
    [[nodiscard]] bool is_empty() const {
        return changes_.empty();
    }

    struct Change {
        std::string key;
        // Empty if the key is erased.
        std::optional<std::string> value;
    };
    [[nodiscard]] std::vector<Change> take_changes() {
        return std::move(changes_);
    }

private:
    std::vector<Change> changes_;
};

struct OpenError {
    // Another program can change it at the moment, such as a server that runs its world.
    bool is_in_use = false;
    std::string reason;
};

class Store {
public:
    // For reading only, also while another program has it open. Creates nothing.
    [[nodiscard]] static std::expected<std::unique_ptr<const Store>, OpenError>
    open(const std::filesystem::path& folder);

    // Creates the store if there is none. Nobody else can open it like this until it is
    // closed, because its user may keep a copy in memory and write that later.
    [[nodiscard]] static std::expected<std::unique_ptr<Store>, OpenError>
    open_to_write(const std::filesystem::path& folder);
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    Store(Store&&) = delete;
    Store& operator=(Store&&) = delete;

    // Returns at once. Another thread writes the batch.
    void write(Batch batch);

    // Waits until everything is written.
    void flush();

    // This and scan() see every batch, also those that are not on the disk yet.
    [[nodiscard]] std::optional<std::string> get(std::string_view key) const;

    // Goes through the keys that start with `prefix`, in order, until `each`
    // returns false.
    void scan(std::string_view prefix,
              const std::function<bool(std::string_view key, std::string_view value)>& each) const;

private:
    class State;
    explicit Store(std::unique_ptr<State> state);
    std::unique_ptr<State> state_;
};

} // namespace store
