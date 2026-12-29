
#include "store/store.h"

#include "files/files.h"
#include "logging/logging.h"

#include <lmdb.h>

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <system_error>
#include <thread>
#include <utility>

namespace store {

namespace {

const logging::Tag kLog("store");

// Whoever can write to the store holds a lock on this file.
constexpr const char* kLockFile = "open.lock";

// This only reserves addresses. The file grows as needed.
constexpr mdb_size_t kMaxBytes = mdb_size_t{64} << 30U;

MDB_val make_val(std::string_view bytes) {
    return {.mv_size = bytes.size(), .mv_data = const_cast<char*>(bytes.data())}; // NOLINT
}

std::string_view get_bytes(const MDB_val& val) {
    return {static_cast<const char*>(val.mv_data), val.mv_size};
}

// Logs the error and ends the program, as a failed script does.
[[noreturn]] void stop(MDB_env* env, std::string_view what, int error) {
    const char* folder = nullptr;
    static_cast<void>(mdb_env_get_path(env, &folder));
    logging::log_error(kLog, "could not {} the store in {}: {}", what,
                       folder != nullptr ? folder : "an unknown folder", mdb_strerror(error));
    std::abort();
}

void stop_if_unreadable(MDB_env* env, int result) {
    if (result != MDB_SUCCESS && result != MDB_NOTFOUND) {
        stop(env, "read", result);
    }
}

class ReadTransaction {
public:
    explicit ReadTransaction(MDB_env* env) {
        stop_if_unreadable(env, mdb_txn_begin(env, nullptr, MDB_RDONLY, &txn_));
    }
    ~ReadTransaction() {
        mdb_txn_abort(txn_);
    }
    ReadTransaction(const ReadTransaction&) = delete;
    ReadTransaction& operator=(const ReadTransaction&) = delete;
    ReadTransaction(ReadTransaction&&) = delete;
    ReadTransaction& operator=(ReadTransaction&&) = delete;

    [[nodiscard]] MDB_txn* get_txn() const {
        return txn_;
    }

private:
    MDB_txn* txn_ = nullptr;
};

} // namespace

void Batch::put(std::string key, std::string value) {
    changes_.push_back({.key = std::move(key), .value = std::move(value)});
}

void Batch::erase(std::string key) {
    changes_.push_back({.key = std::move(key), .value = std::nullopt});
}

class Store::State {
public:
    // A change that is not on the disk yet. The value is null if the key is erased.
    struct Waiting {
        std::shared_ptr<const std::string> value;
        std::uint64_t number = 0; // of its batch
    };

    // `lock` is empty for a store that is only read.
    State(std::optional<files::FileLock> lock, MDB_env* env, MDB_dbi dbi)
        : lock_(std::move(lock)), env_(env), dbi_(dbi), writer_([this] { run_writer(); }) {}

    ~State() {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        writer_.join();
        mdb_env_close(env_);
    }
    State(const State&) = delete;
    State& operator=(const State&) = delete;
    State(State&&) = delete;
    State& operator=(State&&) = delete;

    void write(Batch batch) {
        if (batch.is_empty()) {
            return;
        }
        {
            const std::scoped_lock lock(mutex_);
            std::vector<Batch::Change> given = batch.take_changes();
            std::vector<Written> changes;
            changes.reserve(given.size());
            last_number_ += 1;
            for (Batch::Change& change : given) {
                std::shared_ptr<const std::string> value =
                    change.value ? std::make_shared<const std::string>(std::move(*change.value))
                                 : nullptr;
                waiting_.insert_or_assign(change.key,
                                          Waiting{.value = value, .number = last_number_});
                changes.push_back({.key = std::move(change.key), .value = std::move(value)});
            }
            queue_.push_back(std::move(changes));
        }
        wake_.notify_all();
    }

    // Copies the latest change to a key, if it is not on the disk yet.
    [[nodiscard]] std::optional<Waiting> find_waiting(std::string_view key) {
        const std::scoped_lock lock(mutex_);
        const auto found = waiting_.find(key);
        return found == waiting_.end() ? std::nullopt : std::optional(found->second);
    }

