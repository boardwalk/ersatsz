// Checks the work that is spread over frames: tasks on other threads, the time
// allowed each frame, the order in which kinds of work get their turn, and the
// log lines for a long frame.

#include "common/check.h"
#include "files/files.h"
#include "logging/logging.h"
#include "work/work.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>

namespace {

using check::expect;

struct Gate {
    std::mutex mutex;
    std::condition_variable opened;
    bool open = false;
    std::size_t waiting = 0;

    void wait() {
        std::unique_lock lock(mutex);
        waiting += 1;
        opened.notify_all();
        opened.wait(lock, [this] { return open; });
    }
    void wait_for_jobs(std::size_t count) {
        std::unique_lock lock(mutex);
        opened.wait(lock, [this, count] { return waiting >= count; });
    }
    void open_gate() {
        {
            const std::scoped_lock lock(mutex);
            open = true;
        }
        opened.notify_all();
    }
};

void check_tasks() {
    expect(work::count_threads() >= 1, "there is at least one worker thread");
    std::vector<work::Task<int>> squares;
    squares.reserve(200);
    for (int i = 0; i < 200; ++i) {
        squares.push_back(work::start_task([i] { return i * i; }));
    }
    bool right = true;
    for (int i = 0; i < 200; ++i) {
        right = right && squares.at(static_cast<std::size_t>(i)).take() == i * i;
    }
    expect(right, "every one of many tasks returns its result");
    expect(!squares.front().is_started() && !squares.front().is_ready(),
           "a task has no result after it is taken");

    work::Task<int> thrower = work::start_task([] -> int { throw std::runtime_error("no"); });
    bool thrown = false;
    try {
        static_cast<void>(thrower.take());
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    expect(thrown, "an exception in a task is thrown again when its result is taken");

    // Every thread is held at a gate, so one more task cannot start.
    Gate gate;
    std::atomic<std::size_t> finished{0};
    std::vector<work::Task<int>> held;
    held.reserve(work::count_threads());
    for (std::size_t i = 0; i < work::count_threads(); ++i) {
        held.push_back(work::start_task([&gate, &finished] {
            gate.wait();
            finished += 1;
            return 1;
        }));
    }
    gate.wait_for_jobs(work::count_threads());
    std::atomic<bool> begun{false};
    work::Task<int> late = work::start_task([&begun] {
        begun = true;
        return 2;
    });
    expect(late.is_started() && !late.is_ready() && !held.front().is_ready(),
           "a task is not ready while it is queued or running");
    late.cancel();
    expect(!late.is_started(), "dropping a task clears it");
    gate.open_gate();
    held.clear();
    expect(finished == work::count_threads(), "dropping a running task waits for it to finish");
    // This task was queued last, so the ones before it have had their turn.
    expect(work::start_task([] { return 3; }).take() == 3 && !begun,
           "a task dropped before it started never runs");
}

const work::Kind kLight("check.light");
const work::Kind kHeavy("check.heavy");

constexpr double kPeriod = 16.0;

std::uint64_t count_frame() {
    static std::uint64_t frames = 0;
    return ++frames;
}

// `own` is the main thread's own work and `spread` the work done a little each
// frame.
void finish_frame(double own, double spread = 0.0, double length = kPeriod) {
    work::finish_frame({
        .number = count_frame(),
        .length = length,
        .waiting = length - own - spread,
        .ticks = own / 2.0,
        .period = kPeriod,
    });
}

bool is_near(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

void check_loops() {
    constexpr std::size_t kCount = 2000;
    std::vector<std::atomic<int>> calls(kCount);
    std::vector<std::atomic<int>> in_lane(work::kMaxLanes);
    std::atomic<bool> shared_lane{false};
    std::atomic<bool> bad_lane{false};
    work::run_for_each(kCount, [&](std::size_t index) {
        const std::size_t lane = work::get_lane();
        if (lane >= work::kMaxLanes) {
            bad_lane = true;
            return;
        }
        if (in_lane[lane].fetch_add(1) != 0) {
            shared_lane = true;
        }
        calls[index] += 1;
        in_lane[lane] -= 1;
    });
    expect(std::ranges::all_of(calls, [](const std::atomic<int>& each) { return each == 1; }),
           "a loop calls its job once for every index");
    expect(!bad_lane && !shared_lane, "no two threads of a loop are in the same lane");
    expect(work::get_lane() == 0, "outside a loop the lane is 0");

    std::atomic<int> inner_calls{0};
    std::atomic<bool> changed_lane{false};
    work::run_for_each(8, [&](std::size_t) {
        const std::size_t lane = work::get_lane();
        work::run_for_each(5, [&](std::size_t) {
            inner_calls += 1;
            if (work::get_lane() != lane) {
                changed_lane = true;
            }
        });
    });
    expect(inner_calls == 40 && !changed_lane, "a loop inside another runs on its own thread");

    int alone = 0;
    work::run_for_each(1, [&](std::size_t index) { alone += static_cast<int>(index) + 1; });
    work::run_for_each(0, [&](std::size_t) { alone += 100; });
    expect(alone == 1, "a loop of one index runs it, and a loop of none does nothing");
}

void check_allowance() {
    work::add_time(kHeavy, 50.0);
    expect(work::can_begin(kLight) && work::can_begin(kHeavy),
           "without pacing every item may begin, whatever has been spent");
    finish_frame(1.0, 50.0);

    // Leaves an allowance of 4. An item of the light kind costs 1.5.
    work::set_paced(true);
    expect(is_near(work::get_allowance(), 0.5), "with pacing the allowance starts at its minimum");
    for (int i = 0; i < 8; ++i) {
        finish_frame(11.0);
    }
    expect(is_near(work::get_allowance(), kPeriod - 11.0 - 1.0),
           "the allowance is the time the frames leave free, less a margin");
    finish_frame(13.0);
    expect(is_near(work::get_allowance(), kPeriod - 13.0 - 1.0),
           "the allowance follows the slowest of the last few frames");
    for (int i = 0; i < 7; ++i) {
        finish_frame(11.0);
    }
    expect(is_near(work::get_allowance(), 2.0),
           "a slow frame counts while it is among the last few");
    finish_frame(11.0);
    expect(is_near(work::get_allowance(), 4.0), "a slow frame stops counting after the last few");
    for (int i = 0; i < 8; ++i) {
        finish_frame(1.0);
    }
    expect(is_near(work::get_allowance(), 8.0), "the allowance is never above its maximum");
    for (int i = 0; i < 8; ++i) {
        finish_frame(30.0, 0.0, 32.0);
    }
    expect(is_near(work::get_allowance(), 0.5), "the allowance is never below its minimum");
}

void check_item_order() {
    work::set_paced(true);
    for (int i = 0; i < 8; ++i) {
        finish_frame(11.0);
    }
    for (int i = 0; i < 8; ++i) {
        expect(work::can_begin(kLight), "the first item of a frame may begin");
        work::add_time(kLight, 1.5);
        finish_frame(11.0, 1.5);
    }
    int begun = 0;
    while (begun < 10 && work::can_begin(kLight)) {
        work::add_time(kLight, 1.5);
        begun += 1;
    }
    expect(begun == 2, "items may begin while the cost of their kind fits in the allowance");
    finish_frame(11.0, 3.0);

    // The one heavy item so far cost more than the allowance.
    expect(work::can_begin(kHeavy), "an item that costs more than the allowance may begin a frame");
    work::add_time(kHeavy, 20.0);
    finish_frame(11.0, 20.0);
    for (int i = 0; i < 8; ++i) {
        finish_frame(11.0);
    }
    bool turned_away = true;
    for (int i = 0; i < 4; ++i) {
        turned_away = turned_away && work::can_begin(kLight);
        work::add_time(kLight, 1.5);
        turned_away = turned_away && !work::can_begin(kHeavy);
        finish_frame(11.0, 1.5);
    }
    expect(turned_away,
           "an expensive item is refused in a frame that has already begun another kind");
    expect(work::can_begin(kLight), "the cheap kind still goes first");
    work::add_time(kLight, 1.5);
    expect(work::can_begin(kHeavy),
           "a kind refused for four frames in a row may begin an item at any cost");
    work::add_time(kHeavy, 20.0);
    expect(!work::can_begin(kHeavy), "it may begin only one item that way");
    finish_frame(11.0, 21.5);
    static_cast<void>(work::can_begin(kLight));
    work::add_time(kLight, 1.5);
    expect(!work::can_begin(kHeavy), "a kind that had its turn waits again");
    finish_frame(11.0, 1.5);
}

std::string read_file(const std::filesystem::path& file) {
    return files::read(file).value_or("");
}

void check_long_frame_log(const std::filesystem::path& file) {
    const logging::Tag log("check");
    expect(logging::write_to_file(file), "the log is written to a file");
    work::set_paced(true);
    for (int i = 0; i < 150; ++i) {
        finish_frame(5.0);
    }
    static_cast<void>(work::can_begin(kLight));
    work::add_time(kLight, 2.5);
    const std::uint64_t slow = count_frame();
    work::finish_frame({
        .number = slow,
        .length = 160.0,
        .waiting = 1.0,
        .ticks = 140.0,
        .period = kPeriod,
    });
    for (int i = 0; i < 170; ++i) {
        finish_frame(5.0);
    }
    // An error flushes the lines before it.
    logging::log_error(log, "the last");
    const std::string text = read_file(file);
    const std::string line = " info  work: frame " + std::to_string(slow) + " took 160.0 ms";
    const std::size_t at = text.find(line);
    expect(at != std::string::npos, "the longest frame is logged if it was long");
    const std::string rest =
        at == std::string::npos ? "" : text.substr(at, text.find('\n', at) - at);
    expect(rest.contains("other work on the main thread 156.5") && rest.contains("took 140.0") &&
               rest.contains("check.light 2.5") && rest.contains("waiting 1.0"),
           "the log lists each kind of work, other work on the main thread, the waiting and the "
           "ticks");
    const std::size_t lines = static_cast<std::size_t>(std::ranges::count(text, '\n'));
    for (int i = 0; i < 400; ++i) {
        finish_frame(5.0);
    }
    logging::log_error(log, "the very last");
    const std::string after = read_file(file);
    expect(static_cast<std::size_t>(std::ranges::count(after, '\n')) == lines + 1,
           "nothing is logged when no frame was long");
}

int run() {
    check_tasks();
    check_loops();
    check_allowance();
    check_item_order();
    const check::Folder folder("workcheck");
    check_long_frame_log(folder / "check.log");
    return check::print_summary("ersatsz-workcheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
