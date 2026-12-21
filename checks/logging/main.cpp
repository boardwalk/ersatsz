// Checks the log: that a filter gives each tag the level it says, by the
// longest name that fits; that what is not understood in one is left out
// and named; and that the lines a filter lets through are written to a
// file, whole, and the others are not. Sets ERSATSZ_LOG for itself, and
// writes a file of its own under the system's temporary folder, which it
// takes away after.
//
//     ersatsz-loggingcheck

#include "logging/logging.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <unistd.h>

namespace {

using logging::Level;
using logging::level_of;

int checks = 0;
int failures = 0;

void expect(bool ok, const char* what) {
    checks += 1;
    if (!ok) {
        failures += 1;
        std::printf("FAILED: %s\n", what);
    }
}

void checks_filter() {
    expect(level_of("", "net") == Level::Info, "with nothing said, a tag is at info");
    expect(level_of("warn", "net") == Level::Warn && level_of("off", "sim.things") == Level::Off,
           "a level alone is for every tag");
    const char* some = "warn,net=debug,net.pack=error";
    expect(level_of(some, "net") == Level::Debug && level_of(some, "net.udp") == Level::Debug,
           "a name's level is for its tag and those under it");
    expect(level_of(some, "network") == Level::Warn && level_of(some, "sim") == Level::Warn,
           "and not for a tag that only begins as it does, or another");
    expect(level_of(some, "net.pack") == Level::Error &&
               level_of(some, "net.pack.deep") == Level::Error &&
               level_of("net.pack=error,net=debug,warn", "net.pack") == Level::Error,
           "the longest name that fits is the one that counts, in whatever order");
    std::string wrong;
    const char* garbled = "loud,net=trace,=warn,sim=,,debug=info";
    expect(level_of(garbled, "net", &wrong) == Level::Trace &&
               level_of(garbled, "sim") == Level::Info && wrong == "loud, =warn, sim=",
           "what is not understood in a filter is left out of it and named");
}

std::string text_of(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

bool has(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

void checks_written(const std::filesystem::path& file) {
    const logging::Tag quiet("check");
    const logging::Tag loud("check.loud");
    expect(quiet.on(Level::Warn) && !quiet.on(Level::Info) && loud.on(Level::Trace),
           "a tag has the level the environment's filter gives it");
    expect(logging::to(file), "the log is sent to a file");
    logging::info(quiet, "not wanted");
    logging::warn(quiet, "{} of {}", 3, "four");
    logging::trace(loud, "step {:.2f}", 0.5);
    // An error is in the file at once; the lines before it with it.
    logging::error(quiet, "the last");
    const std::string text = text_of(file);
    expect(has(text, " warn  check: 3 of four\n") && has(text, " trace check.loud: step 0.50\n") &&
               has(text, " error check: the last\n"),
           "lines at a tag's level and above it are written, with their level and tag");
    expect(!has(text, "not wanted"), "and a line below it is not");
    expect(text.find("3 of four") < text.find("step 0.50") &&
               text.find("step 0.50") < text.find("the last"),
           "in the order they were said");
}

int run() {
    // Read once, by the first tag made: none is before this.
    if (setenv("ERSATSZ_LOG", "warn,check.loud=trace", 1) != 0) {
        std::printf("FAILED: could not set ERSATSZ_LOG\n");
        return 1;
    }
    checks_filter();
    std::error_code failed;
    const std::filesystem::path file =
        std::filesystem::temp_directory_path(failed) /
        ("ersatsz-loggingcheck-" + std::to_string(getpid()) + ".log");
    checks_written(file);
    std::filesystem::remove(file, failed);
    std::printf("ersatsz-loggingcheck: %d of %d checks passed\n", checks - failures, checks);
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
