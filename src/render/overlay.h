#pragma once

#include "render/resources.h"
#include "render/scene.h"
#include "render/vk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <vector>

namespace render {

// Draws the interface with overlay.slang, and keeps the pages of glyph distance
// fields. Functions that can fail return the reason.
class Overlay {
public:
    Overlay() = default;
    ~Overlay() = default;
    Overlay(const Overlay&) = delete;
    Overlay& operator=(const Overlay&) = delete;

    // `format` is that of the image to draw into.
    [[nodiscard]] std::expected<void, std::string> start(const Gpu& gpu, VkFormat format);
    // The device must be idle.
    void stop();

    // See Renderer::write_field_texels. The first write to a page waits for the
    // device, because the descriptor sets change.
    [[nodiscard]] std::expected<void, std::string>
    write_texels(std::uint32_t page, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                 std::uint32_t height, std::span<const std::uint8_t> texels);

    // Copies what was written to the pages, and clears pages that are new. Call
    // before draw().
    [[nodiscard]] std::expected<void, std::string> upload_texels(VkCommandBuffer commands,
                                                                 std::size_t frame_index);

    // Leaves `target` as a color attachment.
    void draw(VkCommandBuffer commands, std::size_t frame_index, const Target& target, Extent size,
              const std::vector<Quad>& overlay);

private:
    struct Frame {
        Buffer quads;
        VkDescriptorSet set = VK_NULL_HANDLE;
        // For texels on their way to the pages.
        Buffer staging;
        VkDeviceSize staging_size = 0;
    };

    struct PendingTexels {
        std::uint32_t page = 0;
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> texels;
    };

    [[nodiscard]] std::expected<void, std::string> create_pipeline(VkFormat format);
    [[nodiscard]] std::expected<void, std::string> create_pool();
    [[nodiscard]] std::expected<void, std::string> create_frame(Frame& frame);
    [[nodiscard]] std::expected<void, std::string> create_page(std::uint32_t page);

    Gpu gpu_;
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkDescriptorPool pool_ = VK_NULL_HANDLE;
    std::array<Frame, kFramesInFlight> frames_;
    std::array<Target, kFieldPages> pages_{};
    std::array<bool, kFieldPages> page_ready_{};
    std::vector<PendingTexels> pending_texels_;
    bool warned_quads_ = false;
};

} // namespace render
