#include "common/check.h"

#include <chrono>
#include <print>
#include <stdexcept>
#include <string>
#include <system_error>

namespace check {

namespace {

struct Tally {
    int checked = 0;
    int failed = 0;
};

Tally& get_tally() {
    static Tally all;
    return all;
}

} // namespace

void expect(bool ok, std::string_view what, std::source_location where) {
    get_tally().checked += 1;
    if (!ok) {
        get_tally().failed += 1;
        std::println("{}:{}: FAILED: {}", where.file_name(), where.line(), what);
    }
}

int count_failures() {
    return get_tally().failed;
}

int print_summary(std::string_view program) {
    std::println("{}: {} of {} checks passed", program, get_tally().checked - get_tally().failed,
                 get_tally().checked);
    return get_tally().failed == 0 ? 0 : 1;
}

Folder::Folder(std::string_view name) {
    std::error_code error;
    path_ = std::filesystem::temp_directory_path(error) /
            ("ersatsz-" + std::string(name) + "-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    if (!error) {
        clear();
        std::filesystem::create_directories(path_, error);
    }
    if (error) {
        throw std::runtime_error("could not create " + path_.string() + ": " + error.message());
    }
}

Folder::~Folder() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
}

void Folder::clear() {
    std::error_code error;
    std::filesystem::remove_all(path_, error);
    std::filesystem::create_directories(path_, error);
}

} // namespace check