    // The changes to keys with this prefix that are not in what `transaction` reads, which
    // it begins.
    [[nodiscard]] std::map<std::string, Waiting, std::less<>>
    begin_scan(std::string_view prefix, std::optional<ReadTransaction>& transaction) {
        const std::scoped_lock lock(mutex_);
        transaction.emplace(env_);
        std::map<std::string, Waiting, std::less<>> changes;
        for (auto each = waiting_.lower_bound(prefix);
             each != waiting_.end() && each->first.starts_with(prefix); ++each) {
            changes.insert(*each);
        }
        return changes;
    }

    void flush() {
        std::unique_lock lock(mutex_);
        idle_.wait(lock, [this] { return queue_.empty() && !writing_; });
    }

    [[nodiscard]] MDB_env* get_env() const {
        return env_;
    }
    [[nodiscard]] MDB_dbi get_dbi() const {
        return dbi_;
    }

private:
    struct Written {
        std::string key;
        std::shared_ptr<const std::string> value;
    };

    void run_writer() {
        std::unique_lock lock(mutex_);
        while (true) {
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                return;
            }
            const std::vector<std::vector<Written>> batches = std::exchange(queue_, {});
            const std::uint64_t newest = last_number_;
            writing_ = true;
            lock.unlock();
            commit(batches);
            lock.lock();
            writing_ = false;
            for (const std::vector<Written>& batch : batches) {
                for (const Written& change : batch) {
                    const auto found = waiting_.find(change.key);
                    if (found != waiting_.end() && found->second.number <= newest) {
                        waiting_.erase(found);
                    }
                }
            }
            idle_.notify_all();
        }
    }

    void commit(const std::vector<std::vector<Written>>& batches) const {
        MDB_txn* txn = nullptr;
        int result = mdb_txn_begin(env_, nullptr, 0, &txn);
        for (const std::vector<Written>& batch : batches) {
            for (const Written& change : batch) {
                if (result != MDB_SUCCESS) {
                    break;
                }
                MDB_val key = make_val(change.key);
                if (change.key.empty() || change.key.size() > kMaxKeySize) {
                    result = MDB_BAD_VALSIZE;
                } else if (change.value) {
                    MDB_val value = make_val(*change.value);
                    result = mdb_put(txn, dbi_, &key, &value, 0);
                } else {
                    result = mdb_del(txn, dbi_, &key, nullptr);
                    result = result == MDB_NOTFOUND ? MDB_SUCCESS : result;
                }
            }
        }
        if (result == MDB_SUCCESS) {
            result = mdb_txn_commit(txn);
        }
        if (result != MDB_SUCCESS) {
            stop(env_, "write to", result);
        }
    }

    // Released after the destructor has closed the store.
    std::optional<files::FileLock> lock_;
    MDB_env* env_;
    MDB_dbi dbi_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable idle_;
    std::vector<std::vector<Written>> queue_;
    // Everything in the queue or being written, so that reads need not wait.
    std::map<std::string, Waiting, std::less<>> waiting_;
    std::uint64_t last_number_ = 0;
    bool writing_ = false;
    bool stopping_ = false;
    // Must be last, because it uses the other members.
    std::thread writer_;
};

Store::Store(std::unique_ptr<State> state) : state_(std::move(state)) {}
Store::~Store() = default;

namespace {

struct Database {
    MDB_env* env = nullptr;
    MDB_dbi dbi = 0;
};

// `flags` are those of mdb_env_open.
std::expected<Database, OpenError> open_database(const std::filesystem::path& folder,
                                                 unsigned flags) {
    Database opened;
    int result = mdb_env_create(&opened.env);
    if (result != MDB_SUCCESS) {
        return std::unexpected(OpenError{.is_in_use = false, .reason = mdb_strerror(result)});
    }
    result = mdb_env_set_mapsize(opened.env, kMaxBytes);
    if (result == MDB_SUCCESS) {
        constexpr mdb_mode_t kOwnersToReadAndWrite = 0600;
        // MDB_NOTLS lets any thread read.
        result = mdb_env_open(opened.env, folder.string().c_str(), flags | MDB_NOTLS,
                              kOwnersToReadAndWrite);
    }
    MDB_txn* txn = nullptr;
    if (result == MDB_SUCCESS) {
        result = mdb_txn_begin(opened.env, nullptr, flags & MDB_RDONLY, &txn);
    }
    if (result == MDB_SUCCESS) {
        result = mdb_dbi_open(txn, nullptr, 0, &opened.dbi);
        if (result == MDB_SUCCESS) {
            result = mdb_txn_commit(txn);
        } else {
            mdb_txn_abort(txn);
        }
    }
    if (result != MDB_SUCCESS) {
        mdb_env_close(opened.env);
        return std::unexpected(OpenError{.is_in_use = false, .reason = mdb_strerror(result)});
    }
    return opened;
}

} // namespace

