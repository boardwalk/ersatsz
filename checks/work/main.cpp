// Checks the work that is kept from holding a frame up: that what is done
// aside comes back, is never begun once let go of before it began, and is
// waited for once it has; that with no pacing every item may begin; that
// paced, the allowance is what the frames leave spare, between its floor
// and its ceiling, and follows the worst of the last few frames; that an
// item is turned away when its kind's cost would take the frame past it,
// but never the first of a frame, nor a kind that has been turned away
// for several frames running; and that the log is told of a long frame,
// with what it was made of. Writes a file of its own under the system's
// temporary folder, which it takes away after.
//
//     ersatsz-workcheck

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
#include <fstream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <system_error>
#include <unistd.h>
#include <vector>

namespace {

int checks = 0;
int failures = 0;

void expect(bool ok, const char* what) {
    checks += 1;
    if (!ok) {
        failures += 1;
        std::printf("FAILED: %s\n", what);
    }
}

// Something jobs wait at until they are let through.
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
    // Until so many are waiting at it.
    void until(std::size_t count) {
        std::unique_lock lock(mutex);
        opened.wait(lock, [this, count] { return waiting >= count; });
    }
    void let_through() {
        {
            const std::scoped_lock lock(mutex);
            open = true;
        }
        opened.notify_all();
    }
};

void checks_aside() {
    expect(work::threads() >= 1, "there is a thread for work aside");
    std::vector<work::Aside<int>> squares;
    squares.reserve(200);
    for (int i = 0; i < 200; ++i) {
        squares.push_back(work::aside([i] { return i * i; }));
    }
    bool right = true;
    for (int i = 0; i < 200; ++i) {
        right = right && squares.at(static_cast<std::size_t>(i)).take() == i * i;
    }
    expect(right, "each of many jobs done aside gives back what it made");
    expect(!squares.front().valid() && !squares.front().ready(),
           "and once taken there is nothing more of it");

    work::Aside<int> thrower = work::aside([]() -> int { throw std::runtime_error("no"); });
    bool thrown = false;
    try {
        static_cast<void>(thrower.take());
    } catch (const std::runtime_error&) {
        thrown = true;
    }
    expect(thrown, "what a job throws is thrown where what it made is taken");

    // Every thread is held at a gate, so that one job more is not begun.
    Gate gate;
    std::atomic<std::size_t> finished{0};
    std::vector<work::Aside<int>> held;
    held.reserve(work::threads());
    for (std::size_t i = 0; i < work::threads(); ++i) {
        held.push_back(work::aside([&gate, &finished] {
            gate.wait();
            finished += 1;
            return 1;
        }));
    }
    gate.until(work::threads());
    std::atomic<bool> begun{false};
    work::Aside<int> late = work::aside([&begun] {
        begun = true;
        return 2;
    });
    expect(late.valid() && !late.ready() && !held.front().ready(),
           "a job is not ready while it waits or is being done");
    late.drop();
    expect(!late.valid(), "letting go of a job leaves nothing of it");
    gate.let_through();
    held.clear();
    expect(finished == work::threads(), "letting go of a job that is being done waits for it");
    // Whatever was waiting behind them has had its turn by the time this
    // one, asked for after, is made.
    expect(work::aside([] { return 3; }).take() == 3 && !begun,
           "and a job let go of before it began is never begun");
}

const work::Kind kLight("check.light");
const work::Kind kHeavy("check.heavy");

constexpr double kPeriod = 16.0;
std::uint64_t frames = 0;

// A frame of the usual length in which the main thread's own work was
// `own` and work done a little a frame took `spread`.
void frame(double own, double spread = 0.0, double length = kPeriod) {
    frames += 1;
    work::frame_over({
        .number = frames,
        .length = length,
        .waited = length - own - spread,
        .ticks = own / 2.0,
        .period = kPeriod,
    });
}

