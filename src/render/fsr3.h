#pragma once

#include "render/math.h"
#include "render/renderer.h"
#include "render/vk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace render {

// AMD's FidelityFX Super Resolution 3.1 upscaler, its passes in fsr3.slang,
// and here what the FidelityFX SDK's own program does for them
// (Kits/FidelityFX/upscalers/fsr3/internal/ffx_fsr3upscaler.cpp in 2.4.0):
// its images and the pairs of them it takes in turns, its constants, the
// jitter, the clears on its first frame and when it begins again, and its
// passes in its order. It brings the world, drawn at the render scale with
// the jitter, up to the picture's size, gathering each frame onto those
// before it; at the picture's own size, that smooths edges.
class Fsr3 {
public:
    // How many images it has: the SDK's own, and the output (fsr3.cpp
    // Kind).
    static constexpr std::size_t kKinds = 18;

    // A camera, as the passes need it: to read depth by, and to work out
    // how far the sky moved.
    struct Camera {
        // The scene to clip space, without the jitter, this frame and the
        // last, both measured as this frame's scene is; and the eye in each.
        Mat4 view_projection;
        Mat4 view_projection_before;
        Vec3 eye;
        Vec3 eye_before;
        float near = 0.0F;
        float far = 0.0F;
        float fov_y_radians = 0.0F;
    };

    Fsr3() = default;
    ~Fsr3() = default;
    Fsr3(const Fsr3&) = delete;
    Fsr3& operator=(const Fsr3&) = delete;

    // Makes all that does not change with the picture's size. False, with
    // `error` saying why, where the device cannot run it.
    bool start(VkDevice device, VkPhysicalDevice physical, VmaAllocator allocator,
               std::string& error);
    // Destroys everything. Nothing may be drawing.
    void stop();

    // Makes the images for a picture `size` big, which the world is never
    // drawn bigger than, and begins gathering frames again. Nothing may be
    // drawing. read_from is to be called after.
    bool make_images(Extent size, std::string& error);
    // Has the passes read the world's light, its depth, and how far what
    // each of its pixels shows moved, from these from now on. Nothing may
    // be drawing.
    void read_from(VkImageView color, VkImageView depth, VkImageView moved);

    // Chooses the jitter of a frame about to be drawn at `render`, of a
    // picture `size` big; none unless `moving`, for a frame that will be
    // shown as drawn, not given to record.
    void choose_jitter(Extent render, Extent size, bool moving);
    // Begins gathering again with the next frame recorded, the frames since
    // the last having been left out.
    void forget() {
        history_.any = false;
    }
    // `view_projection` moved by the frame's jitter; and how far that moves
    // the picture in clip space, right and down.
    [[nodiscard]] Mat4 jittered(const Mat4& view_projection) const;
    [[nodiscard]] std::array<float, 2> jitter_in_clip() const;

    // Records the passes, for the frame drawn at the size given to
    // choose_jitter, from `camera`. `jumped` says the camera did not come
    // here from where it was, which begins gathering again. The world's
    // light and motion must be ready to be read, and its depth as well, in
    // its read-only layout. The output is left ready for fragment shaders.
    void record(VkCommandBuffer commands, const Camera& camera, bool jumped);

    // What the passes leave: the picture at its size, in the general layout.
    [[nodiscard]] VkImageView output() const;

private:
    // The levels of SPD's pyramid that a pass writes.
    static constexpr std::uint32_t kSpdWritten = 6;

    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VkImageView view = VK_NULL_HANDLE;
        std::uint32_t levels = 1;
        // For SPD's pyramid, a view of each level written.
        std::array<VkImageView, kSpdWritten> level_views{};
    };

    struct Buffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
    };

    // Who wrote the last frame: what the next frame takes as the one
    // before it.
    struct History {
        bool fresh = true; // the images just made: the SDK's first execution
        bool any = false;  // a frame has been gathered since they were made
        std::uint32_t turn = 0;
        float frame_index = 0.0F;
        float phase_count = 0.0F; // follows the render size a step a frame
        std::array<float, 2> jitter{};
        std::array<std::int32_t, 2> render{};
        std::array<std::int32_t, 2> upscale{};
    };

    bool make_image(std::size_t kind, Extent size, std::string& error);
    void destroy_images();
    void write_sets();
    void clear(VkCommandBuffer commands, std::size_t kind) const;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = nullptr;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    // One set for each way round of the pairs.
    std::array<VkDescriptorSet, 2> sets_{};
    std::array<VkPipeline, 7> pipelines_{};
    Buffer constants_;
    Buffer state_;
    std::array<Image, kKinds> images_{};
    Extent size_;
    VkImageView color_ = VK_NULL_HANDLE;
    VkImageView depth_ = VK_NULL_HANDLE;
    VkImageView moved_ = VK_NULL_HANDLE;

    // The frame's jitter, in pixels of the size it is drawn at, and that
    // size; and where the jitter is in its sequence.
    std::array<float, 2> jitter_{};
    Extent render_;
    std::uint32_t jitter_index_ = 0;
    History history_;
};

} // namespace render
