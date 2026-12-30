#pragma once

#include "render/vk.h"

#include <cstdint>
#include <expected>
#include <span>
#include <string>

// Makes shaders, layouts and pipelines. On failure, each function returns the reason.
namespace render {

[[nodiscard]] std::expected<VkShaderModule, std::string>
create_shader(VkDevice device, std::span<const std::uint32_t> code);

constexpr VkDescriptorSetLayoutBinding make_binding(std::uint32_t number, VkDescriptorType type,
                                                    VkShaderStageFlags stages,
                                                    std::uint32_t count = 1,
                                                    const VkSampler* sampler = nullptr) {
    return {
        .binding = number,
        .descriptorType = type,
        .descriptorCount = count,
        .stageFlags = stages,
        .pImmutableSamplers = sampler,
    };
}

// The layout of a pipeline that uses one set.
struct PipelineLayout {
    VkDescriptorSetLayout set = VK_NULL_HANDLE;
    VkPipelineLayout pipeline = VK_NULL_HANDLE;
};
// `flags` are for each binding, or empty.
[[nodiscard]] std::expected<PipelineLayout, std::string>
create_layout(VkDevice device, std::span<const VkDescriptorSetLayoutBinding> bindings,
              const VkPushConstantRange& push = {},
              std::span<const VkDescriptorBindingFlags> flags = {});
void destroy_layout(VkDevice device, PipelineLayout& layout);

[[nodiscard]] std::expected<VkPipeline, std::string>
create_compute_pipeline(VkDevice device, VkShaderModule shader, const char* entry,
                        VkPipelineLayout layout);

// Drawing pipelines differ in these. The viewport and the scissor are set while
// drawing, and with a depth format also whether and how depth is compared and written.
struct GraphicsPipeline {
    VkShaderModule shader = VK_NULL_HANDLE;
    const char* vertex = nullptr;
    const char* fragment = nullptr;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    // One for each image that is drawn to.
    std::span<const VkFormat> formats;
    std::span<const VkPipelineColorBlendAttachmentState> blends;
    VkFormat depth_format = VK_FORMAT_UNDEFINED;
    // Empty if the shader makes the vertices.
    std::span<const VkVertexInputAttributeDescription> attributes;
    std::uint32_t vertex_size = 0;
    VkPrimitiveTopology topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkCullModeFlags culled = VK_CULL_MODE_NONE;
    bool has_exact_lines = false;
    // Draws only the edges of triangles, slightly nearer so that they are visible.
    bool is_wires = false;
};
[[nodiscard]] std::expected<VkPipeline, std::string>
create_graphics_pipeline(VkDevice device, const GraphicsPipeline& described);

} // namespace render
