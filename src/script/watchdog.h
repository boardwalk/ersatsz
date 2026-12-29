#pragma once

#include "lua.h"

#include <atomic>
#include <cstdint>

namespace script {

// Finds scripts that never end. A thread looks twice a second, and sets the interrupt function
// of a state that is stuck. Luau looks for one at each loop anyway, so this costs no time.
class Watched {
public:
    using Interrupt = void (*)(lua_State* L, int gc);

    Watched(lua_State* state, Interrupt interrupt);
    ~Watched();
    Watched(const Watched&) = delete;
    Watched& operator=(const Watched&) = delete;
    Watched(Watched&&) = delete;
    Watched& operator=(Watched&&) = delete;

    void set_limit(double seconds);

    // Exists while a script runs. One script can start another in the same state.
    class Run {
    public:
        explicit Run(Watched& watched) : watched_(watched) {
            watched_.count_run(watched_.depth_ == 0);
            watched_.depth_ += 1;
        }
        ~Run() {
            watched_.depth_ -= 1;
            watched_.count_run(watched_.depth_ == 0);
        }
        Run(const Run&) = delete;
        Run& operator=(const Run&) = delete;
        Run(Run&&) = delete;
        Run& operator=(Run&&) = delete;

    private:
        Watched& watched_;
    };

    // Only for the watching thread.
    void check_run();

private:
    void count_run(bool is_outermost) {
        if (is_outermost) {
            runs_.store(runs_.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
        }
    }

    lua_State* state_;
    Interrupt interrupt_;
    int depth_ = 0;
    // Goes up as a script starts and as it ends, so it is odd while one runs.
    std::atomic<std::uint64_t> runs_ = 0;
    std::atomic<int> most_looks_;
    // The run that was seen last, and how often.
    std::uint64_t seen_ = 0;
    int looks_ = 0;
};

} // namespace script
