#include "render/pipelines.h"

#include "render/resources.h"

#include <array>
#include <cstddef>

namespace render {

namespace {

VkPipelineShaderStageCreateInfo make_stage(VkShaderModule shader, VkShaderStageFlagBits stage,
                                           const char* entry) {
    return {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .stage = stage,
        .module = shader,
        .pName = entry,
        .pSpecializationInfo = nullptr,
    };
}

} // namespace

std::expected<VkShaderModule, std::string> create_shader(VkDevice device,
                                                         std::span<const std::uint32_t> code) {
    VkShaderModuleCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    info.codeSize = code.size_bytes();
    info.pCode = code.data();
    VkShaderModule shader = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateShaderModule(device, &info, nullptr, &shader);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateShaderModule", result));
    }
    return shader;
}

std::expected<PipelineLayout, std::string>
create_layout(VkDevice device, std::span<const VkDescriptorSetLayoutBinding> bindings,
              const VkPushConstantRange& push, std::span<const VkDescriptorBindingFlags> flags) {
    VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{};
    flags_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    flags_info.bindingCount = static_cast<std::uint32_t>(flags.size());
    flags_info.pBindingFlags = flags.data();
    VkDescriptorSetLayoutCreateInfo set_info{};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_info.pNext = flags.empty() ? nullptr : &flags_info;
    set_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
    set_info.pBindings = bindings.data();
    PipelineLayout layout;
    if (const VkResult result =
            vkCreateDescriptorSetLayout(device, &set_info, nullptr, &layout.set);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateDescriptorSetLayout", result));
    }
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &layout.set;
    layout_info.pushConstantRangeCount = push.size > 0 ? 1 : 0;
    layout_info.pPushConstantRanges = &push;
    if (const VkResult result =
            vkCreatePipelineLayout(device, &layout_info, nullptr, &layout.pipeline);
        result != VK_SUCCESS) {
        destroy_layout(device, layout);
        return std::unexpected(describe_failure("vkCreatePipelineLayout", result));
    }
    return layout;
}

void destroy_layout(VkDevice device, PipelineLayout& layout) {
    vkDestroyPipelineLayout(device, layout.pipeline, nullptr);
    vkDestroyDescriptorSetLayout(device, layout.set, nullptr);
    layout = {};
}

std::expected<VkPipeline, std::string> create_compute_pipeline(VkDevice device,
                                                               VkShaderModule shader,
                                                               const char* entry,
                                                               VkPipelineLayout layout) {
    const VkComputePipelineCreateInfo info{
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .stage = make_stage(shader, VK_SHADER_STAGE_COMPUTE_BIT, entry),
        .layout = layout,
        .basePipelineHandle = VK_NULL_HANDLE,
        .basePipelineIndex = 0,
    };
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (const VkResult result =
            vkCreateComputePipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateComputePipelines", result));
    }
    return pipeline;
}

std::expected<VkPipeline, std::string> create_graphics_pipeline(VkDevice device,
                                                                const GraphicsPipeline& described) {
    const bool has_depth = described.depth_format != VK_FORMAT_UNDEFINED;
    const std::array stages = {
        make_stage(described.shader, VK_SHADER_STAGE_VERTEX_BIT, described.vertex),
        make_stage(described.shader, VK_SHADER_STAGE_FRAGMENT_BIT, described.fragment),
    };
    const VkVertexInputBindingDescription vertex_binding{
        .binding = 0,
        .stride = described.vertex_size,
        .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
    };
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vertex_input.vertexBindingDescriptionCount = described.attributes.empty() ? 0 : 1;
    vertex_input.pVertexBindingDescriptions = &vertex_binding;
    vertex_input.vertexAttributeDescriptionCount =
        static_cast<std::uint32_t>(described.attributes.size());
    vertex_input.pVertexAttributeDescriptions = described.attributes.data();
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = described.topology;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    // The last two are only for depth.
    constexpr std::array kDynamic = {
        VK_DYNAMIC_STATE_VIEWPORT,
        VK_DYNAMIC_STATE_SCISSOR,
        VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
        VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
    };
    VkPipelineDynamicStateCreateInfo dynamic_state{};
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = has_depth ? kDynamic.size() : 2;
    dynamic_state.pDynamicStates = kDynamic.data();
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.pNext = described.has_exact_lines ? &kExactLines : nullptr;
    raster.cullMode = described.culled;
    raster.lineWidth = 1.0F;
    if (described.is_wires) {
        raster.polygonMode = VK_POLYGON_MODE_LINE;
        raster.depthBiasEnable = VK_TRUE;
        raster.depthBiasConstantFactor = 2.0F;
        raster.depthBiasSlopeFactor = 2.0F;
    }
    const VkPipelineMultisampleStateCreateInfo multisample{
        .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT,
        .sampleShadingEnable = VK_FALSE,
        .minSampleShading = 0.0F,
        .pSampleMask = nullptr,
        .alphaToCoverageEnable = VK_FALSE,
        .alphaToOneEnable = VK_FALSE,
    };
    VkPipelineDepthStencilStateCreateInfo depth{};
    depth.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    depth.depthTestEnable = has_depth ? VK_TRUE : VK_FALSE;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = static_cast<std::uint32_t>(described.blends.size());
    blend.pAttachments = described.blends.data();
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = static_cast<std::uint32_t>(described.formats.size());
    rendering.pColorAttachmentFormats = described.formats.data();
    rendering.depthAttachmentFormat = described.depth_format;

    VkGraphicsPipelineCreateInfo info{};
    info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    info.pNext = &rendering;
    info.stageCount = static_cast<std::uint32_t>(stages.size());
    info.pStages = stages.data();
    info.pVertexInputState = &vertex_input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &viewport;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &multisample;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    info.pDynamicState = &dynamic_state;
    info.layout = described.layout;
    VkPipeline pipeline = VK_NULL_HANDLE;
    if (const VkResult result =
            vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &info, nullptr, &pipeline);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateGraphicsPipelines", result));
    }
    return pipeline;
}

} // namespace render
