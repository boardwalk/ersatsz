// Checks the log: that a filter gives each tag its level, by the longest name
// that fits, and that the file gets exactly the lines the filter lets through.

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

void check_filter() {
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

std::string read_file(const std::filesystem::path& path) {
    return files::read(path).value_or("");
}

bool has_text(const std::string& text, const char* part) {
    return text.find(part) != std::string::npos;
}

void check_written_lines(const std::filesystem::path& file) {
    const logging::Tag quiet("check");
    const logging::Tag loud("check.loud");
    expect(quiet.is_enabled(Level::Warn) && !quiet.is_enabled(Level::Info) &&
               loud.is_enabled(Level::Trace),
           "a tag has the level the environment's filter gives it");
    expect(logging::write_to_file(file), "the log is sent to a file");
    logging::log_info(quiet, "not wanted");
    logging::log_warning(quiet, "{} of {}", 3, "four");
    logging::log_trace(loud, "step {:.2f}", 0.5);
    // An error flushes the lines before it.
    logging::log_error(quiet, "the last");
    const std::string text = read_file(file);
    expect(has_text(text, " warn  check: 3 of four\n") &&
               has_text(text, " trace check.loud: step 0.50\n") &&
               has_text(text, " error check: the last\n"),
           "lines at a tag's level and above it are written, with their level and tag");
    expect(!has_text(text, "not wanted"), "and a line below it is not");
    expect(text.find("3 of four") < text.find("step 0.50") &&
               text.find("step 0.50") < text.find("the last"),
           "in the order they were said");
}

int run() {
    // The filter is read once, when the first tag is made.
    if (setenv("ERSATSZ_LOG", "warn,check.loud=trace", 1) != 0) {
        std::printf("FAILED: could not set ERSATSZ_LOG\n");
        return 1;
    }
    check_filter();
    const check::Folder folder("loggingcheck");
    check_written_lines(folder / "check.log");
    return check::print_summary("ersatsz-loggingcheck");
}

} // namespace

int main() {
    return check::run_checks(run);
}
