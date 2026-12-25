#include "render/resources.h"

#include <VkBootstrap.h>

namespace render {

std::string describe_failure(const char* call, VkResult result) {
    return std::string(call) + " failed with VkResult " + std::to_string(result);
}

std::expected<Buffer, std::string> create_buffer(const Gpu& gpu, VkDeviceSize size,
                                                 VkBufferUsageFlags usage,
                                                 VmaAllocationCreateFlags access) {
    VkBufferCreateInfo buffer_info{};
    buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    buffer_info.size = size;
    buffer_info.usage = usage;
    VmaAllocationCreateInfo allocation_info{};
    allocation_info.flags = access != 0 ? access | VMA_ALLOCATION_CREATE_MAPPED_BIT : 0;
    allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
    Buffer buffer;
    VmaAllocationInfo allocated{};
    if (const VkResult result = vmaCreateBuffer(gpu.allocator, &buffer_info, &allocation_info,
                                                &buffer.buffer, &buffer.allocation, &allocated);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vmaCreateBuffer", result));
    }
    buffer.mapped = allocated.pMappedData;
    return buffer;
}

void destroy_buffer(const Gpu& gpu, Buffer& buffer) {
    if (buffer.buffer != VK_NULL_HANDLE) {
        vmaDestroyBuffer(gpu.allocator, buffer.buffer, buffer.allocation);
    }
    buffer = {};
}

std::expected<Target, std::string> create_image(const Gpu& gpu, VkFormat format, Extent size,
                                                VkImageUsageFlags usage,
                                                VkImageAspectFlags aspect) {
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = {.width = size.width, .height = size.height, .depth = 1},
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    Target target;
    VmaAllocationCreateInfo allocation_info{};
    allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
    if (const VkResult result = vmaCreateImage(gpu.allocator, &image_info, &allocation_info,
                                               &target.image, &target.allocation, nullptr);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vmaCreateImage", result));
    }
    VkImageViewCreateInfo view_info{};
    view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    view_info.image = target.image;
    view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
    view_info.format = format;
    view_info.subresourceRange = make_whole_range(aspect);
    if (const VkResult result = vkCreateImageView(gpu.device, &view_info, nullptr, &target.view);
        result != VK_SUCCESS) {
        destroy_target(gpu, target);
        return std::unexpected(describe_failure("vkCreateImageView", result));
    }
    return target;
}

void destroy_target(const Gpu& gpu, Target& target) {
    if (target.view != VK_NULL_HANDLE) {
        vkDestroyImageView(gpu.device, target.view, nullptr);
    }
    if (target.image != VK_NULL_HANDLE) {
        vmaDestroyImage(gpu.allocator, target.image, target.allocation);
    }
    target = {};
}

void convert_layout(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to,
                    VkImageAspectFlags aspect) {
    VkImageMemoryBarrier2 barrier{};
    barrier.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
    barrier.srcStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.srcAccessMask = VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.dstStageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
    barrier.dstAccessMask = VK_ACCESS_2_MEMORY_READ_BIT | VK_ACCESS_2_MEMORY_WRITE_BIT;
    barrier.oldLayout = from;
    barrier.newLayout = to;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = make_whole_range(aspect);

    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.imageMemoryBarrierCount = 1;
    dependency.pImageMemoryBarriers = &barrier;
    vkCmdPipelineBarrier2(commands, &dependency);
}

bool request_exact_lines(vkb::PhysicalDevice& device) {
    VkPhysicalDeviceLineRasterizationFeaturesEXT lines{};
    lines.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_LINE_RASTERIZATION_FEATURES_EXT;
    lines.bresenhamLines = VK_TRUE;
    return device.enable_extension_if_present(VK_EXT_LINE_RASTERIZATION_EXTENSION_NAME) &&
           device.enable_extension_features_if_present(lines);
}

} // namespace render
