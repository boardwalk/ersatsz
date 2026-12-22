#include "work/work.h"

#include "fault/fault.h"
#include "logging/logging.h"
#include "tracy/Tracy.hpp"
#include "tracy/TracyC.h"

#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <exception>
#include <format>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace work {

namespace {

const logging::Tag kLog("work");

// The threads for work aside, begun when the first job is given and ended
// with the program: what has not been begun by then is dropped.
class Pool {
public:
    Pool() {
        const std::size_t count = std::max<std::size_t>(std::thread::hardware_concurrency(), 2) - 1;
        threads_.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            threads_.emplace_back([this] { run(); });
        }
    }
    ~Pool() {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        for (std::thread& thread : threads_) {
            thread.join();
        }
    }
    Pool(const Pool&) = delete;
    Pool& operator=(const Pool&) = delete;
    Pool(Pool&&) = delete;
    Pool& operator=(Pool&&) = delete;

    void give(std::function<void()> job) {
        {
            const std::scoped_lock lock(mutex_);
            waiting_.push_back(std::move(job));
        }
        wake_.notify_one();
    }

    [[nodiscard]] std::size_t threads() const {
        return threads_.size();
    }

private:
    void run() {
#ifdef TRACY_ENABLE
        tracy::SetThreadName("work");
#endif
        for (;;) {
            std::function<void()> job;
            {
                std::unique_lock lock(mutex_);
                wake_.wait(lock, [this] { return stopping_ || !waiting_.empty(); });
                if (stopping_) {
                    return;
                }
                job = std::move(waiting_.front());
                waiting_.pop_front();
            }
            ZoneScopedN("aside");
            job();
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    std::deque<std::function<void()>> waiting_;
    bool stopping_ = false;
    std::vector<std::thread> threads_;
};

Pool& pool() {
    static Pool all;
    return all;
}

// The allowance is held between these, in milliseconds, and is this much
// short of what the frames leave spare.
constexpr double kFloor = 0.5;
constexpr double kCeiling = 8.0;
constexpr double kMargin = 1.0;

// The main thread's own work is taken to be the most of this many frames'.
constexpr std::size_t kOwnFrames = 8;
// Until a frame has been measured, more than any frame has: so the
// allowance begins at its floor.
constexpr double kUnmeasured = 1e9;

// A kind turned away this many frames running has one item begun whatever
// it costs.
constexpr int kStarved = 4;

// How the frames went is said this often, in milliseconds of frames; and a
// frame is long when it is this many times what a frame should be.
constexpr double kSaidEvery = 5000.0;
constexpr double kLong = 1.5;

struct Sort {
    const char* name = "";
    // This frame: what its items took, whether one was turned away and
    // whether one began.
    double now = 0.0;
    bool asked = false;
    bool began = false;
    // What an item of it costs, going by those there have been; and how
    // many frames running all it asked was turned away.
    double cost = 0.0;
    std::uint64_t items = 0;
    int turned_away = 0;
    // Since the log was last told: what it took in all, and the most in a
    // frame.
    double sum = 0.0;
    double most = 0.0;
};

// How the frames have gone since the log was last told.
struct Told {
    std::uint64_t frames = 0;
    double length = 0.0;
    double own = 0.0;
    double waited = 0.0;
    double spread = 0.0;
    double spread_most = 0.0;
    double allowed = 0.0;
    std::uint64_t over = 0;
    // The longest frame, and what it was made of.
    Frame longest;
    double longest_own = 0.0;
    double longest_spread = 0.0;
    std::string longest_kinds;
};

struct State {
    std::vector<Sort> sorts;
    bool paced = false;
    double allowance = kFloor;
    std::array<double, kOwnFrames> own{};
    std::size_t own_at = 0;
    Told told;

    State() {
        own.fill(kUnmeasured);
    }
};

State& state() {
    ERSATSZ_ASSERT(fault::on_main_thread(),
                   "the allowance and the kinds are the main thread's alone");
    static State all;
    return all;
}

double spent(const State& all) {
    double sum = 0.0;
    for (const Sort& sort : all.sorts) {
        sum += sort.now;
    }
    return sum;
}

// What each kind took in the frame that is going on, as words.
std::string kinds_now(const State& all) {
    std::string words;
    for (const Sort& sort : all.sorts) {
        if (sort.now > 0.0) {
            words += std::format("{}{} {:.1f}", words.empty() ? "" : ", ", sort.name, sort.now);
        }
    }
    return words;
}

// Tells the log how the frames went, and begins counting again.
void tell(State& all) {
    Told& told = all.told;
    const auto each = [&told](double sum) { return sum / static_cast<double>(told.frames); };
    if (kLog.on(logging::Level::Debug)) {
        std::string kinds;
        for (const Sort& sort : all.sorts) {
            if (sort.sum > 0.0) {
                kinds += std::format("; {} {:.2f}, at most {:.1f}", sort.name, each(sort.sum),
                                     sort.most);
            }
        }
        logging::debug(kLog,
                       "{} frames of {:.1f} ms: the main thread's own work {:.1f}, waiting {:.1f}, "
                       "work spread over frames {:.2f}, at most {:.1f}, of {:.1f} allowed, and "
                       "over that {} times{}",
                       told.frames, each(told.length), each(told.own), each(told.waited),
                       each(told.spread), told.spread_most, each(told.allowed), told.over, kinds);
    }
    // Long by what a frame should be, and by how the frames have been
    // going: a window that is not being shown is drawn seldom, every frame
    // of it alike.
    const Frame& longest = told.longest;
    if (longest.period > 0.0 &&
        longest.length > kLong * std::max(longest.period, each(told.length))) {
        logging::info(kLog,
                      "frame {} took {:.1f} ms: work spread over frames {:.1f}{}{}{}, the main "
                      "thread's other work {:.1f}, waiting {:.1f}; the ticks in it took {:.1f}",
                      longest.number, longest.length, told.longest_spread,
                      told.longest_kinds.empty() ? "" : " (", told.longest_kinds,
                      told.longest_kinds.empty() ? "" : ")", told.longest_own, longest.waited,
                      longest.ticks);
    }
    told = {};
    for (Sort& sort : all.sorts) {
        sort.sum = 0.0;
        sort.most = 0.0;
    }
}

} // namespace

void run_aside(std::function<void()> job) {
    pool().give(std::move(job));
}

std::size_t threads() {
    return pool().threads();
}

Kind::Kind(const char* name) noexcept : name_(name) {
    try {
        State& all = state();
        index_ = all.sorts.size();
        all.sorts.push_back({.name = name});
    } catch (const std::exception&) {
        // With no room to count it apart, it is counted as the first.
        index_ = 0;
    }
}

std::uint64_t begun([[maybe_unused]] const Kind& kind) noexcept {
#ifdef TRACY_ENABLE
    constexpr std::string_view kFile = __FILE__;
    constexpr std::string_view kFunction = "work::Item";
    const std::uint64_t place =
        ___tracy_alloc_srcloc_name(__LINE__, kFile.data(), kFile.size(), kFunction.data(),
                                   kFunction.size(), kind.name(), std::strlen(kind.name()), 0);
    const TracyCZoneCtx zone = ___tracy_emit_zone_begin_alloc(place, 1);
    return (std::uint64_t{zone.id} << 1U) | (zone.active != 0 ? 1U : 0U);
#else
    return 0;
#endif
}

void over([[maybe_unused]] std::uint64_t zone) noexcept {
#ifdef TRACY_ENABLE
    ___tracy_emit_zone_end(TracyCZoneCtx{.id = static_cast<std::uint32_t>(zone >> 1U),
                                         .active = static_cast<std::int32_t>(zone & 1U)});
#endif
}

bool may_begin(const Kind& kind) noexcept {
    State& all = state();
    if (kind.index() >= all.sorts.size()) {
        return true;
    }
    Sort& sort = all.sorts[kind.index()];
    const double so_far = spent(all);
    if (!all.paced || so_far <= 0.0 || so_far + sort.cost <= all.allowance ||
        (sort.turned_away >= kStarved && !sort.began)) {
        sort.began = true;
        return true;
    }
    sort.asked = true;
    return false;
}

void took(const Kind& kind, double milliseconds) noexcept {
    State& all = state();
    if (kind.index() >= all.sorts.size()) {
        return;
    }
    Sort& sort = all.sorts[kind.index()];
    sort.now += milliseconds;
    sort.began = true;
    // The cost of an item follows the last few, since what a kind makes
    // changes as the game goes on.
    sort.items += 1;
    sort.cost += (milliseconds - sort.cost) /
                 static_cast<double>(std::min<std::uint64_t>(sort.items, kOwnFrames));
}

void paced(bool paced) noexcept {
    State& all = state();
    all.paced = paced;
    all.allowance = kFloor;
    all.own.fill(kUnmeasured);
    all.own_at = 0;
    // What was done before the frames began is no frame's.
    for (Sort& sort : all.sorts) {
        sort.now = 0.0;
        sort.asked = false;
        sort.began = false;
    }
}

double allowance() noexcept {
    return state().allowance;
}

void frame_over(const Frame& frame) noexcept {
    State& all = state();
    const double spread = spent(all);
    const double own = std::max(frame.length - frame.waited - spread, 0.0);
    try {
        Told& told = all.told;
        told.frames += 1;
        told.length += frame.length;
        told.own += own;
        told.waited += frame.waited;
        told.spread += spread;
        told.spread_most = std::max(told.spread_most, spread);
        told.allowed += all.allowance;
        told.over += all.paced && spread > all.allowance + 0.5 ? 1 : 0;
        if (frame.length > told.longest.length) {
            told.longest = frame;
            told.longest_own = own;
            told.longest_spread = spread;
            told.longest_kinds = kinds_now(all);
        }
        for (Sort& sort : all.sorts) {
            sort.sum += sort.now;
            sort.most = std::max(sort.most, sort.now);
        }
        if (told.length >= kSaidEvery) {
            tell(all);
        }
        all.own.at(all.own_at) = own;
        all.own_at = (all.own_at + 1) % kOwnFrames;
    } catch (const std::exception&) {
        // The measure is for reading: the game goes on without it.
        all.told = {};
    }
    for (Sort& sort : all.sorts) {
        sort.turned_away = sort.asked && !sort.began ? sort.turned_away + 1 : 0;
        sort.now = 0.0;
        sort.asked = false;
        sort.began = false;
    }
    all.allowance =
        std::clamp(frame.period - *std::ranges::max_element(all.own) - kMargin, kFloor, kCeiling);
}

} // namespace work
