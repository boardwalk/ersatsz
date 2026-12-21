#include "render/renderer.h"

#include "logging/logging.h"
#include "render/fsr3.h"
#include "render/shaders.h"
#include "render/shapes.h"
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
#include <functional>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <queue>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace render {

namespace {

const logging::Tag kLog("render");
const logging::Tag kVulkanLog("render.vulkan");

// Meshes that are given to the renderer are put into the graphics card's
// memory as the next frame is drawn: counted as work that is spread over
// frames, which is what brings them.
const work::Kind kMeshWork("render.meshes");

// The world is drawn as light, where 1 is white and more is brighter, in the
// first of these formats that the device can draw, blend and read: a small
// float of 32 bits a pixel, as an 8-bit image is, or else one of 64.
constexpr std::array kWorldFormats = {
    VK_FORMAT_B10G11R11_UFLOAT_PACK32,
    VK_FORMAT_R16G16B16A16_SFLOAT,
};
// How far what each pixel of the world shows moved since the frame before,
// as a share of the picture, right and down.
constexpr VkFormat kMovedFormat = VK_FORMAT_R16G16_SFLOAT;
// The interface is drawn over nothing, in 8 bits, since it is never brighter
// than white. Its colours are multiplied by how much they cover, which is
// what blending over nothing leaves.
constexpr VkFormat kInterfaceFormat = VK_FORMAT_R8G8B8A8_SRGB;
// A frame read back is put together as a screen without HDR shows it.
constexpr VkFormat kPictureFormat = VK_FORMAT_R8G8B8A8_SRGB;
// What a screen without HDR takes, either of them; and what one with HDR
// takes, as HDR10, with either of the others.
constexpr std::array kSrgbFormats = {VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_SRGB};
constexpr std::array kHdr10Formats = {
    VK_FORMAT_A2B10G10R10_UNORM_PACK32,
    VK_FORMAT_A2R10G10B10_UNORM_PACK32,
};
// BT.2408's reference white, in nits: what a desktop with HDR on shows its
// own white as, where SDL says that white is 1.
constexpr float kReferenceWhite = 203.0F;
// The least of the picture's size, each way, that the world is drawn at.
constexpr float kLeastRenderScale = 1.0F / 3.0F;
// The camera's moving further than this between two frames is taken as a
// jump: what it saw before is not followed onto what it sees now.
constexpr float kJumpMetres = 20.0F;
// What the screen is sent without HDR, as the log says it.
constexpr const char* kSentSrgb = "8-bit sRGB";
// Depth, and beside it a small number for each pixel, which is used to count
// how many solid things a cut goes through there.
constexpr VkFormat kDepthFormat = VK_FORMAT_D32_SFLOAT_S8_UINT;
constexpr VkImageAspectFlags kDepthAspects =
    VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
// Of the eight bits of that number, the top one marks the pixels where a
// line of sight enters the place that a view is cut into, and the rest count.
constexpr std::uint32_t kEntersBit = 0x80;
constexpr std::uint32_t kCountBits = 0x7F;
// The shader is given the boxes of a cut's place this much smaller on every
// side than they are, in the scene's units: see mesh.slang.
constexpr float kJustIn = 0.002F;

// The CPU prepares one frame while the GPU may still be drawing the one
// before, so everything that changes from frame to frame exists twice.
constexpr std::size_t kFramesInFlight = 2;
// A frame draws up to two views of the world: the one on the screen, and
// the one seen through its doorways. Each has its own Globals.
constexpr std::size_t kViews = 2;
constexpr std::size_t kScreen = 0;
constexpr std::size_t kThrough = 1;
// Every pane has both: a pane's views are numbered from kViews times the
// pane's own number.
constexpr std::size_t kAllViews = kViews * kMostPanes;

constexpr std::uint32_t kMaxInstances = 65536;
// The renderer's own slots, at the start: for each view, the boxes of a
// place it is cut into, once in the cut's colour and once in the
// background's. They are written every frame, and are in no list.
constexpr std::uint32_t kOwnSlots = kAllViews * 2 * kMaxCutBoxes;
// The lists of draws cull.slang makes, for each view and each group, and how
// many draws they have room for between them.
constexpr std::size_t kLists = kAllViews * kGroups;
constexpr std::uint32_t kMaxDraws = 262144;
// A draw in a list: Vulkan's five words, then the slot it draws.
constexpr std::uint32_t kCommandWords = 6;
// How many slots each workgroup of cull.slang looks at.
constexpr std::uint32_t kCullWide = 64;

// Whether the build is profiled, which plots what the views draw.
#ifdef TRACY_ENABLE
constexpr bool kProfiled = true;
#else
constexpr bool kProfiled = false;
#endif
// An instance ID that names nothing.
constexpr std::uint32_t kNoSlot = 0xffffffffU;
// The most quads drawn over a frame; any more are left out.
constexpr std::uint32_t kMaxQuads = 65536;
// The pages of fields glyphs are drawn from: one byte a texel.
constexpr VkFormat kFieldFormat = VK_FORMAT_R8_UNORM;

// The parts of the shader that read what holds for a whole draw.
constexpr VkShaderStageFlags kDrawStages =
    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

// What the shader's Globals, Instance and Draw look like in memory.
struct Globals {
    Mat4 view_projection; // with the jitter
    Mat4 view_projection_before;
    std::array<float, 4> jitter{};          // in clip space, and a pixel's share of it
    std::array<float, 4> light_direction{}; // the fourth is 1 to colour by position
    std::array<float, 4> eye{};             // the fourth is how many boxes follow
    std::array<float, 4> distance{};        // curve radius, where it starts, haze
    std::array<float, 4> background{};
    // The boxes of the place a view is cut into.
    std::array<std::array<float, 4>, kMaxCutBoxes> cut_low{};
    std::array<std::array<float, 4>, kMaxCutBoxes> cut_high{};
    std::array<float, 4> beyond{};        // a cut's plane, if it has one: see Cut::beyond
    std::array<std::int32_t, 4> origin{}; // where the view is measured from, in whole metres
    // How each ring of the ground turns into its far form, two for each.
    std::array<std::array<float, 4>, kMostRings * 2> rings{};
    // The pixels drawn of what is seen through doorways, from the first two
    // up to the second two.
    std::array<std::int32_t, 4> window{};
};

struct InstanceData {
    Mat4 model;
    Mat4 before;
    // Where it is measured from, in whole metres; and its ring, or -1.
    std::array<std::int32_t, 4> at{};
    // Its colour, and how much of it is drawn.
    std::array<float, 4> color{};
    // Its mesh, its group and its views.
    std::array<std::uint32_t, 4> what{};
};

struct DrawData {
    float flat = 0.0F;
    // With `listed`, where the list drawn starts; without, the first slot.
    std::uint32_t first = 0;
    std::uint32_t listed = 0;
};

// The part of a pane's picture that what is seen through its doorway is
// drawn in: in clip space, as a share of w, a little wider than the doorway
// covers; and in the world's pixels.
struct Opening {
    float left = -1.0F;
    float top = -1.0F;
    float right = 1.0F;
    float bottom = 1.0F;
    VkRect2D pixels{};
};

// What cull.slang's View looks like in memory.
struct CullView {
    std::array<std::array<float, 4>, 5> planes{};
    std::array<std::int32_t, 4> origin{};
    std::array<float, 4> eye{};   // and the curve's radius
    std::array<float, 4> curve{}; // where the curve starts
    std::array<std::array<float, 4>, kMostRings / 4> shifts{};
};

// What cull.slang's Params look like in memory.
struct CullParams {
    std::array<std::uint32_t, 4> sizes{}; // slots, and workgroups
    std::array<std::array<std::uint32_t, 4>, kAllViews / 4> seen{};
    std::array<std::array<std::uint32_t, 4>, kLists / 4> first{};
    std::array<std::array<std::uint32_t, 4>, kLists / 4> room{};
    std::array<CullView, kAllViews> views{};
};

// What overlay.slang's Quad looks like in memory.
struct QuadData {
    std::array<float, 4> box{};
    std::array<float, 4> field{};
    std::array<float, 4> color{};
    std::uint32_t kind = 0;
    std::uint32_t page = 0;
    float weight = 0.0F;
    float softness = 0.0F;
};

// What overlay.slang's Picture looks like in memory.
struct PictureData {
    std::array<float, 2> size{};
    std::array<float, 2> unused{};
};

// What present.slang's Output looks like in memory.
struct OutputData {
    std::uint32_t mode = 0;
    float white = 0.0F;
    float headroom = 1.0F;
    float sharpness = 0.0F;
    // The top left corner of the pane being put together, in the picture's
    // pixels.
    std::array<std::int32_t, 2> corner{};
};

// How present.slang encodes a frame: as light, for an sRGB image to encode,
// or as HDR10.
enum class Encoding : std::uint8_t { Srgb = 0, Hdr10 = 1 };

struct Buffer {
    VkBuffer buffer = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    void* mapped = nullptr;
};

// An image we draw into, with the view that Vulkan draws through.
struct Target {
    VkImage image = VK_NULL_HANDLE;
    VmaAllocation allocation = nullptr;
    VkImageView view = VK_NULL_HANDLE;
};

// What a view is drawn into: its picture, how far what each pixel shows
// moved, and its depth, and the depth alone, as FSR 3 reads it.
struct Targets {
    Target color;
    Target moved;
    Target depth;
    VkImageView depth_alone = VK_NULL_HANDLE;
};

// A view's camera from frame to frame.
struct Followed {
    bool any = false;
    Mat4 view_projection; // without the jitter
    Vec3 eye;
    std::array<std::int64_t, 3> origin{};
};

// A view's camera the frame before, measured as this frame's scene is; or
// this frame's, if it jumped here.
struct Before {
    Mat4 view_projection;
    Vec3 eye;
    bool jumped = true;
};

// Takes this frame's camera, which sees the scene measured from `origin`
// through `view_projection` from `eye`, into `followed`, and gives back the
// frame before's. `jumped` says it did not come here from there.
Before follow(Followed& followed, const Mat4& view_projection, Vec3 eye,
              const std::array<std::int64_t, 3>& origin, bool jumped) {
    Before before{.view_projection = view_projection, .eye = eye, .jumped = true};
    if (followed.any && !jumped) {
        // A point here is this much further along in the last frame's
        // measure.
        const Vec3 shift(static_cast<float>(origin[0] - followed.origin[0]),
                         static_cast<float>(origin[1] - followed.origin[1]),
                         static_cast<float>(origin[2] - followed.origin[2]));
        const Vec3 eye_before = followed.eye - shift;
        const Vec3 step = eye - eye_before;
        if (dot(step, step) <= kJumpMetres * kJumpMetres) {
            before = {
                .view_projection =
                    followed.view_projection * transform(shift, {}, Vec3(1.0F, 1.0F, 1.0F)),
                .eye = eye_before,
                .jumped = false,
            };
        }
    }
    followed = {.any = true, .view_projection = view_projection, .eye = eye, .origin = origin};
    return before;
}

// A pane of the picture: where it is, and what its scene is drawn into and
// brought up to the pane's size by.
struct PaneState {
    // Where it is in the picture, in pixels; and the size its world is
    // drawn at. Nothing until its images are made.
    VkRect2D rect{};
    Extent world;
    // FSR 3 for the pane, which gathers the pane's own frames; and whether
    // it has been started.
    Fsr3 fsr3;
    bool started = false;
    // The world, for the screen and for what is seen through its doorways.
    Targets screen;
    Targets through;
    // Put the world brought up by FSR 3, or as drawn, with the interface.
    std::array<VkDescriptorSet, 2> present_sets{};
};

struct Frame {
    VkCommandPool pool = VK_NULL_HANDLE;
    VkCommandBuffer commands = VK_NULL_HANDLE;
    VkFence drawn = VK_NULL_HANDLE;        // signalled when the GPU has finished the frame
    VkSemaphore acquired = VK_NULL_HANDLE; // signalled when the screen's image is ours
    // For each view, what holds for all of it, and the set that binds that
    // with the instances and the lists of draws, which the views share.
    std::array<Buffer, kAllViews> globals;
    // The frame's copy of the instances the renderer keeps, brought up to
    // date with what changed since it was last drawn from.
    Buffer instances;
    std::array<VkDescriptorSet, kAllViews> sets{};
    // The lists of draws cull.slang makes for the frame, how many each has,
    // and what it makes them by; and the set that binds those.
    Buffer draws;
    Buffer work;
    Buffer cull_params;
    // In a profiled build, how many draws and triangles each list had,
    // copied for the CPU to read when the frame is done; and whether it has
    // been, since then.
    Buffer tallies;
    bool tallied = false;
    VkDescriptorSet cull_set = VK_NULL_HANDLE;
    // What is drawn over the picture, and the set that binds it with the
    // pages of fields; and the texels on their way to those pages, with how
    // many bytes there is room for.
    Buffer quads;
    VkDescriptorSet overlay_set = VK_NULL_HANDLE;
    Buffer staging;
    VkDeviceSize staging_room = 0;
};

// A corner of a mesh as the graphics card holds it: the same as a Vertex,
// packed into two thirds of the room. There are millions of them.
struct PackedVertex {
    std::array<float, 3> position{};
    float far_height = 0.0F;
    // Ways up, each part as a sixteenth-bit share of one either way; and
    // after each, the same for how far east and how far south the corner is
    // in its far form.
    std::array<std::int16_t, 4> normal{};
    std::array<std::int16_t, 4> far_normal{};
    // Colours, ten bits each of red, green and blue from the low end up,
    // and two more for whether the first is checkered.
    std::uint32_t color = 0;
    std::uint32_t far_color = 0;
};

std::array<std::int16_t, 4> packed(Vec3 normal, float shift) {
    const auto part = [](float value) {
        return static_cast<std::int16_t>(std::lround(std::clamp(value, -1.0F, 1.0F) * 32767.0F));
    };
    return {part(normal.x), part(normal.y), part(normal.z), part(shift)};
}

std::uint32_t packed(Color color) {
    const auto part = [](float value) {
        return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0F, 1.0F) * 1023.0F));
    };
    return part(color.r) | (part(color.g) << 10U) | (part(color.b) << 20U);
}

