#include "sim/body_state.h"

#include <Jolt/Physics/StateRecorder.h>
#include <Jolt/Physics/StateRecorderImpl.h>

#include <cstddef>
#include <cstring>
#include <string_view>

namespace sim {

namespace {

class HashingRecorder final : public JPH::StateRecorder {
public:
    explicit HashingRecorder(StateHasher& hasher) : hasher_(hasher) {}

    void WriteBytes(const void* data, std::size_t count) override {
        hasher_.add_bytes({static_cast<const char*>(data), count});
    }
    [[nodiscard]] bool IsFailed() const override {
        return false;
    }
    // Only written to.
    void ReadBytes(void* /*data*/, std::size_t /*count*/) override {}
    [[nodiscard]] bool IsEOF() const override {
        return true;
    }

private:
    StateHasher& hasher_;
};

} // namespace

record::Bytes save_body(const JPH::CharacterVirtual& body) {
    JPH::StateRecorderImpl recorder;
    body.SaveState(recorder);
    return {.bytes = recorder.GetData()};
}

bool restore_body(JPH::CharacterVirtual& body, const record::Bytes& saved) {
    // A new body has no contacts, so its state is what comes before them and ends with their
    // count. Jolt makes room for that many before it reads them.
    const std::size_t start = save_body(body).bytes.size();
    JPH::uint32 contacts = 0;
    if (saved.bytes.size() < start) {
        return false;
    }
    std::memcpy(&contacts, saved.bytes.data() + (start - sizeof(contacts)), sizeof(contacts));
    if (contacts > saved.bytes.size() - start) {
        return false;
    }
    JPH::StateRecorderImpl recorder;
    recorder.WriteBytes(saved.bytes.data(), saved.bytes.size());
    body.RestoreState(recorder);
    return !recorder.IsFailed();
}

void add_to_hash(StateHasher& hasher, const JPH::CharacterVirtual& body) {
    HashingRecorder recorder(hasher);
    body.SaveState(recorder);
}

} // namespace sim
