#pragma once

#include "render/scene.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// Vulkan's own names for an instance and a window surface, declared here so
// that nothing which includes this file needs Vulkan's headers.
struct VkInstance_T;
struct VkSurfaceKHR_T;

// Draws Pictures with Vulkan. Every frame is drawn into images the renderer
// owns, the world of each pane into its own and the interface into another,
// and a last pass puts them together for the screen. Reading a frame back puts them
// together the same way, as 8-bit sRGB, so what a test reads is what a
// player would see on a screen without HDR.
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

// Whether a window's picture is to be sent to the screen as HDR, and how
// bright the desktop shows things there.
struct Hdr {
    // Whether HDR is wanted and the desktop has it on for the window's
    // screen. The picture is sent as HDR10 if the screen also takes that.
    bool on = false;
    // The desktop's own white, where 1 is the 80 nits of scRGB's white, as
    // SDL says it; 0 if not known.
    float white = 0.0F;
    // How many times brighter than its white the screen can show; 0 if
    // not known.
    float headroom = 0.0F;
};

// What the renderer needs from a window. Whoever owns the window fills this
// in, which keeps the windowing library out of the renderer.
struct Window {
    // The Vulkan instance extensions the windowing library asks for.
    std::vector<std::string> instance_extensions;
    // Makes the surface Vulkan presents to, or returns null.
    std::function<VkSurfaceKHR_T*(VkInstance_T*)> create_surface;
    std::function<Extent()> size_in_pixels;
    // Asked before every frame, so that HDR follows the desktop and the
    // setting as they change. Leave empty never to send HDR.
    std::function<Hdr()> hdr;
};

struct Options {
    // Leave empty to draw off screen only.
    std::optional<Window> window;
    // The size of the image when there is no window.
    Extent size{.width = 1280, .height = 720};
    // Have Vulkan's validation layers check every call. Creating the renderer
    // fails if they are not installed.
    bool validation = false;
};

// How long drawing a frame waited, in nanoseconds: on the graphics card, to
// finish the frame before that used the same buffers; and with a window, on
// the screen, for an image of it to draw on and to take the picture to be
// shown. The screen may hold frames back to show them no faster than it can.
struct Waited {
    std::uint64_t gpu = 0;
    std::uint64_t screen = 0;
};

// A mesh as the graphics card is given it: its corners, packed, and its
// triangles. Making one of a MeshData takes a while when the mesh is
// large, and can be done on any thread (pack), so that giving the mesh to
// the renderer costs the frame only the handing over.
struct PackedMesh {
    std::vector<std::byte> corners;
    std::vector<std::uint32_t> indices;
};
[[nodiscard]] PackedMesh pack(const MeshData& mesh);

// The Vulkan loader to open, by its path, or null to leave it to the system.
// A Mac has no Vulkan of its own: there it is the loader the app carries, or
// Homebrew's in a build, and the driver is the KosmicKrisp from the same
// place unless the environment names one. The window
// must be made with the same loader as the renderer.
[[nodiscard]] const char* vulkan_library();

class Renderer {
public:
    // Null if no renderer could be made; `error` then says why.
    static std::unique_ptr<Renderer> create(Options options, std::string& error);

    ~Renderer();
    Renderer(const Renderer&) = delete;
    Renderer& operator=(const Renderer&) = delete;

    // Takes a copy of the mesh, or one that is packed already. The ID is
    // good for as long as the renderer is.
    MeshId add_mesh(const MeshData& mesh);
    MeshId add_mesh(PackedMesh mesh);

    // Makes a mesh that was added be this one from now on.
    void replace_mesh(MeshId id, const MeshData& mesh);
    void replace_mesh(MeshId id, PackedMesh mesh);

    // Puts an instance into the world the renderer draws, where it stays
    // until it is taken out; changes one that is in to be this from now on;
    // takes one out, after which its ID names nothing. What is put in or
    // changed is drawn from the next frame drawn. One that is changed to be
    // what it was already is left alone.
    InstanceId put(const Instance& instance);
    void change(InstanceId id, const Instance& instance);
    void take_out(InstanceId id);

    // Puts texels into a page of the distance fields that glyphs are drawn
    // from: `width` by `height` of them, a byte each, a row at a time, at `x`
    // and `y` on the page. A page is all nothing until it is put into, and
    // what is put into it is there from the next frame drawn.
    void put_field_texels(std::uint32_t page, std::uint32_t x, std::uint32_t y, std::uint32_t width,
                          std::uint32_t height, std::span<const std::uint8_t> texels);

    // Draws the picture and, with a window, shows it. False if drawing
    // failed; error() then says why.
    bool draw(const Picture& picture);

    // The size of the picture drawn, in pixels: the window's, or with no
    // window, the size asked for.
    [[nodiscard]] Extent picture_size() const;

    // The frame most recently drawn, as a screen without HDR shows it.
    [[nodiscard]] Image read_pixels();

    [[nodiscard]] const std::string& error() const;
    [[nodiscard]] const std::string& device_name() const;
    // How many problems the validation layers have reported so far.
    [[nodiscard]] std::uint64_t validation_messages() const;
    // How long, of the time it took, the last frame drawn spent waiting.
    [[nodiscard]] Waited waited() const;

private:
    class Vulkan;
    explicit Renderer(std::unique_ptr<Vulkan> vulkan);
    std::unique_ptr<Vulkan> vulkan_;
};

} // namespace render
