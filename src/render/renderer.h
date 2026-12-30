#pragma once

#include "render/scene.h"
#include "timing/timing.h"

#include <cstdint>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Declared here so that other files do not need Vulkan's headers.
struct VkInstance_T;
struct VkSurfaceKHR_T;

// Draws pictures with Vulkan. docs/render.md explains how.
namespace render {

struct Extent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

// sRGB pixels, 4 bytes each, from the top row down.
struct Image {
    Extent size;
    std::vector<std::uint8_t> rgba;
};

// `white` is the desktop's white in units of 80 nits, and `headroom` how much
// brighter the screen can be. 0 means unknown.
struct Hdr {
    bool enabled = false;
    float white = 0.0F;
    float headroom = 0.0F;
};

struct Window {
    std::vector<std::string> instance_extensions;
    // Returns null on failure.
    std::function<VkSurfaceKHR_T*(VkInstance_T*)> create_surface;
    std::function<Extent()> get_size;
    // While this is true, nothing is drawn after the first picture.
    std::function<bool()> is_hidden;
    // Called every frame. Optional: without it there is no HDR.
    std::function<Hdr()> get_hdr;
};

struct Options {
    std::optional<Window> window;
    Extent size{.width = 1280, .height = 720}; // only without a window
    bool validation = false;
};

// The time that the last frame spent waiting, in nanoseconds.
struct WaitTimes {
    timing::Duration gpu{};
    timing::Duration screen{};
};

// A mesh in the format of the graphics card. Packing is slow for large meshes,
// but works on any thread.
struct PackedMesh {
    std::vector<std::byte> vertices;
    std::vector<std::uint32_t> indices;
};
[[nodiscard]] PackedMesh pack_mesh(const MeshData& mesh);

// Returns null to use the system's. Only a Mac needs another one. The window
// must use the same.
[[nodiscard]] const char* find_vulkan_library();

class Renderer {
public:
    // On failure, returns the reason.
    [[nodiscard]] static std::expected<std::unique_ptr<Renderer>, std::string>
    create(Options options);

    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    MeshId add_mesh(const MeshData& mesh);
    MeshId add_mesh(PackedMesh mesh);

    void replace_mesh(MeshId id, const MeshData& mesh);
    void replace_mesh(MeshId id, PackedMesh mesh);
    // Makes every MeshId invalid, and their space free. Remove the instances first.
    void remove_all_meshes();

    // Changes to instances are visible from the next frame.
    InstanceId add_instance(const Instance& instance);
    void update_instance(InstanceId id, const Instance& instance);
    void remove_instance(InstanceId id);

    // Writes one byte per texel to a page of glyph distance fields. Pages
    // start empty.
    void write_field_texels(std::uint32_t page, std::uint32_t x, std::uint32_t y,
                            std::uint32_t width, std::uint32_t height,
                            std::span<const std::uint8_t> texels);

    // Returns false on failure, with the reason in get_error().
    bool draw(const Picture& picture);

    [[nodiscard]] Extent get_picture_size() const;

    // The last picture, without HDR.
    [[nodiscard]] Image read_pixels();

    [[nodiscard]] const std::string& get_error() const;
    [[nodiscard]] const std::string& get_device_name() const;
    [[nodiscard]] std::uint64_t count_validation_messages() const;
    [[nodiscard]] WaitTimes get_wait_times() const;

private:
    class Vulkan;
    explicit Renderer(std::unique_ptr<Vulkan> vulkan);
    std::unique_ptr<Vulkan> vulkan_;
};

} // namespace render
