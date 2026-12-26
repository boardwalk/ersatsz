#pragma once

#include "render/math.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

// Loads models with bones, and moves them. Only for drawing.
namespace animation {

// A clip at one moment, and its share of a pose.
struct Layer {
    std::size_t clip = 0;
    float seconds = 0.0F;
    // Higher tracks cover lower ones. The weights of a track add up to 1, or less
    // if the ones below show through.
    std::size_t track = 0;
    float weight = 1.0F;
    // Only this bone and all that hang from it.
    std::optional<std::size_t> above = std::nullopt;
};

struct Pose {
    std::vector<render::Mat4> boxes; // each moves a cube from -1 to 1 onto a box
    std::vector<render::Mat4> bones; // without scale
};

// A body made of boxes, one for each bone. Small bones share their parent's.
class Model {
public:
    // Reads a binary glTF file with one skinned mesh. Returns null if it cannot.
    [[nodiscard]] static std::unique_ptr<Model> load(const std::filesystem::path& path);

    ~Model();
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;
    Model(Model&&) = delete;
    Model& operator=(Model&&) = delete;

    [[nodiscard]] std::optional<std::size_t> find_clip(std::string_view name) const;

    [[nodiscard]] std::optional<std::size_t> find_bone(std::string_view name) const;

    [[nodiscard]] float get_clip_seconds(std::size_t clip) const;

    [[nodiscard]] float get_height() const; // in metres

    // For a model at zero that faces along x. The layers are in order of track.
    [[nodiscard]] Pose compute_pose(std::span<const Layer> layers, float scale) const;

private:
    struct Data;
    explicit Model(std::unique_ptr<const Data> data);

    std::unique_ptr<const Data> data_;
};

} // namespace animation
