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
    float weight = 1.0F;
};

// A body made of boxes, one for each bone. Small bones, such as fingers, are
// part of the box of the bone that they hang from.
class Model {
public:
    // Reads a binary glTF file with one skinned mesh. Returns null and writes
    // to the log if it cannot.
    [[nodiscard]] static std::unique_ptr<Model> load(const std::filesystem::path& path);

    ~Model();
    Model(const Model&) = delete;
    Model& operator=(const Model&) = delete;
    Model(Model&&) = delete;
    Model& operator=(Model&&) = delete;

    [[nodiscard]] std::optional<std::size_t> find_clip(std::string_view name) const;

    [[nodiscard]] float get_clip_seconds(std::size_t clip) const;

    // In metres.
    [[nodiscard]] float get_height() const;

    // Returns the transform that moves a cube from -1 to 1 onto each box. The
    // model stands at zero and faces along x. `scale` makes it larger.
    [[nodiscard]] std::vector<render::Mat4> compute_boxes(std::span<const Layer> layers,
                                                          float scale) const;

private:
    struct Data;
    explicit Model(std::unique_ptr<const Data> data);

    std::unique_ptr<const Data> data_;
};

} // namespace animation
