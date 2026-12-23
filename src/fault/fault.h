#pragma once

#include <source_location>
#include <string_view>

// Reports crashes, uncaught exceptions and failed assertions in the log, with
// a stack trace. Then the program stops as usual, so debuggers still work.
namespace fault {

// Call once, at the start of main().
void install_crash_handlers();

[[noreturn]] void fail_assertion(std::string_view condition, std::source_location where,
                                 std::string_view why) noexcept;

// For things that have no lock because only the main thread uses them.
[[nodiscard]] bool is_on_main_thread() noexcept;

} // namespace fault

// Does nothing in a release build. `why` is only evaluated on failure.
// NOLINTBEGIN(cppcoreguidelines-macro-usage): it must name the condition as
#ifdef NDEBUG
#define ERSATSZ_ASSERT(condition, why) static_cast<void>(sizeof(static_cast<bool>(condition)))
#else
#define ERSATSZ_ASSERT(condition, why)                                                             \
    (static_cast<bool>(condition)                                                                  \
         ? static_cast<void>(0)                                                                    \
         : ::fault::fail_assertion(#condition, std::source_location::current(), (why)))
#endif
// NOLINTEND(cppcoreguidelines-macro-usage)
