#include "render/fsr3.h"

#include "render/shaders.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace render {

namespace {

// What fsr3.slang's Constants look like in memory, as a uniform buffer lays
// them out.
struct Constants {
    std::array<std::int32_t, 2> render_size{};
    std::array<std::int32_t, 2> previous_render_size{};
    std::array<std::int32_t, 2> upscale_size{};
    std::array<std::int32_t, 2> previous_upscale_size{};
    std::array<std::int32_t, 2> max_size{};
    std::array<float, 2> downscale_factor{};
    std::array<float, 4> device_to_view_depth{};
    std::array<float, 2> jitter{};
    std::array<float, 2> previous_jitter{};
    float tan_half_fov = 0.0F;
    float jitter_sequence_length = 0.0F;
    float frame_index = 0.0F;
    float unused0 = 0.0F;
    std::uint32_t spd_mips = 0;
    std::uint32_t spd_work_groups = 0;
    std::array<float, 2> unused1{};
    Mat4 clip_to_world;
    Mat4 previous_view_projection;
    std::array<float, 4> shift{};
    std::array<float, 4> eye{};
    std::array<float, 4> previous_eye{};
};

static_assert(offsetof(Constants, device_to_view_depth) == 48 &&
                  offsetof(Constants, tan_half_fov) == 80 && offsetof(Constants, spd_mips) == 96 &&
                  offsetof(Constants, clip_to_world) == 112 &&
                  offsetof(Constants, previous_view_projection) == 176 &&
                  offsetof(Constants, shift) == 240 && sizeof(Constants) == 288,
              "Constants is not laid out as fsr3.slang reads it");

// The passes, by their entry points, in the order they run.
constexpr std::array kPasses = {
    "fsr3_prepare_inputs", "fsr3_luma_pyramid",       "fsr3_shading_change_pyramid",
    "fsr3_shading_change", "fsr3_prepare_reactivity", "fsr3_luma_instability",
    "fsr3_accumulate",
};

enum Pass : std::uint8_t {
    PrepareInputs,
    LumaPyramid,
    ShadingChangePyramid,
    ShadingChangePass,
    PrepareReactivity,
    LumaInstability,
    Accumulate,
};

// The images the SDK makes for itself, and its output. The pairs, of which a
// frame reads one and writes the other, as the SDK takes them in turns.
enum Kind : std::uint8_t {
    DilatedMotion,
    DilatedDepth,
    ReconstructedDepth,
    Intermediate,
    Luma1,
    Luma2,
    LumaHistory1,
    LumaHistory2,
    SpdMips,
    FarthestMip1,
    Reactive,
    Accumulation1,
    Accumulation2,
    ShadingChange,
    NewLocks,
    History1,
    History2,
    Output,
    Kinds,
};

static_assert(Kinds == Fsr3::kKinds);

// How big an image is: the picture's size, or half of it each way.
enum class Size : std::uint8_t { Whole, Half };

struct Spec {
    VkFormat format;
    Size size;
    bool levels; // SPD's pyramid: every level down to a pixel
};

// The SDK's own formats for its images, by Fsr3::Kind.
constexpr std::array kSpecs = {
    Spec{.format = VK_FORMAT_R16G16_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R32_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R32_UINT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16G16B16A16_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16G16B16A16_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16G16_SFLOAT, .size = Size::Half, .levels = true},
    Spec{.format = VK_FORMAT_R16_SFLOAT, .size = Size::Half, .levels = false},
    Spec{.format = VK_FORMAT_R8G8B8A8_UNORM, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R8_UNORM, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R8_UNORM, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R8_UNORM, .size = Size::Half, .levels = false},
    Spec{.format = VK_FORMAT_R8_UNORM, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16G16B16A16_SFLOAT, .size = Size::Whole, .levels = false},
    Spec{.format = VK_FORMAT_R16G16B16A16_SFLOAT, .size = Size::Whole, .levels = false},
    // The output, light past white and all.
    Spec{.format = VK_FORMAT_R16G16B16A16_SFLOAT, .size = Size::Whole, .levels = false},
};

// The camera's moving further than this between two frames is taken as a
// jump, which begins the gathering again.
constexpr float kJumpMetres = 20.0F;

// The SDK's Halton sequence, which the jitter follows.
float halton(std::int32_t index, std::int32_t base) {
    float share = 1.0F;
    float result = 0.0F;
    for (std::int32_t left = index; left > 0; left /= base) {
        share /= static_cast<float>(base);
        result += share * static_cast<float>(left % base);
    }
    return result;
}

// ffxFsr3UpscalerGetJitterPhaseCount: more steps the more the picture is
// brought up.
std::int32_t phase_count(std::int32_t render_width, std::int32_t picture_width) {
    const float ratio = static_cast<float>(picture_width) / static_cast<float>(render_width);
    return static_cast<std::int32_t>(8.0F * ratio * ratio);
}

// `m` the other way round, worked out in doubles.
Mat4 inverse(const Mat4& m) {
    std::array<double, 16> a{};
    for (std::size_t i = 0; i < a.size(); ++i) {
        a.at(i) = static_cast<double>(m.m.at(i));
    }
    // The cofactors of the transpose, by minors of two rows at a time.
    const double s0 = (a[0] * a[5]) - (a[4] * a[1]);
    const double s1 = (a[0] * a[6]) - (a[4] * a[2]);
    const double s2 = (a[0] * a[7]) - (a[4] * a[3]);
    const double s3 = (a[1] * a[6]) - (a[5] * a[2]);
    const double s4 = (a[1] * a[7]) - (a[5] * a[3]);
    const double s5 = (a[2] * a[7]) - (a[6] * a[3]);
    const double c5 = (a[10] * a[15]) - (a[14] * a[11]);
    const double c4 = (a[9] * a[15]) - (a[13] * a[11]);
    const double c3 = (a[9] * a[14]) - (a[13] * a[10]);
    const double c2 = (a[8] * a[15]) - (a[12] * a[11]);
    const double c1 = (a[8] * a[14]) - (a[12] * a[10]);
    const double c0 = (a[8] * a[13]) - (a[12] * a[9]);
    const double determinant =
        (s0 * c5) - (s1 * c4) + (s2 * c3) + (s3 * c2) - (s4 * c1) + (s5 * c0);
    const double r = determinant != 0.0 ? 1.0 / determinant : 0.0;
    const std::array<double, 16> inverted = {
        ((a[5] * c5) - (a[6] * c4) + (a[7] * c3)) * r,
        ((-a[1] * c5) + (a[2] * c4) - (a[3] * c3)) * r,
        ((a[13] * s5) - (a[14] * s4) + (a[15] * s3)) * r,
        ((-a[9] * s5) + (a[10] * s4) - (a[11] * s3)) * r,
        ((-a[4] * c5) + (a[6] * c2) - (a[7] * c1)) * r,
        ((a[0] * c5) - (a[2] * c2) + (a[3] * c1)) * r,
        ((-a[12] * s5) + (a[14] * s2) - (a[15] * s1)) * r,
        ((a[8] * s5) - (a[10] * s2) + (a[11] * s1)) * r,
        ((a[4] * c4) - (a[5] * c2) + (a[7] * c0)) * r,
        ((-a[0] * c4) + (a[1] * c2) - (a[3] * c0)) * r,
        ((a[12] * s4) - (a[13] * s2) + (a[15] * s0)) * r,
        ((-a[8] * s4) + (a[9] * s2) - (a[11] * s0)) * r,
        ((-a[4] * c3) + (a[5] * c1) - (a[6] * c0)) * r,
        ((a[0] * c3) - (a[1] * c1) + (a[2] * c0)) * r,
        ((-a[12] * s3) + (a[13] * s1) - (a[14] * s0)) * r,
        ((a[8] * s3) - (a[9] * s1) + (a[10] * s0)) * r,
    };
    Mat4 result;
    for (std::size_t i = 0; i < inverted.size(); ++i) {
        result.m.at(i) = static_cast<float>(inverted.at(i));
    }
    return result;
}

// Every access of `from` finished before any of `to` begins.
void barrier(VkCommandBuffer commands, VkPipelineStageFlags2 from_stages,
             VkAccessFlags2 from_access, VkPipelineStageFlags2 to_stages,
             VkAccessFlags2 to_access) {
    VkMemoryBarrier2 memory{};
    memory.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
    memory.srcStageMask = from_stages;
    memory.srcAccessMask = from_access;
    memory.dstStageMask = to_stages;
    memory.dstAccessMask = to_access;
    VkDependencyInfo dependency{};
    dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
    dependency.memoryBarrierCount = 1;
    dependency.pMemoryBarriers = &memory;
    vkCmdPipelineBarrier2(commands, &dependency);
}

// What the passes and the clears do to the images and buffers, every bit
// of it.
constexpr VkPipelineStageFlags2 kWorkStages =
    VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_2_TRANSFER_BIT;
constexpr VkAccessFlags2 kWorkAccess = VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_SHADER_WRITE_BIT |
                                       VK_ACCESS_2_UNIFORM_READ_BIT |
                                       VK_ACCESS_2_TRANSFER_WRITE_BIT;

// One pass's writes, or the clears', seen by the next.
void between(VkCommandBuffer commands) {
    barrier(commands, kWorkStages, VK_ACCESS_2_SHADER_WRITE_BIT | VK_ACCESS_2_TRANSFER_WRITE_BIT,
            kWorkStages, kWorkAccess);
}

std::uint32_t groups(std::int32_t pixels, std::int32_t size) {
    return static_cast<std::uint32_t>(std::max((pixels + size - 1) / size, 1));
}

// What a binding of fsr3.slang is given.
enum class Use : std::uint8_t { Constants, Sampler, Color, Depth, Read, Write, State };

// A binding, and the image it reads or writes in each set: the first set's,
// then the second's, which differ for a pair of images taken in turns.
struct Slot {
    Use use;
    std::uint8_t first = 0;
    std::uint8_t second = 0;
    std::uint32_t level = 0; // for SPD's levels
};

// What each binding of fsr3.slang is given, in its order. A pair's first is
// read by the first set.
std::span<const Slot> slots() {
    static constexpr std::array kSlots = {
        Slot{.use = Use::Constants},
        Slot{.use = Use::Sampler},
        Slot{.use = Use::Color},
        Slot{.use = Use::Depth},
        Slot{.use = Use::Read, .first = DilatedMotion, .second = DilatedMotion},
        Slot{.use = Use::Write, .first = DilatedMotion, .second = DilatedMotion},
        Slot{.use = Use::Read, .first = DilatedDepth, .second = DilatedDepth},
        Slot{.use = Use::Write, .first = DilatedDepth, .second = DilatedDepth},
        Slot{.use = Use::Write, .first = ReconstructedDepth, .second = ReconstructedDepth},
        Slot{.use = Use::Read, .first = Intermediate, .second = Intermediate},
        Slot{.use = Use::Write, .first = Intermediate, .second = Intermediate},
        // This frame's luma, then the last's.
        Slot{.use = Use::Read, .first = Luma1, .second = Luma2},
        Slot{.use = Use::Write, .first = Luma1, .second = Luma2},
        Slot{.use = Use::Read, .first = Luma2, .second = Luma1},
        Slot{.use = Use::Read, .first = LumaHistory1, .second = LumaHistory2},
        Slot{.use = Use::Write, .first = LumaHistory2, .second = LumaHistory1},
        Slot{.use = Use::Read, .first = SpdMips, .second = SpdMips},
        Slot{.use = Use::Write, .first = SpdMips, .second = SpdMips, .level = 0},
        Slot{.use = Use::Write, .first = SpdMips, .second = SpdMips, .level = 1},
        Slot{.use = Use::Write, .first = SpdMips, .second = SpdMips, .level = 2},
        Slot{.use = Use::Write, .first = SpdMips, .second = SpdMips, .level = 3},
        Slot{.use = Use::Write, .first = SpdMips, .second = SpdMips, .level = 4},
        Slot{.use = Use::Write, .first = SpdMips, .second = SpdMips, .level = 5},
        Slot{.use = Use::Read, .first = FarthestMip1, .second = FarthestMip1},
        Slot{.use = Use::Write, .first = FarthestMip1, .second = FarthestMip1},
        Slot{.use = Use::Read, .first = Reactive, .second = Reactive},
        Slot{.use = Use::Write, .first = Reactive, .second = Reactive},
        Slot{.use = Use::Read, .first = Accumulation1, .second = Accumulation2},
        Slot{.use = Use::Write, .first = Accumulation2, .second = Accumulation1},
        Slot{.use = Use::Read, .first = ShadingChange, .second = ShadingChange},
        Slot{.use = Use::Write, .first = ShadingChange, .second = ShadingChange},
        Slot{.use = Use::Write, .first = NewLocks, .second = NewLocks},
        Slot{.use = Use::Read, .first = History1, .second = History2},
        Slot{.use = Use::Write, .first = History2, .second = History1},
        Slot{.use = Use::Write, .first = Output, .second = Output},
        Slot{.use = Use::State},
    };
    return kSlots;
}

} // namespace

