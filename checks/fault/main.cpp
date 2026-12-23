// Checks the crash handlers (src/fault). For each way of failing, a child
// process logs a line and then fails. It must stop by the usual signal, and its
// log must hold the waiting line, the reason, and a trace into this program.

#include "common/check.h"
#include "fault/fault.h"
#include "files/files.h"
#include "logging/logging.h"
#include "settings/settings.h"

#include <csignal>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>

#include <sys/wait.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/prctl.h>
#endif

namespace {

using check::expect;

const logging::Tag kLog("faultcheck");

// Keeps the compiler from seeing that the pointer is null.
int read_through(const volatile int* where) {
    return *where;
}

// NOLINTNEXTLINE(bugprone-exception-escape): what it throws is to end the program.
void call_without_catching(const std::function<void()>& fail) noexcept {
    fail();
}

// Returns the child's wait status.
int run_in_child(const std::filesystem::path& log, const std::function<void()>& fail) {
    static_cast<void>(std::fflush(stdout));
    const pid_t child = fork();
    if (child == 0) {
#ifdef __linux__
        // The crash is on purpose, so it should leave no core dump.
        static_cast<void>(prctl(PR_SET_DUMPABLE, 0));
#endif
        static_cast<void>(std::freopen("/dev/null", "w", stderr));
        if (!logging::write_to_file(log)) {
            _exit(100);
        }
        logging::log_info(kLog, "a line waiting to be written");
        call_without_catching(fail);
        _exit(101);
    }
    int status = 0;
    static_cast<void>(waitpid(child, &status, 0));
    return status;
}

bool has_text(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

void expect_told(const std::filesystem::path& log, int status, int signal, std::string_view said,
                 const char* what) {
    const std::string text = files::read(log).value_or("");
    expect(WIFSIGNALED(status) && WTERMSIG(status) == signal, what);
    expect(has_text(text, "a line waiting to be written"),
           "the log of a program that fails has the lines that were waiting");
    expect(has_text(text, said), "the log says what failed");
    expect(has_text(text, "crash: where it was, innermost first:") &&
               has_text(text, "crash:   #0 \""),
           "the log says where it failed");
}

const settings::Section kSection("fault", "Settings to check with.");
const settings::Boolean kShown(kSection, "shown", true, "whether it is shown");

int run() {
    const check::Folder folder("faultcheck");

    const std::filesystem::path crashed = folder / "crashed.log";
    expect_told(crashed, run_in_child(crashed, [] { read_through(nullptr); }), SIGSEGV,
                "crash: the program crashed: memory it may not touch (SIGSEGV), at 0x0",
                "a program that crashes is stopped by the signal");

    const std::filesystem::path thrown = folder / "thrown.log";
    expect_told(thrown, run_in_child(thrown, [] { throw std::runtime_error("nobody wants this"); }),
                SIGABRT, "fault: an exception was not caught: nobody wants this",
                "a program with an uncaught exception is stopped by abort");

    bool elsewhere = true;
    std::thread([&] { elsewhere = fault::is_on_main_thread(); }).join();
    expect(fault::is_on_main_thread() && !elsewhere, "the main thread can be told from another");

#ifdef NDEBUG
    bool looked = false;
    ERSATSZ_ASSERT((looked = true), "never");
    expect(!looked, "a release build does not evaluate assertions");
#else
    const std::filesystem::path held = folder / "held.log";
    expect_told(held,
                run_in_child(held,
                             [] {
                                 const int rooms = 2;
                                 ERSATSZ_ASSERT(rooms > 3, std::to_string(rooms) + " rooms");
                             }),
                SIGABRT, "rooms > 3 does not hold: 2 rooms",
                "a program with a failed assertion is stopped by abort");
    expect(has_text(files::read(held).value_or(""), "checks/fault/main.cpp:"),
           "the log says where the assertion is");

    const std::filesystem::path read = folder / "read.log";
    expect(kShown.get(), "a setting can be read on the main thread");
    expect_told(
        read,
        run_in_child(read, [] { std::thread([] { static_cast<void>(kShown.get()); }).join(); }),
        SIGABRT, "the settings are the main thread's alone",
        "a program that reads a setting on another thread is stopped by abort");
#endif
    return check::print_summary("ersatsz-faultcheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
