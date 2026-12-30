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
    destroy_layout(gpu_.device, layout_);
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
    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, layout_.pipeline, 0, 1,
                            &frame.set, 0, nullptr);
    const PictureData picture{
        .size = {static_cast<float>(size.width), static_cast<float>(size.height)},
        .unused = {},
    };
    vkCmdPushConstants(commands, layout_.pipeline, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(picture),
                       &picture);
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
        make_binding(0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                     VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT),
        make_binding(1, VK_DESCRIPTOR_TYPE_SAMPLER, VK_SHADER_STAGE_FRAGMENT_BIT, 1, &sampler_),
        make_binding(2, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_SHADER_STAGE_FRAGMENT_BIT,
                     kFieldPages),
    };
    // Pages that do not exist yet are not bound.
    constexpr std::array<VkDescriptorBindingFlags, 3> kFlags = {
        0,
        0,
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT,
    };
    const VkPushConstantRange push{
        .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
        .offset = 0,
        .size = sizeof(PictureData),
    };
    const auto layout = create_layout(gpu_.device, bindings, push, kFlags);
    if (!layout) {
        return std::unexpected(layout.error());
    }
    layout_ = *layout;
    const auto shader = create_shader(gpu_.device, shaders::kOverlay);
    if (!shader) {
        return std::unexpected(shader.error());
    }
    // The result has premultiplied alpha.
    const VkPipelineColorBlendAttachmentState blend{
        .blendEnable = VK_TRUE,
        .srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA,
        .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .colorBlendOp = VK_BLEND_OP_ADD,
        .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
        .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
        .alphaBlendOp = VK_BLEND_OP_ADD,
        .colorWriteMask = 0xFU,
    };
    const auto pipeline =
        create_graphics_pipeline(gpu_.device, {
                                                  .shader = *shader,
                                                  .vertex = "vertex_overlay",
                                                  .fragment = "fragment_overlay",
                                                  .layout = layout_.pipeline,
                                                  .formats = std::span(&format, 1),
                                                  .blends = std::span(&blend, 1),
                                                  .attributes = {},
                                              });
    vkDestroyShaderModule(gpu_.device, *shader, nullptr);
    if (!pipeline) {
        return std::unexpected(pipeline.error());
    }
    pipeline_ = *pipeline;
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
    set_info.pSetLayouts = &layout_.set;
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