bool Fsr3::start(VkDevice device, VkPhysicalDevice physical, VmaAllocator allocator,
                 std::string& error) {
    device_ = device;
    physical_ = physical;
    allocator_ = allocator;
    // Every image written by the passes and read by them, and the one they
    // keep the last frame's depth in with atomics.
    for (std::size_t kind = 0; kind < kSpecs.size(); ++kind) {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(physical_, kSpecs.at(kind).format, &properties);
        VkFormatFeatureFlags needed = VkFormatFeatureFlags{VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT} |
                                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
                                      VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT;
        if (kind == ReconstructedDepth) {
            needed = VkFormatFeatureFlags{VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT} |
                     VK_FORMAT_FEATURE_STORAGE_IMAGE_ATOMIC_BIT |
                     VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        } else if (kSpecs.at(kind).format == VK_FORMAT_R32_SFLOAT) {
            needed &= ~VkFormatFeatureFlags{VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT};
        }
        if ((properties.optimalTilingFeatures & needed) != needed) {
            error = "this graphics device cannot write FSR 3's images in format " +
                    std::to_string(kSpecs.at(kind).format);
            return false;
        }
    }

    VkSamplerCreateInfo sampler_info{};
    sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    sampler_info.magFilter = VK_FILTER_LINEAR;
    sampler_info.minFilter = VK_FILTER_LINEAR;
    sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    sampler_info.maxLod = VK_LOD_CLAMP_NONE;
    if (const VkResult result = vkCreateSampler(device_, &sampler_info, nullptr, &sampler_);
        result != VK_SUCCESS) {
        error = "vkCreateSampler failed for FSR 3";
        return false;
    }

    std::vector<VkDescriptorSetLayoutBinding> bindings;
    const auto add = [&bindings](VkDescriptorType type) {
        bindings.push_back({
            .binding = static_cast<std::uint32_t>(bindings.size()),
            .descriptorType = type,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
            .pImmutableSamplers = nullptr,
        });
    };
    for (const Slot& slot : slots()) {
        switch (slot.use) {
        case Use::Constants:
            add(VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
            break;
        case Use::Sampler:
            add(VK_DESCRIPTOR_TYPE_SAMPLER);
            bindings.back().pImmutableSamplers = &sampler_;
            break;
        case Use::Color:
        case Use::Depth:
        case Use::Read:
            add(VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
            break;
        case Use::Write:
            add(VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
            break;
        case Use::State:
            add(VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
            break;
        }
    }
    VkDescriptorSetLayoutCreateInfo set_info{};
    set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    set_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
    set_info.pBindings = bindings.data();
    if (vkCreateDescriptorSetLayout(device_, &set_info, nullptr, &set_layout_) != VK_SUCCESS) {
        error = "vkCreateDescriptorSetLayout failed for FSR 3";
        return false;
    }
    VkPipelineLayoutCreateInfo layout_info{};
    layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    layout_info.setLayoutCount = 1;
    layout_info.pSetLayouts = &set_layout_;
    if (vkCreatePipelineLayout(device_, &layout_info, nullptr, &layout_) != VK_SUCCESS) {
        error = "vkCreatePipelineLayout failed for FSR 3";
        return false;
    }

    // Both sets, from a pool of their own.
    std::vector<VkDescriptorPoolSize> pool_sizes;
    for (const VkDescriptorSetLayoutBinding& binding : bindings) {
        const auto same =
            std::ranges::find(pool_sizes, binding.descriptorType, &VkDescriptorPoolSize::type);
        if (same == pool_sizes.end()) {
            pool_sizes.push_back({.type = binding.descriptorType, .descriptorCount = 0});
        }
        std::ranges::find(pool_sizes, binding.descriptorType, &VkDescriptorPoolSize::type)
            ->descriptorCount += static_cast<std::uint32_t>(sets_.size());
    }
    VkDescriptorPoolCreateInfo pool_info{};
    pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pool_info.maxSets = static_cast<std::uint32_t>(sets_.size());
    pool_info.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
    pool_info.pPoolSizes = pool_sizes.data();
    if (vkCreateDescriptorPool(device_, &pool_info, nullptr, &pool_) != VK_SUCCESS) {
        error = "vkCreateDescriptorPool failed for FSR 3";
        return false;
    }
    const std::array layouts = {set_layout_, set_layout_};
    VkDescriptorSetAllocateInfo allocate{};
    allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    allocate.descriptorPool = pool_;
    allocate.descriptorSetCount = static_cast<std::uint32_t>(sets_.size());
    allocate.pSetLayouts = layouts.data();
    if (vkAllocateDescriptorSets(device_, &allocate, sets_.data()) != VK_SUCCESS) {
        error = "vkAllocateDescriptorSets failed for FSR 3";
        return false;
    }

    VkShaderModuleCreateInfo module_info{};
    module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    module_info.codeSize = shaders::kFsr3.size() * sizeof(std::uint32_t);
    module_info.pCode = shaders::kFsr3.data();
    VkShaderModule shader = VK_NULL_HANDLE;
    if (vkCreateShaderModule(device_, &module_info, nullptr, &shader) != VK_SUCCESS) {
        error = "vkCreateShaderModule failed for FSR 3";
        return false;
    }
    bool made = true;
    for (std::size_t pass = 0; pass < kPasses.size() && made; ++pass) {
        const VkComputePipelineCreateInfo pipeline_info{
            .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
            .pNext = nullptr,
            .flags = 0,
            .stage =
                {
                    .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                    .pNext = nullptr,
                    .flags = 0,
                    .stage = VK_SHADER_STAGE_COMPUTE_BIT,
                    .module = shader,
                    .pName = kPasses.at(pass),
                    .pSpecializationInfo = nullptr,
                },
            .layout = layout_,
            .basePipelineHandle = VK_NULL_HANDLE,
            .basePipelineIndex = 0,
        };
        made = vkCreateComputePipelines(device_, VK_NULL_HANDLE, 1, &pipeline_info, nullptr,
                                        &pipelines_.at(pass)) == VK_SUCCESS;
    }
    vkDestroyShaderModule(device_, shader, nullptr);
    if (!made) {
        error = "vkCreateComputePipelines failed for FSR 3";
        return false;
    }

    const auto buffer = [this](Buffer& made_buffer, VkDeviceSize size, VkBufferUsageFlags usage) {
        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = size;
        buffer_info.usage = usage | VK_BUFFER_USAGE_TRANSFER_DST_BIT;
        VmaAllocationCreateInfo allocation_info{};
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
        return vmaCreateBuffer(allocator_, &buffer_info, &allocation_info, &made_buffer.buffer,
                               &made_buffer.allocation, nullptr) == VK_SUCCESS;
    };
    if (!buffer(constants_, sizeof(Constants), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) ||
        !buffer(state_, 32, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT)) {
        error = "vmaCreateBuffer failed for FSR 3";
        return false;
    }
    return true;
}

void Fsr3::stop() {
    if (device_ == VK_NULL_HANDLE) {
        return;
    }
    destroy_images();
    for (Buffer* buffer : {&constants_, &state_}) {
        if (buffer->buffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, buffer->buffer, buffer->allocation);
        }
        *buffer = {};
    }
    for (VkPipeline& pipeline : pipelines_) {
        vkDestroyPipeline(device_, pipeline, nullptr);
        pipeline = VK_NULL_HANDLE;
    }
    vkDestroyDescriptorPool(device_, pool_, nullptr);
    vkDestroyPipelineLayout(device_, layout_, nullptr);
    vkDestroyDescriptorSetLayout(device_, set_layout_, nullptr);
    vkDestroySampler(device_, sampler_, nullptr);
    pool_ = VK_NULL_HANDLE;
    layout_ = VK_NULL_HANDLE;
    set_layout_ = VK_NULL_HANDLE;
    sampler_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
}

bool Fsr3::make_images(Extent size, std::string& error) {
    destroy_images();
    size_ = size;
    for (std::size_t kind = 0; kind < Kinds; ++kind) {
        if (!make_image(kind, size, error)) {
            return false;
        }
    }
    history_ = History{};
    // The world's images are made again after these, and given to read_from.
    color_ = VK_NULL_HANDLE;
    depth_ = VK_NULL_HANDLE;
    return true;
}

bool Fsr3::make_image(std::size_t kind, Extent size, std::string& error) {
    const Spec& spec = kSpecs.at(kind);
    const std::uint32_t width =
        spec.size == Size::Half ? std::max(size.width / 2, 1U) : std::max(size.width, 1U);
    const std::uint32_t height =
        spec.size == Size::Half ? std::max(size.height / 2, 1U) : std::max(size.height, 1U);
    Image& image = images_.at(kind);
    image.levels =
        spec.levels ? static_cast<std::uint32_t>(std::floor(std::log2(std::max(width, height)))) + 1
                    : 1;
    const VkImageCreateInfo image_info{
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .pNext = nullptr,
        .flags = 0,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = spec.format,
        .extent = {.width = width, .height = height, .depth = 1},
        .mipLevels = image.levels,
        .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = VkImageUsageFlags{VK_IMAGE_USAGE_STORAGE_BIT} | VK_IMAGE_USAGE_SAMPLED_BIT |
                 VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = 0,
        .pQueueFamilyIndices = nullptr,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
    VmaAllocationCreateInfo allocation_info{};
    allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
    if (vmaCreateImage(allocator_, &image_info, &allocation_info, &image.image, &image.allocation,
                       nullptr) != VK_SUCCESS) {
        error = "vmaCreateImage failed for FSR 3";
        return false;
    }
    const auto view = [&](std::uint32_t level, std::uint32_t count, VkImageView& made) {
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = image.image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = spec.format;
        view_info.subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel = level,
            .levelCount = count,
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        return vkCreateImageView(device_, &view_info, nullptr, &made) == VK_SUCCESS;
    };
    if (!view(0, image.levels, image.view)) {
        error = "vkCreateImageView failed for FSR 3";
        return false;
    }
    if (spec.levels) {
        // A picture under 64 pixels across has fewer than six levels: the
        // smallest stands in for the rest.
        for (std::uint32_t level = 0; level < kSpdWritten; ++level) {
            if (!view(std::min(level, image.levels - 1), 1, image.level_views.at(level))) {
                error = "vkCreateImageView failed for FSR 3";
                return false;
            }
        }
    }
    return true;
}

void Fsr3::destroy_images() {
    for (Image& image : images_) {
        for (VkImageView level : image.level_views) {
            vkDestroyImageView(device_, level, nullptr);
        }
        vkDestroyImageView(device_, image.view, nullptr);
        if (image.image != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator_, image.image, image.allocation);
        }
        image = Image{};
    }
}

void Fsr3::read_from(VkImageView color, VkImageView depth) {
    color_ = color;
    depth_ = depth;
    write_sets();
}

void Fsr3::write_sets() {
    if (images_.at(Output).image == VK_NULL_HANDLE || color_ == VK_NULL_HANDLE) {
        return;
    }
    const std::span<const Slot> all = slots();
    for (std::size_t turn = 0; turn < sets_.size(); ++turn) {
        std::vector<VkDescriptorImageInfo> images(all.size());
        std::vector<VkWriteDescriptorSet> writes;
        const VkDescriptorBufferInfo constants{
            .buffer = constants_.buffer,
            .offset = 0,
            .range = VK_WHOLE_SIZE,
        };
        const VkDescriptorBufferInfo state{
            .buffer = state_.buffer,
            .offset = 0,
            .range = VK_WHOLE_SIZE,
        };
        for (std::size_t binding = 0; binding < all.size(); ++binding) {
            const Slot& slot = all[binding];
            const Image& image = images_.at(turn == 0 ? slot.first : slot.second);
            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = sets_.at(turn);
            write.dstBinding = static_cast<std::uint32_t>(binding);
            write.descriptorCount = 1;
            VkDescriptorImageInfo& info = images.at(binding);
            info.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
            switch (slot.use) {
            case Use::Constants:
                write.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
                write.pBufferInfo = &constants;
                break;
            case Use::Sampler:
                continue; // it is the layout's own
            case Use::Color:
                info.imageView = color_;
                info.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
                write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                break;
            case Use::Depth:
                info.imageView = depth_;
                info.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL;
                write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                break;
            case Use::Read:
                info.imageView = image.view;
                write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                break;
            case Use::Write:
                info.imageView =
                    kSpecs.at(slot.first).levels ? image.level_views.at(slot.level) : image.view;
                write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_IMAGE;
                break;
            case Use::State:
                write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
                write.pBufferInfo = &state;
                break;
            }
            if (write.pBufferInfo == nullptr) {
                write.pImageInfo = &info;
            }
            writes.push_back(write);
        }
        vkUpdateDescriptorSets(device_, static_cast<std::uint32_t>(writes.size()), writes.data(), 0,
                               nullptr);
    }
}

void Fsr3::choose_jitter(Extent render, Extent size, bool moving) {
    render_ = render;
    if (!moving) {
        jitter_ = {0.0F, 0.0F};
        return;
    }
    // ffxFsr3UpscalerGetJitterOffset: Halton (2, 3) over as many steps as
    // the render size asks for, in its pixels, each from -0.5 to 0.5.
    const std::int32_t phases = std::max(
        phase_count(static_cast<std::int32_t>(render.width), static_cast<std::int32_t>(size.width)),
        1);
    const auto index =
        static_cast<std::int32_t>(jitter_index_ % static_cast<std::uint32_t>(phases));
    jitter_ = {halton(index + 1, 2) - 0.5F, halton(index + 1, 3) - 0.5F};
    jitter_index_ += 1;
}

Mat4 Fsr3::jittered(const Mat4& view_projection) const {
    // The picture moved right and down by the jitter, as the SDK's own
    // programs move it: in clip space, whose y points down the picture, in
    // proportion to w.
    const float right = 2.0F * jitter_[0] / static_cast<float>(render_.width);
    const float down = 2.0F * jitter_[1] / static_cast<float>(render_.height);
    Mat4 moved = view_projection;
    for (int column = 0; column < 4; ++column) {
        moved.at(column, 0) += right * view_projection.at(column, 3);
        moved.at(column, 1) += down * view_projection.at(column, 3);
    }
    return moved;
}

VkImageView Fsr3::output() const {
    return images_.at(Output).view;
}

void Fsr3::clear(VkCommandBuffer commands, std::size_t kind) const {
    const Image& image = images_.at(kind);
    const VkClearColorValue zero{};
    const VkImageSubresourceRange all{
        .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
        .baseMipLevel = 0,
        .levelCount = image.levels,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
    vkCmdClearColorImage(commands, image.image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all);
}

void Fsr3::record(VkCommandBuffer commands, const Camera& camera, bool jumped) {
    History& h = history_;
    const std::array render = {
        static_cast<std::int32_t>(render_.width),
        static_cast<std::int32_t>(render_.height),
    };
    const std::array upscale = {
        static_cast<std::int32_t>(size_.width),
        static_cast<std::int32_t>(size_.height),
    };

    // Where the last frame measured from, seen from here; and how far the
    // camera moved.
    std::array<float, 4> shift{};
    float moved = 0.0F;
    if (h.any) {
        for (std::size_t axis = 0; axis < 3; ++axis) {
            shift.at(axis) = static_cast<float>(camera.origin.at(axis) - h.camera.origin.at(axis));
        }
        const Vec3 now = camera.eye + Vec3(shift[0], shift[1], shift[2]);
        const Vec3 step = now - h.camera.eye;
        moved = std::sqrt(dot(step, step));
    }
    // Not when the render size changes: FSR 3 is made for one that changes
    // from frame to frame, and is given the last frame's.
    const bool first = h.fresh;
    const bool reset = first || !h.any || jumped || moved > kJumpMetres;
    h.fresh = false;
    const Camera& before = reset ? camera : h.camera;
    if (reset) {
        h.render = render;
        h.upscale = upscale;
        h.jitter = jitter_;
        shift = {};
    }

    // The constants, as the SDK's dispatch works them out.
    Constants k;
    k.render_size = render;
    k.previous_render_size = h.render;
    k.upscale_size = upscale;
    k.previous_upscale_size = h.upscale;
    k.max_size = upscale;
    k.downscale_factor = {
        static_cast<float>(render[0]) / static_cast<float>(upscale[0]),
        static_cast<float>(render[1]) / static_cast<float>(upscale[1]),
    };
    // The depth as FSR reads it, the wrong way round and not infinite
    // (setupDeviceDepthToViewSpaceDepthParams): view depth from it, and x
    // and y from the tangents of half the camera's angles.
    const auto near = static_cast<double>(camera.near);
    const auto far = static_cast<double>(camera.far);
    const float aspect = static_cast<float>(render[0]) / static_cast<float>(render[1]);
    const float tan_y = std::tan(camera.fov_y_radians * 0.5F);
    k.device_to_view_depth = {
        static_cast<float>(-near / (far - near)),
        static_cast<float>(near * far / (far - near)),
        tan_y * aspect,
        tan_y,
    };
    k.jitter = jitter_;
    k.previous_jitter = h.jitter;
    k.tan_half_fov = tan_y * aspect;
    const std::int32_t phases = phase_count(render[0], upscale[0]);
    if (reset || h.phase_count == 0.0F) {
        h.phase_count = static_cast<float>(phases);
    } else if (static_cast<float>(phases) > h.phase_count) {
        h.phase_count += 1.0F;
    } else if (static_cast<float>(phases) < h.phase_count) {
        h.phase_count -= 1.0F;
    }
    k.jitter_sequence_length = h.phase_count;
    h.frame_index = reset ? 0.0F : h.frame_index + 1.0F;
    k.frame_index = h.frame_index;
    // ffxSpdSetup over the render size, from its top left.
    const std::uint32_t spd_x = groups(render[0], 64);
    const std::uint32_t spd_y = groups(render[1], 64);
    k.spd_work_groups = spd_x * spd_y;
    k.spd_mips = static_cast<std::uint32_t>(
        std::min(std::floor(std::log2(static_cast<float>(std::max(render[0], render[1])))), 12.0F));
    k.clip_to_world = inverse(camera.view_projection);
    k.previous_view_projection = before.view_projection;
    k.shift = shift;
    k.eye = {camera.eye.x, camera.eye.y, camera.eye.z, 0.0F};
    k.previous_eye = {before.eye.x, before.eye.y, before.eye.z, 0.0F};

    if (first) {
        std::vector<VkImageMemoryBarrier2> layouts;
        for (const Image& image : images_) {
            VkImageMemoryBarrier2 layout{};
            layout.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2;
            layout.srcStageMask = VK_PIPELINE_STAGE_2_NONE;
            layout.dstStageMask = kWorkStages;
            layout.dstAccessMask = kWorkAccess;
            layout.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            layout.newLayout = VK_IMAGE_LAYOUT_GENERAL;
            layout.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            layout.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            layout.image = image.image;
            layout.subresourceRange = {
                .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
                .baseMipLevel = 0,
                .levelCount = image.levels,
                .baseArrayLayer = 0,
                .layerCount = 1,
            };
            layouts.push_back(layout);
        }
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.imageMemoryBarrierCount = static_cast<std::uint32_t>(layouts.size());
        dependency.pImageMemoryBarriers = layouts.data();
        vkCmdPipelineBarrier2(commands, &dependency);
    }
    // Everything before, of any kind, done with what this frame writes over:
    // the last frame's reads of it, the output's by the picture's last pass
    // among them.
    barrier(commands, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT, VK_ACCESS_2_MEMORY_WRITE_BIT,
            kWorkStages, kWorkAccess);

    vkCmdUpdateBuffer(commands, constants_.buffer, 0, sizeof(k), &k);
    // The SDK's clears: on its first frame both of the accumulation and luma
    // pairs, and the new locks, which the accumulation clears behind it as
    // it reads them but which start as whatever the memory held; when it
    // begins again, the accumulation read this frame and the frame's luma;
    // every frame the last frame's depth, to the furthest, 0 the wrong way
    // round, and SPD's pyramid and counter.
    const bool odd = (h.turn & 1U) != 0;
    if (first) {
        for (const Kind kind : {Accumulation1, Accumulation2, Luma1, Luma2, NewLocks}) {
            clear(commands, kind);
        }
    } else if (reset) {
        clear(commands, odd ? Accumulation2 : Accumulation1);
    }
    if (reset) {
        const std::array frame_info = {-1.0F, 1.0F, 0.0F, 0.0F};
        vkCmdUpdateBuffer(commands, state_.buffer, 16, sizeof(frame_info), frame_info.data());
    }
    clear(commands, ReconstructedDepth);
    clear(commands, SpdMips);
    vkCmdFillBuffer(commands, state_.buffer, 0, 16, 0);
    between(commands);

    vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_COMPUTE, layout_, 0, 1,
                            &sets_.at(odd ? 1 : 0), 0, nullptr);
    const auto dispatch = [&](Pass pass, std::uint32_t x, std::uint32_t y) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_COMPUTE, pipelines_.at(pass));
        vkCmdDispatch(commands, x, y, 1);
        between(commands);
    };
    const std::uint32_t render_x = groups(render[0], 8);
    const std::uint32_t render_y = groups(render[1], 8);
    dispatch(PrepareInputs, render_x, render_y);
    dispatch(LumaPyramid, spd_x, spd_y);
    dispatch(ShadingChangePyramid, spd_x, spd_y);
    dispatch(ShadingChangePass, groups(render[0] / 2, 8), groups(render[1] / 2, 8));
    dispatch(PrepareReactivity, render_x, render_y);
    dispatch(LumaInstability, render_x, render_y);
    dispatch(Accumulate, groups(upscale[0], 8), groups(upscale[1], 8));
    // The output for the picture's last pass.
    barrier(commands, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_SHADER_WRITE_BIT,
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_READ_BIT);

    // What the next frame takes as the last.
    h.any = true;
    h.turn += 1;
    h.render = render;
    h.upscale = upscale;
    h.jitter = jitter_;
    h.camera = camera;
}

} // namespace render
