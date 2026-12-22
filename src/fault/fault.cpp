#include "fault/fault.h"

#include "logging/logging.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <string>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <io.h>
#else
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
#endif

namespace fault {
namespace {

// The tag of what is said here, made when it is first wanted: not as the
// program starts, so that the log's filter is read when the program says.
const logging::Tag& tag() {
    static const logging::Tag made("fault");
    return made;
}

// The thread the program began on: the one that first asks, which is as the
// program starts, here or in whatever is made before this is.
std::thread::id main_thread() noexcept {
    static const std::thread::id began = std::this_thread::get_id();
    return began;
}
[[maybe_unused]] const std::thread::id kAsked = main_thread();

// The most frames of a trace written.
constexpr int kMostFrames = 64;

constexpr int kStandardError = 2;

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
        if (log != kStandardError) {
            write_all(kStandardError);
        }
        length_ = 0;
    }

private:
    void write_all(int descriptor) const {
        std::size_t done = 0;
        while (done < length_) {
#ifdef _WIN32
            const int wrote =
                _write(descriptor, &text_.at(done), static_cast<unsigned>(length_ - done));
#else
            const ssize_t wrote = ::write(descriptor, &text_.at(done), length_ - done);
#endif
            if (wrote <= 0) {
                return;
            }
            done += static_cast<std::size_t>(wrote);
        }
    }

    std::array<char, 1024> text_{};
    std::size_t length_ = 0;
};

#ifndef _WIN32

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
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): the system's to write.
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

#else

// The exceptions Windows raises when a program crashes, and what each means.
struct Fatal {
    DWORD code;
    std::string_view name;
    std::string_view meaning;
};
constexpr std::array kFatal = {
    Fatal{.code = EXCEPTION_ACCESS_VIOLATION,
          .name = "EXCEPTION_ACCESS_VIOLATION",
          .meaning = "memory it may not touch"},
    Fatal{.code = EXCEPTION_IN_PAGE_ERROR,
          .name = "EXCEPTION_IN_PAGE_ERROR",
          .meaning = "memory that is not there"},
    Fatal{.code = EXCEPTION_ILLEGAL_INSTRUCTION,
          .name = "EXCEPTION_ILLEGAL_INSTRUCTION",
          .meaning = "an instruction it cannot run"},
    Fatal{.code = EXCEPTION_PRIV_INSTRUCTION,
          .name = "EXCEPTION_PRIV_INSTRUCTION",
          .meaning = "an instruction it may not run"},
    Fatal{.code = EXCEPTION_INT_DIVIDE_BY_ZERO,
          .name = "EXCEPTION_INT_DIVIDE_BY_ZERO",
          .meaning = "arithmetic that cannot be done"},
    Fatal{.code = EXCEPTION_STACK_OVERFLOW,
          .name = "EXCEPTION_STACK_OVERFLOW",
          .meaning = "its stack ran out"},
};

// Where the program was, innermost first, from `context`: the instruction
// it stopped at, and each frame unwound from the one inside it by the
// tables a 64-bit Windows program carries, so each after the first is where
// a call returns to. For each, the file of the program or library it is in
// and how far into it, as elsewhere.
void write_trace(int log, CONTEXT context) {
    Line line;
    line << "crash: where it was, innermost first:";
    line.to(log);
    for (unsigned frame = 0; frame < kMostFrames && context.Rip != 0; ++frame) {
        const std::uintptr_t address = context.Rip;
        line << "crash:   #";
        line.decimal(frame);
        HMODULE module = nullptr;
        std::array<char, MAX_PATH> name{};
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(address), &module) != 0 &&
            GetModuleFileNameA(module, name.data(), static_cast<DWORD>(name.size())) != 0) {
            line << " \"" << name.data() << "\" ";
            line.hex(address - reinterpret_cast<std::uintptr_t>(module));
        } else {
            line << " ";
            line.hex(address);
        }
        line.to(log);
        DWORD64 image = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
        if (function == nullptr) {
            // A function that calls none keeps nothing on the stack but
            // where it returns to.
            context.Rip = *reinterpret_cast<const DWORD64*>(context.Rsp);
            context.Rsp += sizeof(DWORD64);
        } else {
            void* handler_data = nullptr;
            DWORD64 established = 0;
            RtlVirtualUnwind(UNW_FLAG_NHANDLER, image, context.Rip, function, &context,
                             &handler_data, &established, nullptr);
        }
    }
}

// The log to tell of a failure in, flushed; a second failure, in another
// thread, while the first is being told, waits for the program to be
// stopped.
int begin_telling() {
    static std::atomic<bool> telling{false};
    if (telling.exchange(true)) {
        while (true) {
            Sleep(INFINITE);
        }
    }
    return logging::flush();
}

LONG WINAPI on_exception(EXCEPTION_POINTERS* failure) {
    const int log = begin_telling();
    const EXCEPTION_RECORD& record = *failure->ExceptionRecord;
    Line line;
    line << "crash: the program crashed: ";
    const auto* fatal = std::ranges::find(kFatal, record.ExceptionCode, &Fatal::code);
    if (fatal != kFatal.end()) {
        line << fatal->meaning << " (" << fatal->name << ")";
    } else {
        line << "Windows' exception ";
        line.hex(record.ExceptionCode);
    }
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
        line << ", at ";
        line.hex(record.ExceptionInformation[1]);
    }
    line.to(log);
    write_trace(log, *failure->ContextRecord);
    // Stopped as it would have been, now that what it was doing is said.
    return EXCEPTION_CONTINUE_SEARCH;
}

void on_abort(int /*number*/) {
    const int log = begin_telling();
    Line line;
    line << "crash: the program crashed: it was stopped by abort (SIGABRT)";
    line.to(log);
    // From here, so the trace begins with this handler and abort.
    CONTEXT context{};
    RtlCaptureContext(&context);
    write_trace(log, context);
    static_cast<void>(std::signal(SIGABRT, SIG_DFL));
    static_cast<void>(std::raise(SIGABRT));
}

#endif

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
#ifdef _WIN32
    // Room kept on the main thread's stack for telling of it running out.
    ULONG kept = 64 * 1024;
    static_cast<void>(SetThreadStackGuarantee(&kept));
    static_cast<void>(SetUnhandledExceptionFilter(on_exception));
    static_cast<void>(std::signal(SIGABRT, on_abort));
#else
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
#endif
    std::set_terminate(on_terminate);
}

void failed(std::string_view condition, std::source_location where, std::string_view why) noexcept {
    logging::error(tag(), "{}:{}: {} does not hold: {}", where.file_name(), where.line(), condition,
                   why);
    std::abort();
}

bool on_main_thread() noexcept {
    return std::this_thread::get_id() == main_thread();
}

} // namespace fault
