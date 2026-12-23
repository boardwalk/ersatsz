// Checks what happens when the program fails (src/fault). For each way of
// failing, a child of this program writes a few lines to a log, which are
// still waiting to be written when it fails, and then fails: and the child
// must have stopped by the signal it would have without the watching, and
// its log must hold the lines that were waiting, what failed, and a trace
// that begins in this program. Works in a folder of its own under the
// system's temporary folder, and takes it away after.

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

// Something read through a pointer the compiler cannot see is null.
int read_through(const volatile int* where) {
    return *where;
}

// Runs `fail` where nothing catches what it throws.
// NOLINTNEXTLINE(bugprone-exception-escape): what it throws is to end the program.
void uncaught(const std::function<void()>& fail) noexcept {
    fail();
}

// Runs `fail` in a child that logs to `log`, and gives how the child ended.
int child_ends(const std::filesystem::path& log, const std::function<void()>& fail) {
    static_cast<void>(std::fflush(stdout));
    const pid_t child = fork();
    if (child == 0) {
#ifdef __linux__
        // Its failing is meant: nothing of it is to be kept by the system.
        static_cast<void>(prctl(PR_SET_DUMPABLE, 0));
#endif
        // What it says on its standard error is in its log too.
        static_cast<void>(std::freopen("/dev/null", "w", stderr));
        if (!logging::write_to_file(log)) {
            _exit(100);
        }
        logging::log_info(kLog, "a line waiting to be written");
        uncaught(fail);
        _exit(101);
    }
    int status = 0;
    static_cast<void>(waitpid(child, &status, 0));
    return status;
}

bool has(const std::string& text, std::string_view part) {
    return text.find(part) != std::string::npos;
}

// Whether it was stopped by `signal`, and its log has the line that was
// waiting, `said`, and a trace with a frame in this program.
void expect_told(const std::filesystem::path& log, int status, int signal, std::string_view said,
                 const char* what) {
    const std::string text = files::read(log).value_or("");
    expect(WIFSIGNALED(status) && WTERMSIG(status) == signal, what);
    expect(has(text, "a line waiting to be written"), "and the line waiting is in its log");
    expect(has(text, said), "and what failed");
    expect(has(text, "crash: where it was, innermost first:") && has(text, "crash:   #0 \""),
           "and where it was");
}

const settings::Section kSection("fault", "Settings to check with.");
const settings::Boolean kShown(kSection, "shown", true, "whether it is shown");

int run() {
    const check::Folder folder("faultcheck");

    const std::filesystem::path crashed = folder / "crashed.log";
    expect_told(crashed, child_ends(crashed, [] { read_through(nullptr); }), SIGSEGV,
                "crash: the program crashed: memory it may not touch (SIGSEGV), at 0x0",
                "a program that crashes is stopped by the signal it got");

    const std::filesystem::path thrown = folder / "thrown.log";
    expect_told(thrown, child_ends(thrown, [] { throw std::runtime_error("nobody wants this"); }),
                SIGABRT, "fault: an exception was not caught: nobody wants this",
                "a program that throws what nothing catches is stopped by abort");

    bool elsewhere = true;
    std::thread([&] { elsewhere = fault::is_on_main_thread(); }).join();
    expect(fault::is_on_main_thread() && !elsewhere, "the main thread is told from another");

#ifdef NDEBUG
    bool looked = false;
    ERSATSZ_ASSERT((looked = true), "never");
    expect(!looked, "a release build does not look at what is held to");
#else
    const std::filesystem::path held = folder / "held.log";
    expect_told(held,
                child_ends(held,
                           [] {
                               const int rooms = 2;
                               ERSATSZ_ASSERT(rooms > 3, std::to_string(rooms) + " rooms");
                           }),
                SIGABRT, "rooms > 3 does not hold: 2 rooms",
                "a program where what is held to does not hold is stopped by abort");
    expect(has(files::read(held).value_or(""), "checks/fault/main.cpp:"),
           "and it says where it was held to");

    const std::filesystem::path read = folder / "read.log";
    expect(kShown.get(), "a setting is read on the main thread");
    expect_told(
        read, child_ends(read, [] { std::thread([] { static_cast<void>(kShown.get()); }).join(); }),
        SIGABRT, "the settings are the main thread's alone",
        "a program that reads a setting on another thread is stopped by abort");
#endif
    return check::summary("ersatsz-faultcheck");
}

} // namespace

int main() {
    return check::guarded(run);
}
