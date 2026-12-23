#pragma once

#include "render/math.h"
#include "render/renderer.h"
#include "render/vk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>

// The upscaler of AMD's FidelityFX Super Resolution 3.1. fsr3.slang has its
// shaders, and this class replaces the SDK's program:
// Kits/FidelityFX/upscalers/fsr3/internal/ffx_fsr3upscaler.cpp in version
// 2.4.0. It also removes jagged edges when it does not scale.
namespace render {

class Fsr3 {
public:
    static constexpr std::size_t kImageCount = 18;

    // Both frames use the origin of the current one. The matrices are without
    // the jitter.
    struct Camera {
        Mat4 view_projection;
        Mat4 previous_view_projection;
        Vec3 eye;
        Vec3 previous_eye;
        float near = 0.0F;
        float far = 0.0F;
        float fov_y_radians = 0.0F;
    };

    Fsr3() = default;
    ~Fsr3() = default;
    Fsr3(const Fsr3&) = delete;
    Fsr3& operator=(const Fsr3&) = delete;

    // This and make_images return the reason on failure.
    [[nodiscard]] std::expected<void, std::string> start(VkDevice device, VkPhysicalDevice physical,
                                                         VmaAllocator allocator);
    // The device must be idle, as for the next two functions.
    void stop();

    // Call set_inputs() after this. The scene is never larger than `size`.
    [[nodiscard]] std::expected<void, std::string> make_images(Extent size);
    void set_inputs(VkImageView color, VkImageView depth, VkImageView motion);

    // Moves each frame by less than a pixel, so that several frames together
    // have more detail.
    void choose_jitter(Extent render_size, Extent size);
    [[nodiscard]] Mat4 apply_jitter(const Mat4& view_projection) const;
    [[nodiscard]] std::array<float, 2> get_jitter_in_clip() const;

    // The inputs must be readable by shaders. The output is ready for fragment
    // shaders. `jumped` starts again without the frames before.
    void upscale(VkCommandBuffer commands, const Camera& camera, bool jumped);

    // In the general layout.
    [[nodiscard]] VkImageView get_output() const;

private:
    static constexpr std::uint32_t kSpdLevels = 6;

    struct Image {
        VkImage image = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
        VkImageView view = VK_NULL_HANDLE;
        std::uint32_t levels = 1;
        // Only for the image with several levels.
        std::array<VkImageView, kSpdLevels> level_views{};
    };

    struct Buffer {
        VkBuffer buffer = VK_NULL_HANDLE;
        VmaAllocation allocation = nullptr;
    };

    // The state of the last frame.
    struct History {
        bool is_new = true; // no frame since the images were made
        bool has_frames = false;
        std::uint32_t turn = 0;
        float frame_index = 0.0F;
        float phase_count = 0.0F; // changes by up to 1 each frame
        std::array<float, 2> jitter{};
        std::array<std::int32_t, 2> render{};
        std::array<std::int32_t, 2> upscale{};
    };

    [[nodiscard]] std::expected<void, std::string> make_image(std::size_t kind, Extent size);
    void destroy_images();
    void write_sets();
    void clear_image(VkCommandBuffer commands, std::size_t kind) const;

    VkDevice device_ = VK_NULL_HANDLE;
    VkPhysicalDevice physical_ = VK_NULL_HANDLE;
    VmaAllocator allocator_ = nullptr;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    // Frames use them in turn, because some images are pairs: one is read
    // while the other is written.
    std::array<VkDescriptorSet, 2> sets_{};
    std::array<VkPipeline, 7> pipelines_{};
    Buffer constants_;
    Buffer state_;
    std::array<Image, kImageCount> images_{};
    Extent size_;
    VkImageView color_ = VK_NULL_HANDLE;
    VkImageView depth_ = VK_NULL_HANDLE;
    VkImageView motion_ = VK_NULL_HANDLE;

    std::array<float, 2> jitter_{};
    Extent render_;
    std::uint32_t jitter_index_ = 0;
    History history_;
};

} // namespace render
