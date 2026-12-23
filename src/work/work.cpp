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

class Pool {
public:
    Pool() {
        // Leaves one processor for the main thread.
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

    void add(std::function<void()> job) {
        {
            const std::scoped_lock lock(mutex_);
            waiting_.push_back(std::move(job));
        }
        wake_.notify_one();
    }

    [[nodiscard]] std::size_t count_threads() const {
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

Pool& get_pool() {
    static Pool all;
    return all;
}

// All times are in milliseconds.
constexpr double kMinAllowance = 0.5;
constexpr double kMaxAllowance = 8.0;
constexpr double kMargin = 1.0;

constexpr std::size_t kFramesRemembered = 8;
// Keeps the allowance at its minimum until frames have been measured.
constexpr double kUnmeasured = 1e9;

constexpr int kMaxFramesTurnedAway = 4;

constexpr double kLogInterval = 5000.0;
constexpr double kLongFrameRatio = 1.5;

struct KindTimes {
    const char* name = "";
    double this_frame = 0.0;
    bool was_turned_away = false;
    bool has_begun = false;
    double item_cost = 0.0;
    std::uint64_t item_count = 0;
    int frames_turned_away = 0;
    // Since the last log message.
    double total = 0.0;
    double max = 0.0;
};

struct FrameTotals {
    std::uint64_t frames = 0;
    double length = 0.0;
    double own_work = 0.0;
    double waiting = 0.0;
    double spread_work = 0.0;
    double max_spread_work = 0.0;
    double allowance = 0.0;
    std::uint64_t frames_over_allowance = 0;
    FrameTimes longest;
    double longest_own_work = 0.0;
    double longest_spread_work = 0.0;
    std::string longest_kinds;
};

struct State {
    std::vector<KindTimes> kinds;
    bool paced = false;
    double allowance = kMinAllowance;
    std::array<double, kFramesRemembered> own_work{};
    std::size_t next_own_work = 0;
    FrameTotals totals;

    State() {
        own_work.fill(kUnmeasured);
    }
};

State& get_state() {
    ERSATSZ_ASSERT(fault::is_on_main_thread(),
                   "the allowance and the kinds are the main thread's alone");
    static State all;
    return all;
}

double get_time_spent(const State& all) {
    double sum = 0.0;
    for (const KindTimes& kind : all.kinds) {
        sum += kind.this_frame;
    }
    return sum;
}

std::string describe_kinds(const State& all) {
    std::string words;
    for (const KindTimes& kind : all.kinds) {
        if (kind.this_frame > 0.0) {
            words +=
                std::format("{}{} {:.1f}", words.empty() ? "" : ", ", kind.name, kind.this_frame);
        }
    }
    return words;
}

void log_totals(State& all) {
    FrameTotals& totals = all.totals;
    const auto get_average = [&totals](double sum) {
        return sum / static_cast<double>(totals.frames);
    };
    if (kLog.is_enabled(logging::Level::Debug)) {
        std::string kinds;
        for (const KindTimes& kind : all.kinds) {
            if (kind.total > 0.0) {
                kinds += std::format("; {} {:.2f}, at most {:.1f}", kind.name,
                                     get_average(kind.total), kind.max);
            }
        }
        logging::log_debug(
            kLog,
            "{} frames of {:.1f} ms: the main thread's own work {:.1f}, waiting {:.1f}, "
            "work spread over frames {:.2f}, at most {:.1f}, of {:.1f} allowed, and "
            "over that {} times{}",
            totals.frames, get_average(totals.length), get_average(totals.own_work),
            get_average(totals.waiting), get_average(totals.spread_work), totals.max_spread_work,
            get_average(totals.allowance), totals.frames_over_allowance, kinds);
    }
    // Compares with the average too, because a hidden window is drawn rarely.
    const FrameTimes& longest = totals.longest;
    if (longest.period > 0.0 &&
        longest.length > kLongFrameRatio * std::max(longest.period, get_average(totals.length))) {
        logging::log_info(kLog,
                          "frame {} took {:.1f} ms: work spread over frames {:.1f}{}{}{}, the main "
                          "thread's other work {:.1f}, waiting {:.1f}; the ticks in it took {:.1f}",
                          longest.number, longest.length, totals.longest_spread_work,
                          totals.longest_kinds.empty() ? "" : " (", totals.longest_kinds,
                          totals.longest_kinds.empty() ? "" : ")", totals.longest_own_work,
                          longest.waiting, longest.ticks);
    }
    totals = {};
    for (KindTimes& kind : all.kinds) {
        kind.total = 0.0;
        kind.max = 0.0;
    }
}

} // namespace

void run_in_background(std::function<void()> job) {
    get_pool().add(std::move(job));
}

std::size_t count_threads() {
    return get_pool().count_threads();
}

Kind::Kind(const char* name) noexcept : name_(name) {
    try {
        State& all = get_state();
        index_ = all.kinds.size();
        all.kinds.push_back({.name = name});
    } catch (const std::exception&) {
        index_ = 0;
    }
}

std::uint64_t begin_zone([[maybe_unused]] const Kind& kind) noexcept {
#ifdef TRACY_ENABLE
    constexpr std::string_view kFile = __FILE__;
    constexpr std::string_view kFunction = "work::ItemTimer";
    const std::uint64_t place = ___tracy_alloc_srcloc_name(
        __LINE__, kFile.data(), kFile.size(), kFunction.data(), kFunction.size(), kind.get_name(),
        std::strlen(kind.get_name()), 0);
    const TracyCZoneCtx zone = ___tracy_emit_zone_begin_alloc(place, 1);
    return (std::uint64_t{zone.id} << 1U) | (zone.active != 0 ? 1U : 0U);
#else
    return 0;
#endif
}

void end_zone([[maybe_unused]] std::uint64_t zone) noexcept {
#ifdef TRACY_ENABLE
    ___tracy_emit_zone_end(TracyCZoneCtx{.id = static_cast<std::uint32_t>(zone >> 1U),
                                         .active = static_cast<std::int32_t>(zone & 1U)});
#endif
}

bool can_begin(const Kind& kind) noexcept {
    State& all = get_state();
    if (kind.get_index() >= all.kinds.size()) {
        return true;
    }
    KindTimes& times = all.kinds[kind.get_index()];
    const double so_far = get_time_spent(all);
    if (!all.paced || so_far <= 0.0 || so_far + times.item_cost <= all.allowance ||
        (times.frames_turned_away >= kMaxFramesTurnedAway && !times.has_begun)) {
        times.has_begun = true;
        return true;
    }
    times.was_turned_away = true;
    return false;
}

void add_time(const Kind& kind, double milliseconds) noexcept {
    State& all = get_state();
    if (kind.get_index() >= all.kinds.size()) {
        return;
    }
    KindTimes& times = all.kinds[kind.get_index()];
    times.this_frame += milliseconds;
    times.has_begun = true;
    // An average that follows the last few items.
    times.item_count += 1;
    times.item_cost +=
        (milliseconds - times.item_cost) /
        static_cast<double>(std::min<std::uint64_t>(times.item_count, kFramesRemembered));
}

void set_paced(bool paced) noexcept {
    State& all = get_state();
    all.paced = paced;
    all.allowance = kMinAllowance;
    all.own_work.fill(kUnmeasured);
    all.next_own_work = 0;
    for (KindTimes& kind : all.kinds) {
        kind.this_frame = 0.0;
        kind.was_turned_away = false;
        kind.has_begun = false;
    }
}

double get_allowance() noexcept {
    return get_state().allowance;
}

void finish_frame(const FrameTimes& frame) noexcept {
    State& all = get_state();
    const double spread_work = get_time_spent(all);
    const double own_work = std::max(frame.length - frame.waiting - spread_work, 0.0);
    try {
        FrameTotals& totals = all.totals;
        totals.frames += 1;
        totals.length += frame.length;
        totals.own_work += own_work;
        totals.waiting += frame.waiting;
        totals.spread_work += spread_work;
        totals.max_spread_work = std::max(totals.max_spread_work, spread_work);
        totals.allowance += all.allowance;
        totals.frames_over_allowance += all.paced && spread_work > all.allowance + 0.5 ? 1 : 0;
        if (frame.length > totals.longest.length) {
            totals.longest = frame;
            totals.longest_own_work = own_work;
            totals.longest_spread_work = spread_work;
            totals.longest_kinds = describe_kinds(all);
        }
        for (KindTimes& kind : all.kinds) {
            kind.total += kind.this_frame;
            kind.max = std::max(kind.max, kind.this_frame);
        }
        if (totals.length >= kLogInterval) {
            log_totals(all);
        }
        all.own_work.at(all.next_own_work) = own_work;
        all.next_own_work = (all.next_own_work + 1) % kFramesRemembered;
    } catch (const std::exception&) {
        all.totals = {};
    }
    for (KindTimes& kind : all.kinds) {
        kind.frames_turned_away =
            kind.was_turned_away && !kind.has_begun ? kind.frames_turned_away + 1 : 0;
        kind.this_frame = 0.0;
        kind.was_turned_away = false;
        kind.has_begun = false;
    }
    all.allowance = std::clamp(frame.period - *std::ranges::max_element(all.own_work) - kMargin,
                               kMinAllowance, kMaxAllowance);
}

} // namespace work
