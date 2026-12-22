#include "fault/fault.h"

#include "logging/logging.h"

#include <array>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <string>

#include <dlfcn.h>
#include <execinfo.h>
#include <unistd.h>
// macOS refuses <ucontext.h> without _XOPEN_SOURCE, for its old routines;
// the type a signal's context is comes on its own from here.
#ifdef __APPLE__
#include <sys/ucontext.h>
#else
#include <ucontext.h>
#endif

namespace fault {
namespace {

// The tag of what is said here, made when it is first wanted: not as the
// program starts, so that the log's filter is read when the program says.
const logging::Tag& tag() {
    static const logging::Tag made("fault");
    return made;
}

// The signals a program gets when it crashes, and what each means.
struct Fatal {
    int number;
    std::string_view name;
    std::string_view meaning;
};
constexpr std::array kFatal = {
    Fatal{.number = SIGSEGV, .name = "SIGSEGV", .meaning = "memory it may not touch"},
    Fatal{.number = SIGBUS, .name = "SIGBUS", .meaning = "memory that is not there"},
    Fatal{.number = SIGILL, .name = "SIGILL", .meaning = "an instruction it cannot run"},
    Fatal{.number = SIGFPE, .name = "SIGFPE", .meaning = "arithmetic that cannot be done"},
    Fatal{.number = SIGABRT, .name = "SIGABRT", .meaning = "it was stopped by abort"},
};

// The most frames of a trace written.
constexpr int kMostFrames = 64;

// A line put together where nothing may be allocated: in the handler of a
// signal, which may have come in the middle of an allocation.
class Line {
public:
    Line& operator<<(std::string_view text) {
        for (const char letter : text) {
            if (length_ < text_.size()) {
                text_.at(length_++) = letter;
            }
        }
        return *this;
    }

    // In hexadecimal, with 0x before it.
    Line& hex(std::uintptr_t number) {
        std::array<char, 2 + (2 * sizeof number)> digits{};
        std::size_t at = digits.size();
        do {
            digits.at(--at) = "0123456789abcdef"[number & 0xFU];
            number >>= 4U;
        } while (number != 0);
        digits.at(--at) = 'x';
        digits.at(--at) = '0';
        return *this << std::string_view(&digits.at(at), digits.size() - at);
    }

    Line& decimal(unsigned number) {
        std::array<char, 10> digits{};
        std::size_t at = digits.size();
        do {
            digits.at(--at) = static_cast<char>('0' + (number % 10));
            number /= 10;
        } while (number != 0);
        return *this << std::string_view(&digits.at(at), digits.size() - at);
    }

    // Written whole, with the end of the line, to each descriptor given.
    void to(int log) {
        *this << "\n";
        write_all(log);
        if (log != STDERR_FILENO) {
            write_all(STDERR_FILENO);
        }
        length_ = 0;
    }

private:
    void write_all(int descriptor) const {
        std::size_t done = 0;
        while (done < length_) {
            const ssize_t wrote = ::write(descriptor, &text_.at(done), length_ - done);
            if (wrote <= 0) {
                return;
            }
            done += static_cast<std::size_t>(wrote);
        }
    }

    std::array<char, 1024> text_{};
    std::size_t length_ = 0;
};

// The instruction the thread was stopped at by the signal.
std::uintptr_t stopped_at(const void* context) {
    const auto* stopped = static_cast<const ucontext_t*>(context);
#if defined(__APPLE__) && defined(__aarch64__)
    return stopped->uc_mcontext->__ss.__pc;
#elif defined(__APPLE__)
    return stopped->uc_mcontext->__ss.__rip;
#elif defined(__aarch64__)
    return stopped->uc_mcontext.pc;
#else
    return static_cast<std::uintptr_t>(stopped->uc_mcontext.gregs[REG_RIP]);
#endif
}

// Where the program was, innermost first, from the instruction it stopped
// at: the frames of the handler itself are left out, so the first is that
// instruction and each after it where a call returns to. For each, the file
// of the program or library it is in and how far into it, which
// llvm-symbolizer turns into a function and a line (tools/symbolize.py).
void write_trace(int log, std::uintptr_t stopped) {
    std::array<void*, kMostFrames> frames{};
    const auto count = static_cast<std::size_t>(backtrace(frames.data(), kMostFrames));
    std::size_t first = 0;
    while (first < count && reinterpret_cast<std::uintptr_t>(frames.at(first)) != stopped) {
        ++first;
    }
    // Not found, which should not be: all of it, the handler's too.
    if (first == count) {
        first = 0;
    }
    Line line;
    line << "crash: where it was, innermost first:";
    line.to(log);
    for (std::size_t frame = first; frame < count; ++frame) {
        const auto address = reinterpret_cast<std::uintptr_t>(frames.at(frame));
        line << "crash:   #";
        line.decimal(static_cast<unsigned>(frame - first));
        Dl_info info{};
        if (dladdr(frames.at(frame), &info) != 0 && info.dli_fname != nullptr) {
            line << " \"" << info.dli_fname << "\" ";
            line.hex(address - reinterpret_cast<std::uintptr_t>(info.dli_fbase));
        } else {
            line << " ";
            line.hex(address);
        }
        line.to(log);
    }
}

// A second stack for the handler, so that it can run when the thread ran
// out of its own. Only the main thread's.
std::array<char, std::size_t{64} * 1024> spare_stack;

void on_signal(int number, siginfo_t* info, void* context) {
    // A second failure, in another thread, while the first is being told,
    // waits for the program to be stopped.
    static std::atomic<bool> telling{false};
    if (telling.exchange(true)) {
        while (true) {
            pause();
        }
    }
    const int log = logging::flush();
    Line line;
    line << "crash: the program crashed: ";
    for (const Fatal& fatal : kFatal) {
        if (fatal.number == number) {
            line << fatal.meaning << " (" << fatal.name << ")";
        }
    }
    if (number != SIGABRT) {
        line << ", at ";
        line.hex(reinterpret_cast<std::uintptr_t>(info->si_addr));
    }
    line.to(log);
    write_trace(log, stopped_at(context));
    // Stopped as it would have been, now that what it was doing is said.
    static_cast<void>(std::signal(number, SIG_DFL));
    static_cast<void>(std::raise(number));
}

void on_terminate() noexcept {
    if (const std::exception_ptr thrown = std::current_exception()) {
        try {
            std::rethrow_exception(thrown);
        } catch (const std::exception& error) {
            logging::error(tag(), "an exception was not caught: {}", error.what());
        } catch (...) {
            logging::error(tag(), "an exception was not caught");
        }
    } else {
        logging::error(tag(), "the program was ended by std::terminate");
    }
    std::abort();
}

} // namespace

void watch() {
    // The first trace loads what backtrace needs, which allocates: done now,
    // not in a handler.
    std::array<void*, 1> first{};
    static_cast<void>(backtrace(first.data(), 1));

    stack_t spare{};
    spare.ss_sp = spare_stack.data();
    spare.ss_size = spare_stack.size();
    static_cast<void>(sigaltstack(&spare, nullptr));

    struct sigaction action{};
    action.sa_sigaction = on_signal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (const Fatal& fatal : kFatal) {
        static_cast<void>(sigaction(fatal.number, &action, nullptr));
    }
    std::set_terminate(on_terminate);
}

void failed(std::string_view condition, std::source_location where, std::string_view why) noexcept {
    logging::error(tag(), "{}:{}: {} does not hold: {}", where.file_name(), where.line(), condition,
                   why);
    std::abort();
}

} // namespace fault