bool near(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

void checks_allowance() {
    work::took(kHeavy, 50.0);
    expect(work::may_begin(kLight) && work::may_begin(kHeavy),
           "with no pacing every item may begin, whatever has been spent");
    frame(1.0, 50.0);

    work::paced(true);
    expect(near(work::allowance(), 0.5), "paced, the allowance begins at its floor");
    for (int i = 0; i < 8; ++i) {
        frame(11.0);
    }
    expect(near(work::allowance(), kPeriod - 11.0 - 1.0),
           "and is what the frames leave spare, less a margin");
    frame(13.0);
    expect(near(work::allowance(), kPeriod - 13.0 - 1.0), "by the worst of the last few frames");
    for (int i = 0; i < 7; ++i) {
        frame(11.0);
    }
    expect(near(work::allowance(), 2.0), "for as long as that frame is among them");
    frame(11.0);
    expect(near(work::allowance(), 4.0), "and no longer");
    for (int i = 0; i < 8; ++i) {
        frame(1.0);
    }
    expect(near(work::allowance(), 8.0), "it is no more than its ceiling");
    for (int i = 0; i < 8; ++i) {
        frame(30.0, 0.0, 32.0);
    }
    expect(near(work::allowance(), 0.5), "nor less than its floor");
}

void checks_turns() {
    // An allowance of 4, and a light kind whose items cost 1.5.
    work::paced(true);
    for (int i = 0; i < 8; ++i) {
        frame(11.0);
    }
    for (int i = 0; i < 8; ++i) {
        expect(work::may_begin(kLight), "the first item of a frame may begin");
        work::took(kLight, 1.5);
        frame(11.0, 1.5);
    }
    int begun = 0;
    while (begun < 10 && work::may_begin(kLight)) {
        work::took(kLight, 1.5);
        begun += 1;
    }
    expect(begun == 2, "items begin while their kind's cost fits in what is left of the allowance");
    frame(11.0, 3.0);

    // A heavy kind, whose one item so far cost more than the allowance.
    expect(work::may_begin(kHeavy), "an item dearer than the allowance may begin a frame");
    work::took(kHeavy, 20.0);
    frame(11.0, 20.0);
    for (int i = 0; i < 8; ++i) {
        frame(11.0);
    }
    bool turned_away = true;
    for (int i = 0; i < 4; ++i) {
        turned_away = turned_away && work::may_begin(kLight);
        work::took(kLight, 1.5);
        turned_away = turned_away && !work::may_begin(kHeavy);
        frame(11.0, 1.5);
    }
    expect(turned_away, "but is turned away in a frame another kind has begun in");
    expect(work::may_begin(kLight), "the light kind still goes first");
    work::took(kLight, 1.5);
    expect(work::may_begin(kHeavy),
           "and a kind turned away for four frames running has an item begun whatever it costs");
    work::took(kHeavy, 20.0);
    expect(!work::may_begin(kHeavy), "one item, and no more");
    frame(11.0, 21.5);
    static_cast<void>(work::may_begin(kLight));
    work::took(kLight, 1.5);
    expect(!work::may_begin(kHeavy), "and it waits its turn again after");
    frame(11.0, 1.5);
}

std::string text_of(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

void checks_told(const std::filesystem::path& file) {
    const logging::Tag log("check");
    expect(logging::to(file), "the log is sent to a file");
    // Five seconds of frames, one of them long: of ten frames' length,
    // most of it the world's ticks, with some light work in it.
    work::paced(true);
    for (int i = 0; i < 150; ++i) {
        frame(5.0);
    }
    static_cast<void>(work::may_begin(kLight));
    work::took(kLight, 2.5);
    frames += 1;
    const std::uint64_t slow = frames;
    work::frame_over({
        .number = slow,
        .length = 160.0,
        .waited = 1.0,
        .ticks = 140.0,
        .period = kPeriod,
    });
    for (int i = 0; i < 170; ++i) {
        frame(5.0);
    }
    // An error is in the file at once; the lines before it with it.
    logging::error(log, "the last");
    const std::string text = text_of(file);
    const std::string line = " info  work: frame " + std::to_string(slow) + " took 160.0 ms";
    const std::size_t at = text.find(line);
    expect(at != std::string::npos, "the log is told of the longest frame, if it was long");
    const std::string rest =
        at == std::string::npos ? "" : text.substr(at, text.find('\n', at) - at);
    expect(rest.find("other work 156.5") != std::string::npos &&
               rest.find("took 140.0") != std::string::npos &&
               rest.find("check.light 2.5") != std::string::npos &&
               rest.find("waiting 1.0") != std::string::npos,
           "with what it was made of: each kind of work, the main thread's other work, the "
           "waiting and the ticks");
    // Five seconds more with no long frame say nothing.
    const std::size_t lines = static_cast<std::size_t>(std::ranges::count(text, '\n'));
    for (int i = 0; i < 400; ++i) {
        frame(5.0);
    }
    logging::error(log, "the very last");
    const std::string after = text_of(file);
    expect(static_cast<std::size_t>(std::ranges::count(after, '\n')) == lines + 1,
           "and of nothing when no frame was long");
}

int run() {
    checks_aside();
    checks_allowance();
    checks_turns();
    std::error_code failed;
    const std::filesystem::path file = std::filesystem::temp_directory_path(failed) /
                                       ("ersatsz-workcheck-" + std::to_string(getpid()) + ".log");
    checks_told(file);
    std::filesystem::remove(file, failed);
    std::printf("ersatsz-workcheck: %d of %d checks passed\n", checks - failures, checks);
    return failures == 0 ? 0 : 1;
}

} // namespace

int main() {
    try {
        return run();
    } catch (const std::exception& failure) {
        std::printf("FAILED: %s\n", failure.what());
        return 1;
    }
}
