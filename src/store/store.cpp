
#include "store/store.h"

#include "files/files.h"
#include "logging/logging.h"

#include <lmdb.h>

#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <expected>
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

class ReadTransaction {
public:
    explicit ReadTransaction(MDB_env* env) {
        if (mdb_txn_begin(env, nullptr, MDB_RDONLY, &txn_) != MDB_SUCCESS) {
            txn_ = nullptr;
        }
    }
    ~ReadTransaction() {
        if (txn_ != nullptr) {
            mdb_txn_abort(txn_);
        }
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
            queue_.push_back(std::move(batch));
        }
        wake_.notify_all();
    }

    bool flush() {
        std::unique_lock lock(mutex_);
        idle_.wait(lock, [this] { return queue_.empty() && !writing_; });
        return !std::exchange(flush_error_, false);
    }

    bool take_write_error() {
        const std::scoped_lock lock(mutex_);
        return std::exchange(write_error_, false);
    }

    [[nodiscard]] MDB_env* get_env() const {
        return env_;
    }
    [[nodiscard]] MDB_dbi get_dbi() const {
        return dbi_;
    }

private:
    void run_writer() {
        std::unique_lock lock(mutex_);
        while (true) {
            wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
            if (queue_.empty()) {
                return;
            }
            const std::vector<Batch> batches = std::exchange(queue_, {});
            writing_ = true;
            lock.unlock();
            bool succeeded = commit(batches);
            // One batch may be invalid, so write each on its own.
            if (!succeeded && batches.size() > 1) {
                succeeded = true;
                for (const Batch& batch : batches) {
                    succeeded = commit({batch}) && succeeded;
                }
            }
            lock.lock();
            writing_ = false;
            flush_error_ = flush_error_ || !succeeded;
            write_error_ = write_error_ || !succeeded;
            idle_.notify_all();
        }
    }

    [[nodiscard]] bool commit(const std::vector<Batch>& batches) const {
        MDB_txn* txn = nullptr;
        int result = mdb_txn_begin(env_, nullptr, 0, &txn);
        for (const Batch& batch : batches) {
            for (const Batch::Change& change : batch.get_changes()) {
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
        } else if (txn != nullptr) {
            mdb_txn_abort(txn);
        }
        if (result != MDB_SUCCESS && batches.size() == 1) {
            logging::log_error(kLog, "could not write to the store: {}", mdb_strerror(result));
        }
        return result == MDB_SUCCESS;
    }

    // Released after the destructor has closed the store.
    std::optional<files::FileLock> lock_;
    MDB_env* env_;
    MDB_dbi dbi_;
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable idle_;
    std::vector<Batch> queue_;
    bool writing_ = false;
    bool stopping_ = false;
    bool flush_error_ = false;
    bool write_error_ = false;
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

bool Store::flush() {
    return state_->flush();
}

bool Store::take_write_error() {
    return state_->take_write_error();
}

std::optional<std::string> Store::get(std::string_view key) const {
    static_cast<void>(state_->flush());
    const ReadTransaction transaction(state_->get_env());
    MDB_val key_val = make_val(key);
    MDB_val value;
    if (transaction.get_txn() == nullptr ||
        mdb_get(transaction.get_txn(), state_->get_dbi(), &key_val, &value) != MDB_SUCCESS) {
        return std::nullopt;
    }
    return std::string(get_bytes(value));
}

void Store::scan(
    std::string_view prefix,
    const std::function<bool(std::string_view key, std::string_view value)>& each) const {
    static_cast<void>(state_->flush());
    const ReadTransaction transaction(state_->get_env());
    MDB_cursor* cursor = nullptr;
    if (transaction.get_txn() == nullptr ||
        mdb_cursor_open(transaction.get_txn(), state_->get_dbi(), &cursor) != MDB_SUCCESS) {
        return;
    }
    MDB_val key = make_val(prefix);
    MDB_val value;
    int result = mdb_cursor_get(cursor, &key, &value, prefix.empty() ? MDB_FIRST : MDB_SET_RANGE);
    while (result == MDB_SUCCESS && get_bytes(key).starts_with(prefix) &&
           each(get_bytes(key), get_bytes(value))) {
        result = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    mdb_cursor_close(cursor);
}

} // namespace store
