#pragma once

// Does not need Jolt's headers.
namespace physics {

// Sets up Jolt. Keep exactly one while anything uses Jolt.
class Runtime {
public:
    Runtime();
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
};

} // namespace physics
