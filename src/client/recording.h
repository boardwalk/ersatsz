#pragma once

#include <SDL3/SDL.h>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <vector>

namespace client {

// A play session as it can be played again, to show someone what happened:
// the world as it was kept when the session began, and for every frame the
// events that came to the stage, how many ticks the world went on by, and
// how long the frame was and how far between ticks it was drawn.
// Nothing else: a session played again with other settings, another build or
// other options goes its own way.

// Something the interface asked of the stage: see Stage::request.
struct Request {
    std::string what;
    double value = 0.0;
    std::string text;
};

// One frame of a session: the events that came to the stage before it, the
// ticks the world then went on by, the seconds what is only seen went on by,
// how far from the last tick to the next the world was drawn, from 0 to 1,
// whether the player marked it, and what the interface asked of the stage,
// which it is given after the events. See Stage::frame.
struct RecordedFrame {
    std::vector<SDL_Event> events;
    std::uint32_t ticks = 0;
    float seconds = 0.0F;
    float between = 1.0F;
    bool marked = false;
    std::vector<Request> requests;
};

// Whether an event is one that is recorded: those from the keyboard, the
// mouse and gamepads.
bool recorded(const SDL_Event& event);

// Writes a session as it goes, so that what there is of it is kept if the
// game stops without warning.
class Recorder {
public:
    // Starts a recording at `path`, of a world kept as `world` says, as
    // text (host::kept_world). False, with nothing started, if the file
    // cannot be made.
    bool start(const std::filesystem::path& path, const std::string& world);

    // Adds the next frame.
    void frame(const RecordedFrame& frame);

private:
    std::ofstream file_;
    std::uint64_t frames_ = 0;
};

// A session read back.
struct Recording {
    // The world as it was kept when the session began, as text.
    std::string world;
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
