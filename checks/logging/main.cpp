// Checks the log: that a filter gives each tag the level it says, by the
// longest name that fits; that what is not understood in one is left out
// and named; and that the lines a filter lets through are written to a
// file, whole, and the others are not. Sets ERSATSZ_LOG for itself, and
// writes a file of its own under the system's temporary folder, which it
// takes away after.
//
//     ersatsz-loggingcheck

#include "common/check.h"
#include "files/files.h"
#include "logging/logging.h"

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iterator>
#include <string>
#include <system_error>

namespace {

using logging::find_level;
using logging::Level;

using check::expect;

void checks_filter() {
    expect(find_level("", "net") == Level::Info, "with nothing said, a tag is at info");
    expect(find_level("warn", "net") == Level::Warn &&
               find_level("off", "sim.objects") == Level::Off,
           "a level alone is for every tag");
    const char* some = "warn,net=debug,net.pack=error";
    expect(find_level(some, "net") == Level::Debug && find_level(some, "net.udp") == Level::Debug,
           "a name's level is for its tag and those under it");
    expect(find_level(some, "network") == Level::Warn && find_level(some, "sim") == Level::Warn,
           "and not for a tag that only begins as it does, or another");
    expect(find_level(some, "net.pack") == Level::Error &&
               find_level(some, "net.pack.deep") == Level::Error &&
               find_level("net.pack=error,net=debug,warn", "net.pack") == Level::Error,
           "the longest name that fits is the one that counts, in whatever order");
    std::string wrong;
    const char* garbled = "loud,net=trace,=warn,sim=,,debug=info";
    expect(find_level(garbled, "net", &wrong) == Level::Trace &&
               find_level(garbled, "sim") == Level::Info && wrong == "loud, =warn, sim=",
           "what is not understood in a filter is left out of it and named");
}

std::string text_of(const std::filesystem::path& path) {
    return files::read(path).value_or("");
}

bool has(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

void checks_written(const std::filesystem::path& file) {
    const logging::Tag quiet("check");
    const logging::Tag loud("check.loud");
    expect(quiet.is_enabled(Level::Warn) && !quiet.is_enabled(Level::Info) &&
               loud.is_enabled(Level::Trace),
           "a tag has the level the environment's filter gives it");
    expect(logging::write_to_file(file), "the log is sent to a file");
    logging::log_info(quiet, "not wanted");
    logging::log_warning(quiet, "{} of {}", 3, "four");
    logging::log_trace(loud, "step {:.2f}", 0.5);
    // An error is in the file at once; the lines before it with it.
    logging::log_error(quiet, "the last");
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
    const check::Folder folder("loggingcheck");
    checks_written(folder / "check.log");
    return check::summary("ersatsz-loggingcheck");
}

} // namespace

int main() {
    return check::guarded(run);
}
