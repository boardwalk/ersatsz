#include "render/overlay.h"

#include "logging/logging.h"
#include "render/shaders.h"

#include <cstring>

namespace render {

namespace {

const logging::Tag kLog("render");

constexpr std::uint32_t kMaxQuads = 65536;
constexpr VkFormat kFieldFormat = VK_FORMAT_R8_UNORM;

// These structs match the ones in overlay.slang.
struct QuadData {
    std::array<float, 4> box{};
    std::array<float, 4> field{};
    std::array<float, 4> color{};
    std::uint32_t kind = 0;
    std::uint32_t page = 0;
    float weight = 0.0F;
    float softness = 0.0F;
};

struct PictureData {
    std::array<float, 2> size{};
    std::array<float, 2> unused{};
};

} // namespace

std::expected<void, std::string> Overlay::start(const Gpu& gpu, VkFormat format) {
    gpu_ = gpu;
    return create_pipeline(format)
        .and_then([this] { return create_pool(); })
        .and_then([this] -> std::expected<void, std::string> {
            for (Frame& frame : frames_) {
                if (const std::expected<void, std::string> created = create_frame(frame);
                    !created) {
                    return created;
                }
            }
            return {};
        });
}

void Overlay::stop() {
    if (gpu_.device == VK_NULL_HANDLE) {
        return;
    }
    for (Frame& frame : frames_) {
        destroy_buffer(gpu_, frame.quads);
        destroy_buffer(gpu_, frame.staging);
    }
    for (Target& page : pages_) {
        destroy_target(gpu_, page);
    }
    vkDestroyDescriptorPool(gpu_.device, pool_, nullptr);
    vkDestroyPipeline(gpu_.device, pipeline_, nullptr);
    vkDestroyPipelineLayout(gpu_.device, layout_, nullptr);
    vkDestroyDescriptorSetLayout(gpu_.device, set_layout_, nullptr);
    vkDestroySampler(gpu_.device, sampler_, nullptr);
}

std::expected<void, std::string> Overlay::write_texels(std::uint32_t page, std::uint32_t x,
                                                       std::uint32_t y, std::uint32_t width,
                                                       std::uint32_t height,
                                                       std::span<const std::uint8_t> texels) {
    if (page >= kFieldPages || x + width > kFieldPageTexels || y + height > kFieldPageTexels ||
        texels.size() < static_cast<std::size_t>(width) * height || width == 0 || height == 0) {
        return {};
    }
    if (pages_.at(page).image == VK_NULL_HANDLE) {
        if (const std::expected<void, std::string> created = create_page(page); !created) {
            return created;
        }
    }
    pending_texels_.push_back({
        .page = page,
        .x = x,
        .y = y,
        .width = width,
        .height = height,
        .texels = std::vector<std::uint8_t>(
            texels.begin(), texels.begin() + (static_cast<std::ptrdiff_t>(width) * height)),
    });
    return {};
}

std::expected<void, std::string> Overlay::upload_texels(VkCommandBuffer commands,
                                                        std::size_t frame_index) {
    Frame& frame = frames_.at(frame_index);
    if (pending_texels_.empty()) {
        return {};
    }
    VkDeviceSize needed = 0;
    for (const PendingTexels& pending : pending_texels_) {
        needed += pending.texels.size();
    }
    if (needed > frame.staging_size) {
        destroy_buffer(gpu_, frame.staging);
        frame.staging_size = 0;
        const std::expected<Buffer, std::string> staging =
            create_buffer(gpu_, needed, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (!staging) {
            return std::unexpected(staging.error());
        }
        frame.staging = *staging;
        if (frame.staging.mapped == nullptr) {
            return std::unexpected("could not map the buffer for the glyphs' distance fields");
        }
        frame.staging_size = needed;
    }
    std::array<bool, kFieldPages> is_used{};
    for (const PendingTexels& pending : pending_texels_) {
        is_used.at(pending.page) = true;
    }
    for (std::uint32_t page = 0; page < kFieldPages; ++page) {
        if (!is_used.at(page)) {
            continue;
        }
        VkImage image = pages_.at(page).image;
        if (page_ready_.at(page)) {
            convert_layout(commands, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        } else {
            convert_layout(commands, image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            const VkClearColorValue nothing{};
            const VkImageSubresourceRange all = make_whole_range(VK_IMAGE_ASPECT_COLOR_BIT);
            vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &nothing, 1,
                                 &all);
            convert_layout(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        }
    }
    VkDeviceSize offset = 0;
    for (const PendingTexels& pending : pending_texels_) {
        std::memcpy(static_cast<std::byte*>(frame.staging.mapped) + offset, pending.texels.data(),
                    pending.texels.size());
        VkBufferImageCopy region{};
        region.bufferOffset = offset;
        region.imageSubresource = kWholeColor;
        region.imageOffset = {
            .x = static_cast<std::int32_t>(pending.x),
            .y = static_cast<std::int32_t>(pending.y),
            .z = 0,
        };
        region.imageExtent = {.width = pending.width, .height = pending.height, .depth = 1};
        vkCmdCopyBufferToImage(commands, frame.staging.buffer, pages_.at(pending.page).image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
        offset += pending.texels.size();
    }
    vmaFlushAllocation(gpu_.allocator, frame.staging.allocation, 0, VK_WHOLE_SIZE);
    for (std::uint32_t page = 0; page < kFieldPages; ++page) {
        if (is_used.at(page)) {
            convert_layout(commands, pages_.at(page).image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            page_ready_.at(page) = true;
        }
    }
    pending_texels_.clear();
    return {};
}

void Overlay::draw(VkCommandBuffer commands, std::size_t frame_index, const Target& target,
                   Extent size, const std::vector<Quad>& overlay) {
    const Frame& frame = frames_.at(frame_index);
    std::size_t count = overlay.size();
    if (count > kMaxQuads) {
        if (!warned_quads_) {
            logging::log_warning(kLog, "the interface has {} quads, but only {} are drawn", count,
                                 kMaxQuads);
            warned_quads_ = true;
        }
        count = kMaxQuads;
    }
    auto* quads = static_cast<QuadData*>(frame.quads.mapped);
    for (std::size_t i = 0; i < count; ++i) {
        const Quad& quad = overlay[i];
        quads[i] = {
            .box = {quad.left, quad.top, quad.right, quad.bottom},
            .field = {quad.u0, quad.v0, quad.u1, quad.v1},
            .color = {quad.color.r, quad.color.g, quad.color.b, quad.color.a},
            .kind = static_cast<std::uint32_t>(quad.kind),
            .page = quad.page,
            .weight = quad.weight,
            .softness = quad.softness,
        };
    }
    if (count > 0) {
        vmaFlushAllocation(gpu_.allocator, frame.quads.allocation, 0, VK_WHOLE_SIZE);
    }

    VkRenderingAttachmentInfo color{};
    color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
    color.imageView = target.view;
    color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
    color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
    color.clearValue.color = {.float32 = {0.0F, 0.0F, 0.0F, 0.0F}};
    VkRenderingInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    rendering.renderArea = {
        .offset = {.x = 0, .y = 0},
        .extent = {.width = size.width, .height = size.height},
    };
    rendering.layerCount = 1;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachments = &color;
    convert_layout(commands, target.image, VK_IMAGE_LAYOUT_UNDEFINED,
                   VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vkCmdBeginRendering(commands, &rendering);
    if (count == 0) {
        vkCmdEndRendering(commands);
        return;
    }
    const VkViewport viewport{
        .x = 0.0F,
        .y = 0.0F,
        .width = static_cast<float>(size.width),
        .height = static_cast<float>(size.height),
        .minDepth = 0.0F,
        .maxDepth = 1.0F,
    };
    vkCmdSetViewport(commands, 0, 1, &viewport);
    vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
    vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_);
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_, 0, 1, &frame.set, 0,
                            nullptr);
    const PictureData picture{
        .size = {static_cast<float>(size.width), static_cast<float>(size.height)},
        .unused = {},
    };
    vkCmdPushConstants(commands, layout_, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(picture), &picture);
    vkCmdDraw(commands, 6, static_cast<std::uint32_t>(count), 0, 0);
    vkCmdEndRendering(commands);
}

std::expected<void, std::string> Overlay::create_pipeline(VkFormat format) {
    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    if (const VkResult result = vkCreateSampler(gpu_.device, &sampler_info, nullptr, &sampler_);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateSampler", result));
    }
    const std::array bindings = {
        VkDescriptorSetLayoutBinding{
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
        },
        VkDescriptorSetLayoutBinding{
            .binding = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = &sampler_,
        },
        VkDescriptorSetLayoutBinding{
            .binding = 2,
            .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = kFieldPages,
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .pImmutableSamplers = nullptr,
        },
    };
    // Pages that do not exist yet are not bound.
    const std::array<VkDescriptorBindingFlags, 3> binding_flags = {
        0,
        0,
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
    };
    VkDescriptorSetLayoutBindingFlagsCreateInfo flags_info{};
    flags_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
    flags_info.bindingCount = static_cast<std::uint32_t>(binding_flags.size());
    flags_info.pBindingFlags = binding_flags.data();
    VkDescriptorSetLayoutCreateInfo set_info{};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_info.pNext = &flags_info;
    set_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
    set_info.pBindings = bindings.data();
    if (const VkResult result =
            vkCreateDescriptorSetLayout(gpu_.device, &set_info, nullptr, &set_layout_);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateDescriptorSetLayout", result));
    }
    const VkPushConstantRange push{
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
        .offset = 0,
        .size = sizeof(PictureData),
    };
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &set_layout_;
    layout_info.pushConstantRangeCount = 1;
    layout_info.pPushConstantRanges = &push;
    if (const VkResult result =
            vkCreatePipelineLayout(gpu_.device, &layout_info, nullptr, &layout_);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreatePipelineLayout", result));
    }

    VkShaderModuleCreateInfo module_info{};
    module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    module_info.codeSize = shaders::kOverlay.size() * sizeof(std::uint32_t);
    module_info.pCode = shaders::kOverlay.data();
    VkShaderModule shader = VK_NULL_HANDLE;
    if (const VkResult result = vkCreateShaderModule(gpu_.device, &module_info, nullptr, &shader);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateShaderModule", result));
    }
    const std::array stages = {
        VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage = VK_SHADER_STAGE_VERTEX_BIT,
            .module = shader,
            .pName = "vertex_overlay",
            .pSpecializationInfo = nullptr,
        },
        VkPipelineShaderStageCreateInfo{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
            .module = shader,
            .pName = "fragment_overlay",
            .pSpecializationInfo = nullptr,
        },
    };
    VkPipelineVertexInputStateCreateInfo vertex_input{};
    vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    VkPipelineInputAssemblyStateCreateInfo assembly{};
    assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    VkPipelineViewportStateCreateInfo viewport{};
    viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    viewport.viewportCount = 1;
    viewport.scissorCount = 1;
    const std::array dynamic = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic_state{};
    dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dynamic_state.dynamicStateCount = static_cast<std::uint32_t>(dynamic.size());
    dynamic_state.pDynamicStates = dynamic.data();
    VkPipelineRasterizationStateCreateInfo raster{};
    raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.lineWidth = 1.0F;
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
    // The result has premultiplied alpha.
    VkPipelineColorBlendAttachmentState blend_attachment{};
    blend_attachment.blendEnable = VK_TRUE;
    blend_attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
    blend_attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend_attachment.colorBlendOp = VK_BLEND_OP_ADD;
    blend_attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
    blend_attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend_attachment.alphaBlendOp = VK_BLEND_OP_ADD;
    blend_attachment.colorWriteMask = 0xFU;
    VkPipelineColorBlendStateCreateInfo blend{};
    blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    blend.attachmentCount = 1;
    blend.pAttachments = &blend_attachment;
    VkPipelineRenderingCreateInfo rendering{};
    rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rendering.colorAttachmentCount = 1;
    rendering.pColorAttachmentFormats = &format;

    VkGraphicsPipelineCreateInfo pipeline_info{};
    pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pipeline_info.pNext = &rendering;
    pipeline_info.stageCount = static_cast<std::uint32_t>(stages.size());
    pipeline_info.pStages = stages.data();
    pipeline_info.pVertexInputState = &vertex_input;
    pipeline_info.pInputAssemblyState = &assembly;
    pipeline_info.pViewportState = &viewport;
    pipeline_info.pRasterizationState = &raster;
    pipeline_info.pMultisampleState = &multisample;
    pipeline_info.pDepthStencilState = &depth;
    pipeline_info.pColorBlendState = &blend;
    pipeline_info.pDynamicState = &dynamic_state;
    pipeline_info.layout = layout_;
    const VkResult result = vkCreateGraphicsPipelines(gpu_.device, VK_NULL_HANDLE, 1,
                                                      &pipeline_info, nullptr, &pipeline_);
    vkDestroyShaderModule(gpu_.device, shader, nullptr);
    if (result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateGraphicsPipelines", result));
    }
    return {};
}

std::expected<void, std::string> Overlay::create_pool() {
    constexpr auto kSets = static_cast<std::uint32_t>(kFramesInFlight);
    const std::array pool_sizes = {
        VkDescriptorPoolSize{
            .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = kSets,
        },
        VkDescriptorPoolSize{
            .type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
            .descriptorCount = kSets * kFieldPages,
        },
        VkDescriptorPoolSize{
            .type = VK_DESCRIPTOR_TYPE_SAMPLER,
            .descriptorCount = kSets,
        },
    };
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = kSets;
    pool_info.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
    pool_info.pPoolSizes = pool_sizes.data();
    if (const VkResult result = vkCreateDescriptorPool(gpu_.device, &pool_info, nullptr, &pool_);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkCreateDescriptorPool", result));
    }
    return {};
}

std::expected<void, std::string> Overlay::create_frame(Frame& frame) {
    const std::expected<Buffer, std::string> quads =
        create_buffer(gpu_, sizeof(QuadData) * kMaxQuads, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                      VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
    if (!quads) {
        return std::unexpected(quads.error());
    }
    frame.quads = *quads;
    VkDescriptorSetAllocateInfo set_info{};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    set_info.descriptorPool = pool_;
    set_info.descriptorSetCount = 1;
    set_info.pSetLayouts = &set_layout_;
    if (const VkResult result = vkAllocateDescriptorSets(gpu_.device, &set_info, &frame.set);
        result != VK_SUCCESS) {
        return std::unexpected(describe_failure("vkAllocateDescriptorSets", result));
    }
    const VkDescriptorBufferInfo quads_info{
        .buffer = frame.quads.buffer,
        .offset = 0,
        .range = VK_WHOLE_SIZE,
    };
    VkWriteDescriptorSet write{};
    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    write.dstSet = frame.set;
    write.dstBinding = 0;
    write.descriptorCount = 1;
    write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
    write.pBufferInfo = &quads_info;
    vkUpdateDescriptorSets(gpu_.device, 1, &write, 0, nullptr);
    return {};
}

std::expected<void, std::string> Overlay::create_page(std::uint32_t page) {
    vkDeviceWaitIdle(gpu_.device);
    const std::expected<Target, std::string> created = create_image(
        gpu_, kFieldFormat, {.width = kFieldPageTexels, .height = kFieldPageTexels},
        VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, VK_IMAGE_ASPECT_COLOR_BIT);
    if (!created) {
        return std::unexpected(created.error());
    }
    pages_.at(page) = *created;
    page_ready_.at(page) = false;
    const VkDescriptorImageInfo image_info{
        .sampler = VK_NULL_HANDLE,
        .imageView = created->view,
        .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
    };
    for (const Frame& frame : frames_) {
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = frame.set;
        write.dstBinding = 2;
        write.dstArrayElement = page;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
        write.pImageInfo = &image_info;
        vkUpdateDescriptorSets(gpu_.device, 1, &write, 0, nullptr);
    }
    return {};
}

} // namespace render
