#pragma once

#include "render/scene.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Vulkan's own names for an instance and a window surface, declared here so
// that nothing which includes this file needs Vulkan's headers.
struct VkInstance_T;
struct VkSurfaceKHR_T;

// Draws Scenes with Vulkan. Every frame is drawn into an image the renderer
// owns; with a window that image is then copied to the screen, and without one
// it can be read back. So what a test reads is what a player would see.
namespace render {

struct Extent {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
};

// Pixels as bytes of red, green, blue and alpha, top row first, gamma-encoded.
struct Image {
    Extent size;
    std::vector<std::uint8_t> rgba;
};

// What the renderer needs from a window. Whoever owns the window fills this
// in, which keeps the windowing library out of the renderer.
struct Window {
    // The Vulkan instance extensions the windowing library asks for.
    std::vector<std::string> instance_extensions;
    // Makes the surface Vulkan presents to, or returns null.
    std::function<VkSurfaceKHR_T*(VkInstance_T*)> create_surface;
    std::function<Extent()> size_in_pixels;
};

struct Options {
    // Leave empty to draw off screen only.
    std::optional<Window> window;
    // The size of the image when there is no window.
    Extent size{.width = 1280, .height = 720};
    // Have Vulkan's validation layers check every call. Creating the renderer
    // fails if they are not installed.
    bool validation = false;
    // Use the graphics device whose name contains this, instead of the best one.
    std::string device;
};

class Renderer {
public:
    // Null if no renderer could be made; `error` then says why.
    static std::unique_ptr<Renderer> create(Options options, std::string& error);

    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Takes a copy of the mesh. The ID is good for as long as the renderer is.
    MeshId add_mesh(const MeshData& mesh);

    // Makes a mesh that was added be this one from now on.
    void replace_mesh(MeshId id, const MeshData& mesh);

    // Draws the scene and, with a window, shows it. False if drawing failed;
    // error() then says why.
    bool draw(const Scene& scene);

    // The frame most recently drawn.
    [[nodiscard]] Image read_pixels();

    [[nodiscard]] const std::string& error() const;
    [[nodiscard]] const std::string& device_name() const;
    // How many problems the validation layers have reported so far.
    [[nodiscard]] std::uint64_t validation_messages() const;

private:
    class Vulkan;
    explicit Renderer(std::unique_ptr<Vulkan> vulkan);
    std::unique_ptr<Vulkan> vulkan_;
};

} // namespace render