std::expected<std::unique_ptr<Store>, OpenError>
Store::open_to_write(const std::filesystem::path& folder) {
    std::error_code file_error;
    std::filesystem::create_directories(folder, file_error);
    if (file_error) {
        return std::unexpected(OpenError{.is_in_use = false, .reason = file_error.message()});
    }
    bool is_in_use = false;
    std::optional<files::FileLock> lock = files::FileLock::acquire(folder / kLockFile, is_in_use);
    if (!lock) {
        return std::unexpected(OpenError{
            .is_in_use = is_in_use,
            .reason = is_in_use ? "another program has it open" : "its folder is not writable",
        });
    }
    // With MDB_NOMETASYNC, the last write can be undone if the machine stops.
    const std::expected<Database, OpenError> database = open_database(folder, MDB_NOMETASYNC);
    if (!database) {
        return std::unexpected(database.error());
    }
    return std::unique_ptr<Store>(
        new Store(std::make_unique<State>(std::move(lock), database->env, database->dbi)));
}

std::expected<std::unique_ptr<const Store>, OpenError>
Store::open(const std::filesystem::path& folder) {
    const std::expected<Database, OpenError> database = open_database(folder, MDB_RDONLY);
    if (!database) {
        return std::unexpected(database.error());
    }
    return std::unique_ptr<const Store>(
        new Store(std::make_unique<State>(std::nullopt, database->env, database->dbi)));
}

void Store::write(Batch batch) {
    state_->write(std::move(batch));
}

void Store::flush() {
    state_->flush();
}

std::optional<std::string> Store::get(std::string_view key) const {
    if (const std::optional<State::Waiting> waiting = state_->find_waiting(key)) {
        return waiting->value ? std::optional(*waiting->value) : std::nullopt;
    }
    const ReadTransaction transaction(state_->get_env());
    MDB_val key_val = make_val(key);
    MDB_val value;
    const int result = mdb_get(transaction.get_txn(), state_->get_dbi(), &key_val, &value);
    stop_if_unreadable(state_->get_env(), result);
    return result == MDB_SUCCESS ? std::optional(std::string(get_bytes(value))) : std::nullopt;
}

void Store::scan(
    std::string_view prefix,
    const std::function<bool(std::string_view key, std::string_view value)>& each) const {
    std::optional<ReadTransaction> transaction;
    const std::map<std::string, State::Waiting, std::less<>> changes =
        state_->begin_scan(prefix, transaction);
    if (!transaction) {
        return;
    }
    auto change = changes.begin();
    bool wants_more = true;
    // Gives the changes before `key`, and the one to it. Returns true if there was one.
    const auto give_changes = [&](std::optional<std::string_view> key) {
        for (; wants_more && change != changes.end() && (!key || change->first <= *key); ++change) {
            if (change->second.value) {
                wants_more = each(change->first, *change->second.value);
            }
            if (key && change->first == *key) {
                ++change;
                return true;
            }
        }
        return false;
    };
    MDB_cursor* cursor = nullptr;
    stop_if_unreadable(state_->get_env(),
                       mdb_cursor_open(transaction->get_txn(), state_->get_dbi(), &cursor));
    MDB_val key = make_val(prefix);
    MDB_val value;
    int result = mdb_cursor_get(cursor, &key, &value, prefix.empty() ? MDB_FIRST : MDB_SET_RANGE);
    while (wants_more && result == MDB_SUCCESS && get_bytes(key).starts_with(prefix)) {
        if (!give_changes(get_bytes(key)) && wants_more) {
            wants_more = each(get_bytes(key), get_bytes(value));
        }
        result = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    stop_if_unreadable(state_->get_env(), result);
    mdb_cursor_close(cursor);
    give_changes(std::nullopt);
}

} // namespace store
