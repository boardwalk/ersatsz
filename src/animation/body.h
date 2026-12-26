#pragma once

#include "animation/model.h"
#include "render/math.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace animation {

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
    // Stays at the end of the clip, instead of starting again.
    bool once = false;
    // Slowest first. All must start with the same foot.
    std::vector<Pace> paces;

    bool operator==(const Playable&) const = default;
};

// Plays what it is given, and fades from one to the next.
class Body {
public:
    // Call once a frame. `speed` is along the ground, in metres a second, and
    // `scale` the body's size compared with the model's.
    void update(const Playable& wanted, const Model& model, float speed, float scale,
                float seconds);

    // As from Model::compute_boxes, for this frame and the last.
    [[nodiscard]] const std::vector<render::Mat4>& get_boxes() const {
        return boxes_;
    }
    [[nodiscard]] const std::vector<render::Mat4>& get_previous_boxes() const {
        return previous_boxes_;
    }

private:
    struct Part {
        Playable playable;
        float seconds = 0.0F;
        float weight = 0.0F;
        // Between which two paces it moves, and how far towards the second.
        std::size_t slower = 0;
        std::size_t faster = 0;
        float to_faster = 0.0F;
    };

    void start(const Playable& wanted);
    void move_weights(float seconds);
    void advance_steps(Part& part, const Model& model, float speed, float seconds);
    [[nodiscard]] std::vector<Layer> choose_layers(const Model& model) const;

    // The last is the one that it was given, and the others fade out. The
    // weights add up to 1.
    std::vector<Part> parts_;
    // From 0 to 1, over one step with each foot.
    float step_phase_ = 0.0F;
    std::vector<render::Mat4> boxes_;
    std::vector<render::Mat4> previous_boxes_;
};

} // namespace animation
