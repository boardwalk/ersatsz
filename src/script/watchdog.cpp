#include "script/watchdog.h"

#include <chrono>
#include <cmath>
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace script {

namespace {

constexpr double kSecondsBetweenLooks = 0.5;
constexpr double kLimit = 10.0; // seconds

int convert_to_looks(double seconds) {
    return static_cast<int>(std::ceil(seconds / kSecondsBetweenLooks));
}

// The thread that looks at all states. It starts with the first of them.
class Watchdog {
public:
    Watchdog() : thread_([this] { run(); }) {}
    ~Watchdog() {
        {
            const std::scoped_lock lock(mutex_);
            stopping_ = true;
        }
        wake_.notify_all();
        thread_.join();
    }
    Watchdog(const Watchdog&) = delete;
    Watchdog& operator=(const Watchdog&) = delete;
    Watchdog(Watchdog&&) = delete;
    Watchdog& operator=(Watchdog&&) = delete;

    void add(Watched& watched) {
        const std::scoped_lock lock(mutex_);
        all_.push_back(&watched);
    }
    void remove(const Watched& watched) {
        const std::scoped_lock lock(mutex_);
        std::erase(all_, &watched);
    }

private:
    // Counts looks and reads no clock, so a computer that sleeps or a debugger that stops
    // the program does not count as time.
    void run() {
        const std::chrono::duration<double> pause(kSecondsBetweenLooks);
        std::unique_lock lock(mutex_);
        while (!wake_.wait_for(lock, pause, [this] { return stopping_; })) {
            for (Watched* each : all_) {
                each->check_run();
            }
        }
    }

    std::mutex mutex_;
    std::condition_variable wake_;
    bool stopping_ = false;
    std::vector<Watched*> all_;
    std::thread thread_; // last, because it uses the others
};

Watchdog& get_watchdog() {
    static Watchdog watchdog;
    return watchdog;
}

} // namespace

Watched::Watched(lua_State* state, Interrupt interrupt)
    : state_(state), interrupt_(interrupt), most_looks_(convert_to_looks(kLimit)) {
    get_watchdog().add(*this);
}

Watched::~Watched() {
    get_watchdog().remove(*this);
}

void Watched::set_limit(double seconds) {
    most_looks_ = convert_to_looks(seconds);
}

void Watched::check_run() {
    const std::uint64_t run = runs_.load(std::memory_order_relaxed);
    const bool is_running = run % 2 == 1;
    looks_ = is_running && run == seen_ ? looks_ + 1 : 0;
    seen_ = run;
    if (looks_ >= most_looks_) {
        // Luau allows any thread to set this one.
        std::atomic_ref(lua_callbacks(state_)->interrupt).store(interrupt_);
    }
}

} // namespace script
