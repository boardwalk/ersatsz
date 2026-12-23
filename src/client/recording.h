#pragma once

#include "client/stage.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace client {

// A play session that can be replayed: the host's messages, which carry all
// world state, and the timing of each frame. Input is not included.

// `seconds` and `tick_fraction` are the arguments of Stage::update_frame.
// `marked` is set if the player marked this frame.
struct RecordedFrame {
    std::uint32_t ticks = 0;
    float seconds = 0.0F;
    float tick_fraction = 1.0F;
    bool marked = false;
    std::string tape;
};

class Recorder {
public:
    // `initial_tape` is the tape from before the first frame. Returns false if the
    // file cannot be created.
    bool start(const std::filesystem::path& path, std::string_view initial_tape);

    void add_frame(const RecordedFrame& frame);

    // Also the number of the last frame, as replays count from 1.
    [[nodiscard]] std::uint64_t get_frame_count() const {
        return frames_;
    }

private:
    std::ofstream file_;
    std::uint64_t frames_ = 0;
};

struct Recording {
    // From before the first frame.
    std::string initial_tape;
    std::vector<RecordedFrame> frames;
};

// Reads as much as was written. Returns nothing if this is not a recording.
std::optional<Recording> read_recording(const std::filesystem::path& path);

} // namespace client
