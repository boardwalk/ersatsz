#pragma once

#include "timing/timing.h"

#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

// Keeps slow work from holding up a frame. A Task runs on another thread. Work
// that must be on the main thread is split into items, and can_begin() says if
// there is time for another one in this frame. docs/work.md has examples and
// explains the time allowance.
namespace work {

void run_in_background(std::function<void()> job);

// The result of a function that runs on another thread. Destroying it cancels
// the function, or waits if it is already running.
template <typename Made> class Task {
public:
    Task() = default;
    Task(Task&& other) noexcept : state_(std::move(other.state_)) {}
    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            cancel();
            state_ = std::move(other.state_);
        }
        return *this;
    }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;
    ~Task() {
        cancel();
    }

    // Until the result is taken.
    [[nodiscard]] bool is_started() const noexcept {
        return state_ != nullptr;
    }

    [[nodiscard]] bool is_ready() const noexcept {
        if (!state_) {
            return false;
        }
        const std::scoped_lock lock(state_->mutex);
        return state_->status == Status::Done;
    }

    // Waits for the result. Rethrows what the function threw.
    [[nodiscard]] Made take() {
        const std::shared_ptr<State> state = std::move(state_);
        state_.reset();
        std::unique_lock lock(state->mutex);
        state->done.wait(lock, [&state] { return state->status == Status::Done; });
        if (state->error) {
            std::rethrow_exception(state->error);
        }
        std::optional<Made> made = std::move(state->result);
        if (!made) {
            throw std::logic_error("a background task has no result");
        }
        return std::move(*made);
    }

    void cancel() noexcept {
        if (!state_) {
            return;
        }
        {
            std::unique_lock lock(state_->mutex);
            if (state_->status == Status::Waiting) {
                state_->status = Status::Dropped;
            } else {
                state_->done.wait(lock, [this] { return state_->status == Status::Done; });
            }
        }
        state_.reset();
    }

private:
    template <typename Job>
    friend auto start_task(Job job)
        -> Task<std::invoke_result_t<Job&>>; // NOLINT(readability-redundant-declaration)

    enum class Status : std::uint8_t { Waiting, Running, Done, Dropped };
    struct State {
        std::mutex mutex;
        std::condition_variable done;
        Status status = Status::Waiting;
        std::optional<Made> result;
        std::exception_ptr error;
    };
    std::shared_ptr<State> state_;
};

// `job` may use anything that outlives the task.
template <typename Job> [[nodiscard]] auto start_task(Job job) -> Task<std::invoke_result_t<Job&>> {
    using Made = std::invoke_result_t<Job&>;
    using State = Task<Made>::State;
    using Status = Task<Made>::Status;
    Task<Made> asked;
    asked.state_ = std::make_shared<State>();
    run_in_background([state = asked.state_, job = std::make_shared<Job>(std::move(job))] {
        {
            const std::scoped_lock lock(state->mutex);
            if (state->status == Status::Dropped) {
                return;
            }
            state->status = Status::Running;
        }
        std::optional<Made> made;
        std::exception_ptr failed;
        try {
            made.emplace((*job)());
        } catch (...) {
            failed = std::current_exception();
        }
        {
            const std::scoped_lock lock(state->mutex);
            state->result = std::move(made);
            state->error = std::move(failed);
            state->status = Status::Done;
        }
        state->done.notify_all();
    });
    return asked;
}

[[nodiscard]] std::size_t count_threads();

// The most threads that share a loop.
inline constexpr std::size_t kMaxLanes = 64;

// Calls `job(index)` for every index below `count`, on this thread and the free ones.
// `job` must not throw. A loop inside another runs on its own thread alone.
void run_for_each(std::size_t count, const std::function<void(std::size_t index)>& job);

// Returns this thread's lane: its number among those that run a loop, or 0 outside
// one. No two threads share a lane, so memory kept for each lane needs no lock.
[[nodiscard]] std::size_t get_lane() noexcept;

// A kind of item. Declare it once, with a literal as its name.
class Kind {
public:
    explicit Kind(const char* name) noexcept;
    [[nodiscard]] std::size_t get_index() const noexcept {
        return index_;
    }
    [[nodiscard]] const char* get_name() const noexcept {
        return name_;
    }

private:
    std::size_t index_ = 0;
    const char* name_;
};

[[nodiscard]] bool can_begin(const Kind& kind) noexcept;

void add_time(const Kind& kind, double milliseconds) noexcept;

// For the profiler.
[[nodiscard]] std::uint64_t begin_zone(const Kind& kind) noexcept;
void end_zone(std::uint64_t zone) noexcept;

// Measures one item, from here to the end of the scope.
class ItemTimer {
public:
    explicit ItemTimer(const Kind& kind) noexcept : kind_(kind), zone_(begin_zone(kind)) {}
    ~ItemTimer() {
        end_zone(zone_);
        add_time(kind_, timing::convert_to_milliseconds(stopwatch_.get_elapsed()));
    }
    ItemTimer(const ItemTimer&) = delete;
    ItemTimer& operator=(const ItemTimer&) = delete;
    ItemTimer(ItemTimer&&) = delete;
    ItemTimer& operator=(ItemTimer&&) = delete;

private:
    const Kind& kind_;
    timing::Stopwatch stopwatch_;
    std::uint64_t zone_;
};

// Without pacing every item can begin, so that pictures come out the same.
void set_paced(bool paced) noexcept;

// In milliseconds. `waiting` is the main thread's time spent waiting, and
// `period` the length a frame should have, or 0.
struct FrameTimes {
    std::uint64_t number = 0;
    double length = 0.0;
    double waiting = 0.0;
    double ticks = 0.0;
    double period = 0.0;
};

// Computes the next frame's allowance, and writes to the log every five
// seconds.
void finish_frame(const FrameTimes& frame) noexcept;

// In milliseconds.
[[nodiscard]] double get_allowance() noexcept;

} // namespace work
