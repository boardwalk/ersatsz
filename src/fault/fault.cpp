#include "fault/fault.h"

#include "logging/logging.h"

#include <array>
#include <atomic>
#include <csignal>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <io.h>

#include <algorithm>
#else
#include <dlfcn.h>
#include <execinfo.h>
#include <unistd.h>
#ifdef __APPLE__
#include <sys/ucontext.h>
#else
#include <ucontext.h> // IWYU pragma: keep
#endif
#endif

namespace fault {
namespace {

// Made on first use, so that the log reads its settings first.
const logging::Tag& get_tag() {
    static const logging::Tag fault_tag("fault");
    return fault_tag;
}

// The first call comes from a global, before main().
std::thread::id get_main_thread() noexcept {
    static const std::thread::id first_thread = std::this_thread::get_id();
    return first_thread;
}
[[maybe_unused]] const std::thread::id kMainThread = get_main_thread();

constexpr int kMaxFrames = 64;

constexpr int kStandardError = 2;

// Never allocates, because a signal can arrive during an allocation.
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

    Line& add_hex(std::uintptr_t number) {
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

    Line& add_decimal(unsigned number) {
        std::array<char, 10> digits{};
        std::size_t at = digits.size();
        do {
            digits.at(--at) = static_cast<char>('0' + (number % 10));
            number /= 10;
        } while (number != 0);
        return *this << std::string_view(&digits.at(at), digits.size() - at);
    }

    // Also writes to the terminal.
    void write_to(int log) {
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

struct Fatal {
    int number;
    std::string_view name;
    std::string_view meaning;
};
constexpr std::array kFatal = {
    Fatal{.number = SIGSEGV, .name = "SIGSEGV", .meaning = "invalid memory access"},
    Fatal{.number = SIGBUS, .name = "SIGBUS", .meaning = "memory that does not exist"},
    Fatal{.number = SIGILL, .name = "SIGILL", .meaning = "invalid instruction"},
    Fatal{.number = SIGFPE, .name = "SIGFPE", .meaning = "invalid arithmetic"},
    Fatal{.number = SIGABRT, .name = "SIGABRT", .meaning = "abort was called"},
    // The standard library's checks stop an ARM Mac with this one, and others with SIGILL.
    Fatal{.number = SIGTRAP, .name = "SIGTRAP", .meaning = "a failed check"},
};

std::uintptr_t get_crash_address(const void* context) {
    const auto* stopped = static_cast<const ucontext_t*>(context);
#if defined(__APPLE__) && defined(__aarch64__)
    return stopped->uc_mcontext->__ss.__pc;
#elifdef __APPLE__
    return stopped->uc_mcontext->__ss.__rip;
#elifdef __aarch64__
    return stopped->uc_mcontext.pc;
#else
    return static_cast<std::uintptr_t>(stopped->uc_mcontext.gregs[REG_RIP]);
#endif
}

// Leaves out the handler's own frames. tools/symbolize.py turns the output
// into functions and lines.
void write_trace(int log, std::uintptr_t stopped) {
    std::array<void*, kMaxFrames> frames{};
    const auto count = static_cast<std::size_t>(backtrace(frames.data(), kMaxFrames));
    std::size_t first = 0;
    while (first < count && reinterpret_cast<std::uintptr_t>(frames.at(first)) != stopped) {
        ++first;
    }
    // Not found, so write every frame.
    if (first == count) {
        first = 0;
    }
    Line line;
    line << "crash: call stack, innermost first:";
    line.write_to(log);
    for (std::size_t frame = first; frame < count; ++frame) {
        const auto address = reinterpret_cast<std::uintptr_t>(frames.at(frame));
        line << "crash:   #";
        line.add_decimal(static_cast<unsigned>(frame - first));
        Dl_info info{};
        if (dladdr(frames.at(frame), &info) != 0 && info.dli_fname != nullptr) {
            line << " \"" << info.dli_fname << "\" ";
            line.add_hex(address - reinterpret_cast<std::uintptr_t>(info.dli_fbase));
        } else {
            line << " ";
            line.add_hex(address);
        }
        line.write_to(log);
    }
}

// Lets the handler run after a stack overflow on the main thread.
// NOLINTNEXTLINE(cppcoreguidelines-avoid-non-const-global-variables): the system's to write.
std::array<char, std::size_t{64} * 1024> spare_stack;

void handle_signal(int number, siginfo_t* info, void* context) {
    // Only the first failure is reported. Other threads wait for the end.
    static std::atomic<bool> is_reporting{false};
    if (is_reporting.exchange(true)) {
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
        line.add_hex(reinterpret_cast<std::uintptr_t>(info->si_addr));
    }
    line.write_to(log);
    write_trace(log, get_crash_address(context));
    // Crashes again without the handler, for the system or a debugger.
    static_cast<void>(std::signal(number, SIG_DFL));
    static_cast<void>(std::raise(number));
}

#else

struct Fatal {
    DWORD code;
    std::string_view name;
    std::string_view meaning;
};
constexpr std::array kFatal = {
    Fatal{.code = EXCEPTION_ACCESS_VIOLATION,
          .name = "EXCEPTION_ACCESS_VIOLATION",
          .meaning = "invalid memory access"},
    Fatal{.code = EXCEPTION_IN_PAGE_ERROR,
          .name = "EXCEPTION_IN_PAGE_ERROR",
          .meaning = "memory that could not be loaded"},
    Fatal{.code = EXCEPTION_ILLEGAL_INSTRUCTION,
          .name = "EXCEPTION_ILLEGAL_INSTRUCTION",
          .meaning = "invalid instruction"},
    Fatal{.code = EXCEPTION_PRIV_INSTRUCTION,
          .name = "EXCEPTION_PRIV_INSTRUCTION",
          .meaning = "forbidden instruction"},
    Fatal{.code = EXCEPTION_INT_DIVIDE_BY_ZERO,
          .name = "EXCEPTION_INT_DIVIDE_BY_ZERO",
          .meaning = "division by zero"},
    Fatal{.code = EXCEPTION_STACK_OVERFLOW,
          .name = "EXCEPTION_STACK_OVERFLOW",
          .meaning = "stack overflow"},
};

// Writes the same format as on other systems.
void write_trace(int log, CONTEXT context) {
    Line line;
    line << "crash: call stack, innermost first:";
    line.write_to(log);
    for (unsigned frame = 0; frame < kMaxFrames && context.Rip != 0; ++frame) {
        const std::uintptr_t address = context.Rip;
        line << "crash:   #";
        line.add_decimal(frame);
        HMODULE module = nullptr;
        std::array<char, MAX_PATH> name{};
        if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                                   GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                               reinterpret_cast<LPCSTR>(address), &module) != 0 &&
            GetModuleFileNameA(module, name.data(), static_cast<DWORD>(name.size())) != 0) {
            line << " \"" << name.data() << "\" ";
            line.add_hex(address - reinterpret_cast<std::uintptr_t>(module));
        } else {
            line << " ";
            line.add_hex(address);
        }
        line.write_to(log);
        DWORD64 image = 0;
        PRUNTIME_FUNCTION function = RtlLookupFunctionEntry(context.Rip, &image, nullptr);
        if (function == nullptr) {
            // Functions without an entry only have a return address on the
            // stack.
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

// Only the first failure is reported. Other threads wait for the end.
int begin_report() {
    static std::atomic<bool> is_reporting{false};
    if (is_reporting.exchange(true)) {
        while (true) {
            Sleep(INFINITE);
        }
    }
    return logging::flush();
}

LONG WINAPI handle_exception(EXCEPTION_POINTERS* failure) {
    const int log = begin_report();
    const EXCEPTION_RECORD& record = *failure->ExceptionRecord;
    Line line;
    line << "crash: the program crashed: ";
    const auto* fatal = std::ranges::find(kFatal, record.ExceptionCode, &Fatal::code);
    if (fatal != kFatal.end()) {
        line << fatal->meaning << " (" << fatal->name << ")";
    } else {
        line << "Windows' exception ";
        line.add_hex(record.ExceptionCode);
    }
    if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
        line << ", at ";
        line.add_hex(record.ExceptionInformation[1]);
    }
    line.write_to(log);
    write_trace(log, *failure->ContextRecord);
    // Lets Windows or a debugger handle it as usual.
    return EXCEPTION_CONTINUE_SEARCH;
}

void handle_abort(int /*number*/) {
    const int log = begin_report();
    Line line;
    line << "crash: the program crashed: abort was called (SIGABRT)";
    line.write_to(log);
    CONTEXT context{};
    RtlCaptureContext(&context);
    write_trace(log, context);
    static_cast<void>(std::signal(SIGABRT, SIG_DFL));
    static_cast<void>(std::raise(SIGABRT));
}

#endif

void handle_terminate() noexcept {
    if (const std::exception_ptr thrown = std::current_exception()) {
        try {
            std::rethrow_exception(thrown);
        } catch (const std::exception& error) {
            logging::log_error(get_tag(), "uncaught exception: {}", error.what());
        } catch (...) {
            logging::log_error(get_tag(), "uncaught exception");
        }
    } else {
        logging::log_error(get_tag(), "the program called std::terminate");
    }
    std::abort();
}

} // namespace

void install_crash_handlers() {
#ifdef _WIN32
    // Leaves room to report a stack overflow.
    ULONG kept = 64 * 1024;
    static_cast<void>(SetThreadStackGuarantee(&kept));
    static_cast<void>(SetUnhandledExceptionFilter(handle_exception));
    static_cast<void>(std::signal(SIGABRT, handle_abort));
#else
    // The first backtrace allocates, so do it before any crash.
    std::array<void*, 1> first{};
    static_cast<void>(backtrace(first.data(), 1));

    stack_t spare{};
    spare.ss_sp = spare_stack.data();
    spare.ss_size = spare_stack.size();
    static_cast<void>(sigaltstack(&spare, nullptr));

    struct sigaction action{};
    action.sa_sigaction = handle_signal;
    action.sa_flags = SA_SIGINFO | SA_ONSTACK;
    sigemptyset(&action.sa_mask);
    for (const Fatal& fatal : kFatal) {
        static_cast<void>(sigaction(fatal.number, &action, nullptr));
    }
#endif
    std::set_terminate(handle_terminate);
}

void fail_assertion(std::string_view condition, std::source_location where,
                    std::string_view why) noexcept {
    logging::log_error(get_tag(), "{}:{}: assertion failed: {}: {}", where.file_name(),
                       where.line(), condition, why);
    std::abort();
}

bool is_on_main_thread() noexcept {
    return std::this_thread::get_id() == get_main_thread();
}

} // namespace fault