PackedVertex packed(const Vertex& vertex) {
    return {
        .position = {vertex.position.x, vertex.position.y, vertex.position.z},
        .far_height = vertex.far_height,
        .normal = packed(vertex.normal, vertex.far_east),
        .far_normal = packed(vertex.far_normal, vertex.far_south),
        // The two bits left over say whether it is checkered.
        .color = packed(vertex.color) | (vertex.checkered ? 3U << 30U : 0U),
        .far_color = packed(vertex.far_color),
    };
}

// A stretch of one of the shared buffers: where it starts and how long it is.
struct Stretch {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

// Finds room in a buffer that is `size` long so far: in a stretch that was
// given up, the first that is big enough, or else at the end, which makes
// the buffer longer. Says where the room is.
std::uint32_t take_room(std::vector<Stretch>& spare, std::size_t& size, std::uint32_t count) {
    for (std::size_t i = 0; i < spare.size(); ++i) {
        if (spare[i].count >= count) {
            const std::uint32_t first = spare[i].first;
            spare[i].first += count;
            spare[i].count -= count;
            if (spare[i].count == 0) {
                spare.erase(spare.begin() + static_cast<std::ptrdiff_t>(i));
            }
            return first;
        }
    }
    const auto first = static_cast<std::uint32_t>(size);
    size += count;
    return first;
}

// Gives a stretch up. Stretches that were given up and lie end to end
// become one.
void give_room(std::vector<Stretch>& spare, Stretch stretch) {
    if (stretch.count == 0) {
        return;
    }
    const auto after = std::ranges::lower_bound(spare, stretch.first, {}, &Stretch::first);
    const auto at = spare.insert(after, stretch);
    const auto next = at + 1;
    if (next != spare.end() && at->first + at->count == next->first) {
        at->count += next->count;
        spare.erase(next);
    }
    if (at != spare.begin()) {
        const auto before = at - 1;
        if (before->first + before->count == at->first) {
            before->count += at->count;
            spare.erase(at);
        }
    }
}

// Where one mesh lies in the shared vertex and index buffers.
struct MeshRange {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    std::int32_t first_vertex = 0;
    // How many indices and vertices there is room for where it is.
    std::uint32_t index_room = 0;
    std::uint32_t vertex_room = 0;
    // The box it is all in, both its near and far forms, the far form
    // before it moves any corner sideways.
    Vec3 low;
    Vec3 high;
};

// Where a mesh is, as cull.slang reads it: where its indices start, how many
// there are, and where its vertices start.
struct MeshRecord {
    std::uint32_t first_index = 0;
    std::uint32_t index_count = 0;
    std::int32_t first_vertex = 0;
    std::uint32_t unused = 0;
    // The box it is all in, both its forms.
    std::array<float, 4> low{};
    std::array<float, 4> high{};
};

// A list of draws cull.slang makes: where it starts among the frame's, and
// how many it has room for, of which as many as it holds are drawn.
struct List {
    std::uint32_t index = 0;
    std::uint32_t first = 0;
    std::uint32_t room = 0;
};

// Some of the renderer's own slots, drawn as one mesh: the first, and how
// many.
struct Slots {
    std::uint32_t first = 0;
    std::uint32_t count = 0;
};

// A view, ready to draw.
struct ViewCalls {
    // Its list of each group.
    std::array<List, kGroups> lists;
    // Whether the camera is in the ground, with no cut.
    bool inside = false;
    // The place cut into, if the view is cut into.
    Slots into;
    // The same boxes in the background's colour.
    Slots through;
    bool cut = false;
    // Whether the cut is beyond a plane, and the camera inside the box that
    // `into` and `through` draw.
    bool round_camera = false;
    // The frame's draws, and how many each list holds.
    VkBuffer draws = VK_NULL_HANDLE;
    VkBuffer counts = VK_NULL_HANDLE;
};

VKAPI_ATTR VkBool32 VKAPI_CALL on_validation_message(
    VkDebugUtilsMessageSeverityFlagBitsEXT severity, VkDebugUtilsMessageTypeFlagsEXT /*types*/,
    const VkDebugUtilsMessengerCallbackDataEXT* data, void* user) {
    static_cast<std::atomic<std::uint64_t>*>(user)->fetch_add(1);
    if (severity >= VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT) {
        logging::error(kVulkanLog, "{}", data->pMessage);
    } else {
        logging::warn(kVulkanLog, "{}", data->pMessage);
    }
    return VK_FALSE;
}

// All of an image that has one layer and no smaller copies of itself.
constexpr VkImageSubresourceRange whole(VkImageAspectFlags aspect) {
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

// Tells Vulkan what an image is about to be used for.
void change_layout(VkCommandBuffer commands, VkImage image, VkImageLayout from, VkImageLayout to,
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
    barrier.subresourceRange = whole(aspect);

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
                if (pane.started) {
                    pane.fsr3.stop();
                }
            }
            destroy_targets();
            for (VkSemaphore semaphore : presentable_) {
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
                destroy_buffer(frame.work);
                destroy_buffer(frame.cull_params);
                destroy_buffer(frame.tallies);
                destroy_buffer(frame.quads);
                destroy_buffer(frame.staging);
                vkDestroySemaphore(device_.device, frame.acquired, nullptr);
                vkDestroyFence(device_.device, frame.drawn, nullptr);
                vkDestroyCommandPool(device_.device, frame.pool, nullptr);
            }
            TracyVkDestroy(gpu_zones_);
            vkDestroyCommandPool(device_.device, utility_pool_, nullptr);
            vkDestroyDescriptorPool(device_.device, descriptor_pool_, nullptr);
            vkDestroyPipeline(device_.device, pipeline_, nullptr);
            vkDestroyPipeline(device_.device, cut_pipeline_, nullptr);
            vkDestroyPipeline(device_.device, count_pipeline_, nullptr);
            vkDestroyPipeline(device_.device, mark_pipeline_, nullptr);
            vkDestroyPipeline(device_.device, wire_pipeline_, nullptr);
            vkDestroyPipeline(device_.device, window_pipeline_, nullptr);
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
            vkDestroySampler(device_.device, between_texels_, nullptr);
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
        if (!create_instance() || !create_device() || !create_pipeline() ||
            !create_overlay_pipeline() || !create_cull_pipelines() || !create_frames() ||
            !start_gpu_zones() || !create_present() ||
            !resize(options_.window ? options_.window->size_in_pixels() : options_.size) ||
            // A picture is of one pane, to begin with: so that whatever
            // stops FSR 3 from running here is found now.
            !lay_out({Pane{}}, 1.0F)) {
            return false;
        }
        cube_ = add_mesh(cube());
        return true;
    }

    MeshId add_mesh(const MeshData& mesh) {
        return add_mesh(pack(mesh));
    }

    MeshId add_mesh(PackedMesh mesh) {
        meshes_.emplace_back();
        const MeshId id{static_cast<std::uint32_t>(meshes_.size() - 1)};
        replace_mesh(id, std::move(mesh));
        return id;
    }

