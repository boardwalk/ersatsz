#include "physics/runtime.h"

#include "logging/logging.h"

#include <Jolt/Jolt.h>

#include <Jolt/Core/Factory.h>
#include <Jolt/Core/IssueReporting.h>
#include <Jolt/RegisterTypes.h>

#include <cstdarg>
#include <cstdio>

namespace physics {

namespace {

const logging::Tag kLog("physics.jolt");

// NOLINTNEXTLINE(modernize-avoid-variadic-functions)
void log_message(const char* format, ...) {
    std::array<char, 1024> message{};
    std::va_list arguments;
    va_start(arguments, format);
    static_cast<void>(std::vsnprintf(message.data(), message.size(), format, arguments));
    va_end(arguments);
    logging::log_warning(kLog, "{}", message.data());
}

#ifdef JPH_ENABLE_ASSERTS
bool log_failed_assertion(const char* expression, const char* message, const char* file,
                          JPH::uint line) {
    logging::log_error(kLog, "{}:{}: assertion failed: {} {}", file, line, expression,
                       message != nullptr ? message : "");
    return true; // stop here
}
#endif

} // namespace

Runtime::Runtime() {
    JPH::RegisterDefaultAllocator();
    JPH::Trace = log_message;
#ifdef JPH_ENABLE_ASSERTS
    JPH::AssertFailed = log_failed_assertion;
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
