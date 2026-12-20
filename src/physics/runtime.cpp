#include "physics/runtime.h"

#include "logging/logging.h"

// Jolt.h has to come before every other Jolt header.
// clang-format off
#include <Jolt/Jolt.h>
// clang-format on

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>
#include <cstdio>

namespace physics {

namespace {

const logging::Tag kLog("physics.jolt");

// Jolt reports problems through a function of this shape.
// NOLINTNEXTLINE(modernize-avoid-variadic-functions)
void trace(const char* format, ...) {
    std::array<char, 1024> said{};
    std::va_list arguments;
    va_start(arguments, format);
    static_cast<void>(std::vsnprintf(said.data(), said.size(), format, arguments));
    va_end(arguments);
    logging::warn(kLog, "{}", said.data());
}

#ifdef JPH_ENABLE_ASSERTS
bool assert_failed(const char* expression, const char* message, const char* file, JPH::uint line) {
    logging::error(kLog, "{}:{}: assertion failed: {} {}", file, line, expression,
                   message != nullptr ? message : "");
    return true; // stop here
}
#endif

} // namespace

Runtime::Runtime() {
    JPH::RegisterDefaultAllocator();
    JPH::Trace = trace;
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = assert_failed;
#endif
    JPH::Factory::sInstance = new JPH::Factory;
    JPH::RegisterTypes();
}

Runtime::~Runtime() {
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
}

} // namespace physics
