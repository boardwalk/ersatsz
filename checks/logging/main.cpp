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
    expect(find_level("", "net") == Level::Info, "the default level is info");
    expect(find_level("warn", "net") == Level::Warn &&
               find_level("off", "sim.objects") == Level::Off,
           "a level without a tag applies to every tag");
    const char* some = "warn,net=debug,net.pack=error";
    expect(find_level(some, "net") == Level::Debug && find_level(some, "net.udp") == Level::Debug,
           "a level for a tag applies to that tag and the ones under it");
    expect(find_level(some, "network") == Level::Warn && find_level(some, "sim") == Level::Warn,
           "a level for a tag does not apply to other tags, even with the same first letters");
    expect(find_level(some, "net.pack") == Level::Error &&
               find_level(some, "net.pack.deep") == Level::Error &&
               find_level("net.pack=error,net=debug,warn", "net.pack") == Level::Error,
           "the longest matching tag wins, in any order");
    std::string wrong;
    const char* garbled = "loud,net=trace,=warn,sim=,,debug=info";
    expect(find_level(garbled, "net", &wrong) == Level::Trace &&
               find_level(garbled, "sim") == Level::Info && wrong == "loud, =warn, sim=",
           "the parts of a filter that are wrong are skipped and reported");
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
           "the filter in the environment sets the levels");
    expect(logging::write_to_file(file), "the log is written to a file");
    logging::log_info(quiet, "not wanted");
    logging::log_warning(quiet, "{} of {}", 3, "four");
    logging::log_trace(loud, "step {:.2f}", 0.5);
    // An error flushes the lines before it.
    logging::log_error(quiet, "the last");
    const std::string text = read_file(file);
    expect(has_text(text, " warn  check: 3 of four\n") &&
               has_text(text, " trace check.loud: step 0.50\n") &&
               has_text(text, " error check: the last\n"),
           "lines at or above the tag's level are written, with their level and tag");
    expect(!has_text(text, "not wanted"), "lines below the tag's level are not written");
    expect(text.find("3 of four") < text.find("step 0.50") &&
               text.find("step 0.50") < text.find("the last"),
           "lines are written in order");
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
