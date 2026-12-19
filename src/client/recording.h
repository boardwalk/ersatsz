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

// A play session as it can be played again, to show someone what happened
// in the game or in the picture: what the client was told by its host, as
// it goes between machines (client/tape.h), which is all that changes the
// world; and for every frame how many ticks the world went on by, how long
// the frame was and how far between ticks it was drawn, and how each
// player looked at the world in it (Look), which only their client knew.
//
// Nothing else. It has nothing of the players' devices or of the
// interface, so neither is played again: what is seen is the world as it
// went, from where each player saw it. And nothing of how the game was
// set up: a session played again by another build goes its own way.

// One frame of a session: the ticks the world went on by in it, the seconds
// what is only seen went on by, how far from the last tick to the next the
// world was drawn, from 0 to 1, whether the player marked it; how each
// player looked at the world in it; and what went between the stage and
// its host in it. See Stage::frame.
struct RecordedFrame {
    std::uint32_t ticks = 0;
    float seconds = 0.0F;
    float between = 1.0F;
    bool marked = false;
    std::vector<Look> looks;
    std::string taped;
};

// Writes a session as it goes, so that what there is of it is kept if the
// game stops without warning.
class Recorder {
public:
    // Starts a recording at `path`, of a session in which `before` went
    // between the stage and its host before its first frame. False, with
    // nothing started, if the file cannot be made.
    bool start(const std::filesystem::path& path, std::string_view before);

    // Adds the next frame.
    void frame(const RecordedFrame& frame);

private:
    std::ofstream file_;
    std::uint64_t frames_ = 0;
};

// A session read back.
struct Recording {
    // What went between the stage and its host before the first frame.
    std::string before;
    std::vector<RecordedFrame> frames;
};

// Reads a recording: as much as was written of it. Nothing if it is not
// one.
std::optional<Recording> read_recording(const std::filesystem::path& path);

// Where the next recording goes in `folder`, by when it is: the oldest
// recordings there are deleted so that there are no more than `kept` with
// the new one.
std::filesystem::path next_recording(const std::filesystem::path& folder, std::size_t kept);

} // namespace client