    void replace_mesh(MeshId id, PackedMesh mesh) {
        MeshRange& range = meshes_.at(id.value);
        const std::size_t corners = mesh.corners.size() / sizeof(PackedVertex);
        if (corners > range.vertex_room || mesh.indices.size() > range.index_room) {
            // It has no place yet, or has outgrown the one it had: that is
            // given up for something else to use, and it is put wherever
            // there is room.
            const Stretch old_vertices{
                .first = static_cast<std::uint32_t>(range.first_vertex),
                .count = range.vertex_room,
            };
            give_room(spare_vertices_, old_vertices);
            give_room(spare_indices_, {.first = range.first_index, .count = range.index_room});
            range.vertex_room = static_cast<std::uint32_t>(corners);
            range.index_room = static_cast<std::uint32_t>(mesh.indices.size());
            range.first_vertex = static_cast<std::int32_t>(
                take_room(spare_vertices_, vertices_used_, range.vertex_room));
            range.first_index = take_room(spare_indices_, indices_used_, range.index_room);
        }
        range.index_count = static_cast<std::uint32_t>(mesh.indices.size());
        range.low = Vec3(0.0F, 0.0F, 0.0F);
        range.high = Vec3(0.0F, 0.0F, 0.0F);
        for (std::size_t corner = 0; corner < corners; ++corner) {
            PackedVertex vertex;
            std::memcpy(&vertex, mesh.corners.data() + (corner * sizeof(PackedVertex)),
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
        // It is kept until the next frame is drawn, and put into the
        // buffers then.
        meshes_waiting_.push_back({.id = id.value, .mesh = std::move(mesh)});
    }

    InstanceId put(const Instance& instance) {
        std::uint32_t slot = kNoSlot;
        if (!free_slots_.empty()) {
            slot = free_slots_.top();
            free_slots_.pop();
        } else if (slots_.size() < kMaxInstances) {
            slot = static_cast<std::uint32_t>(slots_.size());
            slots_.emplace_back();
            changed_for_.push_back(0);
        } else {
            // Never without saying so: what is left out is missing from the
            // picture.
            if (!said_too_many_) {
                logging::warn(kLog, "more to draw than there is room for: some of it is left out");
                said_too_many_ = true;
            }
            return {kNoSlot};
        }
        slots_[slot] = packed(instance);
        hold(slots_[slot], 1);
        changed(slot);
        return {slot};
    }

    void change(InstanceId id, const Instance& instance) {
        if (id.value < kOwnSlots || id.value >= slots_.size()) {
            return;
        }
        const InstanceData now = packed(instance);
        InstanceData& was = slots_[id.value];
        // The same bytes are what the graphics card would be given again.
        // NOLINTNEXTLINE(bugprone-suspicious-memory-comparison)
        if (std::memcmp(&now, &was, sizeof(now)) == 0) {
            return;
        }
        hold(was, -1);
        was = now;
        hold(was, 1);
        changed(id.value);
    }

    void take_out(InstanceId id) {
        if (id.value < kOwnSlots || id.value >= slots_.size()) {
            return;
        }
        hold(slots_[id.value], -1);
        slots_[id.value] = {};
        changed(id.value);
        free_slots_.push(id.value);
    }

    // An instance as the graphics card keeps it.
    [[nodiscard]] InstanceData packed(const Instance& instance) const {
        const auto metres = [](std::int64_t value) {
            return static_cast<std::int32_t>(
                std::clamp<std::int64_t>(value, std::numeric_limits<std::int32_t>::min(),
                                         std::numeric_limits<std::int32_t>::max()));
        };
        const bool drawn = instance.mesh.value < meshes_.size() &&
                           static_cast<std::size_t>(instance.group) < kGroups;
        return {
            .model = instance.transform,
            .before = instance.before.value_or(instance.transform),
            .at =
                {
                    metres(instance.at[0]),
                    metres(instance.at[1]),
                    metres(instance.at[2]),
                    instance.ring && *instance.ring < kMostRings
                        ? static_cast<std::int32_t>(*instance.ring)
                        : -1,
                },
            .color = {instance.color.r, instance.color.g, instance.color.b, instance.shown},
            .what =
                {
                    instance.mesh.value,
                    static_cast<std::uint32_t>(instance.group),
                    drawn ? instance.views : 0U,
                    0U,
                },
        };
    }

    // Counts, or stops counting, an instance among those each of its views'
    // bits has of its group.
    void hold(const InstanceData& instance, int by) {
        const std::uint32_t group = instance.what[1];
        if (group >= kGroups) {
            return;
        }
        for (std::size_t bit = 0; bit < held_.size(); ++bit) {
            if ((instance.what[2] & (1U << bit)) != 0) {
                held_.at(bit).at(group) += static_cast<std::uint32_t>(by);
            }
        }
    }

    // The slot is to be copied to each frame's copy before that is next
    // drawn from.
    void changed(std::uint32_t slot) {
        for (std::size_t frame = 0; frame < kFramesInFlight; ++frame) {
            const auto bit = static_cast<std::uint8_t>(1U << frame);
            if ((changed_for_[slot] & bit) == 0) {
                changed_for_[slot] |= bit;
                changed_.at(frame).push_back(slot);
            }
        }
    }

    void put_field_texels(std::uint32_t page, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                          std::uint32_t height, std::span<const std::uint8_t> texels) {
        if (page >= kFieldPages || x + width > kFieldPageTexels || y + height > kFieldPageTexels ||
            texels.size() < static_cast<std::size_t>(width) * height || width == 0 || height == 0) {
            return;
        }
        if (pages_.at(page).image == VK_NULL_HANDLE && !make_page(page)) {
            return;
        }
        texels_waiting_.push_back({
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
        waited_ = {};
        if (picture.panes.empty() || picture.panes.size() > kMostPanes) {
            return fail("a picture has from one pane to " + std::to_string(kMostPanes));
        }
        if (options_.window) {
            const Fit fit = fit_window(*options_.window);
            if (fit != Fit::Ready) {
                return fit == Fit::Minimised; // nothing to draw on, or failed
            }
        }
        // A picture of positions is checked pixel by pixel, so it is shown
        // as it is drawn, at the picture's size.
        as_drawn_ = std::ranges::any_of(picture.panes,
                                        [](const Pane& pane) { return pane.scene.positions; });
        if (!lay_out(picture.panes, as_drawn_ ? 1.0F : picture.render_scale) || !put_meshes()) {
            return false;
        }
        // RCAS is told how many stops short of its most, as AMD's FSR 3 tells
        // it; a picture shown as drawn is not sharpened at all.
        const float stops = 2.0F - (2.0F * std::clamp(picture.sharpening, 0.0F, 1.0F));
        sharpening_ = as_drawn_ ? 0.0F : std::exp2(-stops);

        Frame& frame = frames_.at(frame_index_);
        const Clock::time_point before_fence = Clock::now();
        {
            ZoneScopedN("waiting for the GPU");
            vkWaitForFences(device_.device, 1, &frame.drawn, VK_TRUE, UINT64_MAX);
        }
        waited_.gpu += since(before_fence);
        plot_tallies(frame);

        std::uint32_t screen_image = 0;
        if (options_.window) {
            const Clock::time_point before_image = Clock::now();
            ZoneScopedN("waiting for the screen");
            const VkResult acquired =
                vkAcquireNextImageKHR(device_.device, swapchain_.swapchain, UINT64_MAX,
                                      frame.acquired, VK_NULL_HANDLE, &screen_image);
            waited_.screen += since(before_image);
            if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
                swapchain_stale_ = true;
                return true; // the next frame makes a new swapchain
            }
            if (acquired != VK_SUCCESS && acquired != VK_SUBOPTIMAL_KHR) {
                return fail("vkAcquireNextImageKHR", acquired);
            }
        }

        vkResetFences(device_.device, 1, &frame.drawn);
        vkResetCommandPool(device_.device, frame.pool, 0);
        VkCommandBufferBeginInfo begin{};
        begin.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
        begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        vkBeginCommandBuffer(frame.commands, &begin);
        TracyVkCollect(gpu_zones_, frame.commands);
        if (!put_waiting_texels(frame)) {
            return false;
        }

        // What each view draws, listed by the graphics card from the
        // instances kept.
        bring_up_to_date(frame);
        lay_out_lists(frame, picture);
        record_cull(frame);

        // The panes one after another, each into its own images.
        for (std::size_t pane = 0; pane < picture.panes.size(); ++pane) {
            record_pane(frame, pane, picture.panes.at(pane).scene);
        }
        vmaFlushAllocation(allocator_, frame.instances.allocation, 0, VK_WHOLE_SIZE);
        {
            TracyVkZone(gpu_zones_, frame.commands, "overlay");
            record_overlay(frame, picture.overlay);
        }
        // That and the interface ready to be put together, for the screen
        // or by read_pixels.
        change_layout(frame.commands, interface_.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        if (options_.window) {
            VkImage image = images_.at(screen_image);
            change_layout(frame.commands, image, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            TracyVkZone(gpu_zones_, frame.commands, "to the screen");
            record_present(frame.commands, views_.at(screen_image), screen_pipeline_,
                           hdr10_ ? Encoding::Hdr10 : Encoding::Srgb);
            change_layout(frame.commands, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_PRESENT_SRC_KHR);
        }
        vkEndCommandBuffer(frame.commands);

        ZoneScopedN("submitting");
        if (!submit(frame, screen_image)) {
            return false;
        }
        frame_index_ = (frame_index_ + 1) % frames_.size();
        drawn_ = true;
        return true;
    }

    // Records the drawing of one pane's scene into the pane's own images,
    // and bringing it up to the pane's size.
    void record_pane(Frame& frame, std::size_t number, const Scene& scene) {
        PaneState& pane = panes_.at(number);
        const std::size_t screen = (number * kViews) + kScreen;
        const std::size_t through_view = (number * kViews) + kThrough;
        // What is seen through doorways first, since the screen's view reads
        // its picture. The views share the frame's jitter, so that the
        // doorways' picture lines up with the screen's.
        pane.fsr3.choose_jitter(pane.world, extent_of(pane), !as_drawn_);
        const bool seen = scene.through.has_value();
        if (seen) {
            const Through& through = *scene.through;
            const Before before =
                follow(followed_.at(through_view), view_projection(pane, through.camera),
                       through.camera.position, through.origin, scene.jumped);
            const ViewCalls through_calls = write_frame_data(
                frame, scene, through.camera, before, through.view, through.origin, through_view);
            TracyVkZone(gpu_zones_, frame.commands, "seen through doorways");
            record_scene(frame, scene, through.view, through_calls, through_view, false);
        } else {
            // Nothing is followed onto the next picture seen through a
            // doorway, which may be through another.
            followed_.at(through_view).any = false;
        }
        const Camera& camera = scene.camera;
        const Mat4 sees = view_projection(pane, camera);
        const Before before =
            follow(followed_.at(screen), sees, camera.position, scene.origin, scene.jumped);
        const ViewCalls calls =
            write_frame_data(frame, scene, camera, before, scene.view, scene.origin, screen);
        {
            TracyVkZone(gpu_zones_, frame.commands, "world");
            record_scene(frame, scene, scene.view, calls, screen, seen);
        }
        // The world brought up to the pane's size, from its light, how
        // that moved, and its depth.
        for (const Target* target : {&pane.screen.color, &pane.screen.moved}) {
            change_layout(frame.commands, target->image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
        }
        change_layout(frame.commands, pane.screen.depth.image,
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_READ_ONLY_OPTIMAL, kDepthAspects);
        if (as_drawn_) {
            pane.fsr3.forget();
        } else {
            TracyVkZone(gpu_zones_, frame.commands, "FSR 3");
            pane.fsr3.record(frame.commands,
                             {
                                 .view_projection = sees,
                                 .view_projection_before = before.view_projection,
                                 .eye = camera.position,
                                 .eye_before = before.eye,
                                 .near = camera.near,
                                 .far = camera.far,
                                 .fov_y_radians = camera.fov_y_radians,
                             },
                             before.jumped);
        }
    }

    Image read_pixels() {
        Image image;
        if (!drawn_) {
            return image;
        }
        vkQueueWaitIdle(queue_);
        VkPipeline pipeline = present_pipeline(kPictureFormat);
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

        // draw() leaves the world's picture and the interface's ready to be
        // put together.
        run_once([&](VkCommandBuffer commands) {
            change_layout(commands, picture.image, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
            record_present(commands, picture.view, pipeline, Encoding::Srgb);
            change_layout(commands, picture.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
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

    [[nodiscard]] Extent picture_size() const {
        return extent_;
    }

    [[nodiscard]] const std::string& error() const {
        return error_;
    }
    [[nodiscard]] const std::string& device_name() const {
        return device_name_;
    }
    [[nodiscard]] std::uint64_t validation_messages() const {
        return validation_messages_;
    }
    [[nodiscard]] Waited waited() const {
        return waited_;
    }

private:
    using Clock = std::chrono::steady_clock;

    // Nanoseconds from `before` until now.
    static std::uint64_t since(Clock::time_point before) {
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

    bool create_instance() {
        if (const VkResult loaded = volkInitialize(); loaded != VK_SUCCESS) {
            return fail("no Vulkan library was found on this machine");
        }
        vkb::InstanceBuilder builder(vkGetInstanceProcAddr);
        builder.set_app_name("ersatsz").require_api_version(1, 3, 0);
        if (options_.validation) {
            builder.enable_validation_layers()
                .set_debug_callback(on_validation_message)
                .set_debug_callback_user_data_pointer(&validation_messages_)
                .set_debug_messenger_severity(VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
                                              VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
                // Not the general messages: those include the Vulkan loader's
                // remarks about drivers installed on the machine but unusable.
                .set_debug_messenger_type(VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                                          VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT);
        }
        if (options_.window) {
            for (const std::string& extension : options_.window->instance_extensions) {
                builder.enable_extension(extension);
            }
            // Without it a surface offers sRGB alone, and never HDR10.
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
                return fail("the window gave no surface to draw on");
            }
        }
        return true;
    }

    bool create_device() {
        // Dynamic rendering and the newer synchronisation calls are how this
        // file draws. The Vulkan 1.2 features are what drawing many textures
        // through one binding needs; asking now means a device that lacks
        // them is turned away at the start, not when textures arrive.
        VkPhysicalDeviceVulkan13Features features13{};
        features13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        features13.dynamicRendering = VK_TRUE;
        features13.synchronization2 = VK_TRUE;
        // The shader reads which instance it is drawing.
        VkPhysicalDeviceVulkan11Features features11{};
        features11.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES;
        features11.shaderDrawParameters = VK_TRUE;
        VkPhysicalDeviceVulkan12Features features12{};
        features12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
        features12.descriptorIndexing = VK_TRUE;
        features12.runtimeDescriptorArray = VK_TRUE;
        features12.descriptorBindingPartiallyBound = VK_TRUE;
        features12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;

        // Counting the solid things a cut goes through has to count the far
        // sides of things that reach past the furthest the camera sees.
        VkPhysicalDeviceFeatures features{};
        features.depthClamp = VK_TRUE;
        // Triangles drawn as their edges alone, to show how things are made.
        features.fillModeNonSolid = VK_TRUE;
        // The world drawn from lists that the graphics card makes of what it
        // keeps, each list by one call, however many it holds.
        features.multiDrawIndirect = VK_TRUE;
        features12.drawIndirectCount = VK_TRUE;
        // FSR 3 writes images of one and two channels from its shaders.
        features.shaderStorageImageExtendedFormats = VK_TRUE;
        // The world's light and its motion are written apart, by draws that
        // write one and not the other.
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
            return fail("no graphics device here supports what the renderer needs: " +
                        chosen.error().message());
        }
        device_name_ = chosen->name;
        // For telling the screen how bright an HDR picture is; HDR goes
        // without it.
        hdr_metadata_ = surface_ != VK_NULL_HANDLE &&
                        chosen->enable_extension_if_present(VK_EXT_HDR_METADATA_EXTENSION_NAME);

#ifdef TRACY_ENABLE
        // So that the GPU's times are put on the CPU's clock exactly.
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
            return fail("this graphics device cannot keep depth and counts in one image, and "
                        "read the depth");
        }
        const auto* const world_format = std::ranges::find_if(
            kWorldFormats, [this](VkFormat format) { return can_draw_world_in(format); });
        if (world_format == kWorldFormats.end()) {
            return fail("this graphics device cannot draw the world in a format that keeps light");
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

    // Whether the world can be drawn in `format`: drawn into and blended,
    // and read by shaders between texels.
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
        // One set for the whole frame: what is the same for every instance,
        // then every instance's own data.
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
            // And what is seen through doorways, and how that moved.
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
            // And the lists of draws, which say which instance each draws.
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

        // What holds for every instance of a draw.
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

        // The size is set when drawing, so a resized window needs no new pipeline.
        VkPipelineViewportStateCreateInfo viewport{};
        viewport.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
        viewport.viewportCount = 1;
        viewport.scissorCount = 1;
        // Which faces are drawn, how depth is used and what is done with the
        // counts changes from draw to draw.
        const std::array dynamic = {
            VK_DYNAMIC_STATE_VIEWPORT,
            VK_DYNAMIC_STATE_SCISSOR,
            VK_DYNAMIC_STATE_CULL_MODE,
            VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
            VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
            VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
            VK_DYNAMIC_STATE_STENCIL_OP,
            VK_DYNAMIC_STATE_STENCIL_REFERENCE,
            VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK,
            VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
        };
        VkPipelineDynamicStateCreateInfo dynamic_state{};
        dynamic_state.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
        dynamic_state.dynamicStateCount = static_cast<std::uint32_t>(dynamic.size());
        dynamic_state.pDynamicStates = dynamic.data();

        // Meshes wind counter-clockwise seen from outside. The projection
        // turns y over to match Vulkan's screen, which keeps that true here.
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
        depth.front.compareMask = 0xFFU;
        depth.front.writeMask = 0xFFU;
        depth.back = depth.front;

        // The light, and how far it moved.
        std::array<VkPipelineColorBlendAttachmentState, 2> blend_attachments{};
        VkPipelineColorBlendStateCreateInfo blend{};
        blend.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
        blend.attachmentCount = static_cast<std::uint32_t>(blend_attachments.size());
        blend.pAttachments = blend_attachments.data();

        const std::array formats = {world_format_, kMovedFormat};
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
        rendering.stencilAttachmentFormat = kDepthFormat;

        // The pipelines differ in which shaders they run and in what they
        // write.
        struct Kind {
            VkPipeline* pipeline;
            // Which shaders it runs: those for a view as it is, those for
            // the world in a view that is cut into, or those for a doorway.
            const char* vertex;
            const char* fragment;
            bool writes_colour;
            // Whether it draws what is nearer or further than the camera
            // sees as if it were at the nearest or the furthest it does see.
            bool clamps;
        };
        const std::array kinds = {
            Kind{
                .pipeline = &pipeline_,
                .vertex = "vertex_main",
                .fragment = "fragment_main",
                .writes_colour = true,
                .clamps = false,
            },
            Kind{
                .pipeline = &cut_pipeline_,
                .vertex = "vertex_main",
                .fragment = "fragment_cut",
                .writes_colour = true,
                .clamps = false,
            },
            Kind{
                .pipeline = &count_pipeline_,
                .vertex = "vertex_main",
                .fragment = "fragment_cut",
                .writes_colour = false,
                .clamps = true,
            },
            Kind{
                .pipeline = &mark_pipeline_,
                .vertex = "vertex_main",
                .fragment = "fragment_cut",
                .writes_colour = true,
                .clamps = true,
            },
            Kind{
                .pipeline = &window_pipeline_,
                .vertex = "vertex_main",
                .fragment = "fragment_window",
                .writes_colour = true,
                .clamps = false,
            },
        };
        VkResult result = VK_SUCCESS;
        for (const Kind& kind : kinds) {
            const std::array stages = {
                stage(VK_SHADER_STAGE_VERTEX_BIT, kind.vertex),
                stage(VK_SHADER_STAGE_FRAGMENT_BIT, kind.fragment),
            };
            pipeline_info.stageCount = static_cast<std::uint32_t>(stages.size());
            pipeline_info.pStages = stages.data();
            raster.depthClampEnable = kind.clamps ? VK_TRUE : VK_FALSE;
            blend_attachments[0].colorWriteMask = kind.writes_colour ? 0xFU : 0;
            blend_attachments[1].colorWriteMask = kind.writes_colour ? 0x3U : 0;
            result = vkCreateGraphicsPipelines(device_.device, VK_NULL_HANDLE, 1, &pipeline_info,
                                               nullptr, kind.pipeline);
            if (result != VK_SUCCESS) {
                break;
            }
        }
        if (result == VK_SUCCESS) {
            // The same as the first, drawing each triangle as its edges, a
            // little nearer than it is, so that an edge shows over the
            // triangle it is the edge of.
            const std::array stages = {
                stage(VK_SHADER_STAGE_VERTEX_BIT, "vertex_main"),
                stage(VK_SHADER_STAGE_FRAGMENT_BIT, "fragment_main"),
            };
            pipeline_info.stageCount = static_cast<std::uint32_t>(stages.size());
            pipeline_info.pStages = stages.data();
            raster.polygonMode = VK_POLYGON_MODE_LINE;
            raster.depthClampEnable = VK_FALSE;
            raster.depthBiasEnable = VK_TRUE;
            raster.depthBiasConstantFactor = 2.0F;
            raster.depthBiasSlopeFactor = 2.0F;
            // Over what has been drawn of them, whose motion stands.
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

    // The pipeline that draws over the picture: see overlay.slang.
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
                vkCreateSampler(device_.device, &sampler_info, nullptr, &between_texels_);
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
                .pImmutableSamplers = &between_texels_,
            },
            VkDescriptorSetLayoutBinding{
                .binding = 2,
                .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE,
                .descriptorCount = kFieldPages,
                .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT,
                .pImmutableSamplers = nullptr,
            },
        };
        // A page that has not been made yet is never read, and is not bound.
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
        // The corners come from the quads, not from vertex buffers.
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
        // Each quad over what is under it, by how much it covers; in linear
        // light, since the image keeps its colours gamma-encoded. Over
        // nothing to begin with, so what is left is the colours multiplied
        // by how much they cover, and how much that is altogether.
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

    // What puts a frame together for the screen: see present.slang. Its
    // set reads the world's picture as FSR 3 leaves it, and the interface's,
    // which change with the window's size; its pipelines are made as each format written to
    // is first needed.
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
        const std::array layouts = {present_set_layout_, present_set_layout_};
        allocate.descriptorSetCount = static_cast<std::uint32_t>(layouts.size());
        allocate.pSetLayouts = layouts.data();
        for (PaneState& pane : panes_) {
            if (const VkResult result =
                    vkAllocateDescriptorSets(device_.device, &allocate, pane.present_sets.data());
                result != VK_SUCCESS) {
                return fail("vkAllocateDescriptorSets", result);
            }
        }
        return true;
    }

    // The pipeline that puts a frame together into an image of `format`,
    // made the first time it is asked for; null if it cannot be made.
    VkPipeline present_pipeline(VkFormat format) {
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

    // Has the sets that put a frame together read the pictures just made:
    // the one the world was brought up to, or the one it was drawn into,
    // and the interface.
    void bind_present(const PaneState& pane) {
        const std::array images = {
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = pane.fsr3.output(),
                .imageLayout = VK_IMAGE_LAYOUT_GENERAL,
            },
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = pane.screen.color.view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            },
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = interface_.view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            },
        };
        std::array<VkWriteDescriptorSet, 4> writes{};
        for (std::uint32_t i = 0; i < writes.size(); ++i) {
            const std::uint32_t set = i / 2;
            const std::uint32_t binding = i % 2;
            writes.at(i).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes.at(i).dstSet = pane.present_sets.at(set);
            writes.at(i).dstBinding = binding;
            writes.at(i).descriptorCount = 1;
            writes.at(i).descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
            writes.at(i).pImageInfo = &images.at(binding == 0 ? set : 2);
        }
        vkUpdateDescriptorSets(device_.device, static_cast<std::uint32_t>(writes.size()),
                               writes.data(), 0, nullptr);
    }

    // Records putting the frame together into `target`, which is ready to
    // be drawn into, with `pipeline`, made for its format.
    void record_present(VkCommandBuffer commands, VkImageView target, VkPipeline pipeline,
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
        // ST 2084 runs to 10000 nits. Without HDR, white is white and the
        // world is shown no brighter.
        const bool hdr10 = encoding == Encoding::Hdr10;
        // Each pane's world in its own part of the picture, with the
        // interface over it there.
        for (std::size_t number = 0; number < pane_count_; ++number) {
            const PaneState& pane = panes_.at(number);
            vkCmdSetScissor(commands, 0, 1, &pane.rect);
            vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, present_layout_, 0,
                                    1, &pane.present_sets.at(as_drawn_ ? 1 : 0), 0, nullptr);
            const OutputData output{
                .mode = static_cast<std::uint32_t>(encoding),
                .white = hdr10 ? paper_white() / 10000.0F : 0.0F,
                .headroom = hdr10 ? headroom() : 1.0F,
                .sharpness = sharpening_,
                .corner = {pane.rect.offset.x, pane.rect.offset.y},
            };
            vkCmdPushConstants(commands, present_layout_, VK_SHADER_STAGE_FRAGMENT_BIT, 0,
                               sizeof(output), &output);
            vkCmdDraw(commands, 3, 1, 0, 0);
        }
        vkCmdEndRendering(commands);
    }

    // The profiler's view of the GPU, in a build that has it: each part of
    // a frame timed by the GPU itself. Tracy begins it with commands of its
    // own, in a pool of its own that lets it begin them twice.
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

    // cull.slang's three passes, and what they are given: the frame's
    // copy of the instances, the meshes' table, the frame's lists of draws
    // and its counts, and what they are made by.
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
                .buffer = frame.work.buffer,
                .offset = 0,
                .range = VK_WHOLE_SIZE,
            },
        };
        std::array<VkWriteDescriptorSet, infos.size()> writes{};
        for (std::size_t i = 0; i < infos.size(); ++i) {
            writes.at(i).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes.at(i).dstSet = frame.cull_set;
            writes.at(i).dstBinding = static_cast<std::uint32_t>(i);
            writes.at(i).descriptorCount = 1;
            writes.at(i).descriptorType =
                i == 0 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
            writes.at(i).pBufferInfo = &infos.at(i);
        }
        vkUpdateDescriptorSets(device_.device, static_cast<std::uint32_t>(writes.size()),
                               writes.data(), 0, nullptr);
        return true;
    }

    // Makes the meshes' table hold at least `meshes`, with what it held kept,
    // and has every frame's cull read it. Nothing may be drawing.
    bool make_mesh_table(std::size_t meshes) {
        if (mesh_table_.buffer != VK_NULL_HANDLE && meshes <= mesh_table_room_) {
            return true;
        }
        const std::size_t room = std::max<std::size_t>(meshes + (meshes / 2), 1024);
        Buffer made = create_buffer(room * sizeof(MeshRecord), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT,
                                    VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (made.buffer == VK_NULL_HANDLE) {
            return false;
        }
        if (made.mapped == nullptr) {
            destroy_buffer(made);
            return fail("the meshes' table could not be mapped");
        }
        std::memset(made.mapped, 0, room * sizeof(MeshRecord));
        if (mesh_table_.buffer != VK_NULL_HANDLE) {
            std::memcpy(made.mapped, mesh_table_.mapped, mesh_table_room_ * sizeof(MeshRecord));
        }
        vmaFlushAllocation(allocator_, made.allocation, 0, VK_WHOLE_SIZE);
        destroy_buffer(mesh_table_);
        mesh_table_ = made;
        mesh_table_room_ = room;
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

        // Each frame has a set for each view, and one for the overlay; and
        // two sets, which every frame shares, put the pictures together.
        // FSR 3 has sets of its own.
        constexpr auto kSets = static_cast<std::uint32_t>(kFramesInFlight * kAllViews);
        constexpr auto kOverlaySets = static_cast<std::uint32_t>(kFramesInFlight);
        constexpr auto kPresentSets = static_cast<std::uint32_t>(2 * kMostPanes);
        constexpr std::uint32_t kPresentImages = kPresentSets * 2;
        // And a set for cull.slang.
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

        // The meshes' table, which cull.slang reads, with room to begin
        // with; put_meshes makes it bigger when it has to be.
        if (!make_mesh_table(1024)) {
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

        // Signalled to begin with, so the first frame does not wait for one before it.
        VkFenceCreateInfo fence_info{};
        fence_info.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
        fence_info.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        vkCreateFence(device_.device, &fence_info, nullptr, &frame.drawn);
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
            return fail("the instances could not be mapped");
        }
        // Every slot is in no view until something is put in it.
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
        frame.work = create_buffer(
            sizeof(std::uint32_t) * kLists * (2 + (kMaxInstances / kCullWide)), work_usage, 0);
        frame.cull_params = create_buffer(sizeof(CullParams), VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (frame.draws.buffer == VK_NULL_HANDLE || frame.work.buffer == VK_NULL_HANDLE ||
            frame.cull_params.buffer == VK_NULL_HANDLE) {
            return false;
        }
        if constexpr (kProfiled) {
            frame.tallies =
                create_buffer(sizeof(std::uint32_t) * 2 * kLists, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                              VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT);
            if (frame.tallies.buffer == VK_NULL_HANDLE) {
                return false;
            }
        }
        if (!create_cull_set(frame)) {
            return false;
        }
        for (std::size_t view = 0; view < kAllViews; ++view) {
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

    // Makes a page of fields, and has every frame's overlay set read it. No
    // frame may be drawing while the sets change.
    bool make_page(std::uint32_t page) {
        vkDeviceWaitIdle(device_.device);
        Target& made = pages_.at(page);
        if (!create_image(made, kFieldFormat,
                          {.width = kFieldPageTexels, .height = kFieldPageTexels},
                          VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT)) {
            destroy_target(made);
            return false;
        }
        page_ready_.at(page) = false;
        const VkDescriptorImageInfo image_info{
            .sampler = VK_NULL_HANDLE,
            .imageView = made.view,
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

    // Records the putting of the texels that are waiting into their pages,
    // through the frame's staging buffer, made bigger first if it has to be:
    // the frame has finished with it by now. A page put into for the first
    // time is cleared to nothing first.
    bool put_waiting_texels(Frame& frame) {
        if (texels_waiting_.empty()) {
            return true;
        }
        VkDeviceSize needed = 0;
        for (const Texels& waiting : texels_waiting_) {
            needed += waiting.texels.size();
        }
        if (needed > frame.staging_room) {
            destroy_buffer(frame.staging);
            frame.staging = create_buffer(needed, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                                          VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
            if (frame.staging.buffer == VK_NULL_HANDLE || frame.staging.mapped == nullptr) {
                frame.staging_room = 0;
                return fail("the buffer for glyphs' fields could not be made");
            }
            frame.staging_room = needed;
        }
        VkCommandBuffer commands = frame.commands;
        std::array<bool, kFieldPages> touched{};
        for (const Texels& waiting : texels_waiting_) {
            touched.at(waiting.page) = true;
        }
        for (std::uint32_t page = 0; page < kFieldPages; ++page) {
            if (!touched.at(page)) {
                continue;
            }
            VkImage image = pages_.at(page).image;
            if (page_ready_.at(page)) {
                change_layout(commands, image, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            } else {
                change_layout(commands, image, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
                const VkClearColorValue nothing{};
                const VkImageSubresourceRange all = whole(VK_IMAGE_ASPECT_COLOR_BIT);
                vkCmdClearColorImage(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                     &nothing, 1, &all);
                change_layout(commands, image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
            }
        }
        VkDeviceSize offset = 0;
        for (const Texels& waiting : texels_waiting_) {
            std::memcpy(static_cast<std::byte*>(frame.staging.mapped) + offset,
                        waiting.texels.data(), waiting.texels.size());
            VkBufferImageCopy region{};
            region.bufferOffset = offset;
            region.imageSubresource = kWholeColor;
            region.imageOffset = {
                .x = static_cast<std::int32_t>(waiting.x),
                .y = static_cast<std::int32_t>(waiting.y),
                .z = 0,
            };
            region.imageExtent = {.width = waiting.width, .height = waiting.height, .depth = 1};
            vkCmdCopyBufferToImage(commands, frame.staging.buffer, pages_.at(waiting.page).image,
                                   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            offset += waiting.texels.size();
        }
        vmaFlushAllocation(allocator_, frame.staging.allocation, 0, VK_WHOLE_SIZE);
        for (std::uint32_t page = 0; page < kFieldPages; ++page) {
            if (touched.at(page)) {
                change_layout(commands, pages_.at(page).image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
                page_ready_.at(page) = true;
            }
        }
        texels_waiting_.clear();
        return true;
    }

    // Records the drawing of the quads into the interface's picture, over
    // nothing, which leaves it as it was drawn into.
    void record_overlay(const Frame& frame, const std::vector<Quad>& overlay) {
        std::size_t count = overlay.size();
        if (count > kMaxQuads) {
            if (!said_too_many_quads_) {
                logging::warn(kLog, "{} quads over the picture; only {} are drawn", count,
                              kMaxQuads);
                said_too_many_quads_ = true;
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
        // Nothing, which covers nothing.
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
        // Last frame's interface is not needed.
        change_layout(commands, interface_.image, VK_IMAGE_LAYOUT_UNDEFINED,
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

    // A buffer the CPU can reach through `mapped`.
    Buffer create_buffer(VkDeviceSize size, VkBufferUsageFlags usage,
                         VmaAllocationCreateFlags access) {
        VkBufferCreateInfo buffer_info{};
        buffer_info.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        buffer_info.size = size;
        buffer_info.usage = usage;
        VmaAllocationCreateInfo allocation_info{};
        // Mapped if the CPU is to reach it at all; otherwise only the
        // graphics card does.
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
        view_info.subresourceRange = whole(aspect);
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
            // Whatever is laid out next makes it again.
            pane.rect = {};
            pane.world = {};
        }
    }

    void destroy_world_targets(PaneState& pane) {
        for (Targets* targets : {&pane.screen, &pane.through}) {
            if (targets->depth_alone != VK_NULL_HANDLE) {
                vkDestroyImageView(device_.device, targets->depth_alone, nullptr);
            }
            targets->depth_alone = VK_NULL_HANDLE;
            destroy_target(targets->depth);
            destroy_target(targets->moved);
            destroy_target(targets->color);
        }
    }

    // Makes the images a view is drawn into. Its picture, and how far what
    // it shows moved, are read by a shader: by the other view's, for what is
    // seen through doorways, or by FSR 3, which reads its depth as well.
    bool create_targets(Targets& targets, Extent size) {
        if (!create_image(targets.color, world_format_, size,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT) ||
            !create_image(targets.moved, kMovedFormat, size,
                          VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          VK_IMAGE_ASPECT_COLOR_BIT) ||
            !create_image(targets.depth, kDepthFormat, size,
                          VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                          kDepthAspects)) {
            return false;
        }
        VkImageViewCreateInfo view_info{};
        view_info.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
        view_info.image = targets.depth.image;
        view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
        view_info.format = kDepthFormat;
        view_info.subresourceRange = whole(VK_IMAGE_ASPECT_DEPTH_BIT);
        if (const VkResult result =
                vkCreateImageView(device_.device, &view_info, nullptr, &targets.depth_alone);
            result != VK_SUCCESS) {
            return fail("vkCreateImageView", result);
        }
        return true;
    }

    // Has every frame's sets for a pane read what is seen through its
    // doorways, and how it moved, from the images just made for them, which
    // are left ready to be read: they hold nothing until a view seen
    // through a doorway is drawn.
    void bind_through(std::size_t number) {
        const Targets& through_ = panes_.at(number).through;
        run_once([&through_](VkCommandBuffer commands) {
            for (const Target* target : {&through_.color, &through_.moved}) {
                change_layout(commands, target->image, VK_IMAGE_LAYOUT_UNDEFINED,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        });
        const std::array images = {
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = through_.color.view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            },
            VkDescriptorImageInfo{
                .sampler = VK_NULL_HANDLE,
                .imageView = through_.moved.view,
                .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
            },
        };
        for (const Frame& frame : frames_) {
            for (std::size_t view = 0; view < kViews; ++view) {
                VkDescriptorSet set = frame.sets.at((number * kViews) + view);
                std::array<VkWriteDescriptorSet, 2> writes{};
                for (std::uint32_t i = 0; i < writes.size(); ++i) {
                    writes.at(i).sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
                    writes.at(i).dstSet = set;
                    writes.at(i).dstBinding = 2 + i;
                    writes.at(i).descriptorCount = 1;
                    writes.at(i).descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE;
                    writes.at(i).pImageInfo = &images.at(i);
                }
                vkUpdateDescriptorSets(device_.device, static_cast<std::uint32_t>(writes.size()),
                                       writes.data(), 0, nullptr);
            }
        }
    }

    // Makes everything whose size is the window's: the swapchain, if there is
    // a window, and the images we draw into, the world's at its own size.
    bool resize(Extent size) {
        vkDeviceWaitIdle(device_.device);
        destroy_targets();
        window_size_ = size;
        extent_ = size;
        drawn_ = false;

        if (options_.window) {
            // HDR10 if it is wanted and the screen takes it; otherwise sRGB,
            // which the image encodes as the frame is written into it.
            const std::optional<VkSurfaceFormatKHR> hdr10 =
                hdr_.on ? offered(kHdr10Formats, VK_COLOR_SPACE_HDR10_ST2084_EXT) : std::nullopt;
            const std::optional<VkSurfaceFormatKHR> srgb =
                offered(kSrgbFormats, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR);
            if (!hdr10 && !srgb) {
                return fail("the screen takes no gamma-encoded colours");
            }
            const VkSurfaceFormatKHR format = hdr10.value_or(srgb.value_or(VkSurfaceFormatKHR{}));
            auto swapchain = vkb::SwapchainBuilder(device_)
                                 .set_old_swapchain(swapchain_)
                                 .set_desired_format(format)
                                 .set_desired_extent(size.width, size.height)
                                 .set_desired_present_mode(VK_PRESENT_MODE_FIFO_KHR)
                                 .build();
            if (!swapchain) {
                return fail("could not make a swapchain: " + swapchain.error().message());
            }
            swapchain_.destroy_image_views(views_);
            views_.clear();
            vkb::destroy_swapchain(swapchain_);
            swapchain_ = swapchain.value();
            if (swapchain_.image_format != format.format ||
                swapchain_.color_space != format.colorSpace) {
                return fail("the swapchain did not take the format asked for (" +
                            std::to_string(swapchain_.image_format) + ")");
            }
            swapchain_stale_ = false;
            images_ = swapchain_.get_images().value();
            auto views = swapchain_.get_image_views();
            if (!views) {
                return fail("could not view the swapchain's images: " + views.error().message());
            }
            views_ = views.value();
            screen_pipeline_ = present_pipeline(format.format);
            if (screen_pipeline_ == VK_NULL_HANDLE) {
                return false;
            }
            hdr10_ = hdr10.has_value();
            say_hdr();
            tell_brightness();
            // The screen decides its own size; it can differ from what was asked.
            extent_ = {.width = swapchain_.extent.width, .height = swapchain_.extent.height};

            VkSemaphoreCreateInfo semaphore_info{};
            semaphore_info.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
            while (presentable_.size() < images_.size()) {
                VkSemaphore semaphore = VK_NULL_HANDLE;
                vkCreateSemaphore(device_.device, &semaphore_info, nullptr, &semaphore);
                presentable_.push_back(semaphore);
            }
        }

        // The panes' images are made as a picture is laid out.
        return create_image(interface_, kInterfaceFormat, extent_,
                            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT,
                            VK_IMAGE_ASPECT_COLOR_BIT);
    }

    [[nodiscard]] static Extent extent_of(const PaneState& pane) {
        return {.width = pane.rect.extent.width, .height = pane.rect.extent.height};
    }

    // The size a pane's world is drawn at: the pane's, times the render
    // scale each way, and at least a pixel.
    [[nodiscard]] Extent world_size(Extent pane) const {
        const auto scaled = [this](std::uint32_t pixels) {
            const float made = std::round(static_cast<float>(pixels) * render_scale_);
            return std::max(static_cast<std::uint32_t>(made), std::uint32_t{1});
        };
        return {.width = scaled(pane.width), .height = scaled(pane.height)};
    }

    // Where a pane is in the picture, in pixels: its edges on whole pixels,
    // the same for two panes that meet, and at least a pixel each way.
    [[nodiscard]] VkRect2D pixels_of(const Pane& pane) const {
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

    // Has the renderer's panes be those of a picture, with their worlds
    // drawn at `scale` of their size: makes again the images of any whose
    // size, or whose world's, is not what it was.
    bool lay_out(const std::vector<Pane>& panes, float scale) {
        render_scale_ = std::clamp(scale, kLeastRenderScale, 1.0F);
        bool idle = false;
        for (std::size_t number = 0; number < panes.size(); ++number) {
            PaneState& pane = panes_.at(number);
            const VkRect2D rect = pixels_of(panes.at(number));
            const Extent size{.width = rect.extent.width, .height = rect.extent.height};
            const Extent world = world_size(size);
            const bool resized =
                size.width != pane.rect.extent.width || size.height != pane.rect.extent.height;
            pane.rect.offset = rect.offset;
            if (!resized && world.width == pane.world.width && world.height == pane.world.height) {
                continue;
            }
            if (!idle) {
                vkDeviceWaitIdle(device_.device);
                idle = true;
            }
            if (!make_pane(number, size, world, resized)) {
                return false;
            }
        }
        if (panes.size() != pane_count_) {
            // A pane that was not in the last picture goes on from nothing.
            for (std::size_t view = pane_count_ * kViews; view < kAllViews; ++view) {
                followed_.at(view).any = false;
            }
            pane_count_ = panes.size();
        }
        return true;
    }

    // Makes the images a pane's world is drawn into and brought up in, at
    // the sizes given. Nothing may be drawing.
    bool make_pane(std::size_t number, Extent size, Extent world, bool resized) {
        PaneState& pane = panes_.at(number);
        drawn_ = false;
        if (!pane.started) {
            if (!pane.fsr3.start(device_.device, device_.physical_device, allocator_, error_)) {
                return false;
            }
            pane.started = true;
        }
        destroy_world_targets(pane);
        pane.rect.extent = {.width = size.width, .height = size.height};
        pane.world = world;
        if ((resized && !pane.fsr3.make_images(size, error_)) ||
            !create_targets(pane.screen, world) || !create_targets(pane.through, world)) {
            return false;
        }
        bind_through(number);
        pane.fsr3.read_from(pane.screen.color.view, pane.screen.depth_alone,
                            pane.screen.moved.view);
        bind_present(pane);
        return true;
    }

    // Whether a frame can be drawn for the window: it can; or the window is
    // minimised, which leaves nothing to draw on; or the screen could not
    // be made ready, and error() says why.
    enum class Fit : std::uint8_t { Ready, Minimised, Failed };

    // Makes the swapchain fit `window` as it is now: its size, and
    // whether HDR is on.
    Fit fit_window(const Window& window) {
        const Extent size = window.size_in_pixels();
        if (size.width == 0 || size.height == 0) {
            return Fit::Minimised;
        }
        if (window.hdr) {
            see_hdr(window.hdr());
        }
        const bool resized = size.width != window_size_.width || size.height != window_size_.height;
        if ((resized || swapchain_stale_) && !resize(size)) {
            return Fit::Failed;
        }
        return Fit::Ready;
    }

    // The first of `formats` that the window's surface offers in `space`.
    template <std::size_t Count>
    [[nodiscard]] std::optional<VkSurfaceFormatKHR>
    offered(const std::array<VkFormat, Count>& formats, VkColorSpaceKHR space) const {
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

    // Takes what the window says of HDR. Whether it is on decides the
    // swapchain's format, and so makes a new one when it changes; how
    // bright the desktop shows things only changes how a frame is encoded
    // and what the screen is told.
    void see_hdr(const Hdr& hdr) {
        if (hdr.on != hdr_.on) {
            swapchain_stale_ = true;
        }
        const bool brighter = hdr.white != hdr_.white || hdr.headroom != hdr_.headroom;
        hdr_ = hdr;
        if (brighter && !swapchain_stale_) {
            say_hdr();
            tell_brightness();
        }
    }

    // How bright white is shown with HDR, in nits: the desktop's own white.
    [[nodiscard]] float paper_white() const {
        return kReferenceWhite * (hdr_.white > 0.0F ? hdr_.white : 1.0F);
    }

    // How many times brighter than white the world can be shown with HDR.
    [[nodiscard]] float headroom() const {
        return std::max(hdr_.headroom, 1.0F);
    }

    // Says what the screen is sent, when that changes.
    void say_hdr() {
        std::string now = kSentSrgb;
        if (hdr10_) {
            std::array<char, 96> said{};
            std::snprintf(said.data(), said.size(), "HDR10, white at %.0f nits, up to %.0f",
                          static_cast<double>(paper_white()),
                          static_cast<double>(paper_white() * headroom()));
            now = said.data();
        } else if (hdr_.on) {
            now += ": HDR is on, but the screen's surface offers no HDR10";
        }
        if (now != said_hdr_) {
            logging::info(kLog, "sending {}", now);
        }
        said_hdr_ = now;
    }

    // Tells the screen how bright an HDR10 frame is: its brightest, and its
    // white as the most a whole frame averages, in BT.2020's primaries and
    // D65's white.
    void tell_brightness() const {
        if (!hdr10_ || !hdr_metadata_ || vkSetHdrMetadataEXT == nullptr) {
            return;
        }
        const float white = paper_white();
        const float brightest = white * headroom();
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

    // Runs a few commands and waits for them to be done.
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

    // Makes one of the mesh buffers big enough for `wanted` bytes, with a
    // quarter as much room again, if it is not: a new buffer, with what the
    // old one held, `held` bytes of it, copied across by the graphics card.
    // Nothing may be drawing from the buffer.
    bool make_room(Buffer& buffer, VkDeviceSize& room, VkDeviceSize held, VkDeviceSize wanted,
                   VkBufferUsageFlags usage) {
        if (buffer.buffer != VK_NULL_HANDLE && wanted <= room) {
            return true;
        }
        const VkDeviceSize bigger = std::max<VkDeviceSize>((wanted * 5) / 4, 65536);
        Buffer made = create_buffer(
            bigger, usage | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
            VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT);
        if (made.buffer == VK_NULL_HANDLE) {
            return false;
        }
        if (made.mapped == nullptr) {
            destroy_buffer(made);
            return fail("mesh buffers could not be mapped");
        }
        if (buffer.buffer != VK_NULL_HANDLE && held > 0) {
            run_once([&](VkCommandBuffer commands) {
                const VkBufferCopy all{.srcOffset = 0, .dstOffset = 0, .size = held};
                vkCmdCopyBuffer(commands, buffer.buffer, made.buffer, 1, &all);
            });
        }
        destroy_buffer(buffer);
        buffer = made;
        room = bigger;
        return true;
    }

    // Puts the meshes that are waiting into the vertex buffer and the index
    // buffer that hold every mesh, which are in memory the CPU writes
    // directly. Only what has changed is written; the buffers are made
    // again, bigger, only when they are full.
    bool put_meshes() {
        if (meshes_waiting_.empty()) {
            return true;
        }
        const work::Item timed(kMeshWork);
        // Nothing may be drawing from the buffers while they change.
        vkDeviceWaitIdle(device_.device);
        if (!make_room(vertices_, vertex_bytes_, vertex_bytes_held_,
                       vertices_used_ * sizeof(PackedVertex), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT) ||
            !make_room(indices_, index_bytes_, index_bytes_held_,
                       indices_used_ * sizeof(std::uint32_t), VK_BUFFER_USAGE_INDEX_BUFFER_BIT)) {
            return false;
        }
        if (!make_mesh_table(meshes_.size())) {
            return false;
        }
        auto* table = static_cast<MeshRecord*>(mesh_table_.mapped);
        for (const Waiting& waiting : meshes_waiting_) {
            const MeshRange& range = meshes_[waiting.id];
            table[waiting.id] = {
                .first_index = range.first_index,
                .index_count = range.index_count,
                .first_vertex = range.first_vertex,
                .unused = 0,
                .low = {range.low.x, range.low.y, range.low.z, 0.0F},
                .high = {range.high.x, range.high.y, range.high.z, 0.0F},
            };
            // A mesh that was replaced again since has another place by now;
            // and a mesh with nothing in it has nothing to put anywhere.
            const PackedMesh& mesh = waiting.mesh;
            if (mesh.corners.size() / sizeof(PackedVertex) > range.vertex_room ||
                mesh.indices.size() > range.index_room || mesh.corners.empty() ||
                mesh.indices.empty()) {
                continue;
            }
            const std::size_t vertex_from =
                static_cast<std::size_t>(range.first_vertex) * sizeof(PackedVertex);
            const std::size_t index_from =
                static_cast<std::size_t>(range.first_index) * sizeof(std::uint32_t);
            std::memcpy(static_cast<std::byte*>(vertices_.mapped) + vertex_from,
                        mesh.corners.data(), mesh.corners.size());
            std::memcpy(static_cast<std::byte*>(indices_.mapped) + index_from, mesh.indices.data(),
                        mesh.indices.size() * sizeof(std::uint32_t));
        }
        vmaFlushAllocation(allocator_, vertices_.allocation, 0, VK_WHOLE_SIZE);
        vmaFlushAllocation(allocator_, indices_.allocation, 0, VK_WHOLE_SIZE);
        vmaFlushAllocation(allocator_, mesh_table_.allocation, 0, VK_WHOLE_SIZE);
        vertex_bytes_held_ = vertices_used_ * sizeof(PackedVertex);
        index_bytes_held_ = indices_used_ * sizeof(std::uint32_t);
        meshes_waiting_.clear();
        meshes_waiting_.shrink_to_fit();
        return true;
    }

    // Brings the frame's copy of the instances up to date with what has
    // changed since it was last drawn from, which it no longer is.
    void bring_up_to_date(Frame& frame) {
        const std::size_t number = frame_index_;
        const auto bit = static_cast<std::uint8_t>(1U << number);
        auto* copy = static_cast<InstanceData*>(frame.instances.mapped);
        for (const std::uint32_t slot : changed_.at(number)) {
            copy[slot] = slots_[slot];
            changed_for_[slot] &= static_cast<std::uint8_t>(~bit);
        }
        changed_.at(number).clear();
    }

    // Where each list of the frame's views starts, and how many it has room
    // for: as many as there are instances of its group among those its view
    // draws.
    void lay_out_lists(Frame& frame, const Picture& picture) {
        CullParams params;
        params.sizes = {
            static_cast<std::uint32_t>(slots_.size()),
            static_cast<std::uint32_t>((slots_.size() + kCullWide - 1) / kCullWide),
            0,
            0,
        };
        std::array<std::optional<std::uint32_t>, kAllViews> bits{};
        for (std::size_t pane = 0; pane < picture.panes.size(); ++pane) {
            const Scene& scene = picture.panes.at(pane).scene;
            const std::size_t screen = (pane * kViews) + kScreen;
            bits.at(screen) = scene.view.seen;
            const PaneState& state = panes_.at(pane);
            Opening& window = windows_.at(pane);
            window = window_of(state, scene);
            params.views.at(screen) = culled_by(state, scene, scene.camera, scene.view,
                                                scene.origin, window_of(state, Scene{}));
            if (scene.through) {
                // The doorway's view as seen through the doorway: its camera
                // sees as the screen's does, carried through the portal, so
                // the doorway is in the same part of its picture.
                const Through& through = *scene.through;
                const std::size_t beyond = (pane * kViews) + kThrough;
                bits.at(beyond) = through.view.seen;
                params.views.at(beyond) =
                    culled_by(state, scene, through.camera, through.view, through.origin, window);
            }
        }
        std::uint32_t first = 0;
        for (std::size_t view = 0; view < kAllViews; ++view) {
            const std::uint32_t bit = bits.at(view).value_or(kNoSlot);
            const bool drawn = bit < held_.size();
            params.seen.at(view / 4).at(view % 4) = drawn ? 1U << (bit % 32U) : 0U;
            for (std::size_t group = 0; group < kGroups; ++group) {
                const std::size_t index = (view * kGroups) + group;
                std::uint32_t room = drawn ? held_.at(bit).at(group) : 0;
                if (first + room > kMaxDraws) {
                    if (!said_too_many_draws_) {
                        logging::warn(kLog, "more draws than there is room for: some are left out");
                        said_too_many_draws_ = true;
                    }
                    room = kMaxDraws - first;
                }
                lists_.at(index) = {
                    .index = static_cast<std::uint32_t>(index),
                    .first = first,
                    .room = room,
                };
                params.first.at(index / 4).at(index % 4) = first;
                params.room.at(index / 4).at(index % 4) = room;
                first += room;
            }
        }
        std::memcpy(frame.cull_params.mapped, &params, sizeof(params));
        vmaFlushAllocation(allocator_, frame.cull_params.allocation, 0, VK_WHOLE_SIZE);
    }

    // Where on the screen of `pane` the doorway that `scene` sees through
    // is, as the least and most of x and y in clip space as shares of w;
    // or nothing, if none is seen through, or some of it is nearer than the
    // camera sees.
    [[nodiscard]] static std::optional<std::array<float, 4>> doorway_covers(const PaneState& pane,
                                                                            const Scene& scene) {
        if (!scene.through || !scene.through->doorway) {
            return std::nullopt;
        }
        const Mat4& doorway = *scene.through->doorway;
        const Camera& camera = scene.camera;
        const Mat4 sees = view_projection(pane, camera);
        std::array<float, 4> covers = {
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest(),
        };
        for (std::uint32_t corner = 0; corner < 8; ++corner) {
            std::array<float, 4> at = applied(doorway, {
                                                           (corner & 1U) != 0 ? 1.0F : -1.0F,
                                                           (corner & 2U) != 0 ? 1.0F : -1.0F,
                                                           (corner & 4U) != 0 ? 1.0F : -1.0F,
                                                           1.0F,
                                                       });
            // Lowered by the world's curve, as mesh.slang draws it.
            if (scene.curve_radius > 0.0F) {
                const float out =
                    std::max(std::hypot(at[0] - camera.position.x, at[2] - camera.position.z) -
                                 scene.curve_from,
                             0.0F);
                at[1] -= (out * out) / (2.0F * scene.curve_radius);
            }
            const std::array<float, 4> clip = applied(sees, at);
            if (clip[3] < camera.near) {
                return std::nullopt;
            }
            covers[0] = std::min(covers[0], clip[0] / clip[3]);
            covers[1] = std::min(covers[1], clip[1] / clip[3]);
            covers[2] = std::max(covers[2], clip[0] / clip[3]);
            covers[3] = std::max(covers[3], clip[1] / clip[3]);
        }
        return covers;
    }

    // `point` as `matrix` takes it.
    [[nodiscard]] static std::array<float, 4> applied(const Mat4& matrix,
                                                      const std::array<float, 4>& point) {
        std::array<float, 4> result{};
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4; ++column) {
                result.at(static_cast<std::size_t>(row)) +=
                    matrix.at(column, row) * point.at(static_cast<std::size_t>(column));
            }
        }
        return result;
    }

    // The part of the picture of `pane`, drawing `scene`, that its doorway's
    // view is drawn in: where the doorway is on the screen, or all of it.
    [[nodiscard]] static Opening window_of(const PaneState& pane, const Scene& scene) {
        // Wider each way by two pixels, which is more than FSR 3's jitter
        // ever moves anything.
        const float wider_x = 4.0F / static_cast<float>(std::max(pane.world.width, 1U));
        const float wider_y = 4.0F / static_cast<float>(std::max(pane.world.height, 1U));
        Opening window{
            .left = -1.0F - wider_x,
            .top = -1.0F - wider_y,
            .right = 1.0F + wider_x,
            .bottom = 1.0F + wider_y,
            .pixels = {},
        };
        if (const std::optional<std::array<float, 4>> covers = doorway_covers(pane, scene)) {
            window.left = std::clamp((*covers)[0] - wider_x, window.left, window.right);
            window.top = std::clamp((*covers)[1] - wider_y, window.top, window.bottom);
            window.right = std::clamp((*covers)[2] + wider_x, window.left, window.right);
            window.bottom = std::clamp((*covers)[3] + wider_y, window.top, window.bottom);
        }
        // Clip space runs from -1 at the left and top to 1 at the right and
        // bottom: see perspective() in math.h.
        const auto pixel = [](float at, std::uint32_t across, bool up) {
            const float exact = (at + 1.0F) * 0.5F * static_cast<float>(across);
            const float whole = up ? std::ceil(exact) : std::floor(exact);
            return static_cast<std::int32_t>(std::clamp(whole, 0.0F, static_cast<float>(across)));
        };
        const std::int32_t left = pixel(window.left, pane.world.width, false);
        const std::int32_t top = pixel(window.top, pane.world.height, false);
        const std::int32_t right = std::max(pixel(window.right, pane.world.width, true), left);
        const std::int32_t bottom = std::max(pixel(window.bottom, pane.world.height, true), top);
        window.pixels = {
            .offset = {.x = left, .y = top},
            .extent =
                {
                    .width = static_cast<std::uint32_t>(right - left),
                    .height = static_cast<std::uint32_t>(bottom - top),
                },
        };
        return window;
    }

    // What a view, of `scene`, from `camera`, measured from `origin`, is
    // culled by: what of it is in `window`.
    [[nodiscard]] static CullView culled_by(const PaneState& pane, const Scene& scene,
                                            const Camera& camera, const View& view,
                                            const std::array<std::int64_t, 3>& origin,
                                            const Opening& window) {
        CullView culled;
        const Mat4 sees = view_projection(pane, camera);
        const auto row = [&sees](int number) {
            return std::array{
                sees.at(0, number),
                sees.at(1, number),
                sees.at(2, number),
                sees.at(3, number),
            };
        };
        // Inside a side, x or y is on its side of the window's edge, as a
        // share of w: x - left w, right w - x, and the same for y, are not
        // less than nothing.
        const std::array<float, 4> w = row(3);
        const std::array<std::tuple<std::array<float, 4>, float, float>, 4> sides = {
            std::tuple{row(0), window.left, 1.0F},
            std::tuple{row(0), window.right, -1.0F},
            std::tuple{row(1), window.top, 1.0F},
            std::tuple{row(1), window.bottom, -1.0F},
        };
        for (std::size_t side = 0; side < sides.size(); ++side) {
            const auto& [of, edge, sign] = sides.at(side);
            std::array<float, 4> plane{};
            for (std::size_t i = 0; i < 4; ++i) {
                plane.at(i) = sign * (of.at(i) - (edge * w.at(i)));
            }
            const float length = std::hypot(plane[0], plane[1], plane[2]);
            if (length > 0.0F) {
                for (float& part : plane) {
                    part /= length;
                }
            }
            culled.planes.at(side) = plane;
        }
        // What a cut by a plane keeps; or everything.
        culled.planes.at(4) = {0.0F, 0.0F, 0.0F, 1.0F};
        if (view.cut && view.cut->beyond) {
            const Cut::Plane& plane = *view.cut->beyond;
            const float length = std::sqrt(dot(plane.toward, plane.toward));
            if (length > 0.0F) {
                culled.planes.at(4) = {
                    plane.toward.x / length,
                    plane.toward.y / length,
                    plane.toward.z / length,
                    -plane.from / length,
                };
            }
        }
        const auto metres = [](std::int64_t value) {
            return static_cast<std::int32_t>(
                std::clamp<std::int64_t>(value, std::numeric_limits<std::int32_t>::min(),
                                         std::numeric_limits<std::int32_t>::max()));
        };
        culled.origin = {metres(origin[0]), metres(origin[1]), metres(origin[2]), 0};
        culled.eye = {camera.position.x, camera.position.y, camera.position.z, scene.curve_radius};
        culled.curve = {scene.curve_from, 0.0F, 0.0F, 0.0F};
        for (std::size_t ring = 0; ring < std::min(view.rings.size(), kMostRings); ++ring) {
            culled.shifts.at(ring / 4).at(ring % 4) = view.rings[ring].shift;
        }
        return culled;
    }

    // cull.slang's passes, one after another, and the lists they make
    // ready to be drawn from.
    void record_cull(Frame& frame) {
        TracyVkZone(gpu_zones_, frame.commands, "listing");
        const auto workgroups =
            static_cast<std::uint32_t>((slots_.size() + kCullWide - 1) / kCullWide);
        VkMemoryBarrier2 between{};
        between.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        between.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        between.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        between.dstStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        between.dstAccessMask =
            VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        VkDependencyInfo dependency{};
        dependency.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO;
        dependency.memoryBarrierCount = 1;
        dependency.pMemoryBarriers = &between;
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
        VkMemoryBarrier2 drawn{};
        drawn.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
        drawn.srcStageMask = VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT;
        drawn.srcAccessMask = VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
        drawn.dstStageMask = VK_PIPELINE_STAGE_2_DRAW_INDIRECT_BIT |
                             VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_2_COPY_BIT;
        drawn.dstAccessMask = VK_ACCESS_2_INDIRECT_COMMAND_READ_BIT |
                              VK_ACCESS_2_SHADER_STORAGE_READ_BIT | VK_ACCESS_2_TRANSFER_READ_BIT;
        dependency.pMemoryBarriers = &drawn;
        vkCmdPipelineBarrier2(frame.commands, &dependency);
        if constexpr (kProfiled) {
            const VkBufferCopy tallies{
                .srcOffset = 0,
                .dstOffset = 0,
                .size = sizeof(std::uint32_t) * 2 * kLists,
            };
            vkCmdCopyBuffer(frame.commands, frame.work.buffer, frame.tallies.buffer, 1, &tallies);
            VkMemoryBarrier2 read{};
            read.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2;
            read.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            read.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            read.dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT;
            read.dstAccessMask = VK_ACCESS_2_HOST_READ_BIT;
            dependency.pMemoryBarriers = &read;
            vkCmdPipelineBarrier2(frame.commands, &dependency);
            frame.tallied = true;
        }
    }

    // In a profiled build, how many draws and triangles the views of the
    // frame last drawn in `frame` had: on the screen, and seen through
    // doorways, all panes together.
    void plot_tallies(Frame& frame) {
        if constexpr (kProfiled) {
            if (!frame.tallied) {
                return;
            }
            frame.tallied = false;
            vmaInvalidateAllocation(allocator_, frame.tallies.allocation, 0, VK_WHOLE_SIZE);
            std::array<std::uint32_t, 2 * kLists> counted{};
            std::memcpy(counted.data(), frame.tallies.mapped, sizeof(counted));
            std::array<std::int64_t, kViews> draws{};
            std::array<std::int64_t, kViews> triangles{};
            for (std::size_t list = 0; list < kLists; ++list) {
                const std::size_t view = (list / kGroups) % kViews;
                draws.at(view) += counted.at(list);
                triangles.at(view) += counted.at(kLists + list);
            }
            TracyPlot("draws on the screen", draws.at(kScreen));
            TracyPlot("triangles on the screen", triangles.at(kScreen));
            TracyPlot("draws through doorways", draws.at(kThrough));
            TracyPlot("triangles through doorways", triangles.at(kThrough));
        } else {
            static_cast<void>(frame);
        }
    }

    // The scene to clip space, as `camera` sees it, without the jitter.
    [[nodiscard]] static Mat4 view_projection(const PaneState& pane, const Camera& camera) {
        const float aspect = static_cast<float>(pane.rect.extent.width) /
                             static_cast<float>(pane.rect.extent.height);
        return perspective(camera.fov_y_radians, aspect, camera.near, camera.far) *
               look_at(camera.position, camera.target, Vec3(0.0F, 1.0F, 0.0F));
    }

    // Copies a view of the scene, measured from `origin`, from `camera`,
    // which saw it as `before` had it the frame before, into this frame's
    // buffers, as the view `which`, and returns what to draw.
    ViewCalls write_frame_data(Frame& frame, const Scene& scene, const Camera& camera,
                               const Before& before, const View& view,
                               const std::array<std::int64_t, 3>& origin, std::size_t which) {
        const PaneState& pane = panes_.at(which / kViews);
        const Vec3 light = scene.light_direction;
        Globals globals;
        globals.view_projection = pane.fsr3.jittered(view_projection(pane, camera));
        globals.view_projection_before = before.view_projection;
        const auto [right, down] = pane.fsr3.jitter_in_clip();
        globals.jitter = {
            right,
            down,
            2.0F / static_cast<float>(pane.world.width),
            2.0F / static_cast<float>(pane.world.height),
        };
        globals.light_direction = {light.x, light.y, light.z, scene.positions ? 1.0F : 0.0F};
        globals.distance = {scene.curve_radius, scene.curve_from, scene.haze, 0.0F};
        globals.background = {scene.background.r, scene.background.g, scene.background.b, 1.0F};
        const auto metres = [](std::int64_t value) {
            return static_cast<std::int32_t>(
                std::clamp<std::int64_t>(value, std::numeric_limits<std::int32_t>::min(),
                                         std::numeric_limits<std::int32_t>::max()));
        };
        globals.origin = {metres(origin[0]), metres(origin[1]), metres(origin[2]), 0};
        const VkRect2D& window = windows_.at(which / kViews).pixels;
        globals.window = {
            window.offset.x,
            window.offset.y,
            window.offset.x + static_cast<std::int32_t>(window.extent.width),
            window.offset.y + static_cast<std::int32_t>(window.extent.height),
        };
        for (std::size_t ring = 0; ring < std::min(view.rings.size(), kMostRings); ++ring) {
            const FarForm& far = view.rings[ring];
            globals.rings.at(ring * 2) = {far.round.x, far.round.z, far.from, far.to};
            globals.rings.at((ring * 2) + 1) = {far.shift, 0.0F, 0.0F, 0.0F};
        }
        // The boxes of the place cut into, for the shader, and as cubes to
        // draw: once in the cut's colour, for the cut faces, and once in the
        // background's, for what shows through the place.
        struct Cube {
            Mat4 transform;
            Color color;
        };
        std::vector<Cube> into;
        std::vector<Cube> through;
        if (view.cut && view.cut->beyond) {
            // Beyond a plane: what a line enters the place by is one box
            // round the camera, which every line of sight comes out of, and
            // whose far side is where the camera sees no further.
            const Cut::Plane& plane = *view.cut->beyond;
            globals.beyond = {plane.toward.x, plane.toward.y, plane.toward.z, plane.from};
            const float half = camera.far * 0.5F;
            into.push_back({
                .transform = transform(camera.position, {}, Vec3(half, half, half)),
                .color = view.cut->face,
            });
            through.push_back({.transform = into.back().transform, .color = scene.background});
        } else if (view.cut) {
            for (const Box& box : view.cut->into) {
                if (into.size() == kMaxCutBoxes) {
                    break;
                }
                globals.cut_low.at(into.size()) = {
                    box.low.x + kJustIn,
                    box.low.y + kJustIn,
                    box.low.z + kJustIn,
                    0.0F,
                };
                globals.cut_high.at(into.size()) = {
                    box.high.x - kJustIn,
                    box.high.y - kJustIn,
                    box.high.z - kJustIn,
                    0.0F,
                };
                const Vec3 half = (box.high - box.low) * 0.5F;
                into.push_back({
                    .transform = transform(box.low + half, {}, half),
                    .color = view.cut->face,
                });
                through.push_back({.transform = into.back().transform, .color = scene.background});
            }
        }
        globals.eye = {
            camera.position.x,
            camera.position.y,
            camera.position.z,
            static_cast<float>(into.size()),
        };
        const Buffer& buffer = frame.globals.at(which);
        std::memcpy(buffer.mapped, &globals, sizeof(globals));
        vmaFlushAllocation(allocator_, buffer.allocation, 0, VK_WHOLE_SIZE);

        ViewCalls calls;
        for (std::size_t group = 0; group < kGroups; ++group) {
            calls.lists.at(group) = lists_.at((which * kGroups) + group);
        }
        calls.draws = frame.draws.buffer;
        calls.counts = frame.work.buffer;
        calls.inside = view.inside.has_value() && !view.cut;
        calls.cut = view.cut.has_value();
        calls.round_camera = view.cut && view.cut->beyond;
        // The boxes in the view's own slots, measured from where it is.
        auto* copy = static_cast<InstanceData*>(frame.instances.mapped);
        const auto own = [&](const std::vector<Cube>& boxes, std::uint32_t first) {
            for (std::size_t i = 0; i < boxes.size(); ++i) {
                copy[first + i] = {
                    .model = boxes[i].transform,
                    .before = boxes[i].transform,
                    .at = {globals.origin[0], globals.origin[1], globals.origin[2], -1},
                    .color = {boxes[i].color.r, boxes[i].color.g, boxes[i].color.b, 1.0F},
                    .what = {cube_.value, 0, 0, 0},
                };
            }
            return Slots{.first = first, .count = static_cast<std::uint32_t>(boxes.size())};
        };
        const auto first = static_cast<std::uint32_t>(which * 2 * kMaxCutBoxes);
        calls.into = own(into, first);
        calls.through = own(through, first + kMaxCutBoxes);
        return calls;
    }

    // Records the drawing of a view, `which`, into its images. What is seen
    // through doorways is left ready to be read by the screen's view; the
    // screen's is left to draw() to make ready. `seen` is whether there is a
    // picture of what is seen through this view's doorways.
    void record_scene(const Frame& frame, const Scene& scene, const View& drawn,
                      const ViewCalls& view, std::size_t which, bool seen) {
        const PaneState& pane = panes_.at(which / kViews);
        const bool screen = which % kViews == kScreen;
        const Targets& targets = screen ? pane.screen : pane.through;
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
        // What is seen through doorways is only drawn where its doorway is,
        // and starts as the rest does.
        vkCmdSetScissor(commands, 0, 1, screen ? &area : &windows_.at(which / kViews).pixels);
        vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_, 0, 1,
                                &frame.sets.at(which), 0, nullptr);
        const VkDeviceSize offset = 0;
        vkCmdBindVertexBuffers(commands, 0, 1, &vertices_.buffer, &offset);
        vkCmdBindIndexBuffer(commands, indices_.buffer, 0, VK_INDEX_TYPE_UINT32);

        // Last frame's pixels are not needed, so every image starts undefined.
        for (const Target* target : {&targets.color, &targets.moved}) {
            change_layout(commands, target->image, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        change_layout(commands, targets.depth.image, VK_IMAGE_LAYOUT_UNDEFINED,
                      VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL, kDepthAspects);

        VkRenderingAttachmentInfo color{};
        color.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        color.imageView = targets.color.view;
        color.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        color.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        color.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        // A view that is cut into starts as the colour of what is left out,
        // and one from inside the ground as the colour of the ground.
        const Color nothing = drawn.cut ? drawn.cut->face : drawn.inside.value_or(scene.background);
        color.clearValue.color.float32[0] = nothing.r;
        color.clearValue.color.float32[1] = nothing.g;
        color.clearValue.color.float32[2] = nothing.b;
        color.clearValue.color.float32[3] = 1.0F;
        // Where nothing is drawn nothing moved; FSR 3 works out how the sky
        // did itself.
        VkRenderingAttachmentInfo moved = color;
        moved.imageView = targets.moved.view;
        moved.clearValue = {};
        const std::array colors = {color, moved};
        // Depth and the counts are two parts of one image. The screen's
        // depth is kept for FSR 3.
        VkRenderingAttachmentInfo depth{};
        depth.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        depth.imageView = targets.depth.view;
        depth.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        depth.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        depth.storeOp = screen ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE;
        // Depth runs from 1 at the nearest the camera sees down to 0 at the
        // furthest: see perspective() in math.h.
        depth.clearValue.depthStencil = {.depth = 0.0F, .stencil = 0};
        VkRenderingInfo rendering{};
        rendering.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
        rendering.renderArea = area;
        rendering.layerCount = 1;
        rendering.colorAttachmentCount = static_cast<std::uint32_t>(colors.size());
        rendering.pColorAttachments = colors.data();
        rendering.pDepthAttachment = &depth;
        rendering.pStencilAttachment = &depth;
        vkCmdBeginRendering(commands, &rendering);
        if (view.cut) {
            TracyVkZone(gpu_zones_, commands, "cut into");
            record_cut_view(commands, view);
        } else if (view.inside) {
            TracyVkZone(gpu_zones_, commands, "from inside the ground");
            record_view_from_inside(commands, view);
        } else {
            // Each its own zone, so that what costs is seen apart.
            {
                TracyVkZone(gpu_zones_, commands, "solids");
                draw(commands, view, Group::Solids, with(pipeline_));
            }
            {
                TracyVkZone(gpu_zones_, commands, "others");
                draw(commands, view, Group::Others, with(pipeline_));
            }
            {
                TracyVkZone(gpu_zones_, commands, "ground");
                draw(commands, view, Group::Ground, with(pipeline_));
            }
            {
                TracyVkZone(gpu_zones_, commands, "whole");
                draw(commands, view, Group::Whole, with(pipeline_));
            }
        }
        if (scene.wires && !view.cut) {
            TracyVkZone(gpu_zones_, commands, "wires");
            // The edges of the world's triangles, over what has been drawn
            // of them and hidden by whatever is nearer.
            How wires = with(wire_pipeline_);
            wires.colours = Colours::Edge;
            wires.writes_depth = false;
            for (const Group group : {Group::Solids, Group::Ground}) {
                draw(commands, view, group, wires);
            }
        }
        // Doorways, showing what is seen through them, or the background;
        // drawn, like the world, only where a line of sight comes into the
        // air, if it does not start there.
        How doorways = with(view.cut ? cut_pipeline_ : pipeline_);
        if (seen) {
            doorways.pipeline = window_pipeline_;
        }
        doorways.colours = Colours::Background;
        if (view.cut || view.inside) {
            doorways.where = VK_COMPARE_OP_EQUAL;
            doorways.with = kEntersBit;
        }
        {
            TracyVkZone(gpu_zones_, commands, "doorways");
            draw(commands, view, Group::Doorways, doorways);
        }
        vkCmdEndRendering(commands);

        // The picture seen through doorways, and how it moved, are ready to
        // be read there; the screen's have what goes over them still to come.
        if (!screen) {
            for (const Target* target : {&targets.color, &targets.moved}) {
                change_layout(commands, target->image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
            }
        }
    }

    // How a draw is coloured, numbered as mesh.slang's Draw has it: lit, or
    // in the instances' own colours unlit, or that even in a picture that is
    // coloured by position.
    enum class Colours : std::uint8_t { Lit = 0, Flat = 1, Plain = 2, Background = 3, Edge = 4 };

    // Which faces of what it draws are drawn: those seen from in front, as
    // usual, or from behind, or both.
    enum class Faces : std::uint8_t { Front, Back, Both };

    // How a draw is made.
    struct How {
        VkPipeline pipeline = VK_NULL_HANDLE;
        Faces faces = Faces::Front;
        // Whether the nearer hides the further, and is remembered as nearer.
        bool depth = true;
        bool writes_depth = true;
        Colours colours = Colours::Lit;
        // Drawn only where the pixel's number, taking the bits of `of`,
        // compares this way with `with`: the test is of `with` against the
        // number, as Vulkan has it.
        VkCompareOp where = VK_COMPARE_OP_ALWAYS;
        std::uint32_t with = 0;
        std::uint32_t of = 0xFF;
        // What it does to the bits `changes` of the number wherever it is
        // drawn: to those of a face seen from in front, and from behind.
        VkStencilOp front = VK_STENCIL_OP_KEEP;
        VkStencilOp back = VK_STENCIL_OP_KEEP;
        std::uint32_t changes = 0;
    };

    // Which faces Vulkan is to leave out for those to be the ones drawn.
    [[nodiscard]] static VkCullModeFlags left_out(Faces faces) {
        switch (faces) {
        case Faces::Both:
            return VK_CULL_MODE_NONE;
        case Faces::Back:
            return VK_CULL_MODE_FRONT_BIT;
        case Faces::Front:
            break;
        }
        return VK_CULL_MODE_BACK_BIT;
    }

    [[nodiscard]] static How with(VkPipeline pipeline) {
        How how;
        how.pipeline = pipeline;
        return how;
    }

    // Draws a group of a view, from its list.
    void draw(VkCommandBuffer commands, const ViewCalls& view, Group group, const How& how) const {
        const List& list = view.lists.at(static_cast<std::size_t>(group));
        if (list.room == 0) {
            return;
        }
        set(commands, how);
        const DrawData data{
            .flat = static_cast<float>(how.colours),
            .first = list.first,
            .listed = 1,
        };
        vkCmdPushConstants(commands, pipeline_layout_, kDrawStages, 0, sizeof(data), &data);
        constexpr std::uint32_t kStride = kCommandWords * sizeof(std::uint32_t);
        vkCmdDrawIndexedIndirectCount(commands, view.draws, VkDeviceSize{list.first} * kStride,
                                      view.counts, VkDeviceSize{list.index} * sizeof(std::uint32_t),
                                      list.room, kStride);
    }

    // Draws some of the renderer's own slots, which are boxes.
    void draw(VkCommandBuffer commands, Slots slots, const How& how) const {
        if (slots.count == 0) {
            return;
        }
        set(commands, how);
        const DrawData data{
            .flat = static_cast<float>(how.colours),
            .first = slots.first,
            .listed = 0,
        };
        vkCmdPushConstants(commands, pipeline_layout_, kDrawStages, 0, sizeof(data), &data);
        const MeshRange& cube = meshes_.at(cube_.value);
        vkCmdDrawIndexed(commands, cube.index_count, slots.count, cube.first_index,
                         cube.first_vertex, 0);
    }

    // Makes the draws that follow be made `how`.
    static void set(VkCommandBuffer commands, const How& how) {
        vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, how.pipeline);
        vkCmdSetCullMode(commands, left_out(how.faces));
        vkCmdSetDepthCompareOp(commands, how.depth ? VK_COMPARE_OP_GREATER : VK_COMPARE_OP_ALWAYS);
        vkCmdSetDepthWriteEnable(commands, how.depth && how.writes_depth ? VK_TRUE : VK_FALSE);
        const bool numbers = how.where != VK_COMPARE_OP_ALWAYS || how.changes != 0;
        vkCmdSetStencilTestEnable(commands, numbers ? VK_TRUE : VK_FALSE);
        vkCmdSetStencilOp(commands, VK_STENCIL_FACE_FRONT_BIT, VK_STENCIL_OP_KEEP, how.front,
                          VK_STENCIL_OP_KEEP, how.where);
        vkCmdSetStencilOp(commands, VK_STENCIL_FACE_BACK_BIT, VK_STENCIL_OP_KEEP, how.back,
                          VK_STENCIL_OP_KEEP, how.where);
        vkCmdSetStencilReference(commands, VK_STENCIL_FACE_FRONT_AND_BACK, how.with);
        vkCmdSetStencilCompareMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, how.of);
        vkCmdSetStencilWriteMask(commands, VK_STENCIL_FACE_FRONT_AND_BACK, how.changes);
    }

    // A view that is cut into: see Cut in scene.h.
    void record_cut_view(VkCommandBuffer commands, const ViewCalls& view) const {
        // Mark the pixels where a line of sight enters the place at all.
        // The boxes of the place are drawn with the shader that leaves out
        // what comes before a line enters, which keeps their far sides just
        // where a line does enter: so the marks and everything drawn after
        // them agree to the last pixel about which lines those are. The
        // pixels start as the background, which is what such a line shows if
        // it comes to nothing more.
        How mark = with(mark_pipeline_);
        mark.faces = Faces::Both;
        mark.depth = false;
        mark.colours = Colours::Plain;
        mark.front = VK_STENCIL_OP_REPLACE;
        mark.back = VK_STENCIL_OP_REPLACE;
        mark.with = kEntersBit;
        mark.changes = kEntersBit;
        {
            TracyVkZone(gpu_zones_, commands, "marking where it enters");
            draw(commands, view.through, mark);
        }
        // There, count for every line of sight how many solid things the
        // place where it enters is inside. Following the line on from there
        // to where nothing is left, it comes out of each of those once more
        // than it goes in, and out of every other as often as it goes in.
        // The shader leaves out what comes before the line enters.
        How count = with(count_pipeline_);
        count.faces = Faces::Both;
        count.depth = false;
        count.where = VK_COMPARE_OP_EQUAL;
        count.with = kEntersBit;
        count.of = kEntersBit;
        count.front = VK_STENCIL_OP_DECREMENT_AND_WRAP;
        count.back = VK_STENCIL_OP_INCREMENT_AND_WRAP;
        count.changes = kCountBits;
        {
            TracyVkZone(gpu_zones_, commands, "counting solids");
            draw(commands, view, Group::Solids, count);
        }
        {
            TracyVkZone(gpu_zones_, commands, "counting buried");
            draw(commands, view, Group::Buried, count);
        }
        // Where that is none, the line enters into the air: draw the world
        // beyond there as usual.
        How world = with(cut_pipeline_);
        world.where = VK_COMPARE_OP_EQUAL;
        world.with = kEntersBit;
        {
            TracyVkZone(gpu_zones_, commands, "beyond: solids");
            draw(commands, view, Group::Solids, world);
        }
        {
            TracyVkZone(gpu_zones_, commands, "beyond: others");
            draw(commands, view, Group::Others, world);
            // Beyond a plane, a cut takes away what is in front of it of
            // anything.
            if (view.round_camera) {
                draw(commands, view, Group::Whole, world);
            }
        }
        {
            TracyVkZone(gpu_zones_, commands, "beyond: ground");
            draw(commands, view, Group::Ground, world);
        }
        // Where it is not, the cut goes through something solid: draw the
        // face of the place that the line enters by, in the cut's colour.
        // The mark alone is less than the mark with a count beside it.
        How faces = with(pipeline_);
        faces.faces = view.round_camera ? Faces::Back : Faces::Front;
        faces.colours = Colours::Flat;
        faces.where = VK_COMPARE_OP_LESS;
        faces.with = kEntersBit;
        {
            TracyVkZone(gpu_zones_, commands, "faces of the cut");
            draw(commands, view.into, faces);
        }
        // What no cut into a place's boxes takes anything away from.
        if (!view.round_camera) {
            TracyVkZone(gpu_zones_, commands, "not cut");
            draw(commands, view, Group::Whole, with(pipeline_));
        }
    }

    // A view from inside the ground: see View::inside in scene.h.
    void record_view_from_inside(VkCommandBuffer commands, const ViewCalls& view) const {
        // A line of sight comes out into the air where it passes through
        // the ground's surface from behind. Mark those pixels, and start them
        // as the background.
        How mark = with(pipeline_);
        mark.faces = Faces::Back;
        mark.depth = false;
        mark.colours = Colours::Background;
        mark.back = VK_STENCIL_OP_REPLACE;
        mark.with = kEntersBit;
        mark.changes = kEntersBit;
        draw(commands, view, Group::Ground, mark);
        // There, the world as usual: whatever is seen is seen through one of
        // those.
        How world = with(pipeline_);
        world.where = VK_COMPARE_OP_EQUAL;
        world.with = kEntersBit;
        for (const Group group : {Group::Solids, Group::Others, Group::Ground}) {
            draw(commands, view, group, world);
        }
        draw(commands, view, Group::Whole, with(pipeline_));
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
            signal.semaphore = presentable_.at(screen_image);
            submit_info.waitSemaphoreInfoCount = 1;
            submit_info.pWaitSemaphoreInfos = &wait;
            submit_info.signalSemaphoreInfoCount = 1;
            submit_info.pSignalSemaphoreInfos = &signal;
        }
        if (const VkResult result = vkQueueSubmit2(queue_, 1, &submit_info, frame.drawn);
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
        waited_.screen += since(before_present);
        if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
            swapchain_stale_ = true;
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
    // For a view as it is; for the world in a view that is cut into; for
    // counting the solid things a cut goes through; and for marking where
    // lines of sight enter the place cut into.
    VkPipeline pipeline_ = VK_NULL_HANDLE;
    VkPipeline cut_pipeline_ = VK_NULL_HANDLE;
    VkPipeline count_pipeline_ = VK_NULL_HANDLE;
    VkPipeline mark_pipeline_ = VK_NULL_HANDLE;
    VkPipeline wire_pipeline_ = VK_NULL_HANDLE;
    // For doorways, which show what is seen through them.
    VkPipeline window_pipeline_ = VK_NULL_HANDLE;
    // For what is drawn over the picture: see overlay.slang.
    VkDescriptorSetLayout overlay_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout overlay_layout_ = VK_NULL_HANDLE;
    VkPipeline overlay_pipeline_ = VK_NULL_HANDLE;
    VkSampler between_texels_ = VK_NULL_HANDLE;
    // For putting a frame together: see present.slang. A pipeline for each
    // format written to, and the one for the screen's.
    VkDescriptorSetLayout present_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout present_layout_ = VK_NULL_HANDLE;
    VkShaderModule present_shader_ = VK_NULL_HANDLE;
    std::vector<std::pair<VkFormat, VkPipeline>> present_pipelines_;
    VkPipeline screen_pipeline_ = VK_NULL_HANDLE;
    // The pages of fields glyphs are drawn from, each made when it is first
    // put into; whether each has been put into since it was made, which
    // leaves it ready to be read; and texels waiting to be put in them.
    std::array<Target, kFieldPages> pages_{};
    std::array<bool, kFieldPages> page_ready_{};
    struct Texels {
        std::uint32_t page = 0;
        std::uint32_t x = 0;
        std::uint32_t y = 0;
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        std::vector<std::uint8_t> texels;
    };
    std::vector<Texels> texels_waiting_;
    // Whether it has been said that there were more quads than room for.
    // Where each pane's doorway's view is drawn this frame.
    std::array<Opening, kMostPanes> windows_{};
    bool said_too_many_quads_ = false;
    bool said_too_many_draws_ = false;
    // A cube from -1 to 1 on every axis, for the boxes of a cut.
    MeshId cube_;
    VkDescriptorPool descriptor_pool_ = VK_NULL_HANDLE;
    VkCommandPool utility_pool_ = VK_NULL_HANDLE;
    // The profiler's view of the GPU: nothing in a build without it.
    [[maybe_unused]] TracyVkCtx gpu_zones_ = nullptr;
    std::array<Frame, kFramesInFlight> frames_;
    std::size_t frame_index_ = 0;

    // Where every mesh is in the buffers the GPU holds: how many vertices
    // and indices have a place, counting the stretches among them that a
    // mesh has given up; how many bytes the buffers have room for; and how
    // many they held when last filled.
    std::size_t vertices_used_ = 0;
    std::size_t indices_used_ = 0;
    std::vector<Stretch> spare_vertices_;
    std::vector<Stretch> spare_indices_;
    VkDeviceSize vertex_bytes_ = 0;
    VkDeviceSize index_bytes_ = 0;
    VkDeviceSize vertex_bytes_held_ = 0;
    VkDeviceSize index_bytes_held_ = 0;
    std::vector<MeshRange> meshes_;
    // Where each is, for cull.slang, and how many there is room for.
    Buffer mesh_table_;
    std::size_t mesh_table_room_ = 0;
    // The instances kept, from the renderer's own slots on, as they are
    // copied to the graphics card; the slots given up, lowest first; and how
    // many instances of each group each bit of the views has. And for each
    // frame, the slots changed since its copy was last brought up to date,
    // with which frames each slot is listed for.
    std::vector<InstanceData> slots_ = std::vector<InstanceData>(kOwnSlots);
    std::priority_queue<std::uint32_t, std::vector<std::uint32_t>, std::greater<>> free_slots_;
    std::array<std::array<std::uint32_t, kGroups>, 32> held_{};
    std::array<std::vector<std::uint32_t>, kFramesInFlight> changed_;
    std::vector<std::uint8_t> changed_for_ = std::vector<std::uint8_t>(kOwnSlots);
    // cull.slang's passes, and what they are given.
    VkDescriptorSetLayout cull_set_layout_ = VK_NULL_HANDLE;
    VkPipelineLayout cull_layout_ = VK_NULL_HANDLE;
    std::array<VkPipeline, 3> cull_pipelines_{};
    // The lists of the frame being drawn.
    std::array<List, kLists> lists_{};
    // A mesh that has been given to the renderer and is not in the buffers
    // yet: which mesh, and its corners and triangles as the buffers have
    // them.
    struct Waiting {
        std::uint32_t id = 0;
        PackedMesh mesh;
    };
    std::vector<Waiting> meshes_waiting_;
    // Whether it has been said that there was more to draw than room for.
    bool said_too_many_ = false;
    Buffer vertices_;
    Buffer indices_;

    // What a frame is drawn into: the world of each pane, for the screen
    // and for what is seen through its doorways, in the first of
    // kWorldFormats the device can draw it in; and the interface. The
    // picture is `extent_`. A pane's world is drawn at the render scale of
    // the pane's size, which FSR 3 brings up to that size.
    Extent extent_;
    float render_scale_ = 1.0F;
    VkFormat world_format_ = VK_FORMAT_UNDEFINED;
    std::array<PaneState, kMostPanes> panes_;
    // How many panes the picture being drawn has.
    std::size_t pane_count_ = 0;
    // Each view's camera from frame to frame, for how far what it sees moved.
    std::array<Followed, kAllViews> followed_{};
    Target interface_;

    // The screen, when there is a window.
    Extent window_size_;
    vkb::Swapchain swapchain_;
    std::vector<VkImage> images_;
    std::vector<VkImageView> views_;
    // One for each image: signalled when that image is ready to be shown.
    std::vector<VkSemaphore> presentable_;
    // What the window last said of HDR; whether the screen is sent HDR10;
    // whether it can be told how bright that is; and what was last said
    // of what it is sent.
    Hdr hdr_;
    bool hdr10_ = false;
    bool hdr_metadata_ = false;
    std::string said_hdr_ = kSentSrgb;

    bool drawn_ = false;           // the world's and the interface's pictures hold a frame
    bool swapchain_stale_ = false; // the screen changed; make a new swapchain
    bool as_drawn_ = false;        // the last frame is shown as drawn, not brought up by FSR 3
    float sharpening_ = 0.0F;      // how much the world is sharpened once it is brought up
    // How long the last frame drawn waited.
    Waited waited_;
};

Renderer::Renderer(std::unique_ptr<Vulkan> vulkan) : vulkan_(std::move(vulkan)) {}
Renderer::~Renderer() = default;

std::unique_ptr<Renderer> Renderer::create(Options options, std::string& error) {
    auto vulkan = std::make_unique<Vulkan>(std::move(options));
    if (!vulkan->start()) {
        error = vulkan->error();
        return nullptr;
    }
    return std::unique_ptr<Renderer>(new Renderer(std::move(vulkan)));
}

PackedMesh pack(const MeshData& mesh) {
    PackedMesh made{.corners = {}, .indices = mesh.indices};
    made.corners.resize(mesh.vertices.size() * sizeof(PackedVertex));
    std::byte* to = made.corners.data();
    for (const Vertex& vertex : mesh.vertices) {
        const PackedVertex corner = packed(vertex);
        std::memcpy(to, &corner, sizeof(PackedVertex));
        to += sizeof(PackedVertex);
    }
    return made;
}

MeshId Renderer::add_mesh(const MeshData& mesh) {
    return vulkan_->add_mesh(pack(mesh));
}

MeshId Renderer::add_mesh(PackedMesh mesh) {
    return vulkan_->add_mesh(std::move(mesh));
}

void Renderer::replace_mesh(MeshId id, const MeshData& mesh) {
    vulkan_->replace_mesh(id, pack(mesh));
}

void Renderer::replace_mesh(MeshId id, PackedMesh mesh) {
    vulkan_->replace_mesh(id, std::move(mesh));
}

InstanceId Renderer::put(const Instance& instance) {
    return vulkan_->put(instance);
}

void Renderer::change(InstanceId id, const Instance& instance) {
    vulkan_->change(id, instance);
}

void Renderer::take_out(InstanceId id) {
    vulkan_->take_out(id);
}

void Renderer::put_field_texels(std::uint32_t page, std::uint32_t x, std::uint32_t y,
                                std::uint32_t width, std::uint32_t height,
                                std::span<const std::uint8_t> texels) {
    vulkan_->put_field_texels(page, x, y, width, height, texels);
}

bool Renderer::draw(const Picture& picture) {
    return vulkan_->draw(picture);
}

Extent Renderer::picture_size() const {
    return vulkan_->picture_size();
}

Image Renderer::read_pixels() {
    return vulkan_->read_pixels();
}

const std::string& Renderer::error() const {
    return vulkan_->error();
}

const std::string& Renderer::device_name() const {
    return vulkan_->device_name();
}

std::uint64_t Renderer::validation_messages() const {
    return vulkan_->validation_messages();
}

Waited Renderer::waited() const {
    return vulkan_->waited();
}

} // namespace render
