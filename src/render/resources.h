#pragma once

#include "render/renderer.h"
#include "render/vk.h"

#include <cstddef>
#include <expected>
#include <string>

// Buffers and images on the graphics card, for the parts of the renderer.
namespace render {

// The CPU prepares a frame while the GPU draws the one before.
inline constexpr std::size_t kFramesInFlight = 2;

struct Gpu {
    VkDevice device = VK_NULL_HANDLE;
    VmaAllocator allocator = nullptr;
};

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    void* mapped = nullptr;
};

struct Target {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkImageView view = VK_NULL_HANDLE;
};

// Says which call failed.
[[nodiscard]] std::string describe_failure(const char* call, VkResult result);

// Without `access`, only the GPU can use the buffer. This and create_image
// return the reason on failure.
[[nodiscard]] std::expected<Buffer, std::string> create_buffer(const Gpu& gpu, VkDeviceSize size,
                                                               VkBufferUsageFlags usage,
                                                               VmaAllocationCreateFlags access);
[[nodiscard]] std::expected<Target, std::string> create_image(const Gpu& gpu, VkFormat format,
                                                              Extent size, VkImageUsageFlags usage,
                                                              VkImageAspectFlags aspect);

// These do nothing if there is nothing to destroy.
void destroy_buffer(const Gpu& gpu, Buffer& buffer);
void destroy_target(const Gpu& gpu, Target& target);

constexpr VkImageSubresourceRange make_whole_range(VkImageAspectFlags aspect) {
    return {
        .aspectMask = aspect,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
}

inline constexpr VkImageSubresourceLayers kWholeColor{
    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
    .mipLevel = 0,
    .baseArrayLayer = 0,
    .layerCount = 1,
};

// Waits for all earlier commands.
void convert_layout(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to,
                    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT);

} // namespace render
