#pragma once

#include "animation/model.h"
#include "render/math.h"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace animation {

constexpr float kFadeSeconds = 0.12F;

// A clip, or a mix of clips for walking and running. Plays nothing for a
// missing clip.
struct Playable {
    struct Pace {
        std::optional<std::size_t> clip;
        float speed = 0.0F; // metres a second, for a model of its own size

        bool operator==(const Pace&) const = default;
    };

    std::optional<std::size_t> clip;
    float from = 0.0F; // seconds
    float speed = 1.0F;
    bool once = false; // stays at the end
    // The second to be at in this tick, if it does not run by itself.
    std::optional<float> at;
    // As in Layer.
    std::optional<std::size_t> above;
    float fade = kFadeSeconds;
    // Slowest first. All must start with the same foot.
    std::vector<Pace> paces;
};

// Plays what it is given, and fades from one to the next.
class Body {
public:
    // Call once a frame. Each of `wanted` covers the ones before it. `speed` is in metres
    // a second, `scale` the size over the model's, and `tick_seconds` the simulation's.
    void update(std::span<const Playable> wanted, const Model& model, float speed, float scale,
                float seconds, float tick_seconds);

    // As from Model::compute_pose, for this frame and the last.
    [[nodiscard]] const Pose& get_pose() const {
        return pose_;
    }
    [[nodiscard]] const Pose& get_previous_pose() const {
        return previous_pose_;
    }

private:
    struct Part {
        Playable playable;
        float seconds = 0.0F;
        float rate = 0.0F; // to get to `playable.at` in one tick
        float weight = 0.0F;
        // Between which two paces it moves, and how far towards the second.
        std::size_t slower = 0;
        std::size_t faster = 0;
        float to_faster = 0.0F;
    };
    // Unless it is ending, the last part is the one that is wanted. The others
    // fade out.
    struct Track {
        std::vector<Part> parts;
        bool is_ending = false;
    };

    static void advance_parts(Track& track, float seconds);
    static void move_weights(Track& track, float seconds);
    void start(Track& track, const Playable& wanted, const Model& model, float tick_seconds) const;
    void advance_steps(Part& part, const Model& model, float speed, float seconds);
    [[nodiscard]] std::vector<Layer> choose_layers(const Model& model) const;

    std::vector<Track> tracks_;
    // From 0 to 1, over one step with each foot.
    float step_phase_ = 0.0F;
    Pose pose_;
    Pose previous_pose_;
};

} // namespace animation
