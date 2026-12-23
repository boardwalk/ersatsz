// What every check program shares: counting what it checks and saying what
// failed and where, a folder of its own to write in that goes when it is
// done, and the line it ends with.
#pragma once

#include "fault/fault.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <source_location>
#include <string_view>

namespace check {

// Counts one check, and says where it was and what, if it failed.
void expect(bool ok, std::string_view what,
            std::source_location where = std::source_location::current());

// How many checks have failed so far.
int failures();

// Says how many of the checks passed, as PROGRAM: N of M checks passed, and
// gives what the program exits with: 0 if none failed, else 1.
int summary(std::string_view program);

// Runs a program's checks, saying of an exception that comes out of them
// that it failed.
template <typename Body> int guarded(Body&& body) {
    fault::install_crash_handlers();
    try {
        return body();
    } catch (const std::exception& failure) {
        std::printf("FAILED: %s\n", failure.what());
        return 1;
    }
}

// A folder of a program's own under the system's temporary folder, empty
// when made and taken away, whatever is in it, when this goes. Nothing a
// check writes goes anywhere else.
class Folder {
public:
    // ersatsz-NAME-<the time>: throws if it cannot be made.
    explicit Folder(std::string_view name);
    ~Folder();
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    Folder(Folder&&) = delete;
    Folder& operator=(Folder&&) = delete;

    [[nodiscard]] const std::filesystem::path& path() const {
        return path_;
    }
    // A path in it.
    [[nodiscard]] std::filesystem::path operator/(std::string_view name) const {
        return path_ / name;
    }
    // Takes away everything in it, for a check that begins afresh.
    void empty();

private:
    std::filesystem::path path_;
};

} // namespace check
