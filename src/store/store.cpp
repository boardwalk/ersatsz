// See store.h.

#include "store/store.h"

#include "logging/logging.h"

#include <lmdb.h>

#include <condition_variable>
#include <cstddef>
#include <cstdio>
#include <mutex>
#include <system_error>
#include <thread>
#include <utility>

namespace store {

namespace {

const logging::Tag kLog("store");

// How big the store may ever get: what it may take of the program's
// addresses, not of the disk, which it takes only as it fills.
constexpr mdb_size_t kMostBytes = mdb_size_t{64} << 30U;

MDB_val val_of(std::string_view bytes) {
    // LMDB does not write through what it is given to read or to put.
    return {.mv_size = bytes.size(), .mv_data = const_cast<char*>(bytes.data())}; // NOLINT
}

std::string_view bytes_of(const MDB_val& val) {
    return {static_cast<const char*>(val.mv_data), val.mv_size};
}

// A view of the store as it is at one moment, to read from; ended when it
// goes.
class Reading {
public:
    explicit Reading(MDB_env* env) {
        if (mdb_txn_begin(env, nullptr, MDB_RDONLY, &txn_) != MDB_SUCCESS) {
            txn_ = nullptr;
        }
    }
    ~Reading() {
        if (txn_ != nullptr) {
            mdb_txn_abort(txn_);
        }
    }
    Reading(const Reading&) = delete;
    Reading& operator=(const Reading&) = delete;
    Reading(Reading&&) = delete;
    Reading& operator=(Reading&&) = delete;

