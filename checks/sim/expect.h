#pragma once

#include <cstdio>
#include <print>

namespace simcheck {

// Prints what is wrong, and remembers that something was.
class Expect {
public:
    void operator()(bool right, const char* what) {
        if (!right) {
            std::println(stderr, "ersatsz-simcheck: {}", what);
            good_ = false;
        }
    }
    [[nodiscard]] bool is_good() const {
        return good_;
    }

private:
    bool good_ = true;
};

} // namespace simcheck
