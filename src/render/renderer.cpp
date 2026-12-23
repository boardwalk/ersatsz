#include "render/renderer.h"

#include "logging/logging.h"
#include "render/fsr3.h"
#include "render/shaders.h"
#include "render/vk.h"
#include "tracy/Tracy.hpp"
#include "tracy/TracyVulkan.hpp"
#include "work/work.h"

#include <VkBootstrap.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <expected>
#include <functional>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <queue>
#include <ranges>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#ifdef __APPLE__
#include "assets/assets.h"

#include <cstdlib>
#include <filesystem>

#include <dlfcn.h>
#endif

namespace render {

namespace {

const logging::Tag kLog("render");
const logging::Tag kVulkanLog("render.vulkan");

// Uploading meshes counts as work that is spread over frames.
const work::Kind kMeshWork("render.meshes");

// Linear light, where 1 is white. The first supported format is used.
constexpr std::array kWorldFormats = {
    VK_FORMAT_B10G11R11_UFLOAT_PACK32,
    VK_FORMAT_R16G16B16A16_SFLOAT,
};
// The movement of each pixel since the last frame, as a share of the picture.
constexpr VkFormat kMotionFormat = VK_FORMAT_R16G16_SFLOAT;
// With premultiplied alpha.
constexpr VkFormat kInterfaceFormat = VK_FORMAT_R8G8B8A8_SRGB;
constexpr VkFormat kPictureFormat = VK_FORMAT_R8G8B8A8_SRGB;
constexpr std::array kSrgbFormats = {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
constexpr std::array kHdr10Formats = {
    VK_FORMAT_A2B10G10R10_UNORM_PACK32,
    VK_FORMAT_A2R10G10B10_UNORM_PACK32,
};
// In nits, from BT.2408.
constexpr float kReferenceWhite = 203.0F;
constexpr float kMinRenderScale = 1.0F / 3.0F;
// In metres. A camera that moves further than this in one frame has jumped.
constexpr float kJumpDistance = 20.0F;
constexpr const char* kSentSrgb = "8-bit sRGB";
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT;

// The CPU prepares a frame while the GPU draws the one before.
constexpr std::size_t kFramesInFlight = 2;
// Each pane has a view for the screen and one through its doorway.
constexpr std::size_t kViewsPerPane = 2;
constexpr std::size_t kScreenView = 0;
constexpr std::size_t kDoorwayView = 1;
constexpr std::size_t kMaxViews = kViewsPerPane * kMaxPanes;

constexpr std::uint32_t kMaxInstances = 65536;
// cull.slang makes a list of draws for each group in each view.
constexpr std::size_t kMaxLists = kMaxViews * kGroupCount;
constexpr std::uint32_t kMaxDraws = 262144;
// Vulkan's five words, and the instance's slot.
constexpr std::uint32_t kCommandWords = 6;
// Slots per workgroup in cull.slang.
constexpr std::uint32_t kCullGroupSize = 64;

#ifdef TRACY_ENABLE
constexpr bool kProfiled = true;
#else
constexpr bool kProfiled = false;
#endif
constexpr std::uint32_t kNoSlot = 0xffffffffU;
constexpr std::uint32_t kMaxQuads = 65536;
constexpr VkFormat kFieldFormat = VK_FORMAT_R8_UNORM;

constexpr VkShaderStageFlags kDrawStages =
    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

// These structs match the ones in the shaders.
struct Globals {
    Mat4 view_projection; // with the jitter
    Mat4 previous_view_projection;
    std::array<float, 4> jitter{}; // in clip space, then the size of a pixel
    std::array<float, 4> light_direction{};
    std::array<float, 4> eye{};
    std::array<float, 4> distance{}; // curve radius, curve start, haze
    std::array<float, 4> background{};
    std::array<float, 4> clip_plane{};
    std::array<std::int32_t, 4> origin{}; // in whole metres
    // Two for each ring.
    std::array<std::array<float, 4>, kMaxRings * 2> rings{};
    std::array<std::int32_t, 4> doorway_area{};
};

struct InstanceData {
    Mat4 model;
    Mat4 previous_model;
    std::array<std::int32_t, 4> origin_and_ring{};
    // With the coverage.
    std::array<float, 4> color{};
    std::array<std::uint32_t, 4> mesh_group_views{};
};

struct DrawData {
    float flat = 0.0F;
    std::uint32_t first = 0;
};

// The part of a pane that shows a doorway's view, in clip space and in pixels.
// A little larger than the doorway.
struct DoorwayArea {
    float left = -1.0F;
    float top = -1.0F;
    float right = 1.0F;
    float bottom = 1.0F;
    VkRect2D pixels{};
};

// In cull.slang.
struct CullView {
    std::array<std::array<float, 4>, 5> planes{};
    std::array<std::int32_t, 4> origin{};
    std::array<float, 4> eye{};   // with the curve's radius
    std::array<float, 4> curve{}; // the curve's start
    std::array<std::array<float, 4>, kMaxRings / 4> shifts{};
};

struct CullParams {
    std::array<std::uint32_t, 4> sizes{}; // slots, and workgroups
    std::array<std::array<std::uint32_t, 4>, kMaxViews / 4> view_bits{};
    std::array<std::array<std::uint32_t, 4>, kMaxLists / 4> first{};
    std::array<std::array<std::uint32_t, 4>, kMaxLists / 4> capacity{};
    std::array<CullView, kMaxViews> views{};
};

// In overlay.slang.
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

// In present.slang.
struct OutputData {
    std::uint32_t mode = 0;
    float white = 0.0F;
    float headroom = 1.0F;
    float sharpness = 0.0F;
    // The top left corner of the pane.
    std::array<std::int32_t, 2> corner{};
};

enum class Encoding : std::uint8_t { Srgb = 0, Hdr10 = 1 };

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

// The images that a view is drawn into. `depth_view` is for FSR 3.
struct Targets {
    Target color;
    Target motion;
    Target depth;
    VkImageView depth_view = VK_NULL_HANDLE;
};

// The camera of a view in the last frame.
struct CameraHistory {
    bool is_set = false;
    Mat4 view_projection; // without the jitter
    Vec3 eye;
    std::array<std::int64_t, 3> origin{};
};

// The same, relative to the origin of this frame. If the camera jumped, it is
// the current one.
struct PreviousCamera {
    Mat4 view_projection;
    Vec3 eye;
    bool jumped = true;
};

// Stores the current camera and returns the last one.
PreviousCamera update_camera_history(CameraHistory& history, const Mat4& view_projection, Vec3 eye,
                                     const std::array<std::int64_t, 3>& origin, bool jumped) {
    PreviousCamera previous{.view_projection = view_projection, .eye = eye, .jumped = true};
    if (history.is_set && !jumped) {
        const Vec3 shift(static_cast<float>(origin[0] - history.origin[0]),
                         static_cast<float>(origin[1] - history.origin[1]),
                         static_cast<float>(origin[2] - history.origin[2]));
        const Vec3 previous_eye = history.eye - shift;
        const Vec3 step = eye - previous_eye;
        if (compute_dot(step, step) <= kJumpDistance * kJumpDistance) {
            previous = {
                .view_projection =
                    history.view_projection * make_transform(shift, {}, Vec3(1.0F, 1.0F, 1.0F)),
                .eye = previous_eye,
                .jumped = false,
            };
        }
    }
    history = {.is_set = true, .view_projection = view_projection, .eye = eye, .origin = origin};
    return previous;
}

// `rect` is in pixels, and `world` is the size the scene is drawn at.
struct PaneState {
    VkRect2D rect{};
    Extent world;
    Fsr3 fsr3;
    bool is_started = false;
    Targets screen;
    Targets doorway;
    VkDescriptorSet present_set = VK_NULL_HANDLE;
};

// Everything that exists once for each frame in flight.
struct Frame {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence finished = VK_NULL_HANDLE;
    VkSemaphore acquired = VK_NULL_HANDLE; // for the swapchain's image
    std::array<Buffer, kMaxViews> globals;
    // A copy of all instances, updated before use.
    Buffer instances;
    std::array<VkDescriptorSet, kMaxViews> sets{};
    // The input and the output of cull.slang.
    Buffer draws;
    Buffer counts;
    Buffer cull_params;
    // Only in profile builds.
    Buffer profile_counts;
    bool has_profile_counts = false;
    VkDescriptorSet cull_set = VK_NULL_HANDLE;
    Buffer quads;
    VkDescriptorSet overlay_set = VK_NULL_HANDLE;
    // For texels on their way to the glyph pages.
    Buffer staging;
    VkDeviceSize staging_size = 0;
};

// Two thirds of the size of Vertex, because there are millions.
struct PackedVertex {
    std::array<float, 3> position{};
    float far_height = 0.0F;
    // The fourth value is far_east here, and far_south in `far_normal`.
    std::array<std::int16_t, 4> normal{};
    std::array<std::int16_t, 4> far_normal{};
    // 10 bits per channel. The two highest bits mean checkered.
    std::uint32_t color = 0;
    std::uint32_t far_color = 0;
};

std::array<std::int16_t, 4> pack_normal(Vec3 normal, float shift) {
    const auto part = [](float value) {
        return static_cast<std::int16_t>(std::lround(std::clamp(value, -1.0F, 1.0F) * 32767.0F));
    };
    return {part(normal.x), part(normal.y), part(normal.z), part(shift)};
}

std::uint32_t pack_color(Color color) {
    const auto part = [](float value) {
        return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 1023.0F));
    };
    return part(color.r) | (part(color.g) << 10U) | (part(color.b) << 20U);
}

PackedVertex pack_vertex(const Vertex& vertex) {
    return {
        .position = {vertex.position.x, vertex.position.y, vertex.position.z},
        .far_height = vertex.far_height,
        .normal = pack_normal(vertex.normal, vertex.far_east),
        .far_normal = pack_normal(vertex.far_normal, vertex.far_south),
        .color = pack_color(vertex.color) | (vertex.checkered ? 3U << 30U : 0U),
        .far_color = pack_color(vertex.far_color),
    };
}

struct BufferRange {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

// Uses the first free range that is large enough, and otherwise grows the
// buffer.
std::uint32_t allocate_range(std::vector<BufferRange>& free_ranges, std::size_t& size,
                             std::uint32_t count) {
    for (std::size_t i = 0; i < free_ranges.size(); ++i) {
        if (free_ranges[i].count >= count) {
            const std::uint32_t first = free_ranges[i].first;
            free_ranges[i].first += count;
            free_ranges[i].count -= count;
            if (free_ranges[i].count == 0) {
                free_ranges.erase(free_ranges.begin() + static_cast<std::ptrdiff_t>(i));
            }
            return first;
        }
    }
    const auto first = static_cast<std::uint32_t>(size);
    size += count;
    return first;
}

// Joins neighbouring free ranges.
void release_range(std::vector<BufferRange>& free_ranges, BufferRange range) {
    if (range.count == 0) {
        return;
    }
    const auto after = std::ranges::lower_bound(free_ranges, range.first, {}, &BufferRange::first);
    const auto at = free_ranges.insert(after, range);
    const auto next = at + 1;
    if (next != free_ranges.end() && at->first + at->count == next->first) {
        at->count += next->count;
        free_ranges.erase(next);
    }
    if (at != free_ranges.begin()) {
        const auto before = at - 1;
        if (before->first + before->count == at->first) {
            before->count += at->count;
            free_ranges.erase(at);
        }
    }
}

// The place of a mesh in the shared buffers. The box from `low` to `high`
// holds both forms.
struct MeshRange {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    std::int32_t first_vertex = 0;
    std::uint32_t index_capacity = 0;
    std::uint32_t vertex_capacity = 0;
    Vec3 low;
    Vec3 high;
};

// The same for cull.slang.
struct MeshRecord {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    std::int32_t first_vertex = 0;
    std::uint32_t unused = 0;
    std::array<float, 4> low{};
    std::array<float, 4> high{};
};

// The place of a list in Frame::draws.
struct DrawList {
    std::uint32_t index = 0;
    std::uint32_t first = 0;
    std::uint32_t capacity = 0;
};

struct ViewDraws {
    std::array<DrawList, kGroupCount> lists;
    VkBuffer draws = VK_NULL_HANDLE;
    VkBuffer counts = VK_NULL_HANDLE;
};

VKAPI_ATTR VkBool32 VKAPI_CALL handle_validation_message(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT /*types*/,
    const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    static_cast<std::atomic<std::uint64_t>*>(user)->fetch_add(1);
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        logging::log_error(kVulkanLog, "{}", data->pMessage);
    } else {
        logging::log_warning(kVulkanLog, "{}", data->pMessage);
    }
    return VK_FALSE;
}

constexpr VkImageSubresourceRange make_whole_range(VkImageAspectFlags aspect) {
    return {
        .aspectMask = aspect,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
}

constexpr VkImageSubresourceLayers kWholeColor{
    .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT,
    .mipLevel = 0,
    .baseArrayLayer = 0,
    .layerCount = 1,
};

// Waits for all earlier commands.
void convert_layout(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to,
                    VkImageAspectFlags aspect = VK_IMAGE_ASPECT_COLOR_BIT) {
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

} // namespace

class Renderer::Vulkan {
public:
    explicit Vulkan(Options options) : options_(std::move(options)) {}

    ~Vulkan() {
        if (device_.device != VK_NULL_HANDLE) {
            vkDeviceWaitIdle(device_.device);
            for (PaneState& pane : panes_) {
                if (pane.is_started) {
                    pane.fsr3.stop();
                }
            }
            destroy_targets();
            for (VkSemaphore semaphore : present_semaphores_) {
                vkDestroySemaphore(device_.device, semaphore, nullptr);
            }
            swapchain_.destroy_image_views(views_);
            vkb::destroy_swapchain(swapchain_);
            destroy_buffer(vertices_);
            destroy_buffer(indices_);
            destroy_buffer(mesh_table_);
            for (Frame& frame : frames_) {
                for (Buffer& globals : frame.globals) {
                    destroy_buffer(globals);
                }
                destroy_buffer(frame.instances);
                destroy_buffer(frame.draws);
                destroy_buffer(frame.counts);
                destroy_buffer(frame.cull_params);
                destroy_buffer(frame.profile_counts);
                destroy_buffer(frame.quads);
                destroy_buffer(frame.staging);
                vkDestroySemaphore(device_.device, frame.acquired, nullptr);
                vkDestroyFence(device_.device, frame.finished, nullptr);
                vkDestroyCommandPool(device_.device, frame.pool, nullptr);
            }
            TracyVkDestroy(gpu_zones_);
            vkDestroyCommandPool(device_.device, utility_pool_, nullptr);
            vkDestroyDescriptorPool(device_.device, descriptor_pool_, nullptr);
            vkDestroyPipeline(device_.device, world_pipeline_, nullptr);
            vkDestroyPipeline(device_.device, wire_pipeline_, nullptr);
            vkDestroyPipeline(device_.device, doorway_pipeline_, nullptr);
            vkDestroyPipelineLayout(device_.device, pipeline_layout_, nullptr);
            vkDestroyDescriptorSetLayout(device_.device, set_layout_, nullptr);
            for (VkPipeline pass : cull_pipelines_) {
                vkDestroyPipeline(device_.device, pass, nullptr);
            }
            vkDestroyPipelineLayout(device_.device, cull_layout_, nullptr);
            vkDestroyDescriptorSetLayout(device_.device, cull_set_layout_, nullptr);
            vkDestroyPipeline(device_.device, overlay_pipeline_, nullptr);
            vkDestroyPipelineLayout(device_.device, overlay_layout_, nullptr);
            vkDestroyDescriptorSetLayout(device_.device, overlay_set_layout_, nullptr);
            vkDestroySampler(device_.device, linear_sampler_, nullptr);
            for (const auto& [format, pipeline] : present_pipelines_) {
                vkDestroyPipeline(device_.device, pipeline, nullptr);
            }
            vkDestroyShaderModule(device_.device, present_shader_, nullptr);
            vkDestroyPipelineLayout(device_.device, present_layout_, nullptr);
            vkDestroyDescriptorSetLayout(device_.device, present_set_layout_, nullptr);
            for (Target& page : pages_) {
                destroy_target(page);
            }
            if (allocator_ != nullptr) {
                vmaDestroyAllocator(allocator_);
            }
            vkb::destroy_device(device_);
        }
        if (instance_.instance != VK_NULL_HANDLE) {
            if (surface_ != VK_NULL_HANDLE) {
                vkb::destroy_surface(instance_, surface_);
            }
            vkb::destroy_instance(instance_);
        }
    }

    Vulkan(const Vulkan&) = delete;
    Vulkan& operator=(const Vulkan&) = delete;

    bool start() {
        return create_instance() && create_device() && create_pipeline() &&
               create_overlay_pipeline() && create_cull_pipelines() && create_frames() &&
               start_gpu_zones() && create_present() &&
               resize(options_.window ? options_.window->get_size() : options_.size) &&
               // Finds out now if FSR 3 cannot run here.
               update_panes({Pane{}}, 1.0F);
    }

    MeshId add_mesh(const MeshData& mesh) {
        return add_mesh(pack_mesh(mesh));
    }

    MeshId add_mesh(PackedMesh mesh) {
        meshes_.emplace_back();
        const MeshId id{static_cast<std::uint32_t>(meshes_.size() - 1)};
        replace_mesh(id, std::move(mesh));
        return id;
    }

    void replace_mesh(MeshId id, PackedMesh mesh) {
        MeshRange& range = meshes_.at(id.value);
        const std::size_t corners = mesh.vertices.size() / sizeof(PackedVertex);
        // Moves the mesh if it no longer fits.
        if (corners > range.vertex_capacity || mesh.indices.size() > range.index_capacity) {
            const BufferRange old_vertices{
                .first = static_cast<std::uint32_t>(range.first_vertex),
                .count = range.vertex_capacity,
            };
            release_range(free_vertices_, old_vertices);
            release_range(free_indices_,
                          {.first = range.first_index, .count = range.index_capacity});
            range.vertex_capacity = static_cast<std::uint32_t>(corners);
            range.index_capacity = static_cast<std::uint32_t>(mesh.indices.size());
            range.first_vertex = static_cast<std::int32_t>(
                allocate_range(free_vertices_, vertices_used_, range.vertex_capacity));
            range.first_index = allocate_range(free_indices_, indices_used_, range.index_capacity);
        }
        range.index_count = static_cast<std::uint32_t>(mesh.indices.size());
        range.low = Vec3(0.0F, 0.0F, 0.0F);
        range.high = Vec3(0.0F, 0.0F, 0.0F);
        for (std::size_t corner = 0; corner < corners; ++corner) {
            PackedVertex vertex;
            std::memcpy(&vertex, mesh.vertices.data() + (corner * sizeof(PackedVertex)),
                        sizeof(vertex));
            const auto [x, y, z] = vertex.position;
            const float low_y = std::min(y, vertex.far_height);
            const float high_y = std::max(y, vertex.far_height);
            if (corner == 0) {
                range.low = Vec3(x, low_y, z);
                range.high = Vec3(x, high_y, z);
            }
            range.low = Vec3(std::min(range.low.x, x), std::min(range.low.y, low_y),
                             std::min(range.low.z, z));
            range.high = Vec3(std::max(range.high.x, x), std::max(range.high.y, high_y),
                              std::max(range.high.z, z));
        }
        // The next frame uploads it.
        pending_meshes_.push_back({.id = id.value, .mesh = std::move(mesh)});
    }

    InstanceId add_instance(const Instance& instance) {
        std::uint32_t slot = kNoSlot;
        if (!free_slots_.empty()) {
            slot = free_slots_.top();
            free_slots_.pop();
        } else if (slots_.size() < kMaxInstances) {
            slot = static_cast<std::uint32_t>(slots_.size());
            slots_.emplace_back();
            slot_frames_.push_back(0);
        } else {
            if (!warned_instances_) {
                logging::log_warning(kLog, "too many objects to draw; some are left out");
                warned_instances_ = true;
            }
            return {kNoSlot};
        }
        slots_[slot] = pack_instance(instance);
        count_instance(slots_[slot], 1);
        add_changed_slot(slot);
        return {slot};
    }

    void update_instance(InstanceId id, const Instance& instance) {
        if (id.value >= slots_.size()) {
            return;
        }
        const InstanceData updated = pack_instance(instance);
        InstanceData& current = slots_[id.value];
        // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison)
        if (std::memcmp(&updated, &current, sizeof(updated)) == 0) {
            return;
        }
        count_instance(current, -1);
        current = updated;
        count_instance(current, 1);
        add_changed_slot(id.value);
    }

    void remove_instance(InstanceId id) {
        if (id.value >= slots_.size()) {
            return;
        }
        count_instance(slots_[id.value], -1);
        slots_[id.value] = {};
        add_changed_slot(id.value);
        free_slots_.push(id.value);
    }

    // An instance with no mesh is in no view.
    [[nodiscard]] InstanceData pack_instance(const Instance& instance) const {
        const auto metres = [](std::int64_t value) {
            return static_cast<std::int32_t>(
                std::clamp<std::int64_t>(value, std::numeric_limits<std::int32_t>::min(),
                                         std::numeric_limits<std::int32_t>::max()));
        };
        const bool is_drawn = instance.mesh.value < meshes_.size() &&
                              static_cast<std::size_t>(instance.group) < kGroupCount;
        return {
            .model = instance.transform,
            .previous_model = instance.previous_transform.value_or(instance.transform),
            .origin_and_ring =
                {
                    metres(instance.origin[0]),
                    metres(instance.origin[1]),
                    metres(instance.origin[2]),
                    instance.ring && *instance.ring < kMaxRings
                        ? static_cast<std::int32_t>(*instance.ring)
                        : -1,
                },
            .color = {instance.color.r, instance.color.g, instance.color.b, instance.coverage},
            .mesh_group_views =
                {
                    instance.mesh.value,
                    static_cast<std::uint32_t>(instance.group),
                    is_drawn ? instance.views : 0U,
                    0U,
                },
        };
    }

    // Counts instances by view and group, to know how long the draw lists can
    // be.
    void count_instance(const InstanceData& instance, int change) {
        const std::uint32_t group = instance.mesh_group_views[1];
        if (group >= kGroupCount) {
            return;
        }
        for (std::size_t bit = 0; bit < group_counts_.size(); ++bit) {
            if ((instance.mesh_group_views[2] & (1U << bit)) != 0) {
                group_counts_.at(bit).at(group) += static_cast<std::uint32_t>(change);
            }
        }
    }

    // Every frame in flight has its own copy to update.
    void add_changed_slot(std::uint32_t slot) {
        for (std::size_t frame = 0; frame < kFramesInFlight; ++frame) {
            const auto bit = static_cast<std::uint8_t>(1U << frame);
            if ((slot_frames_[slot] & bit) == 0) {
                slot_frames_[slot] |= bit;
                changed_slots_.at(frame).push_back(slot);
            }
        }
    }

    void write_field_texels(std::uint32_t page, std::uint32_t x, std::uint32_t y,
                            std::uint32_t width, std::uint32_t height,
                            std::span<const std::uint8_t> texels) {
        if (page >= kFieldPages || x + width > kFieldPageTexels || y + height > kFieldPageTexels ||
            texels.size() < static_cast<std::size_t>(width) * height || width == 0 || height == 0) {
            return;
        }
        if (pages_.at(page).image == VK_NULL_HANDLE && !create_page(page)) {
            return;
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
    }

    bool draw(const Picture& picture) {
        wait_times_ = {};
        if (picture.panes.empty() || picture.panes.size() > kMaxPanes) {
            return fail("the number of panes in a picture must be from 1 to " +
                        std::to_string(kMaxPanes));
        }
        if (options_.window) {
            const SwapchainState fit = update_swapchain(*options_.window);
            if (fit != SwapchainState::Ready) {
                return fit == SwapchainState::Minimised;
            }
        }
        if (!update_panes(picture.panes, picture.render_scale) || !upload_meshes()) {
            return false;
        }
        // The same conversion as in AMD's FSR 3.
        const float stops = 2.0F - (2.0F * std::clamp(picture.sharpening, 0.0F, 1.0F));
        sharpening_ = std::exp2(-stops);

        Frame& frame = frames_.at(frame_index_);
        const Clock::time_point before_fence = Clock::now();
        {
            ZoneScopedN("waiting for the GPU");
            vkWaitForFences(device_.device, 1, &frame.finished, VK_TRUE, UINT64_MAX);
        }
        wait_times_.gpu += get_time_since(before_fence);
        report_profile_counts(frame);

        std::uint32_t screen_image = 0;
        if (options_.window) {
            const Clock::time_point before_image = Clock::now();
            ZoneScopedN("waiting for the screen");
            const VkResult acquired =
                vkAcquireNextImageKHR(device_.device, swapchain_.swapchain, UINT64_MAX,
                                      frame.acquired, VK_NULL_HANDLE, &screen_image);
            wait_times_.screen += get_time_since(before_image);
            if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
                needs_swapchain_ = true;
                return true; // try again in the next frame
            }
            if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) {
                return fail("vkAcquireNextImageKHR", acquired);
            }
        }

        vkResetFences(device_.device, 1, &frame.finished);
        vkResetCommandPool(device_.device, frame.pool, 0);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(frame.commands, &begin);
        TracyVkCollect(gpu_zones_, frame.commands);
        if (!upload_texels(frame)) {
            return false;
        }

        update_instances(frame);
        prepare_draw_lists(frame, picture);
        cull_instances(frame);

        for (std::size_t pane = 0; pane < picture.panes.size(); ++pane) {
            draw_pane(frame, pane, picture.panes.at(pane).scene);
        }
        vmaFlushAllocation(allocator_, frame.instances.allocation, 0, VK_WHOLE_SIZE);
        {
            TracyVkZone(gpu_zones_, frame.commands, "overlay");
            draw_overlay(frame, picture.overlay);
        }
        convert_layout(frame.commands, interface_.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (options_.window) {
            VkImage image = images_.at(screen_image);
            convert_layout(frame.commands, image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            TracyVkZone(gpu_zones_, frame.commands, "drawing to the screen");
            compose_picture(frame.commands, views_.at(screen_image), screen_pipeline_,
                            hdr10_ ? Encoding::Hdr10 : Encoding::Srgb);
            convert_layout(frame.commands, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }
        vkEndCommandBuffer(frame.commands);

        ZoneScopedN("submitting");
        if (!submit(frame, screen_image)) {
            return false;
        }
        frame_index_ = (frame_index_ + 1) % frames_.size();
        has_frame_ = true;
        return true;
    }

    void draw_pane(Frame& frame, std::size_t pane_index, const Scene& scene) {
        PaneState& pane = panes_.at(pane_index);
        const std::size_t screen_view = (pane_index * kViewsPerPane) + kScreenView;
        const std::size_t doorway_view = (pane_index * kViewsPerPane) + kDoorwayView;
        // Both views use the same jitter, so that they line up. The doorway's
        // comes first, because the other one shows it.
        pane.fsr3.choose_jitter(pane.world, get_size(pane));
        const bool has_doorway_view = scene.doorway_view.has_value();
        if (has_doorway_view) {
            const DoorwayView& doorway = *scene.doorway_view;
            const PreviousCamera previous = update_camera_history(
                camera_histories_.at(doorway_view), make_view_projection(pane, doorway.camera),
                doorway.camera.position, doorway.origin, scene.jumped);
            const ViewDraws doorway_draws = write_frame_data(
                frame, scene, doorway.camera, previous, doorway.view, doorway.origin, doorway_view);
            TracyVkZone(gpu_zones_, frame.commands, "view through doorways");
            draw_view(frame, scene, doorway_draws, doorway_view, false);
        } else {
            // The next one may be another doorway.
            camera_histories_.at(doorway_view).is_set = false;
        }
        const Camera& camera = scene.camera;
        const Mat4 view_projection = make_view_projection(pane, camera);
        const PreviousCamera previous =
            update_camera_history(camera_histories_.at(screen_view), view_projection,
                                  camera.position, scene.origin, scene.jumped);
        const ViewDraws draws =
            write_frame_data(frame, scene, camera, previous, scene.view, scene.origin, screen_view);
        {
            TracyVkZone(gpu_zones_, frame.commands, "world");
            draw_view(frame, scene, draws, screen_view, has_doorway_view);
        }
        for (const Target* target : {&pane.screen.color, &pane.screen.motion}) {
            convert_layout(frame.commands, target->image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        convert_layout(frame.commands, pane.screen.depth.image,
                       VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                       VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT);
        TracyVkZone(gpu_zones_, frame.commands, "FSR 3");
        pane.fsr3.upscale(frame.commands,
                          {
                              .view_projection = view_projection,
                              .previous_view_projection = previous.view_projection,
                              .eye = camera.position,
                              .previous_eye = previous.eye,
                              .near = camera.near,
                              .far = camera.far,
                              .fov_y_radians = camera.fov_y_radians,
                          },
                          previous.jumped);
    }

    Image read_pixels() {
        Image image;
        if (!has_frame_) {
            return image;
        }
        vkQueueWaitIdle(queue_);
        VkPipeline pipeline = get_present_pipeline(kPictureFormat);
        if (pipeline == VK_NULL_HANDLE) {
            return image;
        }
        const VkDeviceSize size = VkDeviceSize{extent_.width} * extent_.height * 4;
        Buffer pixels = create_buffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                      VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
        Target picture;
        if (pixels.buffer == VK_NULL_HANDLE ||
            !create_image(picture, kPictureFormat, extent_,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT)) {
            destroy_target(picture);
            destroy_buffer(pixels);
            return image;
        }

        run_once([&](VkCommandBuffer commands) {
            convert_layout(commands, picture.image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            compose_picture(commands, picture.view, pipeline, Encoding::Srgb);
            convert_layout(commands, picture.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                           VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
            VkBufferImageCopy region{};
            region.imageSubresource = kWholeColor;
            region.imageExtent = {.width = extent_.width, .height = extent_.height, .depth = 1};
            vkCmdCopyImageToBuffer(commands, picture.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
                                   pixels.buffer, 1, &region);
        });

        image.size = extent_;
        image.rgba.resize(static_cast<std::size_t>(size));
        vmaInvalidateAllocation(allocator_, pixels.allocation, 0, VK_WHOLE_SIZE);
        if (pixels.mapped != nullptr) {
            std::memcpy(image.rgba.data(), pixels.mapped, image.rgba.size());
        }
        destroy_target(picture);
        destroy_buffer(pixels);
        return image;
    }

    [[nodiscard]] Extent get_picture_size() const {
        return extent_;
    }

    [[nodiscard]] const std::string& get_error() const {
        return error_;
    }
    [[nodiscard]] const std::string& get_device_name() const {
        return device_name_;
    }
    [[nodiscard]] std::uint64_t count_validation_messages() const {
        return validation_messages_;
    }
    [[nodiscard]] WaitTimes get_wait_times() const {
        return wait_times_;
    }

private:
    using Clock = std::chrono::steady_clock;

    static std::uint64_t get_time_since(Clock::time_point before) {
        return static_cast<std::uint64_t>(
            std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now() - before).count());
    }

    bool fail(const std::string& what) {
        error_ = what;
        return false;
    }

    bool fail(const char* call, VkResult result) {
        return fail(std::string(call) + " failed with VkResult " + std::to_string(result));
    }

    static VkResult load_vulkan() {
#ifdef __APPLE__
        if (const char* path = find_vulkan_library()) {
            void* library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
            if (library == nullptr) {
                return VK_ERROR_INITIALIZATION_FAILED;
            }
            volkInitializeCustom(reinterpret_cast<PFN_vkGetInstanceProcAddr>(
                dlsym(library, "vkGetInstanceProcAddr")));
            return VK_SUCCESS;
        }
#endif
        return volkInitialize();
    }

    bool create_instance() {
        if (const VkResult loaded = load_vulkan(); loaded != VK_SUCCESS) {
            return fail("no Vulkan library was found on this machine");
        }
        vkb::InstanceBuilder builder(vkGetInstanceProcAddr);
        builder.set_app_name("ersatsz").require_api_version(1, 3, 0);
        if (options_.validation) {
            builder.enable_validation_layers()
                .set_debug_callback(handle_validation_message)
                .set_debug_callback_user_data_pointer(&validation_messages_)
                .set_debug_messenger_severity(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                              VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
                // General messages are about other drivers on the machine.
                .set_debug_messenger_type(VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT);
        }
        if (options_.window) {
            for (const std::string& extension : options_.window->instance_extensions) {
                builder.enable_extension(extension);
            }
            // Needed for HDR10.
            const auto system = vkb::SystemInfo::get_system_info(vkGetInstanceProcAddr);
            if (system && system.value().is_extension_available(
                              VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME)) {
                builder.enable_extension(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME);
            }
        } else {
            builder.set_headless();
        }
        auto instance = builder.build();
        if (!instance) {
            return fail("could not start Vulkan 1.3: " + instance.error().message());
        }
        instance_ = instance.value();
        volkLoadInstance(instance_.instance);

        if (options_.window) {
            surface_ = options_.window->create_surface(instance_.instance);
            if (surface_ == VK_NULL_HANDLE) {
                return fail("the window has no surface to draw on");
            }
        }
        return true;
    }

    bool create_device() {
        VkPhysicalDeviceVulkan13Features features13{};
        features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        features13.dynamicRendering = VK_TRUE;
        features13.synchronization2 = VK_TRUE;
        // For the instance's index in shaders.
        VkPhysicalDeviceVulkan11Features features11{};
        features11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        features11.shaderDrawParameters = VK_TRUE;
        VkPhysicalDeviceVulkan12Features features12{};
        features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        features12.descriptorIndexing = VK_TRUE;
        features12.runtimeDescriptorArray = VK_TRUE;
        features12.descriptorBindingPartiallyBound = VK_TRUE;
        features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;

        // For views through doorways.
        VkPhysicalDeviceFeatures features{};
        features.shaderClipDistance = VK_TRUE;
        // For the lists of cull.slang.
        features.multiDrawIndirect = VK_TRUE;
        features12.drawIndirectCount = VK_TRUE;
        // For FSR 3.
        features.shaderStorageImageExtendedFormats = VK_TRUE;
        // Some draws write light but no motion.
        features.independentBlend = VK_TRUE;

        vkb::PhysicalDeviceSelector selector(instance_);
        selector.set_minimum_version(1, 3)
            .set_required_features(features)
            .set_required_features_11(features11)
            .set_required_features_12(features12)
            .set_required_features_13(features13)
            .allow_any_gpu_device_type()
            .prefer_gpu_device_type(vkb::PreferredDeviceType::discrete);
        if (surface_ != VK_NULL_HANDLE) {
            selector.set_surface(surface_);
        } else {
            selector.require_present(false);
        }
        auto chosen = selector.select();
        if (!chosen) {
            return fail("no graphics device on this machine has what the renderer needs: " +
                        chosen.error().message());
        }
        device_name_ = chosen->name;
        has_hdr_metadata_ = surface_ != VK_NULL_HANDLE &&
                            chosen->enable_extension_if_present(VK_EXT_HDR_METADATA_EXTENSION_NAME);

        // Optional. KosmicKrisp on a Mac cannot do this.
        VkPhysicalDeviceFeatures edges{};
        edges.fillModeNonSolid = VK_TRUE;
        can_draw_wires_ = chosen->enable_features_if_present(edges);
        if (!can_draw_wires_) {
            logging::log_info(kLog, "{} cannot draw only edges, so wireframes are not shown",
                              device_name_);
        }

#ifdef TRACY_ENABLE
        // Matches the GPU's clock to the CPU's.
        chosen->enable_extension_if_present(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME);
#endif
        auto device = vkb::DeviceBuilder(chosen.value()).build();
        if (!device) {
            return fail("could not open " + device_name_ + ": " + device.error().message());
        }
        device_ = device.value();
        VkFormatProperties depth_format{};
        vkGetPhysicalDeviceFormatProperties(device_.physical_device, kDepthFormat, &depth_format);
        constexpr VkFormatFeatureFlags kDepthNeeds =
            VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
        if ((depth_format.optimalTilingFeatures & kDepthNeeds) != kDepthNeeds) {
            return fail("this graphics device has no depth format that shaders can read");
        }
        const auto* const world_format = std::ranges::find_if(
            kWorldFormats, [this](VkFormat format) { return can_draw_world_in(format); });
        if (world_format == kWorldFormats.end()) {
            return fail("this graphics device cannot draw to the format used for light");
        }
        world_format_ = *world_format;
        volkLoadDevice(device_.device);
        queue_ = device_.get_queue(vkb::QueueType::graphics).value();
        queue_family_ = device_.get_queue_index(vkb::QueueType::graphics).value();

        VmaVulkanFunctions functions{};
        VmaAllocatorCreateInfo allocator_info{};
        allocator_info.physicalDevice = chosen->physical_device;
        allocator_info.device = device_.device;
        allocator_info.instance = instance_.instance;
        allocator_info.vulkanApiVersion = VK_API_VERSION_1_3;
        vmaImportVulkanFunctionsFromVolk(&allocator_info, &functions);
        allocator_info.pVulkanFunctions = &functions;
        if (const VkResult result = vmaCreateAllocator(&allocator_info, &allocator_);
            result != VK_SUCCESS) {
            return fail("vmaCreateAllocator", result);
        }
        return true;
    }

    [[nodiscard]] bool can_draw_world_in(VkFormat format) const {
        VkFormatProperties properties{};
        vkGetPhysicalDeviceFormatProperties(device_.physical_device, format, &properties);
        constexpr std::array kNeeded = {
            VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT,
            VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT,
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT,
            VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT,
        };
        return std::ranges::all_of(kNeeded, [&properties](VkFormatFeatureFlagBits feature) {
            return (properties.optimalTilingFeatures & feature) != 0;
        });
    }

    bool create_pipeline() {
        const std::array bindings = {
            VkDescriptorSetLayoutBinding{
                .binding = 0,
                .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                .pImmutableSamplers = nullptr,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
                .pImmutableSamplers = nullptr,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 2,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                .pImmutableSamplers = nullptr,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 3,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                .pImmutableSamplers = nullptr,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 4,
                .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
                .pImmutableSamplers = nullptr,
            },
        };
        VkDescriptorSetLayoutCreateInfo set_info{};
        set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        set_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        set_info.pBindings = bindings.data();
        if (const VkResult result =
                vkCreateDescriptorSetLayout(device_.device, &set_info, nullptr, &set_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreateDescriptorSetLayout", result);
        }

        const VkPushConstantRange push{
            .stageFlags = kDrawStages,
            .offset = 0,
            .size = sizeof(DrawData),
        };
        VkPipelineLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &set_layout_;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &push;
        if (const VkResult result =
                vkCreatePipelineLayout(device_.device, &layout_info, nullptr, &pipeline_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreatePipelineLayout", result);
        }

        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = shaders::kMesh.size() * sizeof(std::uint32_t);
        module_info.pCode = shaders::kMesh.data();
        VkShaderModule shader = VK_NULL_HANDLE;
        if (const VkResult result =
                vkCreateShaderModule(device_.device, &module_info, nullptr, &shader);
            result != VK_SUCCESS) {
            return fail("vkCreateShaderModule", result);
        }

        const auto stage = [shader](VkShaderStageFlagBits which, const char* entry) {
            return VkPipelineShaderStageCreateInfo{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = which,
                .module = shader,
                .pName = entry,
                .pSpecializationInfo = nullptr,
            };
        };
        const VkVertexInputBindingDescription vertex_binding{
            .binding = 0,
            .stride = sizeof(PackedVertex),
            .inputRate = VK_VERTEX_INPUT_RATE_VERTEX,
        };
        const std::array attributes = {
            VkVertexInputAttributeDescription{
                .location = 0,
                .binding = 0,
                .format = VK_FORMAT_R32G32B32_SFLOAT,
                .offset = offsetof(PackedVertex, position),
            },
            VkVertexInputAttributeDescription{
                .location = 1,
                .binding = 0,
                .format = VK_FORMAT_R16G16B16A16_SNORM,
                .offset = offsetof(PackedVertex, normal),
            },
            VkVertexInputAttributeDescription{
                .location = 2,
                .binding = 0,
                .format = VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                .offset = offsetof(PackedVertex, color),
            },
            VkVertexInputAttributeDescription{
                .location = 3,
                .binding = 0,
                .format = VK_FORMAT_R32_SFLOAT,
                .offset = offsetof(PackedVertex, far_height),
            },
            VkVertexInputAttributeDescription{
                .location = 4,
                .binding = 0,
                .format = VK_FORMAT_R16G16B16A16_SNORM,
                .offset = offsetof(PackedVertex, far_normal),
            },
            VkVertexInputAttributeDescription{
                .location = 5,
                .binding = 0,
                .format = VK_FORMAT_A2B10G10R10_UNORM_PACK32,
                .offset = offsetof(PackedVertex, far_color),
            },
        };
        VkPipelineVertexInputStateCreateInfo vertex_input{};
        vertex_input.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
        vertex_input.vertexBindingDescriptionCount = 1;
        vertex_input.pVertexBindingDescriptions = &vertex_binding;
        vertex_input.vertexAttributeDescriptionCount =
            static_cast<std::uint32_t>(attributes.size());
        vertex_input.pVertexAttributeDescriptions = attributes.data();

        VkPipelineInputAssemblyStateCreateInfo assembly{};
        assembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
        assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;

        VkPipelineViewportStateCreateInfo viewport{};
        viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        // These change while drawing.
        const std::array dynamic = {
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
        };
        VkPipelineDynamicStateCreateInfo dynamic_state{};
        dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic_state.dynamicStateCount = static_cast<std::uint32_t>(dynamic.size());
        dynamic_state.pDynamicStates = dynamic.data();

        VkPipelineRasterizationStateCreateInfo raster{};
        raster.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
        raster.polygonMode = VK_POLYGON_MODE_FILL;
        raster.cullMode = VK_CULL_MODE_BACK_BIT;
        raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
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
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_TRUE;
        depth.depthCompareOp = VK_COMPARE_OP_GREATER;

        std::array<VkPipelineColorBlendAttachmentState, 2> blend_attachments{};
        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = static_cast<std::uint32_t>(blend_attachments.size());
        blend.pAttachments = blend_attachments.data();

        const std::array formats = {world_format_, kMotionFormat};
        VkPipelineRenderingCreateInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
        rendering.colorAttachmentCount = static_cast<std::uint32_t>(formats.size());

        VkGraphicsPipelineCreateInfo pipeline_info{};
        pipeline_info.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
        pipeline_info.pNext = &rendering;
        pipeline_info.pVertexInputState = &vertex_input;
        pipeline_info.pInputAssemblyState = &assembly;
        pipeline_info.pViewportState = &viewport;
        pipeline_info.pRasterizationState = &raster;
        pipeline_info.pMultisampleState = &multisample;
        pipeline_info.pDepthStencilState = &depth;
        pipeline_info.pColorBlendState = &blend;
        pipeline_info.pDynamicState = &dynamic_state;
        pipeline_info.layout = pipeline_layout_;

        rendering.pColorAttachmentFormats = formats.data();
        rendering.depthAttachmentFormat = kDepthFormat;

        blend_attachments[0].colorWriteMask = 0xFU;
        blend_attachments[1].colorWriteMask = 0x3U;
        struct Kind {
            VkPipeline* pipeline;
            const char* fragment;
        };
        const std::array kinds = {
            Kind{.pipeline = &world_pipeline_, .fragment = "fragment_main"},
            Kind{.pipeline = &doorway_pipeline_, .fragment = "fragment_window"},
        };
        VkResult result = VK_SUCCESS;
        for (const Kind& kind : kinds) {
            const std::array stages = {
                stage(VK_SHADER_STAGE_VERTEX_BIT, "vertex_main"),
                stage(VK_SHADER_STAGE_FRAGMENT_BIT, kind.fragment),
            };
            pipeline_info.stageCount = static_cast<std::uint32_t>(stages.size());
            pipeline_info.pStages = stages.data();
            result = vkCreateGraphicsPipelines(device_.device, VK_NULL_HANDLE, 1, &pipeline_info,
                                               nullptr, kind.pipeline);
            if (result != VK_SUCCESS) {
                break;
            }
        }
        if (result == VK_SUCCESS && can_draw_wires_) {
            const std::array stages = {
                stage(VK_SHADER_STAGE_VERTEX_BIT, "vertex_main"),
                stage(VK_SHADER_STAGE_FRAGMENT_BIT, "fragment_main"),
            };
            pipeline_info.stageCount = static_cast<std::uint32_t>(stages.size());
            pipeline_info.pStages = stages.data();
            // Slightly nearer than the triangle, so that its edges are
            // visible.
            raster.polygonMode = VK_POLYGON_MODE_LINE;
            raster.depthBiasEnable = VK_TRUE;
            raster.depthBiasConstantFactor = 2.0F;
            raster.depthBiasSlopeFactor = 2.0F;
            blend_attachments[0].colorWriteMask = 0xFU;
            blend_attachments[1].colorWriteMask = 0;
            result = vkCreateGraphicsPipelines(device_.device, VK_NULL_HANDLE, 1, &pipeline_info,
                                               nullptr, &wire_pipeline_);
        }
        vkDestroyShaderModule(device_.device, shader, nullptr);
        if (result != VK_SUCCESS) {
            return fail("vkCreateGraphicsPipelines", result);
        }
        return true;
    }

    // For overlay.slang.
    bool create_overlay_pipeline() {
        VkSamplerCreateInfo sampler_info{};
        sampler_info.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
        sampler_info.magFilter = VK_FILTER_LINEAR;
        sampler_info.minFilter = VK_FILTER_LINEAR;
        sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
        sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
        if (const VkResult result =
                vkCreateSampler(device_.device, &sampler_info, nullptr, &linear_sampler_);
            result != VK_SUCCESS) {
            return fail("vkCreateSampler", result);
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
                .pImmutableSamplers = &linear_sampler_,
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
        if (const VkResult result = vkCreateDescriptorSetLayout(device_.device, &set_info, nullptr,
                                                                &overlay_set_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreateDescriptorSetLayout", result);
        }
        const VkPushConstantRange push{
            .stageFlags = VK_SHADER_STAGE_VERTEX_BIT,
            .offset = 0,
            .size = sizeof(PictureData),
        };
        VkPipelineLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &overlay_set_layout_;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &push;
        if (const VkResult result =
                vkCreatePipelineLayout(device_.device, &layout_info, nullptr, &overlay_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreatePipelineLayout", result);
        }

        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = shaders::kOverlay.size() * sizeof(std::uint32_t);
        module_info.pCode = shaders::kOverlay.data();
        VkShaderModule shader = VK_NULL_HANDLE;
        if (const VkResult result =
                vkCreateShaderModule(device_.device, &module_info, nullptr, &shader);
            result != VK_SUCCESS) {
            return fail("vkCreateShaderModule", result);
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
        rendering.pColorAttachmentFormats = &kInterfaceFormat;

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
        pipeline_info.layout = overlay_layout_;
        const VkResult result = vkCreateGraphicsPipelines(
            device_.device, VK_NULL_HANDLE, 1, &pipeline_info, nullptr, &overlay_pipeline_);
        vkDestroyShaderModule(device_.device, shader, nullptr);
        if (result != VK_SUCCESS) {
            return fail("vkCreateGraphicsPipelines", result);
        }
        return true;
    }

    // For present.slang.
    bool create_present() {
        const std::array bindings = {
            VkDescriptorSetLayoutBinding{
                .binding = 0,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                .pImmutableSamplers = nullptr,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 1,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                .pImmutableSamplers = nullptr,
            },
        };
        VkDescriptorSetLayoutCreateInfo set_info{};
        set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        set_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        set_info.pBindings = bindings.data();
        if (const VkResult result = vkCreateDescriptorSetLayout(device_.device, &set_info, nullptr,
                                                                &present_set_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreateDescriptorSetLayout", result);
        }
        const VkPushConstantRange push{
            .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
            .offset = 0,
            .size = sizeof(OutputData),
        };
        VkPipelineLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &present_set_layout_;
        layout_info.pushConstantRangeCount = 1;
        layout_info.pPushConstantRanges = &push;
        if (const VkResult result =
                vkCreatePipelineLayout(device_.device, &layout_info, nullptr, &present_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreatePipelineLayout", result);
        }
        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = shaders::kPresent.size() * sizeof(std::uint32_t);
        module_info.pCode = shaders::kPresent.data();
        if (const VkResult result =
                vkCreateShaderModule(device_.device, &module_info, nullptr, &present_shader_);
            result != VK_SUCCESS) {
            return fail("vkCreateShaderModule", result);
        }
        VkDescriptorSetAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        allocate.descriptorPool = descriptor_pool_;
        allocate.descriptorSetCount = 1;
        allocate.pSetLayouts = &present_set_layout_;
        for (PaneState& pane : panes_) {
            if (const VkResult result =
                    vkAllocateDescriptorSets(device_.device, &allocate, &pane.present_set);
                result != VK_SUCCESS) {
                return fail("vkAllocateDescriptorSets", result);
            }
        }
        return true;
    }

    // Makes the pipeline on first use. Returns null on failure.
    VkPipeline get_present_pipeline(VkFormat format) {
        for (const auto& [made_for, pipeline] : present_pipelines_) {
            if (made_for == format) {
                return pipeline;
            }
        }
        const std::array stages = {
            VkPipelineShaderStageCreateInfo{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = VK_SHADER_STAGE_VERTEX_BIT,
                .module = present_shader_,
                .pName = "vertex_present",
                .pSpecializationInfo = nullptr,
            },
            VkPipelineShaderStageCreateInfo{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                .pNext = nullptr,
                .flags = 0,
                .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                .module = present_shader_,
                .pName = "fragment_present",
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
        VkPipelineColorBlendAttachmentState blend_attachment{};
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
        pipeline_info.layout = present_layout_;
        VkPipeline pipeline = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateGraphicsPipelines(device_.device, VK_NULL_HANDLE, 1,
                                                              &pipeline_info, nullptr, &pipeline);
            result != VK_SUCCESS) {
            fail("vkCreateGraphicsPipelines", result);
            return VK_NULL_HANDLE;
        }
        present_pipelines_.emplace_back(format, pipeline);
        return pipeline;
    }

    void bind_present(const PaneState& pane) {
        const std::array images = {
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = pane.fsr3.get_output(),
                .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
            },
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = interface_.view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            },
        };
        std::array<VkWriteDescriptorSet, 2> writes{};
        for (auto&& [binding, write, image] :
             std::views::zip(std::views::iota(0U), writes, images)) {
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = pane.present_set;
            write.dstBinding = binding;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            write.pImageInfo = &image;
        }
        vkUpdateDescriptorSets(device_.device, static_cast<std::uint32_t>(writes.size()),
                               writes.data(), 0, nullptr);
    }

    // Puts the scenes and the interface together in `target`.
    void compose_picture(VkCommandBuffer commands, VkImageView target, VkPipeline pipeline,
                         Encoding encoding) const {
        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = target;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea = {
            .offset = {.x = 0, .y = 0},
            .extent = {.width = extent_.width, .height = extent_.height},
        };
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        vkCmdBeginRendering(commands, &rendering);
        const VkViewport viewport{
            .x = 0.0F,
            .y = 0.0F,
            .width = static_cast<float>(extent_.width),
            .height = static_cast<float>(extent_.height),
            .minDepth = 0.0F,
            .maxDepth = 1.0F,
        };
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        const bool hdr10 = encoding == Encoding::Hdr10;
        for (std::size_t number = 0; number < pane_count_; ++number) {
            const PaneState& pane = panes_.at(number);
            vkCmdSetScissor(commands, 0, 1, &pane.rect);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, present_layout_, 0,
                                    1, &pane.present_set, 0, nullptr);
            const OutputData output{
                .mode = static_cast<std::uint32_t>(encoding),
                // ST 2084 goes up to 10000 nits.
                .white = hdr10 ? get_white_nits() / 10000.0F : 0.0F,
                .headroom = hdr10 ? get_headroom() : 1.0F,
                .sharpness = sharpening_,
                .corner = {pane.rect.offset.x, pane.rect.offset.y},
            };
            vkCmdPushConstants(commands, present_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(output), &output);
            vkCmdDraw(commands, 3, 1, 0, 0);
        }
        vkCmdEndRendering(commands);
    }

    // Lets Tracy measure the GPU, in profile builds.
    // NOLINTNEXTLINE(readability-convert-member-functions-to-static): it is not, with Tracy.
    bool start_gpu_zones() {
#ifdef TRACY_ENABLE
        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        pool_info.queueFamilyIndex = queue_family_;
        VkCommandPool pool = VK_NULL_HANDLE;
        if (const VkResult result = vkCreateCommandPool(device_.device, &pool_info, nullptr, &pool);
            result != VK_SUCCESS) {
            return fail("vkCreateCommandPool", result);
        }
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = pool;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        vkAllocateCommandBuffers(device_.device, &allocate, &commands);
        gpu_zones_ =
            TracyVkContextCalibrated(instance_.instance, device_.physical_device, device_.device,
                                     queue_, commands, vkGetInstanceProcAddr, vkGetDeviceProcAddr);
        vkDestroyCommandPool(device_.device, pool, nullptr);
#endif
        return true;
    }

    // For cull.slang.
    bool create_cull_pipelines() {
        const auto binding = [](std::uint32_t number, VkDescriptorType type) {
            return VkDescriptorSetLayoutBinding{
                .binding = number,
                .descriptorType = type,
                .descriptorCount = 1,
                .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
                .pImmutableSamplers = nullptr,
            };
        };
        const std::array bindings = {
            binding(0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER),
            binding(1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
            binding(2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
            binding(3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
            binding(4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER),
        };
        VkDescriptorSetLayoutCreateInfo set_info{};
        set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
        set_info.bindingCount = static_cast<std::uint32_t>(bindings.size());
        set_info.pBindings = bindings.data();
        if (const VkResult result =
                vkCreateDescriptorSetLayout(device_.device, &set_info, nullptr, &cull_set_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreateDescriptorSetLayout", result);
        }
        VkPipelineLayoutCreateInfo layout_info{};
        layout_info.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
        layout_info.setLayoutCount = 1;
        layout_info.pSetLayouts = &cull_set_layout_;
        if (const VkResult result =
                vkCreatePipelineLayout(device_.device, &layout_info, nullptr, &cull_layout_);
            result != VK_SUCCESS) {
            return fail("vkCreatePipelineLayout", result);
        }
        VkShaderModuleCreateInfo module_info{};
        module_info.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        module_info.codeSize = shaders::kCull.size() * sizeof(std::uint32_t);
        module_info.pCode = shaders::kCull.data();
        VkShaderModule shader = VK_NULL_HANDLE;
        if (const VkResult result =
                vkCreateShaderModule(device_.device, &module_info, nullptr, &shader);
            result != VK_SUCCESS) {
            return fail("vkCreateShaderModule", result);
        }
        constexpr std::array kPasses = {"count", "scan", "write"};
        for (std::size_t pass = 0; pass < kPasses.size(); ++pass) {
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
                .layout = cull_layout_,
                .basePipelineHandle = VK_NULL_HANDLE,
                .basePipelineIndex = 0,
            };
            if (const VkResult result =
                    vkCreateComputePipelines(device_.device, VK_NULL_HANDLE, 1, &pipeline_info,
                                             nullptr, &cull_pipelines_.at(pass));
                result != VK_SUCCESS) {
                vkDestroyShaderModule(device_.device, shader, nullptr);
                return fail("vkCreateComputePipelines", result);
            }
        }
        vkDestroyShaderModule(device_.device, shader, nullptr);
        return true;
    }

    bool create_cull_set(Frame& frame) {
        VkDescriptorSetAllocateInfo set_info{};
        set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        set_info.descriptorPool = descriptor_pool_;
        set_info.descriptorSetCount = 1;
        set_info.pSetLayouts = &cull_set_layout_;
        if (const VkResult result =
                vkAllocateDescriptorSets(device_.device, &set_info, &frame.cull_set);
            result != VK_SUCCESS) {
            return fail("vkAllocateDescriptorSets", result);
        }
        const std::array infos = {
            VkDescriptorBufferInfo{
                .buffer = frame.cull_params.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            },
            VkDescriptorBufferInfo{
                .buffer = frame.instances.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            },
            VkDescriptorBufferInfo{
                .buffer = mesh_table_.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            },
            VkDescriptorBufferInfo{
                .buffer = frame.draws.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            },
            VkDescriptorBufferInfo{
                .buffer = frame.counts.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            },
        };
        std::array<VkWriteDescriptorSet, infos.size()> writes{};
        for (auto&& [binding, write, info] : std::views::zip(std::views::iota(0U), writes, infos)) {
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = frame.cull_set;
            write.dstBinding = binding;
            write.descriptorCount = 1;
            write.descriptorType = binding == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER
                                                : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &info;
        }
        vkUpdateDescriptorSets(device_.device, static_cast<std::uint32_t>(writes.size()),
                               writes.data(), 0, nullptr);
        return true;
    }

    // Keeps what is in the table. The device must be idle.
    bool reserve_mesh_table(std::size_t meshes) {
        if (mesh_table_.buffer != VK_NULL_HANDLE && meshes <= mesh_table_size_) {
            return true;
        }
        const std::size_t capacity = std::max<std::size_t>(meshes + (meshes / 2), 1024);
        Buffer created =
            create_buffer(capacity * sizeof(MeshRecord), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (created.buffer == VK_NULL_HANDLE) {
            return false;
        }
        if (created.mapped == nullptr) {
            destroy_buffer(created);
            return fail("could not map the table of meshes");
        }
        std::memset(created.mapped, 0, capacity * sizeof(MeshRecord));
        if (mesh_table_.buffer != VK_NULL_HANDLE) {
            std::memcpy(created.mapped, mesh_table_.mapped, mesh_table_size_ * sizeof(MeshRecord));
        }
        vmaFlushAllocation(allocator_, created.allocation, 0, VK_WHOLE_SIZE);
        destroy_buffer(mesh_table_);
        mesh_table_ = created;
        mesh_table_size_ = capacity;
        for (const Frame& frame : frames_) {
            if (frame.cull_set == VK_NULL_HANDLE) {
                continue;
            }
            const VkDescriptorBufferInfo info{
                .buffer = mesh_table_.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            };
            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = frame.cull_set;
            write.dstBinding = 2;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            write.pBufferInfo = &info;
            vkUpdateDescriptorSets(device_.device, 1, &write, 0, nullptr);
        }
        return true;
    }

    bool create_frames() {
        VkCommandPoolCreateInfo pool_info{};
        pool_info.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        pool_info.queueFamilyIndex = queue_family_;
        if (const VkResult result =
                vkCreateCommandPool(device_.device, &pool_info, nullptr, &utility_pool_);
            result != VK_SUCCESS) {
            return fail("vkCreateCommandPool", result);
        }

        // A frame has a set for each view, one for the overlay and one for
        // culling. Panes share theirs between frames.
        constexpr auto kSets = static_cast<std::uint32_t>(kFramesInFlight * kMaxViews);
        constexpr auto kOverlaySets = static_cast<std::uint32_t>(kFramesInFlight);
        constexpr auto kPresentSets = static_cast<std::uint32_t>(kMaxPanes);
        constexpr std::uint32_t kPresentImages = kPresentSets * 2;
        constexpr auto kCullSets = static_cast<std::uint32_t>(kFramesInFlight);
        const std::array pool_sizes = {
            VkDescriptorPoolSize{
                .type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptorCount = kSets + kCullSets,
            },
            VkDescriptorPoolSize{
                .type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .descriptorCount = (kSets * 2) + kOverlaySets + (kCullSets * 4),
            },
            VkDescriptorPoolSize{
                .type = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .descriptorCount = (kSets * 2) + (kOverlaySets * kFieldPages) + kPresentImages,
            },
            VkDescriptorPoolSize{
                .type = VK_DESCRIPTOR_TYPE_SAMPLER,
                .descriptorCount = kOverlaySets,
            },
        };
        VkDescriptorPoolCreateInfo descriptor_pool_info{};
        descriptor_pool_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
        descriptor_pool_info.maxSets = kSets + kOverlaySets + kPresentSets + kCullSets;
        descriptor_pool_info.poolSizeCount = static_cast<std::uint32_t>(pool_sizes.size());
        descriptor_pool_info.pPoolSizes = pool_sizes.data();
        if (const VkResult result = vkCreateDescriptorPool(device_.device, &descriptor_pool_info,
                                                           nullptr, &descriptor_pool_);
            result != VK_SUCCESS) {
            return fail("vkCreateDescriptorPool", result);
        }

        if (!reserve_mesh_table(1024)) {
            return false;
        }
        for (Frame& frame : frames_) {
            if (!create_frame(frame, pool_info)) {
                return false;
            }
        }
        return true;
    }

    bool create_frame(Frame& frame, const VkCommandPoolCreateInfo& pool_info) {
        vkCreateCommandPool(device_.device, &pool_info, nullptr, &frame.pool);
        VkCommandBufferAllocateInfo commands_info{};
        commands_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        commands_info.commandPool = frame.pool;
        commands_info.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        commands_info.commandBufferCount = 1;
        vkAllocateCommandBuffers(device_.device, &commands_info, &frame.commands);

        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        // The first frame has nothing to wait for.
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(device_.device, &fence_info, nullptr, &frame.finished);
        VkSemaphoreCreateInfo semaphore_info{};
        semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
        vkCreateSemaphore(device_.device, &semaphore_info, nullptr, &frame.acquired);

        frame.instances =
            create_buffer(sizeof(InstanceData) * kMaxInstances, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (frame.instances.buffer == VK_NULL_HANDLE) {
            return false;
        }
        if (frame.instances.mapped == nullptr) {
            return fail("could not map the instances");
        }
        std::memset(frame.instances.mapped, 0, sizeof(InstanceData) * kMaxInstances);
        vmaFlushAllocation(allocator_, frame.instances.allocation, 0, VK_WHOLE_SIZE);
        frame.draws = create_buffer(
            VkDeviceSize{kMaxDraws} * kCommandWords * sizeof(std::uint32_t),
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT, 0);
        VkBufferUsageFlags work_usage =
            VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;
        if constexpr (kProfiled) {
            work_usage |= VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
        }
        frame.counts = create_buffer(sizeof(std::uint32_t) * kMaxLists *
                                         (2 + (kMaxInstances / kCullGroupSize)),
                                     work_usage, 0);
        frame.cull_params = create_buffer(sizeof(CullParams), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (frame.draws.buffer == VK_NULL_HANDLE || frame.counts.buffer == VK_NULL_HANDLE ||
            frame.cull_params.buffer == VK_NULL_HANDLE) {
            return false;
        }
        if constexpr (kProfiled) {
            frame.profile_counts = create_buffer(sizeof(std::uint32_t) * 2 * kMaxLists,
                                                 VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                                                 VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
            if (frame.profile_counts.buffer == VK_NULL_HANDLE) {
                return false;
            }
        }
        if (!create_cull_set(frame)) {
            return false;
        }
        for (std::size_t view = 0; view < kMaxViews; ++view) {
            frame.globals.at(view) =
                create_buffer(sizeof(Globals), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                              VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
            if (frame.globals.at(view).buffer == VK_NULL_HANDLE) {
                return false;
            }
            VkDescriptorSetAllocateInfo set_info{};
            set_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
            set_info.descriptorPool = descriptor_pool_;
            set_info.descriptorSetCount = 1;
            set_info.pSetLayouts = &set_layout_;
            if (const VkResult result =
                    vkAllocateDescriptorSets(device_.device, &set_info, &frame.sets.at(view));
                result != VK_SUCCESS) {
                return fail("vkAllocateDescriptorSets", result);
            }
            const VkDescriptorBufferInfo globals_info{
                .buffer = frame.globals.at(view).buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            };
            const VkDescriptorBufferInfo instances_info{
                .buffer = frame.instances.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            };
            const VkDescriptorBufferInfo draws_info{
                .buffer = frame.draws.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            };
            std::array<VkWriteDescriptorSet, 3> writes{};
            writes[0].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[0].dstSet = frame.sets.at(view);
            writes[0].dstBinding = 0;
            writes[0].descriptorCount = 1;
            writes[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
            writes[0].pBufferInfo = &globals_info;
            writes[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[1].dstSet = frame.sets.at(view);
            writes[1].dstBinding = 1;
            writes[1].descriptorCount = 1;
            writes[1].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[1].pBufferInfo = &instances_info;
            writes[2].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[2].dstSet = frame.sets.at(view);
            writes[2].dstBinding = 4;
            writes[2].descriptorCount = 1;
            writes[2].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes[2].pBufferInfo = &draws_info;
            vkUpdateDescriptorSets(device_.device, static_cast<std::uint32_t>(writes.size()),
                                   writes.data(), 0, nullptr);
        }

        frame.quads =
            create_buffer(sizeof(QuadData) * kMaxQuads, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (frame.quads.buffer == VK_NULL_HANDLE) {
            return false;
        }
        VkDescriptorSetAllocateInfo overlay_info{};
        overlay_info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
        overlay_info.descriptorPool = descriptor_pool_;
        overlay_info.descriptorSetCount = 1;
        overlay_info.pSetLayouts = &overlay_set_layout_;
        if (const VkResult result =
                vkAllocateDescriptorSets(device_.device, &overlay_info, &frame.overlay_set);
            result != VK_SUCCESS) {
            return fail("vkAllocateDescriptorSets", result);
        }
        const VkDescriptorBufferInfo quads_info{
            .buffer = frame.quads.buffer,
            .offset = 0,
            .range = VK_WHOLE_SIZE,
        };
        VkWriteDescriptorSet write{};
        write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        write.dstSet = frame.overlay_set;
        write.dstBinding = 0;
        write.descriptorCount = 1;
        write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
        write.pBufferInfo = &quads_info;
        vkUpdateDescriptorSets(device_.device, 1, &write, 0, nullptr);
        return true;
    }

    // Waits for the device, because the descriptor sets change.
    bool create_page(std::uint32_t page) {
        vkDeviceWaitIdle(device_.device);
        Target& created = pages_.at(page);
        if (!create_image(created, kFieldFormat,
                          {.width = kFieldPageTexels, .height = kFieldPageTexels},
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT)) {
            destroy_target(created);
            return false;
        }
        page_ready_.at(page) = false;
        const VkDescriptorImageInfo image_info{
            .sampler = VK_NULL_HANDLE,
            .imageView = created.view,
            .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        };
        for (const Frame& frame : frames_) {
            VkWriteDescriptorSet write{};
            write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            write.dstSet = frame.overlay_set;
            write.dstBinding = 2;
            write.dstArrayElement = page;
            write.descriptorCount = 1;
            write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            write.pImageInfo = &image_info;
            vkUpdateDescriptorSets(device_.device, 1, &write, 0, nullptr);
        }
        return true;
    }

    // Clears pages that are new.
    bool upload_texels(Frame& frame) {
        if (pending_texels_.empty()) {
            return true;
        }
        VkDeviceSize needed = 0;
        for (const PendingTexels& pending : pending_texels_) {
            needed += pending.texels.size();
        }
        if (needed > frame.staging_size) {
            destroy_buffer(frame.staging);
            frame.staging = create_buffer(needed, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
            if (frame.staging.buffer == VK_NULL_HANDLE || frame.staging.mapped == nullptr) {
                frame.staging_size = 0;
                return fail("could not create the buffer for the glyphs' distance fields");
            }
            frame.staging_size = needed;
        }
        VkCommandBuffer commands = frame.commands;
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
                vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                     &nothing, 1, &all);
                convert_layout(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            }
        }
        VkDeviceSize offset = 0;
        for (const PendingTexels& pending : pending_texels_) {
            std::memcpy(static_cast<std::byte*>(frame.staging.mapped) + offset,
                        pending.texels.data(), pending.texels.size());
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
        vmaFlushAllocation(allocator_, frame.staging.allocation, 0, VK_WHOLE_SIZE);
        for (std::uint32_t page = 0; page < kFieldPages; ++page) {
            if (is_used.at(page)) {
                convert_layout(commands, pages_.at(page).image,
                               VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                page_ready_.at(page) = true;
            }
        }
        pending_texels_.clear();
        return true;
    }

    void draw_overlay(const Frame& frame, const std::vector<Quad>& overlay) {
        std::size_t count = overlay.size();
        if (count > kMaxQuads) {
            if (!warned_quads_) {
                logging::log_warning(kLog, "the interface has {} quads, but only {} are drawn",
                                     count, kMaxQuads);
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
            vmaFlushAllocation(allocator_, frame.quads.allocation, 0, VK_WHOLE_SIZE);
        }

        VkCommandBuffer commands = frame.commands;
        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = interface_.view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color = {.float32 = {0.0F, 0.0F, 0.0F, 0.0F}};
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea = {
            .offset = {.x = 0, .y = 0},
            .extent = {.width = extent_.width, .height = extent_.height},
        };
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = 1;
        rendering.pColorAttachments = &color;
        convert_layout(commands, interface_.image, VK_IMAGE_LAYOUT_UNDEFINED,
                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        vkCmdBeginRendering(commands, &rendering);
        if (count == 0) {
            vkCmdEndRendering(commands);
            return;
        }
        const VkViewport viewport{
            .x = 0.0F,
            .y = 0.0F,
            .width = static_cast<float>(extent_.width),
            .height = static_cast<float>(extent_.height),
            .minDepth = 0.0F,
            .maxDepth = 1.0F,
        };
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1, &rendering.renderArea);
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_pipeline_);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, overlay_layout_, 0, 1,
                                &frame.overlay_set, 0, nullptr);
        const PictureData picture{
            .size = {static_cast<float>(extent_.width), static_cast<float>(extent_.height)},
            .unused = {},
        };
        vkCmdPushConstants(commands, overlay_layout_, VK_SHADER_STAGE_VERTEX_BIT, 0,
                           sizeof(picture), &picture);
        vkCmdDraw(commands, 6, static_cast<std::uint32_t>(count), 0, 0);
        vkCmdEndRendering(commands);
    }

    Buffer create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                         VmaAllocationCreateFlags access) {
        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = size;
        buffer_info.usage = usage;
        VmaAllocationCreateInfo allocation_info{};
        // Without `access`, only the GPU can use it.
        allocation_info.flags = access != 0 ? access | VMA_ALLOCATION_CREATE_MAPPED_BIT : 0;
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
        Buffer buffer;
        VmaAllocationInfo allocated{};
        if (const VkResult result = vmaCreateBuffer(allocator_, &buffer_info, &allocation_info,
                                                    &buffer.buffer, &buffer.allocation, &allocated);
            result != VK_SUCCESS) {
            fail("vmaCreateBuffer", result);
            return {};
        }
        buffer.mapped = allocated.pMappedData;
        return buffer;
    }

    void destroy_buffer(Buffer& buffer) {
        if (buffer.buffer != VK_NULL_HANDLE) {
            vmaDestroyBuffer(allocator_, buffer.buffer, buffer.allocation);
        }
        buffer = {};
    }

    bool create_image(Target& target, VkFormat format, Extent size, VkImageUsageFlags usage,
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
        VmaAllocationCreateInfo allocation_info{};
        allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
        if (const VkResult result = vmaCreateImage(allocator_, &image_info, &allocation_info,
                                                   &target.image, &target.allocation, nullptr);
            result != VK_SUCCESS) {
            return fail("vmaCreateImage", result);
        }
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = target.image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = format;
        view_info.subresourceRange = make_whole_range(aspect);
        if (const VkResult result =
                vkCreateImageView(device_.device, &view_info, nullptr, &target.view);
            result != VK_SUCCESS) {
            return fail("vkCreateImageView", result);
        }
        return true;
    }

    void destroy_target(Target& target) {
        if (target.view != VK_NULL_HANDLE) {
            vkDestroyImageView(device_.device, target.view, nullptr);
        }
        if (target.image != VK_NULL_HANDLE) {
            vmaDestroyImage(allocator_, target.image, target.allocation);
        }
        target = {};
    }

    void destroy_targets() {
        destroy_world_targets();
        destroy_target(interface_);
    }

    void destroy_world_targets() {
        for (PaneState& pane : panes_) {
            destroy_world_targets(pane);
            pane.rect = {};
            pane.world = {};
        }
    }

    void destroy_world_targets(PaneState& pane) {
        for (Targets* targets : {&pane.screen, &pane.doorway}) {
            if (targets->depth_view != VK_NULL_HANDLE) {
                vkDestroyImageView(device_.device, targets->depth_view, nullptr);
            }
            targets->depth_view = VK_NULL_HANDLE;
            destroy_target(targets->depth);
            destroy_target(targets->motion);
            destroy_target(targets->color);
        }
    }

    // All of them are also read by shaders.
    bool create_targets(Targets& targets, Extent size) {
        if (!create_image(targets.color, world_format_, size,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT) ||
            !create_image(targets.motion, kMotionFormat, size,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT) ||
            !create_image(targets.depth, kDepthFormat, size,
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_DEPTH_BIT)) {
            return false;
        }
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = targets.depth.image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = kDepthFormat;
        view_info.subresourceRange = make_whole_range(VK_IMAGE_ASPECT_DEPTH_BIT);
        if (const VkResult result =
                vkCreateImageView(device_.device, &view_info, nullptr, &targets.depth_view);
            result != VK_SUCCESS) {
            return fail("vkCreateImageView", result);
        }
        return true;
    }

    // The images can be read before a doorway was drawn, so they need a valid
    // layout.
    void bind_doorway_view(std::size_t pane_index) {
        const Targets& targets = panes_.at(pane_index).doorway;
        run_once([&targets](VkCommandBuffer commands) {
            for (const Target* target : {&targets.color, &targets.motion}) {
                convert_layout(commands, target->image, VK_IMAGE_LAYOUT_UNDEFINED,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        });
        const std::array images = {
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = targets.color.view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            },
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = targets.motion.view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            },
        };
        for (const Frame& frame : frames_) {
            for (std::size_t view = 0; view < kViewsPerPane; ++view) {
                VkDescriptorSet set = frame.sets.at((pane_index * kViewsPerPane) + view);
                std::array<VkWriteDescriptorSet, 2> writes{};
                for (auto&& [binding, write, image] :
                     std::views::zip(std::views::iota(2U), writes, images)) {
                    write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                    write.dstSet = set;
                    write.dstBinding = binding;
                    write.descriptorCount = 1;
                    write.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                    write.pImageInfo = &image;
                }
                vkUpdateDescriptorSets(device_.device, static_cast<std::uint32_t>(writes.size()),
                                       writes.data(), 0, nullptr);
            }
        }
    }

    // Makes everything that depends on the size of the window.
    bool resize(Extent size) {
        vkDeviceWaitIdle(device_.device);
        destroy_targets();
        window_size_ = size;
        extent_ = size;
        has_frame_ = false;

        if (options_.window) {
            // HDR10 if possible, and sRGB otherwise.
            const std::optional<VkSurfaceFormatKHR> hdr10 =
                hdr_.enabled ? find_surface_format(kHdr10Formats, VK_COLOR_SPACE_HDR10_ST2084_EXT)
                             : std::nullopt;
            const std::optional<VkSurfaceFormatKHR> srgb =
                find_surface_format(kSrgbFormats, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
            if (!hdr10 && !srgb) {
                return fail("the screen has no sRGB format");
            }
            const VkSurfaceFormatKHR format = hdr10.value_or(srgb.value_or(VkSurfaceFormatKHR{}));
            auto swapchain = vkb::SwapchainBuilder(device_)
                                 .set_old_swapchain(swapchain_)
                                 .set_desired_format(format)
                                 .set_desired_extent(size.width, size.height)
                                 .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
                                 .build();
            if (!swapchain) {
                return fail("could not create a swapchain: " + swapchain.error().message());
            }
            swapchain_.destroy_image_views(views_);
            views_.clear();
            vkb::destroy_swapchain(swapchain_);
            swapchain_ = swapchain.value();
            if (swapchain_.image_format != format.format ||
                swapchain_.color_space != format.colorSpace) {
                return fail("the swapchain did not use the requested format (" +
                            std::to_string(swapchain_.image_format) + ")");
            }
            needs_swapchain_ = false;
            images_ = swapchain_.get_images().value();
            auto views = swapchain_.get_image_views();
            if (!views) {
                return fail("could not create views of the swapchain's images: " +
                            views.error().message());
            }
            views_ = views.value();
            screen_pipeline_ = get_present_pipeline(format.format);
            if (screen_pipeline_ == VK_NULL_HANDLE) {
                return false;
            }
            hdr10_ = hdr10.has_value();
            log_hdr();
            send_hdr_metadata();
            // The screen can choose a different size.
            extent_ = {.width = swapchain_.extent.width, .height = swapchain_.extent.height};

            VkSemaphoreCreateInfo semaphore_info{};
            semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            while (present_semaphores_.size() < images_.size()) {
                VkSemaphore semaphore = VK_NULL_HANDLE;
                vkCreateSemaphore(device_.device, &semaphore_info, nullptr, &semaphore);
                present_semaphores_.push_back(semaphore);
            }
        }

        return create_image(interface_, kInterfaceFormat, extent_,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT);
    }

    [[nodiscard]] static Extent get_size(const PaneState& pane) {
        return {.width = pane.rect.extent.width, .height = pane.rect.extent.height};
    }

    [[nodiscard]] Extent get_world_size(Extent pane) const {
        const auto scaled = [this](std::uint32_t pixels) {
            const float size = std::round(static_cast<float>(pixels) * render_scale_);
            return std::max(static_cast<std::uint32_t>(size), std::uint32_t{1});
        };
        return {.width = scaled(pane.width), .height = scaled(pane.height)};
    }

    // Rounds edges, so that neighbouring panes meet.
    [[nodiscard]] VkRect2D get_pane_rect(const Pane& pane) const {
        const auto edge = [](float share, std::uint32_t pixels) {
            const float at = std::round(std::clamp(share, 0.0F, 1.0F) * static_cast<float>(pixels));
            return static_cast<std::int32_t>(at);
        };
        const std::int32_t left = edge(pane.left, extent_.width);
        const std::int32_t top = edge(pane.top, extent_.height);
        const std::int32_t right = std::max(edge(pane.left + pane.width, extent_.width), left + 1);
        const std::int32_t bottom = std::max(edge(pane.top + pane.height, extent_.height), top + 1);
        return {
            .offset = {.x = left, .y = top},
            .extent =
                {
                    .width = static_cast<std::uint32_t>(right - left),
                    .height = static_cast<std::uint32_t>(bottom - top),
                },
        };
    }

    // Makes new images for panes that have a new size.
    bool update_panes(const std::vector<Pane>& panes, float scale) {
        render_scale_ = std::clamp(scale, kMinRenderScale, 1.0F);
        bool is_idle = false;
        for (std::size_t pane_index = 0; pane_index < panes.size(); ++pane_index) {
            PaneState& pane = panes_.at(pane_index);
            const VkRect2D rect = get_pane_rect(panes.at(pane_index));
            const Extent size{.width = rect.extent.width, .height = rect.extent.height};
            const Extent world = get_world_size(size);
            const bool is_resized =
                size.width != pane.rect.extent.width || size.height != pane.rect.extent.height;
            pane.rect.offset = rect.offset;
            if (!is_resized && world.width == pane.world.width &&
                world.height == pane.world.height) {
                continue;
            }
            if (!is_idle) {
                vkDeviceWaitIdle(device_.device);
                is_idle = true;
            }
            if (!resize_pane(pane_index, size, world, is_resized)) {
                return false;
            }
        }
        if (panes.size() != pane_count_) {
            // New panes have no history.
            for (std::size_t view = pane_count_ * kViewsPerPane; view < kMaxViews; ++view) {
                camera_histories_.at(view).is_set = false;
            }
            pane_count_ = panes.size();
        }
        return true;
    }

    // The device must be idle.
    bool resize_pane(std::size_t pane_index, Extent size, Extent world, bool is_resized) {
        PaneState& pane = panes_.at(pane_index);
        has_frame_ = false;
        if (!pane.is_started) {
            if (const auto started =
                    pane.fsr3.start(device_.device, device_.physical_device, allocator_);
                !started) {
                return fail(started.error());
            }
            pane.is_started = true;
        }
        destroy_world_targets(pane);
        pane.rect.extent = {.width = size.width, .height = size.height};
        pane.world = world;
        if (is_resized) {
            if (const auto made = pane.fsr3.make_images(size); !made) {
                return fail(made.error());
            }
        }
        if (!create_targets(pane.screen, world) || !create_targets(pane.doorway, world)) {
            return false;
        }
        bind_doorway_view(pane_index);
        pane.fsr3.set_inputs(pane.screen.color.view, pane.screen.depth_view,
                             pane.screen.motion.view);
        bind_present(pane);
        return true;
    }

    // Nothing can be drawn while the window is minimised. If this failed,
    // get_error() has the reason.
    enum class SwapchainState : std::uint8_t { Ready, Minimised, Failed };

    SwapchainState update_swapchain(const Window& window) {
        const Extent size = window.get_size();
        if (size.width == 0 || size.height == 0) {
            return SwapchainState::Minimised;
        }
        if (window.get_hdr) {
            update_hdr(window.get_hdr());
        }
        const bool resized = size.width != window_size_.width || size.height != window_size_.height;
        if ((resized || needs_swapchain_) && !resize(size)) {
            return SwapchainState::Failed;
        }
        return SwapchainState::Ready;
    }

    template <std::size_t Count>
    [[nodiscard]] std::optional<VkSurfaceFormatKHR>
    // Returns the first format that the screen supports.
    find_surface_format(const std::array<VkFormat, Count>& formats, VkColorSpaceKHR space) const {
        std::uint32_t count = 0;
        vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physical_device, surface_, &count, nullptr);
        std::vector<VkSurfaceFormatKHR> surface(count);
        vkGetPhysicalDeviceSurfaceFormatsKHR(device_.physical_device, surface_, &count,
                                             surface.data());
        for (const VkFormat format : formats) {
            const bool found =
                std::ranges::any_of(surface, [format, space](const VkSurfaceFormatKHR& offer) {
                    return offer.format == format && offer.colorSpace == space;
                });
            if (found) {
                return VkSurfaceFormatKHR{.format = format, .colorSpace = space};
            }
        }
        return std::nullopt;
    }

    void update_hdr(const Hdr& hdr) {
        if (hdr.enabled != hdr_.enabled) {
            needs_swapchain_ = true;
        }
        const bool has_new_brightness = hdr.white != hdr_.white || hdr.headroom != hdr_.headroom;
        hdr_ = hdr;
        if (has_new_brightness && !needs_swapchain_) {
            log_hdr();
            send_hdr_metadata();
        }
    }

    [[nodiscard]] float get_white_nits() const {
        return kReferenceWhite * (hdr_.white > 0.0F ? hdr_.white : 1.0F);
    }

    [[nodiscard]] float get_headroom() const {
        return std::max(hdr_.headroom, 1.0F);
    }

    void log_hdr() {
        std::string message = kSentSrgb;
        if (hdr10_) {
            std::array<char, 96> text{};
            std::snprintf(text.data(), text.size(),
                          "HDR10, with white at %.0f nits and a peak of %.0f",
                          static_cast<double>(get_white_nits()),
                          static_cast<double>(get_white_nits() * get_headroom()));
            message = text.data();
        } else if (hdr_.enabled) {
            message += ": HDR is on, but the window's surface has no HDR10 format";
        }
        if (message != logged_hdr_) {
            logging::log_info(kLog, "sending {}", message);
        }
        logged_hdr_ = message;
    }

    // The colours are BT.2020 with a white of D65.
    void send_hdr_metadata() const {
        if (!hdr10_ || !has_hdr_metadata_ || vkSetHdrMetadataEXT == nullptr) {
            return;
        }
        const float white = get_white_nits();
        const float brightest = white * get_headroom();
        const VkHdrMetadataEXT metadata{
            .sType = VK_STRUCTURE_TYPE_HDR_METADATA_EXT,
            .pNext = nullptr,
            .displayPrimaryRed = {.x = 0.708F, .y = 0.292F},
            .displayPrimaryGreen = {.x = 0.170F, .y = 0.797F},
            .displayPrimaryBlue = {.x = 0.131F, .y = 0.046F},
            .whitePoint = {.x = 0.3127F, .y = 0.3290F},
            .maxLuminance = brightest,
            .minLuminance = 0.0F,
            .maxContentLightLevel = brightest,
            .maxFrameAverageLightLevel = white,
        };
        vkSetHdrMetadataEXT(device_.device, 1, &swapchain_.swapchain, &metadata);
    }

    // Records commands, and waits until they are done.
    template <typename Record> void run_once(const Record& record) {
        VkCommandBufferAllocateInfo allocate{};
        allocate.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        allocate.commandPool = utility_pool_;
        allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        allocate.commandBufferCount = 1;
        VkCommandBuffer commands = VK_NULL_HANDLE;
        vkAllocateCommandBuffers(device_.device, &allocate, &commands);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(commands, &begin);
        record(commands);
        vkEndCommandBuffer(commands);
        VkCommandBufferSubmitInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        command_info.commandBuffer = commands;
        VkSubmitInfo2 submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit_info.commandBufferInfoCount = 1;
        submit_info.pCommandBufferInfos = &command_info;
        vkQueueSubmit2(queue_, 1, &submit_info, VK_NULL_HANDLE);
        vkQueueWaitIdle(queue_);
        vkFreeCommandBuffers(device_.device, utility_pool_, 1, &commands);
    }

    // Copies the first `used` bytes to a larger buffer. The device must be
    // idle.
    bool reserve_buffer(Buffer& buffer, VkDeviceSize& size, VkDeviceSize used, VkDeviceSize needed,
                        VkBufferUsageFlags usage) {
        if (buffer.buffer != VK_NULL_HANDLE && needed <= size) {
            return true;
        }
        const VkDeviceSize new_size = std::max<VkDeviceSize>((needed * 5) / 4, 65536);
        Buffer created = create_buffer(
            new_size, usage | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (created.buffer == VK_NULL_HANDLE) {
            return false;
        }
        if (created.mapped == nullptr) {
            destroy_buffer(created);
            return fail("could not map the mesh buffers");
        }
        if (buffer.buffer != VK_NULL_HANDLE && used > 0) {
            run_once([&](VkCommandBuffer commands) {
                const VkBufferCopy all{.srcOffset = 0, .dstOffset = 0, .size = used};
                vkCmdCopyBuffer(commands, buffer.buffer, created.buffer, 1, &all);
            });
        }
        destroy_buffer(buffer);
        buffer = created;
        size = new_size;
        return true;
    }

    // Writes only the new meshes.
    bool upload_meshes() {
        if (pending_meshes_.empty()) {
            return true;
        }
        const work::ItemTimer timed(kMeshWork);
        vkDeviceWaitIdle(device_.device);
        if (!reserve_buffer(vertices_, vertex_buffer_size_, vertex_buffer_used_,
                            vertices_used_ * sizeof(PackedVertex),
                            VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
            !reserve_buffer(indices_, index_buffer_size_, index_buffer_used_,
                            indices_used_ * sizeof(std::uint32_t),
                            VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) {
            return false;
        }
        if (!reserve_mesh_table(meshes_.size())) {
            return false;
        }
        auto* table = static_cast<MeshRecord*>(mesh_table_.mapped);
        for (const PendingMesh& pending : pending_meshes_) {
            const MeshRange& range = meshes_[pending.id];
            table[pending.id] = {
                .first_index = range.first_index,
                .index_count = range.index_count,
                .first_vertex = range.first_vertex,
                .unused = 0,
                .low = {range.low.x, range.low.y, range.low.z, 0.0F},
                .high = {range.high.x, range.high.y, range.high.z, 0.0F},
            };
            // If the mesh was replaced again, this one may no longer fit.
            const PackedMesh& mesh = pending.mesh;
            if (mesh.vertices.size() / sizeof(PackedVertex) > range.vertex_capacity ||
                mesh.indices.size() > range.index_capacity || mesh.vertices.empty() ||
                mesh.indices.empty()) {
                continue;
            }
            const std::size_t vertex_from =
                static_cast<std::size_t>(range.first_vertex) * sizeof(PackedVertex);
            const std::size_t index_from =
                static_cast<std::size_t>(range.first_index) * sizeof(std::uint32_t);
            std::memcpy(static_cast<std::byte*>(vertices_.mapped) + vertex_from,
                        mesh.vertices.data(), mesh.vertices.size());
            std::memcpy(static_cast<std::byte*>(indices_.mapped) + index_from, mesh.indices.data(),
                        mesh.indices.size() * sizeof(std::uint32_t));
        }
        vmaFlushAllocation(allocator_, vertices_.allocation, 0, VK_WHOLE_SIZE);
        vmaFlushAllocation(allocator_, indices_.allocation, 0, VK_WHOLE_SIZE);
        vmaFlushAllocation(allocator_, mesh_table_.allocation, 0, VK_WHOLE_SIZE);
        vertex_buffer_used_ = vertices_used_ * sizeof(PackedVertex);
        index_buffer_used_ = indices_used_ * sizeof(std::uint32_t);
        pending_meshes_.clear();
        pending_meshes_.shrink_to_fit();
        return true;
    }

    void update_instances(Frame& frame) {
        const std::size_t index = frame_index_;
        const auto bit = static_cast<std::uint8_t>(1U << index);
        auto* copy = static_cast<InstanceData*>(frame.instances.mapped);
        for (const std::uint32_t slot : changed_slots_.at(index)) {
            copy[slot] = slots_[slot];
            slot_frames_[slot] &= static_cast<std::uint8_t>(~bit);
        }
        changed_slots_.at(index).clear();
    }

    // Gives each list enough space for all instances of its group in its view.
    void prepare_draw_lists(Frame& frame, const Picture& picture) {
        CullParams params;
        params.sizes = {
            static_cast<std::uint32_t>(slots_.size()),
            static_cast<std::uint32_t>((slots_.size() + kCullGroupSize - 1) / kCullGroupSize),
            0,
            0,
        };
        std::array<std::optional<std::uint32_t>, kMaxViews> view_bits{};
        for (std::size_t pane = 0; pane < picture.panes.size(); ++pane) {
            const Scene& scene = picture.panes.at(pane).scene;
            const std::size_t screen_view = (pane * kViewsPerPane) + kScreenView;
            view_bits.at(screen_view) = scene.view.view_bit;
            const PaneState& pane_state = panes_.at(pane);
            DoorwayArea& area = doorway_areas_.at(pane);
            area = get_doorway_area(pane_state, scene);
            params.views.at(screen_view) =
                make_cull_view(pane_state, scene, scene.camera, scene.view, scene.origin,
                               get_doorway_area(pane_state, Scene{}));
            if (scene.doorway_view) {
                const DoorwayView& doorway = *scene.doorway_view;
                const std::size_t doorway_view = (pane * kViewsPerPane) + kDoorwayView;
                view_bits.at(doorway_view) = doorway.view.view_bit;
                params.views.at(doorway_view) = make_cull_view(pane_state, scene, doorway.camera,
                                                               doorway.view, doorway.origin, area);
            }
        }
        std::uint32_t first = 0;
        for (std::size_t view = 0; view < kMaxViews; ++view) {
            const std::uint32_t bit = view_bits.at(view).value_or(kNoSlot);
            const bool is_drawn = bit < group_counts_.size();
            params.view_bits.at(view / 4).at(view % 4) = is_drawn ? 1U << (bit % 32U) : 0U;
            for (std::size_t group = 0; group < kGroupCount; ++group) {
                const std::size_t index = (view * kGroupCount) + group;
                std::uint32_t capacity = is_drawn ? group_counts_.at(bit).at(group) : 0;
                if (first + capacity > kMaxDraws) {
                    if (!warned_draws_) {
                        logging::log_warning(kLog, "too many draws; some are left out");
                        warned_draws_ = true;
                    }
                    capacity = kMaxDraws - first;
                }
                lists_.at(index) = {
                    .index = static_cast<std::uint32_t>(index),
                    .first = first,
                    .capacity = capacity,
                };
                params.first.at(index / 4).at(index % 4) = first;
                params.capacity.at(index / 4).at(index % 4) = capacity;
                first += capacity;
            }
        }
        std::memcpy(frame.cull_params.mapped, &params, sizeof(params));
        vmaFlushAllocation(allocator_, frame.cull_params.allocation, 0, VK_WHOLE_SIZE);
    }

    // In clip space, as the lowest x and y and the highest. Returns nothing if
    // the doorway reaches behind the camera.
    [[nodiscard]] static std::optional<std::array<float, 4>>
    find_doorway_bounds(const PaneState& pane, const Scene& scene) {
        if (!scene.doorway_view || !scene.doorway_view->doorway) {
            return std::nullopt;
        }
        const Mat4& doorway = *scene.doorway_view->doorway;
        const Camera& camera = scene.camera;
        const Mat4 view_projection = make_view_projection(pane, camera);
        std::array<float, 4> bounds = {
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest(),
        };
        for (std::uint32_t corner = 0; corner < 8; ++corner) {
            std::array<float, 4> point = multiply(doorway, {
                                                               (corner & 1U) != 0 ? 1.0F : -1.0F,
                                                               (corner & 2U) != 0 ? 1.0F : -1.0F,
                                                               (corner & 4U) != 0 ? 1.0F : -1.0F,
                                                               1.0F,
                                                           });
            // The same curve as in mesh.slang.
            if (scene.curve_radius > 0.0F) {
                const float distance = std::max(
                    std::hypot(point[0] - camera.position.x, point[2] - camera.position.z) -
                        scene.curve_start,
                    0.0F);
                point[1] -= (distance * distance) / (2.0F * scene.curve_radius);
            }
            const std::array<float, 4> clip = multiply(view_projection, point);
            if (clip[3] < camera.near) {
                return std::nullopt;
            }
            bounds[0] = std::min(bounds[0], clip[0] / clip[3]);
            bounds[1] = std::min(bounds[1], clip[1] / clip[3]);
            bounds[2] = std::max(bounds[2], clip[0] / clip[3]);
            bounds[3] = std::max(bounds[3], clip[1] / clip[3]);
        }
        return bounds;
    }

    [[nodiscard]] static std::array<float, 4> multiply(const Mat4& matrix,
                                                       const std::array<float, 4>& point) {
        std::array<float, 4> result{};
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                result.at(static_cast<std::size_t>(row)) +=
                    matrix.get(column, row) * point.at(static_cast<std::size_t>(column));
            }
        }
        return result;
    }

    [[nodiscard]] static DoorwayArea get_doorway_area(const PaneState& pane, const Scene& scene) {
        // Two pixels, which is more than the jitter.
        const float margin_x = 4.0F / static_cast<float>(std::max(pane.world.width, 1U));
        const float margin_y = 4.0F / static_cast<float>(std::max(pane.world.height, 1U));
        DoorwayArea area{
            .left = -1.0F - margin_x,
            .top = -1.0F - margin_y,
            .right = 1.0F + margin_x,
            .bottom = 1.0F + margin_y,
            .pixels = {},
        };
        if (const std::optional<std::array<float, 4>> bounds = find_doorway_bounds(pane, scene)) {
            area.left = std::clamp((*bounds)[0] - margin_x, area.left, area.right);
            area.top = std::clamp((*bounds)[1] - margin_y, area.top, area.bottom);
            area.right = std::clamp((*bounds)[2] + margin_x, area.left, area.right);
            area.bottom = std::clamp((*bounds)[3] + margin_y, area.top, area.bottom);
        }
        const auto pixel = [](float at, std::uint32_t size, bool round_up) {
            const float exact = (at + 1.0F) * 0.5F * static_cast<float>(size);
            const float rounded = round_up ? std::ceil(exact) : std::floor(exact);
            return static_cast<std::int32_t>(std::clamp(rounded, 0.0F, static_cast<float>(size)));
        };
        const std::int32_t left = pixel(area.left, pane.world.width, false);
        const std::int32_t top = pixel(area.top, pane.world.height, false);
        const std::int32_t right = std::max(pixel(area.right, pane.world.width, true), left);
        const std::int32_t bottom = std::max(pixel(area.bottom, pane.world.height, true), top);
        area.pixels = {
            .offset = {.x = left, .y = top},
            .extent =
                {
                    .width = static_cast<std::uint32_t>(right - left),
                    .height = static_cast<std::uint32_t>(bottom - top),
                },
        };
        return area;
    }

    // Its planes are the sides of `area`.
    [[nodiscard]] static CullView make_cull_view(const PaneState& pane, const Scene& scene,
                                                 const Camera& camera, const View& view,
                                                 const std::array<std::int64_t, 3>& origin,
                                                 const DoorwayArea& area) {
        CullView cull_view;
        const Mat4 view_projection = make_view_projection(pane, camera);
        const auto row = [&view_projection](int number) {
            return std::array{
                view_projection.get(0, number),
                view_projection.get(1, number),
                view_projection.get(2, number),
                view_projection.get(3, number),
            };
        };
        // A point is inside if x - left * w and right * w - x are not
        // negative, and the same for y.
        const std::array<float, 4> w = row(3);
        const std::array<std::tuple<std::array<float, 4>, float, float>, 4> sides = {
            std::tuple{row(0), area.left, 1.0F},
            std::tuple{row(0), area.right, -1.0F},
            std::tuple{row(1), area.top, 1.0F},
            std::tuple{row(1), area.bottom, -1.0F},
        };
        for (std::size_t side = 0; side < sides.size(); ++side) {
            const auto& [values, edge, sign] = sides.at(side);
            std::array<float, 4> plane{};
            for (std::size_t i = 0; i < 4; ++i) {
                plane.at(i) = sign * (values.at(i) - (edge * w.at(i)));
            }
            const float length = std::hypot(plane[0], plane[1], plane[2]);
            if (length > 0.0F) {
                for (float& part : plane) {
                    part /= length;
                }
            }
            cull_view.planes.at(side) = plane;
        }
        cull_view.planes.at(4) = get_clip_plane(view);
        const auto metres = [](std::int64_t value) {
            return static_cast<std::int32_t>(
                std::clamp<std::int64_t>(value, std::numeric_limits<std::int32_t>::min(),
                                         std::numeric_limits<std::int32_t>::max()));
        };
        cull_view.origin = {metres(origin[0]), metres(origin[1]), metres(origin[2]), 0};
        cull_view.eye = {
            camera.position.x,
            camera.position.y,
            camera.position.z,
            scene.curve_radius,
        };
        cull_view.curve = {scene.curve_start, 0.0F, 0.0F, 0.0F};
        for (std::size_t ring = 0; ring < std::min(view.rings.size(), kMaxRings); ++ring) {
            cull_view.shifts.at(ring / 4).at(ring % 4) = view.rings[ring].shift;
        }
        return cull_view;
    }

    // Runs cull.slang, which fills the draw lists.
    void cull_instances(Frame& frame) {
        TracyVkZone(gpu_zones_, frame.commands, "listing");
        const auto workgroups =
            static_cast<std::uint32_t>((slots_.size() + kCullGroupSize - 1) / kCullGroupSize);
        VkMemoryBarrier2 pass_barrier{};
        pass_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        pass_barrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        pass_barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        pass_barrier.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        pass_barrier.dstAccessMask =
            VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &pass_barrier;
        vkCmdBindDescriptorSets(frame.commands, VK_PIPELINE_BIND_POINT_COMPUTE, cull_layout_, 0, 1,
                                &frame.cull_set, 0, nullptr);
        const std::array<std::uint32_t, 3> sizes = {workgroups, 1, workgroups};
        for (std::size_t pass = 0; pass < cull_pipelines_.size(); ++pass) {
            if (pass > 0) {
                vkCmdPipelineBarrier2(frame.commands, &dependency);
            }
            vkCmdBindPipeline(frame.commands, VK_PIPELINE_BIND_POINT_COMPUTE,
                              cull_pipelines_.at(pass));
            vkCmdDispatch(frame.commands, sizes.at(pass), 1, 1);
        }
        VkMemoryBarrier2 draw_barrier{};
        draw_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        draw_barrier.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        draw_barrier.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        draw_barrier.dstStageMask = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT |
                                    VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
                                    VK_PIPELINE_STAGE_2_COPY_BIT;
        draw_barrier.dstAccessMask = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT |
                                     VK_ACCESS_2_SHADER_STORAGE_READ_BIT |
                                     VK_ACCESS_2_TRANSFER_READ_BIT;
        dependency.pMemoryBarriers = &draw_barrier;
        vkCmdPipelineBarrier2(frame.commands, &dependency);
        if constexpr (kProfiled) {
            const VkBufferCopy tallies{
                .srcOffset = 0,
                .dstOffset = 0,
                .size = sizeof(std::uint32_t) * 2 * kMaxLists,
            };
            vkCmdCopyBuffer(frame.commands, frame.counts.buffer, frame.profile_counts.buffer, 1,
                            &tallies);
            VkMemoryBarrier2 read_barrier{};
            read_barrier.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
            read_barrier.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            read_barrier.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            read_barrier.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
            read_barrier.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
            dependency.pMemoryBarriers = &read_barrier;
            vkCmdPipelineBarrier2(frame.commands, &dependency);
            frame.has_profile_counts = true;
        }
    }

    // Sends the draws and triangles of the last frame to Tracy.
    void report_profile_counts(Frame& frame) {
        if constexpr (kProfiled) {
            if (!frame.has_profile_counts) {
                return;
            }
            frame.has_profile_counts = false;
            vmaInvalidateAllocation(allocator_, frame.profile_counts.allocation, 0, VK_WHOLE_SIZE);
            std::array<std::uint32_t, 2 * kMaxLists> counts{};
            std::memcpy(counts.data(), frame.profile_counts.mapped, sizeof(counts));
            std::array<std::int64_t, kViewsPerPane> draws{};
            std::array<std::int64_t, kViewsPerPane> triangles{};
            for (std::size_t list = 0; list < kMaxLists; ++list) {
                const std::size_t view = (list / kGroupCount) % kViewsPerPane;
                draws.at(view) += counts.at(list);
                triangles.at(view) += counts.at(kMaxLists + list);
            }
            TracyPlot("draws for the screen", draws.at(kScreenView));
            TracyPlot("triangles for the screen", triangles.at(kScreenView));
            TracyPlot("draws for doorways", draws.at(kDoorwayView));
            TracyPlot("triangles for doorways", triangles.at(kDoorwayView));
        } else {
            static_cast<void>(frame);
        }
    }

    [[nodiscard]] static Mat4 make_view_projection(const PaneState& pane, const Camera& camera) {
        const float aspect = static_cast<float>(pane.rect.extent.width) /
                             static_cast<float>(pane.rect.extent.height);
        return make_perspective(camera.fov_y_radians, aspect, camera.near, camera.far) *
               make_look_at(camera.position, camera.target, Vec3(0.0F, 1.0F, 0.0F));
    }

    // Writes the constants for a view.
    ViewDraws write_frame_data(Frame& frame, const Scene& scene, const Camera& camera,
                               const PreviousCamera& previous, const View& view,
                               const std::array<std::int64_t, 3>& origin, std::size_t view_index) {
        const PaneState& pane = panes_.at(view_index / kViewsPerPane);
        const Vec3 light = scene.light_direction;
        Globals globals;
        globals.view_projection = pane.fsr3.apply_jitter(make_view_projection(pane, camera));
        globals.previous_view_projection = previous.view_projection;
        const auto [right, down] = pane.fsr3.get_jitter_in_clip();
        globals.jitter = {
            right,
            down,
            2.0F / static_cast<float>(pane.world.width),
            2.0F / static_cast<float>(pane.world.height),
        };
        globals.light_direction = {light.x, light.y, light.z, 0.0F};
        globals.distance = {scene.curve_radius, scene.curve_start, scene.haze_distance, 0.0F};
        globals.background = {scene.background.r, scene.background.g, scene.background.b, 1.0F};
        const auto metres = [](std::int64_t value) {
            return static_cast<std::int32_t>(
                std::clamp<std::int64_t>(value, std::numeric_limits<std::int32_t>::min(),
                                         std::numeric_limits<std::int32_t>::max()));
        };
        globals.origin = {metres(origin[0]), metres(origin[1]), metres(origin[2]), 0};
        const VkRect2D& area = doorway_areas_.at(view_index / kViewsPerPane).pixels;
        globals.doorway_area = {
            area.offset.x,
            area.offset.y,
            area.offset.x + static_cast<std::int32_t>(area.extent.width),
            area.offset.y + static_cast<std::int32_t>(area.extent.height),
        };
        for (std::size_t ring = 0; ring < std::min(view.rings.size(), kMaxRings); ++ring) {
            const FarForm& form = view.rings[ring];
            globals.rings.at(ring * 2) = {form.center.x, form.center.z, form.start, form.end};
            globals.rings.at((ring * 2) + 1) = {form.shift, 0.0F, 0.0F, 0.0F};
        }
        globals.clip_plane = get_clip_plane(view);
        globals.eye = {camera.position.x, camera.position.y, camera.position.z, 0.0F};
        const Buffer& buffer = frame.globals.at(view_index);
        std::memcpy(buffer.mapped, &globals, sizeof(globals));
        vmaFlushAllocation(allocator_, buffer.allocation, 0, VK_WHOLE_SIZE);

        ViewDraws draws;
        for (std::size_t group = 0; group < kGroupCount; ++group) {
            draws.lists.at(group) = lists_.at((view_index * kGroupCount) + group);
        }
        draws.draws = frame.draws.buffer;
        draws.counts = frame.counts.buffer;
        return draws;
    }

    // A point is kept if its dot product with xyz, plus w, is not negative.
    [[nodiscard]] static std::array<float, 4> get_clip_plane(const View& view) {
        if (view.clip_plane) {
            const float length =
                std::sqrt(compute_dot(view.clip_plane->normal, view.clip_plane->normal));
            if (length > 0.0F) {
                return {
                    view.clip_plane->normal.x / length,
                    view.clip_plane->normal.y / length,
                    view.clip_plane->normal.z / length,
                    -view.clip_plane->distance / length,
                };
            }
        }
        return {0.0F, 0.0F, 0.0F, 1.0F};
    }

    // `has_doorway_view` means that the view through the doorway has been
    // drawn.
    void draw_view(const Frame& frame, const Scene& scene, const ViewDraws& draws,
                   std::size_t view_index, bool has_doorway_view) {
        const PaneState& pane = panes_.at(view_index / kViewsPerPane);
        const bool is_screen = view_index % kViewsPerPane == kScreenView;
        const Targets& targets = is_screen ? pane.screen : pane.doorway;
        VkCommandBuffer commands = frame.commands;
        const VkRect2D area{
            .offset = {.x = 0, .y = 0},
            .extent = {.width = pane.world.width, .height = pane.world.height},
        };
        const VkViewport viewport{
            .x = 0.0F,
            .y = 0.0F,
            .width = static_cast<float>(pane.world.width),
            .height = static_cast<float>(pane.world.height),
            .minDepth = 0.0F,
            .maxDepth = 1.0F,
        };
        vkCmdSetViewport(commands, 0, 1, &viewport);
        vkCmdSetScissor(commands, 0, 1,
                        is_screen ? &area : &doorway_areas_.at(view_index / kViewsPerPane).pixels);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1,
                                &frame.sets.at(view_index), 0, nullptr);
        // The menu's scene has no meshes.
        if (vertices_.buffer != VK_NULL_HANDLE) {
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(commands, 0, 1, &vertices_.buffer, &offset);
            vkCmdBindIndexBuffer(commands, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);
        }

        for (const Target* target : {&targets.color, &targets.motion}) {
            convert_layout(commands, target->image, VK_IMAGE_LAYOUT_UNDEFINED,
                           VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        convert_layout(commands, targets.depth.image, VK_IMAGE_LAYOUT_UNDEFINED,
                       VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, VK_IMAGE_ASPECT_DEPTH_BIT);

        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = targets.color.view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        color.clearValue.color.float32[0] = scene.background.r;
        color.clearValue.color.float32[1] = scene.background.g;
        color.clearValue.color.float32[2] = scene.background.b;
        color.clearValue.color.float32[3] = 1.0F;
        // FSR 3 works out the motion of the sky.
        VkRenderingAttachmentInfo motion = color;
        motion.imageView = targets.motion.view;
        motion.clearValue = {};
        const std::array colors = {color, motion};
        // FSR 3 needs the depth of the screen's view.
        VkRenderingAttachmentInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth.imageView = targets.depth.view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = is_screen ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        depth.clearValue.depthStencil = {.depth = 0.0F, .stencil = 0};
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea = area;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
        rendering.pColorAttachments = colors.data();
        rendering.pDepthAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
        {
            TracyVkZone(gpu_zones_, commands, "scenery");
            draw_group(commands, draws, Group::Scenery, make_draw_style(world_pipeline_));
        }
        {
            TracyVkZone(gpu_zones_, commands, "others");
            draw_group(commands, draws, Group::Others, make_draw_style(world_pipeline_));
        }
        if (scene.wires && can_draw_wires_) {
            TracyVkZone(gpu_zones_, commands, "wires");
            DrawStyle wires = make_draw_style(wire_pipeline_);
            wires.color = DrawColor::Edge;
            wires.writes_depth = false;
            draw_group(commands, draws, Group::Scenery, wires);
        }
        DrawStyle doorways =
            make_draw_style(has_doorway_view ? doorway_pipeline_ : world_pipeline_);
        doorways.color = DrawColor::Background;
        {
            TracyVkZone(gpu_zones_, commands, "doorways");
            draw_group(commands, draws, Group::Doorways, doorways);
        }
        vkCmdEndRendering(commands);

        if (!is_screen) {
            for (const Target* target : {&targets.color, &targets.motion}) {
                convert_layout(commands, target->image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                               VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        }
    }

    // The values match mesh.slang.
    enum class DrawColor : std::uint8_t { Lit = 0, Background = 1, Edge = 2 };

    struct DrawStyle {
        VkPipeline pipeline = VK_NULL_HANDLE;
        bool writes_depth = true;
        DrawColor color = DrawColor::Lit;
    };

    [[nodiscard]] static DrawStyle make_draw_style(VkPipeline pipeline) {
        DrawStyle style;
        style.pipeline = pipeline;
        return style;
    }

    void draw_group(VkCommandBuffer commands, const ViewDraws& draws, Group group,
                    const DrawStyle& style) const {
        const DrawList& list = draws.lists.at(static_cast<std::size_t>(group));
        if (list.capacity == 0) {
            return;
        }
        set_draw_style(commands, style);
        const DrawData data{
            .flat = static_cast<float>(style.color),
            .first = list.first,
        };
        vkCmdPushConstants(commands, pipeline_layout_, kDrawStages, 0, sizeof(data), &data);
        constexpr std::uint32_t kStride = kCommandWords * sizeof(std::uint32_t);
        vkCmdDrawIndexedIndirectCount(
            commands, draws.draws, VkDeviceSize{list.first} * kStride, draws.counts,
            VkDeviceSize{list.index} * sizeof(std::uint32_t), list.capacity, kStride);
    }

    static void set_draw_style(VkCommandBuffer commands, const DrawStyle& style) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, style.pipeline);
        vkCmdSetDepthWriteEnable(commands, style.writes_depth ? VK_TRUE : VK_FALSE);
    }

    bool submit(const Frame& frame, std::uint32_t screen_image) {
        VkCommandBufferSubmitInfo command_info{};
        command_info.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO;
        command_info.commandBuffer = frame.commands;
        VkSemaphoreSubmitInfo wait{};
        wait.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        wait.semaphore = frame.acquired;
        wait.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;
        VkSemaphoreSubmitInfo signal{};
        signal.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO;
        signal.stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT;

        VkSubmitInfo2 submit_info{};
        submit_info.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2;
        submit_info.commandBufferInfoCount = 1;
        submit_info.pCommandBufferInfos = &command_info;
        if (options_.window) {
            signal.semaphore = present_semaphores_.at(screen_image);
            submit_info.waitSemaphoreInfoCount = 1;
            submit_info.pWaitSemaphoreInfos = &wait;
            submit_info.signalSemaphoreInfoCount = 1;
            submit_info.pSignalSemaphoreInfos = &signal;
        }
        if (const VkResult result = vkQueueSubmit2(queue_, 1, &submit_info, frame.finished);
            result != VK_SUCCESS) {
            return fail("vkQueueSubmit2", result);
        }
        if (!options_.window) {
            return true;
        }

        VkPresentInfoKHR present{};
        present.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        present.waitSemaphoreCount = 1;
        present.pWaitSemaphores = &signal.semaphore;
        present.swapchainCount = 1;
        present.pSwapchains = &swapchain_.swapchain;
        present.pImageIndices = &screen_image;
        const Clock::time_point before_present = Clock::now();
        const VkResult presented = vkQueuePresentKHR(queue_, &present);
        wait_times_.screen += get_time_since(before_present);
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
            needs_swapchain_ = true;
        } else if (presented != VK_SUCCESS) {
            return fail("vkQueuePresentKHR", presented);
        }
        return true;
    }

    Options options_;
    std::string error_;
    std::string device_name_;
    std::atomic<std::uint64_t> validation_messages_ = 0;

    vkb::Instance instance_;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    vkb::Device device_;
    VkQueue queue_ = VK_NULL_HANDLE;
    std::uint32_t queue_family_ = 0;
    VmaAllocator allocator_ = nullptr;

    VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout pipeline_layout_ = VK_NULL_HANDLE;
    VkPipeline world_pipeline_ = VK_NULL_HANDLE;
    VkPipeline wire_pipeline_ = VK_NULL_HANDLE;
    bool can_draw_wires_ = false;
    VkPipeline doorway_pipeline_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout overlay_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout overlay_layout_ = VK_NULL_HANDLE;
    VkPipeline overlay_pipeline_ = VK_NULL_HANDLE;
    VkSampler linear_sampler_ = VK_NULL_HANDLE;
    VkDescriptorSetLayout present_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout present_layout_ = VK_NULL_HANDLE;
    VkShaderModule present_shader_ = VK_NULL_HANDLE;
    std::vector<std::pair<VkFormat, VkPipeline>> present_pipelines_;
    VkPipeline screen_pipeline_ = VK_NULL_HANDLE;
    std::array<Target, kFieldPages> pages_{};
    std::array<bool, kFieldPages> page_ready_{};
    struct PendingTexels {
        std::uint32_t page = 0;
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> texels;
    };
    std::vector<PendingTexels> pending_texels_;
    // For each pane.
    std::array<DoorwayArea, kMaxPanes> doorway_areas_{};
    bool warned_quads_ = false;
    bool warned_draws_ = false;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkCommandPool utility_pool_ = VK_NULL_HANDLE;
    [[maybe_unused]] TracyVkCtx gpu_zones_ = nullptr;
    std::array<Frame, kFramesInFlight> frames_;
    std::size_t frame_index_ = 0;

    std::size_t vertices_used_ = 0;
    std::size_t indices_used_ = 0;
    std::vector<BufferRange> free_vertices_;
    std::vector<BufferRange> free_indices_;
    VkDeviceSize vertex_buffer_size_ = 0;
    VkDeviceSize index_buffer_size_ = 0;
    VkDeviceSize vertex_buffer_used_ = 0;
    VkDeviceSize index_buffer_used_ = 0;
    std::vector<MeshRange> meshes_;
    Buffer mesh_table_;
    std::size_t mesh_table_size_ = 0;
    // All instances. An InstanceId is an index in here.
    std::vector<InstanceData> slots_;
    // The lowest slot is used first.
    std::priority_queue<std::uint32_t, std::vector<std::uint32_t>, std::greater<>> free_slots_;
    // By view bit.
    std::array<std::array<std::uint32_t, kGroupCount>, 32> group_counts_{};
    std::array<std::vector<std::uint32_t>, kFramesInFlight> changed_slots_;
    // The frames in `changed_slots_` that have each slot, as bits.
    std::vector<std::uint8_t> slot_frames_;
    VkDescriptorSetLayout cull_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout cull_layout_ = VK_NULL_HANDLE;
    std::array<VkPipeline, 3> cull_pipelines_{};
    std::array<DrawList, kMaxLists> lists_{};
    struct PendingMesh {
        std::uint32_t id = 0;
        PackedMesh mesh;
    };
    std::vector<PendingMesh> pending_meshes_;
    bool warned_instances_ = false;
    Buffer vertices_;
    Buffer indices_;

    Extent extent_;
    float render_scale_ = 1.0F;
    VkFormat world_format_ = VK_FORMAT_UNDEFINED;
    std::array<PaneState, kMaxPanes> panes_;
    std::size_t pane_count_ = 0;
    std::array<CameraHistory, kMaxViews> camera_histories_{};
    Target interface_;

    Extent window_size_;
    vkb::Swapchain swapchain_;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    // One for each image of the swapchain.
    std::vector<VkSemaphore> present_semaphores_;
    Hdr hdr_;
    bool hdr10_ = false;
    bool has_hdr_metadata_ = false;
    std::string logged_hdr_ = kSentSrgb;

    bool has_frame_ = false;
    bool needs_swapchain_ = false;
    float sharpening_ = 0.0F;
    WaitTimes wait_times_;
};

Renderer::Renderer(std::unique_ptr<Vulkan> vulkan) : vulkan_(std::move(vulkan)) {}
Renderer::~Renderer() = default;

std::expected<std::unique_ptr<Renderer>, std::string> Renderer::create(Options options) {
    auto vulkan = std::make_unique<Vulkan>(std::move(options));
    if (!vulkan->start()) {
        return std::unexpected(vulkan->get_error());
    }
    return std::unique_ptr<Renderer>(new Renderer(std::move(vulkan)));
}

PackedMesh pack_mesh(const MeshData& mesh) {
    PackedMesh packed{.vertices = {}, .indices = mesh.indices};
    packed.vertices.resize(mesh.vertices.size() * sizeof(PackedVertex));
    std::byte* target = packed.vertices.data();
    for (const Vertex& vertex : mesh.vertices) {
        const PackedVertex packed_vertex = pack_vertex(vertex);
        std::memcpy(target, &packed_vertex, sizeof(PackedVertex));
        target += sizeof(PackedVertex);
    }
    return packed;
}

MeshId Renderer::add_mesh(const MeshData& mesh) {
    return vulkan_->add_mesh(pack_mesh(mesh));
}

MeshId Renderer::add_mesh(PackedMesh mesh) {
    return vulkan_->add_mesh(std::move(mesh));
}

void Renderer::replace_mesh(MeshId id, const MeshData& mesh) {
    vulkan_->replace_mesh(id, pack_mesh(mesh));
}

void Renderer::replace_mesh(MeshId id, PackedMesh mesh) {
    vulkan_->replace_mesh(id, std::move(mesh));
}

InstanceId Renderer::add_instance(const Instance& instance) {
    return vulkan_->add_instance(instance);
}

void Renderer::update_instance(InstanceId id, const Instance& instance) {
    vulkan_->update_instance(id, instance);
}

void Renderer::remove_instance(InstanceId id) {
    vulkan_->remove_instance(id);
}

void Renderer::write_field_texels(std::uint32_t page, std::uint32_t x, std::uint32_t y,
                                  std::uint32_t width, std::uint32_t height,
                                  std::span<const std::uint8_t> texels) {
    vulkan_->write_field_texels(page, x, y, width, height, texels);
}

bool Renderer::draw(const Picture& picture) {
    return vulkan_->draw(picture);
}

Extent Renderer::get_picture_size() const {
    return vulkan_->get_picture_size();
}

Image Renderer::read_pixels() {
    return vulkan_->read_pixels();
}

const std::string& Renderer::get_error() const {
    return vulkan_->get_error();
}

const std::string& Renderer::get_device_name() const {
    return vulkan_->get_device_name();
}

std::uint64_t Renderer::count_validation_messages() const {
    return vulkan_->count_validation_messages();
}

WaitTimes Renderer::get_wait_times() const {
    return vulkan_->get_wait_times();
}

const char* find_vulkan_library() {
#ifdef __APPLE__
    static const std::string chosen = []() -> std::string {
        const std::filesystem::path app = assets::get_program_folder();
        // The one in the app, or Homebrew's.
        std::filesystem::path loader = app.parent_path() / "Frameworks/libvulkan.1.dylib";
        std::filesystem::path driver = app / "vulkan/icd.d/kosmickrisp.json";
        if (!std::filesystem::exists(loader)) {
            loader = "/opt/homebrew/lib/libvulkan.1.dylib";
            driver = "/opt/homebrew/share/vulkan/icd.d/kosmickrisp_mesa_icd.aarch64.json";
        }
        // Otherwise the loader might choose MoltenVK.
        if (std::getenv("VK_DRIVER_FILES") == nullptr &&
            std::getenv("VK_ICD_FILENAMES") == nullptr && std::filesystem::exists(driver)) {
            setenv("VK_DRIVER_FILES", driver.c_str(), 0);
        }
        return std::filesystem::exists(loader) ? loader.string() : std::string();
    }();
    return chosen.empty() ? nullptr : chosen.c_str();
#else
    return nullptr;
#endif
}

} // namespace render
