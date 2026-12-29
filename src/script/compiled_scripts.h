#pragma once

#include "script/scripts.h"

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>

namespace script {

class ApprovedLibraries;

// For messages: "door.luau" for "kinds/door".
[[nodiscard]] std::string get_file_name(const std::string& path);

// A set of scripts and what they compile to, for all machines that run them. Each script
// is checked and compiled once, when the first of them needs it.
class CompiledScripts {
public:
    explicit CompiledScripts(SharedScripts scripts) : scripts_(std::move(scripts)) {}

    [[nodiscard]] const Scripts& get_scripts() const {
        return *scripts_;
    }

    struct Result {
        std::string bytecode;
        std::string error; // empty if there is none
    };
    // Returns null if there is no such script. Threads can call this at the same time.
    [[nodiscard]] const Result* find(const std::string& path,
                                     const ApprovedLibraries& libraries) const;

private:
    SharedScripts scripts_;
    mutable std::mutex mutex_;
    mutable std::map<std::string, Result, std::less<>> results_;
};
using SharedCompiled = std::shared_ptr<const CompiledScripts>;

} // namespace script
