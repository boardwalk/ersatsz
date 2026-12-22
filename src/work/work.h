#pragma once

#include <chrono>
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

// Work that is not to hold a frame up.
//
// There are two ways to keep it from doing so, and what takes long uses
// both: what can be worked out away from everything else is done aside, on
// another thread, and only what has to be done on the main thread, such as
// handing a mesh to the renderer, is done there, a little a frame.
//
// Aside:
//
//     work::Aside<Mesh> made = work::aside([pieces] { return mesh_of(pieces); });
//     ...
//     if (made.ready()) { use(made.take()); }
//
// The program has one set of threads for this, one fewer than the machine
// has processors, so that however many things are being made the frame
// keeps a processor to itself. What was asked for goes with whoever holds
// the Aside: when that is let go of, a job not yet begun is never begun,
// and one that is being done is waited for. So a job may read what whoever
// asked keeps for at least as long as the Aside, as the land of a map is
// read while tiles of it are made.
//
// A little a frame:
//
//     const work::Kind kUploads("view.uploads");
//     ...
//     while (!waiting.empty() && work::may_begin(kUploads)) {
//         const work::Item timed(kUploads);
//         upload(waiting.front());
//         waiting.pop_front();
//     }
//
// Whoever has the work keeps its own list of what is wanted, which may
// change before its turn comes, and asks before each item. All of it shares
// one allowance a frame, which is what the frames leave spare: the time
// from one frame to the next that the screen keeps to, less the most the
// main thread worked in the last few frames, less a margin; never less
// than a floor, so that work moves on a machine that is not keeping up,
// nor more than a ceiling. An item is not begun when what its kind has cost
// so far would take the frame past the allowance. Two things are let past
// that: the first item of a frame, since no allowance can split an item;
// and one item of a kind that has been turned away for several frames
// running, which would otherwise wait for a frame the others never leave
// it.
//
// Only what is seen may be spread this way, by the clock. What changes the
// simulation happens on the same tick on every machine: it can be worked
// out aside, and is then put in on a tick the host chooses and tells.
//
// With no window nothing is paced: every item may begin, and whoever has
// work aside waits for it, so that a frame is the same every time it is
// drawn.
//
// Each frame that is over is measured (frame_over), and the log says how
// the last five seconds went, under the tag work: at debug, each kind's
// time a frame; and at info, the longest frame, if it was more than half
// as long again as a frame should be and as the frames have been, with
// what it was made of. Its number is the frame's in the recording of the
// session, to play it again by.
//
// The allowance and the kinds are the main thread's: only aside, and what
// is asked of an Aside, may be used from another. A debug build holds to
// that.
namespace work {

// Starts `job` on one of the program's threads for work aside.
void run_aside(std::function<void()> job);

// Something being made aside, or nothing.
template <typename Made> class Aside {
public:
    Aside() = default;
    Aside(Aside&& other) noexcept : state_(std::move(other.state_)) {}
    Aside& operator=(Aside&& other) noexcept {
        if (this != &other) {
            drop();
            state_ = std::move(other.state_);
        }
        return *this;
    }
    Aside(const Aside&) = delete;
    Aside& operator=(const Aside&) = delete;
    ~Aside() {
        drop();
    }

    // Whether anything was asked for that has not been taken.
    [[nodiscard]] bool valid() const noexcept {
        return state_ != nullptr;
    }

    // Whether it is made, so that taking it does not wait.
    [[nodiscard]] bool ready() const noexcept {
        if (!state_) {
            return false;
        }
        const std::scoped_lock lock(state_->mutex);
        return state_->at == At::Done;
    }

    // What was made, waited for if it is not made yet; and nothing is
    // being made any more. What the job threw is thrown here.
    [[nodiscard]] Made take() {
        const std::shared_ptr<State> state = std::move(state_);
        state_.reset();
        std::unique_lock lock(state->mutex);
        state->done.wait(lock, [&state] { return state->at == At::Done; });
        if (state->failed) {
            std::rethrow_exception(state->failed);
        }
        std::optional<Made> made = std::move(state->made);
        if (!made) {
            throw std::logic_error("work done aside made nothing");
        }
        return std::move(*made);
    }

    // Lets go of it: never begun, if it has not been, and otherwise waited
    // for and dropped.
    void drop() noexcept {
        if (!state_) {
            return;
        }
        {
            std::unique_lock lock(state_->mutex);
            if (state_->at == At::Waiting) {
                state_->at = At::Dropped;
            } else {
                state_->done.wait(lock, [this] { return state_->at == At::Done; });
            }
        }
        state_.reset();
    }

private:
    template <typename Job>
    friend auto aside(Job job)
        -> Aside<std::invoke_result_t<Job&>>; // NOLINT(readability-redundant-declaration)

    enum class At : std::uint8_t { Waiting, Running, Done, Dropped };
    struct State {
        std::mutex mutex;
        std::condition_variable done;
        At at = At::Waiting;
        std::optional<Made> made;
        std::exception_ptr failed;
    };
    std::shared_ptr<State> state_;
};

// Has `job` done aside: what it gives back is what is made.
template <typename Job> [[nodiscard]] auto aside(Job job) -> Aside<std::invoke_result_t<Job&>> {
    using Made = std::invoke_result_t<Job&>;
    using State = Aside<Made>::State;
    using At = Aside<Made>::At;
    Aside<Made> asked;
    asked.state_ = std::make_shared<State>();
    run_aside([state = asked.state_, job = std::make_shared<Job>(std::move(job))] {
        {
            const std::scoped_lock lock(state->mutex);
            if (state->at == At::Dropped) {
                return;
            }
            state->at = At::Running;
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
            state->made = std::move(made);
            state->failed = std::move(failed);
            state->at = At::Done;
        }
        state->done.notify_all();
    });
    return asked;
}

// How many threads there are for work aside.
[[nodiscard]] std::size_t threads();

// A kind of work that is done a little a frame, named as a log's tag is: a
// literal, kept as given. Made once, where the work is.
class Kind {
public:
    explicit Kind(const char* name) noexcept;
    [[nodiscard]] std::size_t index() const noexcept {
        return index_;
    }
    [[nodiscard]] const char* name() const noexcept {
        return name_;
    }

private:
    std::size_t index_ = 0;
    const char* name_;
};

// Whether an item of a kind may begin now.
[[nodiscard]] bool may_begin(const Kind& kind) noexcept;

// An item of a kind took so long, in milliseconds. Item says this itself.
void took(const Kind& kind, double milliseconds) noexcept;

// An item of a kind is begun, and is over, for the profiler: in a build
// that has it, a zone named by the kind; otherwise nothing. Item says these
// itself.
[[nodiscard]] std::uint64_t begun(const Kind& kind) noexcept;
void over(std::uint64_t zone) noexcept;

// An item of work being done: from where this is made to the end of its
// scope is counted as its kind's.
class Item {
public:
    explicit Item(const Kind& kind) noexcept
        : kind_(kind), began_(std::chrono::steady_clock::now()), zone_(begun(kind)) {}
    ~Item() {
        over(zone_);
        took(kind_,
             std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began_)
                 .count());
    }
    Item(const Item&) = delete;
    Item& operator=(const Item&) = delete;
    Item(Item&&) = delete;
    Item& operator=(Item&&) = delete;

private:
    const Kind& kind_;
    std::chrono::steady_clock::time_point began_;
    std::uint64_t zone_;
};

// Whether frames are paced, as they are in a window: there is an allowance
// then. Otherwise, as at first, every item may begin. Saying either begins
// the allowance again at its floor.
void paced(bool paced) noexcept;

// A frame that is over, in milliseconds: its number; how long it was, from
// the end of the one before; how much of that the main thread waited, on
// the graphics card, the screen or a clock; how much of it was the world's
// ticks; and how long a frame should be, which the screen or a limit keeps
// it to, or 0 if nothing does.
struct Frame {
    std::uint64_t number = 0;
    double length = 0.0;
    double waited = 0.0;
    double ticks = 0.0;
    double period = 0.0;
};

// Measures a frame that is over, and makes the next one's allowance.
void frame_over(const Frame& frame) noexcept;

// What a frame may spend on work done a little a frame, in milliseconds,
// as it stands for the frame that is going on.
[[nodiscard]] double allowance() noexcept;

} // namespace work
