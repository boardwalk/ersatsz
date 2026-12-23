// Shared by the check programs: counting checks, reporting failures, and a
// temporary folder to write in.

#pragma once

#include "fault/fault.h"

#include <cstdio>
#include <exception>
#include <filesystem>
#include <source_location>
#include <string_view>

namespace check {

// Counts one check. A failed one is printed with `what` and the place.
void expect(bool ok, std::string_view what,
            std::source_location where = std::source_location::current());

int count_failures();

// Returns the exit code: 0 if no check failed, else 1.
int print_summary(std::string_view program);

// Runs a program's checks. An exception that escapes them is a failure.
template <typename Body> int run_checks(Body&& body) {
    fault::install_crash_handlers();
    try {
        return body();
    } catch (const std::exception& failure) {
        // std::println could throw.
        std::fputs("FAILED: ", stdout);
        std::puts(failure.what());
        return 1;
    }
}

// A temporary folder, removed with everything in it at the end. Checks must not
// write anywhere else.
class Folder {
public:
    // Throws if the folder cannot be made.
    explicit Folder(std::string_view name);
    ~Folder();
    Folder(const Folder&) = delete;
    Folder& operator=(const Folder&) = delete;
    Folder(Folder&&) = delete;
    Folder& operator=(Folder&&) = delete;

    [[nodiscard]] const std::filesystem::path& get_path() const {
        return path_;
    }
    [[nodiscard]] std::filesystem::path operator/(std::string_view name) const {
        return path_ / name;
    }
    void clear();

private:
    std::filesystem::path path_;
};

} // namespace check
