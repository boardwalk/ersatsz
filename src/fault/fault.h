// When the program fails: it crashes, an exception is thrown that nothing
// catches, or something the code holds to does not hold. Whatever the log
// still had to write is written first, so that what it said last is not
// lost; then what failed, and where the program was, frame by frame; and
// then the program stops as it would have, for a debugger or the system to
// see.
#pragma once

#include <source_location>
#include <string_view>

namespace fault {

// Watches for failing from now on, in every thread. Once, as main begins.
void watch();

// Says that `condition`, held to at `where`, does not hold, and why; and
// stops the program. What ERSATSZ_ASSERT comes to.
[[noreturn]] void failed(std::string_view condition, std::source_location where,
                         std::string_view why) noexcept;

// Whether this is the thread the program began on. What only that thread may
// use, since nothing guards it, holds to this wherever it is used.
[[nodiscard]] bool on_main_thread() noexcept;

} // namespace fault

// Holds `condition` to be true, in a debug build: if it is not, says so
// with `why` and stops the program. A release build does not look at it.
// `why` is worked out only if it is needed, so it may be put together.
// NOLINTBEGIN(cppcoreguidelines-macro-usage): it must name the condition as
// written, where it is written, and leave it out of a release build.
#ifdef NDEBUG
#define ERSATSZ_ASSERT(condition, why) static_cast<void>(sizeof(static_cast<bool>(condition)))
#else
#define ERSATSZ_ASSERT(condition, why)                                                             \
    (static_cast<bool>(condition)                                                                  \
         ? static_cast<void>(0)                                                                    \
         : ::fault::failed(#condition, std::source_location::current(), (why)))
#endif
// NOLINTEND(cppcoreguidelines-macro-usage)