    [[nodiscard]] MDB_txn* txn() const {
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
    State(MDB_env* env, MDB_dbi dbi) : env_(env), dbi_(dbi), writer_([this] { write_behind(); }) {}

    ~State() {
        {
            const std::scoped_lock lock(mutex_);
            stop_ = true;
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
        if (batch.empty()) {
            return;
        }
        {
            const std::scoped_lock lock(mutex_);
            waiting_.push_back(std::move(batch));
        }
        wake_.notify_all();
    }

    bool flush() {
        std::unique_lock lock(mutex_);
        idle_.wait(lock, [this] { return waiting_.empty() && !writing_; });
        return !std::exchange(failed_, false);
    }

    bool lost() {
        const std::scoped_lock lock(mutex_);
        return std::exchange(lost_, false);
    }

    [[nodiscard]] MDB_env* env() const {
        return env_;
    }
    [[nodiscard]] MDB_dbi dbi() const {
        return dbi_;
    }

private:
    // The store's own thread: writes the batches that wait, oldest first,
    // all that wait at once as one writing, until the store goes and none
    // waits.
    void write_behind() {
        std::unique_lock lock(mutex_);
        while (true) {
            wake_.wait(lock, [this] { return stop_ || !waiting_.empty(); });
            if (waiting_.empty()) {
                return;
            }
            const std::vector<Batch> batches = std::exchange(waiting_, {});
            writing_ = true;
            lock.unlock();
            bool written = commit(batches);
            if (!written && batches.size() > 1) {
                // One of them cannot be written: the others still are, each
                // by itself.
                written = true;
                for (const Batch& batch : batches) {
                    written = commit({batch}) && written;
                }
            }
            lock.lock();
            writing_ = false;
            failed_ = failed_ || !written;
            lost_ = lost_ || !written;
            idle_.notify_all();
        }
    }

    // Writes batches as one: all of them are there after, or none is.
    [[nodiscard]] bool commit(const std::vector<Batch>& batches) const {
        MDB_txn* txn = nullptr;
        int result = mdb_txn_begin(env_, nullptr, 0, &txn);
        for (const Batch& batch : batches) {
            for (const Batch::Change& change : batch.changes()) {
                if (result != MDB_SUCCESS) {
                    break;
                }
                MDB_val key = val_of(change.key);
                if (change.key.empty() || change.key.size() > kLongestKey) {
                    result = MDB_BAD_VALSIZE;
                } else if (change.value) {
                    MDB_val value = val_of(*change.value);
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
            logging::error(kLog, "the store could not be written: {}", mdb_strerror(result));
        }
        return result == MDB_SUCCESS;
    }

    MDB_env* env_;
    MDB_dbi dbi_;
    // What waits to be written, oldest first; whether the writer is writing,
    // is to stop, and has failed to write since that was last asked, of
    // flush and of lost.
    std::mutex mutex_;
    std::condition_variable wake_;
    std::condition_variable idle_;
    std::vector<Batch> waiting_;
    bool writing_ = false;
    bool stop_ = false;
    bool failed_ = false;
    bool lost_ = false;
    // The writer comes last: it uses everything above from when it starts.
    std::thread writer_;
};

Store::Store(std::unique_ptr<State> state) : state_(std::move(state)) {}
Store::~Store() = default;

std::unique_ptr<Store> Store::open(const std::filesystem::path& folder, std::string* why) {
    const auto failed = [&](const std::string& what) {
        if (why != nullptr) {
            *why = what;
        }
        return nullptr;
    };
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error) {
        return failed(error.message());
    }
    MDB_env* env = nullptr;
    int result = mdb_env_create(&env);
    if (result != MDB_SUCCESS) {
        return failed(mdb_strerror(result));
    }
    // A writing is on disk before the next begins, all but the note of
    // which writing is the newest: if the machine stops, the last may be
    // undone, and nothing is left half written. Reading is not tied to a
    // thread.
    result = mdb_env_set_mapsize(env, kMostBytes);
    if (result == MDB_SUCCESS) {
        constexpr mdb_mode_t kOwnersToReadAndWrite = 0600;
        result = mdb_env_open(env, folder.string().c_str(), MDB_NOMETASYNC | MDB_NOTLS,
                              kOwnersToReadAndWrite);
    }
    MDB_txn* txn = nullptr;
    MDB_dbi dbi = 0;
    if (result == MDB_SUCCESS) {
        result = mdb_txn_begin(env, nullptr, 0, &txn);
    }
    if (result == MDB_SUCCESS) {
        result = mdb_dbi_open(txn, nullptr, 0, &dbi);
        if (result == MDB_SUCCESS) {
            result = mdb_txn_commit(txn);
        } else {
            mdb_txn_abort(txn);
        }
    }
    if (result != MDB_SUCCESS) {
        mdb_env_close(env);
        return failed(mdb_strerror(result));
    }
    return std::unique_ptr<Store>(new Store(std::make_unique<State>(env, dbi)));
}

void Store::write(Batch batch) {
    state_->write(std::move(batch));
}

bool Store::flush() {
    return state_->flush();
}

bool Store::lost() {
    return state_->lost();
}

std::optional<std::string> Store::get(std::string_view key) {
    static_cast<void>(state_->flush());
    const Reading reading(state_->env());
    MDB_val wanted = val_of(key);
    MDB_val found;
    if (reading.txn() == nullptr ||
        mdb_get(reading.txn(), state_->dbi(), &wanted, &found) != MDB_SUCCESS) {
        return std::nullopt;
    }
    return std::string(bytes_of(found));
}

void Store::scan(std::string_view prefix,
                 const std::function<bool(std::string_view key, std::string_view value)>& each) {
    static_cast<void>(state_->flush());
    const Reading reading(state_->env());
    MDB_cursor* cursor = nullptr;
    if (reading.txn() == nullptr ||
        mdb_cursor_open(reading.txn(), state_->dbi(), &cursor) != MDB_SUCCESS) {
        return;
    }
    MDB_val key = val_of(prefix);
    MDB_val value;
    // From the first key that is not before the prefix; from the very first
    // if there is no prefix.
    int result = mdb_cursor_get(cursor, &key, &value, prefix.empty() ? MDB_FIRST : MDB_SET_RANGE);
    while (result == MDB_SUCCESS && bytes_of(key).starts_with(prefix) &&
           each(bytes_of(key), bytes_of(value))) {
        result = mdb_cursor_get(cursor, &key, &value, MDB_NEXT);
    }
    mdb_cursor_close(cursor);
}

} // namespace store
