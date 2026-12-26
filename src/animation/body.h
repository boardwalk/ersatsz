#pragma once

#include "animation/model.h"
#include "render/math.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace animation {

// The clips that a body plays. A missing one leaves the model at rest.
struct Clips {
    struct Pace {
        std::optional<std::size_t> clip;
        float speed = 0.0F; // metres a second, for a model of its own size
    };

    std::optional<std::size_t> stand;
    std::optional<std::size_t> jump;
    // The feet leave the ground at this second of `jump`.
    float jump_start = 0.0F;
    std::optional<std::size_t> fall;
    // Slowest first. All must start with the same foot.
    std::vector<Pace> paces;
};

struct Movement {
    float speed = 0.0F; // along the ground, in metres a second
    float rise = 0.0F;  // up, in metres a second
    bool on_ground = true;
};

// Chooses what a body plays from the way it moves, and fades from one clip to
// the next.
class Body {
public:
    // Call once a frame. `scale` is the body's size compared with the model's.
    void update(const Clips& clips, const Model& model, const Movement& movement, float scale,
                float seconds);

    // As from Model::compute_boxes, for this frame and the last.
    [[nodiscard]] const std::vector<render::Mat4>& get_boxes() const {
        return boxes_;
    }
    [[nodiscard]] const std::vector<render::Mat4>& get_previous_boxes() const {
        return previous_boxes_;
    }

private:
    enum Action : std::uint8_t { kStand, kStep, kJump, kFall, kActionCount };

    [[nodiscard]] Action choose_action(const Clips& clips, const Model& model,
                                       const Movement& movement, float seconds);
    void move_weights(Action action, float seconds);
    void advance_steps(const Clips& clips, const Model& model, float speed, float seconds);
    [[nodiscard]] std::vector<Layer> choose_layers(const Clips& clips, const Model& model) const;

    // Always add up to 1.
    std::array<float, kActionCount> weights_{1.0F};
    // Since each action began. That of kStep is not used.
    std::array<float, kActionCount> seconds_{};
    Action action_ = kStand;
    float air_seconds_ = 0.0F;
    float last_rise_ = 0.0F;
    // From 0 to 1, over one step with each foot.
    float step_phase_ = 0.0F;
    // Between which two paces it moves, and how far towards the second.
    std::size_t slower_pace_ = 0;
    std::size_t faster_pace_ = 0;
    float to_faster_ = 0.0F;
    std::vector<render::Mat4> boxes_;
    std::vector<render::Mat4> previous_boxes_;
};

} // namespace animation
