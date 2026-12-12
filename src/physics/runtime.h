#pragma once

// What every user of Jolt in this program shares. This header names no Jolt
// type, so code that only needs a Runtime does not need Jolt's headers.
namespace physics {

// Sets Jolt up for the process. Keep exactly one alive around everything that
// uses Jolt.
class Runtime {
public:
    Runtime();
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;
};

} // namespace physics
