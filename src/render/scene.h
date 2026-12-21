#pragma once

#include "render/math.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// What to draw, as plain data. The renderer's whole input is a Picture, of
// Scenes, and neither knows anything about the graphics API, so the code
// that decides what is on screen can be written and tested without one.
namespace render {

// Linear, not gamma-encoded.
struct Color {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;

    constexpr Color() = default;
    constexpr Color(float r_, float g_, float b_) : r(r_), g(g_), b(b_) {}
};

// A mesh's own colours, one for each corner, are multiplied by the colour of
// the instance that draws it. White leaves the instance's colour as it is.
//
// A corner may have a second form, for a mesh that is drawn turning into
// something plainer with distance: how high it is then, which way up, and
// what colour. See FarForm. A mesh that is never drawn so leaves them alone.
struct Vertex {
    Vec3 position;
    Vec3 normal;
    Color color;
    float far_height = 0.0F;
    Vec3 far_normal;
    Color far_color;
    // And how far east and south of its place it is then, as shares of
    // FarForm::shift, no more than one either way.
    float far_east = 0.0F;
    float far_south = 0.0F;
    // Whether it is part of a top that shows the checkerboard of metre
    // squares that distances are read off: every other square of the world
    // is drawn a shade darker.
    bool checkered = false;
};

// Triangles, three indices each, counter-clockwise seen from outside.
struct MeshData {
    std::vector<Vertex> vertices;
    std::vector<std::uint32_t> indices;
};

// Names a mesh that Renderer::add_mesh has taken.
struct MeshId {
    std::uint32_t value = 0;
};

// How a mesh turns into its far form: not at all nearer than `from` to the
// upright line through `round`, wholly by `to`, and evenly between. How near
// goes by whichever is more of how far east or west it is and how far north
// or south, so that the far form begins and ends on squares. In the scene's
// units.
//
// This is how ground drawn in blocks of several sizes changes from one size
// to the next without a jump: each size's far form is the next size's ground,
// which it has turned into by where the next size takes over.
struct FarForm {
    Vec3 round;
    float from = 0.0F;
    float to = 0.0F;
    // How far a corner that is a whole share east or south of its place in
    // the far form is from it.
    float shift = 0.0F;
};

// Which of a view's groups an instance is drawn in: see View.
enum class Group : std::uint8_t {
    Solids = 0,
    Others = 1,
    Whole = 2,
    Ground = 3,
    Buried = 4,
    Doorways = 5,
};
constexpr std::size_t kGroups = 6;

// The most sizes of block a view's ground is drawn in, each with a far form
// of its own: see View::rings.
constexpr std::size_t kMostRings = 12;

// One mesh drawn once, kept by the renderer from when it is put in until it
// is taken out: see Renderer::put. A face seen from behind is not drawn.
struct Instance {
    MeshId mesh;
    Group group = Group::Solids;
    // The views it is drawn in: each whose `seen` is one of these bits.
    std::uint32_t views = 0;
    // Where it is measured from, in whole metres, as Scene::origin is; and
    // where it is from there. Measured from somewhere near, so that the
    // numbers within are small.
    std::array<std::int64_t, 3> at{};
    Mat4 transform;
    Color color;
    // The size of block it is part of, if it is ground that turns into its
    // far form with distance: the number of the view's ring it turns as.
    std::optional<std::uint32_t> ring = std::nullopt;
    // How much of it is drawn, from nothing to all of it: less than all is
    // drawn at a share of the pixels it covers, scattered evenly over them
    // and the same pixels for everything, so that something can come into
    // view a little at a time. A solid thing is drawn front and back at the
    // same pixels, so a cut still finds it closed.
    float shown = 1.0F;
    // Where it was drawn the frame before, measured from `at` too, if it has
    // moved since: so that what is gathered from frame to frame follows it.
    // Its shape is taken to be as it is now. A frame after the camera jumped
    // needs none.
    std::optional<Mat4> before = std::nullopt;
};

// Names an instance that Renderer::put has taken.
struct InstanceId {
    std::uint32_t value = 0;
};

// A box with its sides square to the axes.
struct Box {
    Vec3 low;
    Vec3 high;
};

// The most boxes a cut's place can be made of; any more are ignored.
constexpr std::size_t kMaxCutBoxes = 16;

// A cut into a view: a place to look into, whatever is in the way.
//
// Along every line of sight, whatever comes before the line first enters the
// place is left out, and from there on everything is drawn as usual: the
// scene's background shows where the line comes to nothing after that. Where
// a line enters the place inside something solid, the solid thing is shown
// cut through, in one flat colour, as in a drawing of a building with a wall
// taken off. A line that never enters the place shows that colour too.
//
// The camera must be outside the place: from inside it there is nothing to
// cut.
//
// The place is either some boxes, or everything beyond a plane, which is how
// what is seen through a doorway is drawn: from wherever the camera is,
// whatever it is inside, and as if the line of sight began at the doorway.
struct Cut {
    // The boxes that between them make up the place. They may touch or
    // overlap.
    std::vector<Box> into;
    // The colour of a solid thing where the cut goes through it, and of
    // everything along a line of sight that never enters the place.
    Color face;
    // Or the plane the place is beyond: what is `from` or more along
    // `toward`, in the scene's units. The boxes are not looked at if there is
    // one.
    struct Plane {
        Vec3 toward;
        float from = 0.0F;
    };
    std::optional<Plane> beyond;
};

// One picture of a world, of the instances the renderer keeps.
//
// They are drawn in groups:
//
// - Solids: solid things. Each mesh must be closed, with no holes in its
//   skin, for a cut to tell where it goes through one; they may touch and
//   overlap one another freely.
// - Others: anything else, a mesh that is not closed, or that should not show
//   a cut face. A cut takes away what is in front of it all the same.
// - Whole: things that no cut into a place's boxes takes anything away from.
//   A cut beyond a plane takes away what is in front of it, as of the others.
// - Ground: the surface of the ground, sheets with the ground on one side of
//   them and air on the other, seen only from the air's side. A cut takes
//   away what is in front of it, as it does of anything.
// - Buried: the ground that those are the surface of, as closed shapes.
//   Never drawn: only there for a cut to tell when it goes through the
//   ground.
// - Doorways: wherever one is drawn, what is seen through it shows, which is
//   the scene's `through`; or the background, if there is none. They are cut
//   like the world.
struct View {
    // Which instances it draws: those that have this bit, from 0 to 31,
    // among their views.
    std::uint32_t seen = 0;
    // How each size of block of the ground turns into its far form, by its
    // ring: see Instance::ring. No more than kMostRings.
    std::vector<FarForm> rings;
    // With no cut, a view is all of the above as any renderer would draw it.
    std::optional<Cut> cut;
    // Set when the camera is in the ground, and there is no cut: the colour
    // of the ground's inside. A line of sight shows the world only from
    // where it comes out through the ground's surface into the air, and one
    // that never does shows this.
    std::optional<Color> inside;
};

// How far apart the peaks are in a picture coloured by position.
constexpr float kPositionWave = 8.0F;

struct Camera {
    Vec3 position{0.0F, 0.0F, 10.0F};
    Vec3 target;
    float fov_y_radians = 0.8F;
    float near = 0.1F;
    // A hundred kilometres.
    float far = 100'000.0F;
};

// What is seen through doorways: the same world from another camera, drawn
// first into a picture the size of the scene's. Nothing is seen through the
// doorways in it.
struct Through {
    Camera camera;
    // Where it is measured from, as Scene::origin is.
    std::array<std::int64_t, 3> origin{};
    View view;
    // The doorway it is seen through, as the scene is measured: where a cube
    // from -1 to 1 on every axis is put to fill it. Only what is seen through
    // that part of the picture is drawn; other doorways show the background.
    std::optional<Mat4> doorway;
};

// A colour in linear light, and how much it covers, from 0 to 1, by which it
// is not multiplied.
struct Rgba {
    float r = 1.0F;
    float g = 1.0F;
    float b = 1.0F;
    float a = 1.0F;
};

// A page of the distance fields that glyphs are drawn from is this many
// texels square, and there are at most this many: see
// Renderer::put_field_texels. The same as text/fonts.h has them.
constexpr std::uint32_t kFieldPageTexels = 2048;
constexpr std::uint32_t kFieldPages = 8;

// Something drawn flat over the finished picture of the world: a rectangle
// in one colour, or a glyph of text drawn from its distance field. Measured
// in the picture's pixels from its top left.
struct Quad {
    enum class Kind : std::uint8_t { Fill = 0, Glyph = 1 };
    Kind kind = Kind::Fill;
    float left = 0.0F;
    float top = 0.0F;
    float right = 0.0F;
    float bottom = 0.0F;
    Rgba color;
    // A glyph's field: which page it is on, and its corners there, in texels.
    std::uint32_t page = 0;
    float u0 = 0.0F;
    float v0 = 0.0F;
    float u1 = 0.0F;
    float v1 = 0.0F;
    // A glyph drawn heavier than its outline: its edge moved out this many
    // pixels. And how soft its edge is: it fades over this many pixels more
    // than the one every edge fades over, centred on the edge, eased in and
    // out, and is drawn without the adjustment sharp text has for being
    // blended in linear light. A glyph's outline, shadow and glow are glyphs drawn
    // heavier and softer, under it. Its field reaches only so far
    // (text::Line::reach): past that, the edge and its softness cover the
    // whole box.
    float weight = 0.0F;
    float softness = 0.0F;
};

struct Scene {
    Camera camera;
    // Where the scene is measured from, in whole metres from wherever the
    // program measures that from: only how far it moves between frames
    // matters, which tells how far everything drawn moved.
    std::array<std::int64_t, 3> origin{};
    // Whether the camera jumped here from somewhere else since the last
    // frame, as it does through a portal: nothing seen before is gathered
    // onto this frame.
    bool jumped = false;
    // What is seen through the view's doorways, if anything.
    std::optional<Through> through;
    // What shows where a line of sight comes to nothing: the sky.
    Color background{0.02F, 0.025F, 0.035F};
    // The world is drawn curving down and away from the camera, as the
    // ground of a planet with this radius does, in the scene's units; flat
    // if it is nothing. The curve starts this far from the camera, so that
    // what is near is drawn just where it is.
    float curve_radius = 0.0F;
    float curve_from = 500.0F;
    // Things fade into the background with distance: all but a third of
    // their own colour is gone this far off. Not at all if it is nothing.
    float haze = 0.0F;
    // The way the light travels, from one sun infinitely far away.
    Vec3 light_direction{-0.4F, -1.0F, -0.3F};
    View view;
    // For looking at how things are made: draws the edges of every triangle
    // of the world over the picture, as dark lines, wherever the triangle
    // itself is seen. Not in a view that is cut into.
    bool wires = false;
    // For checking pictures: colours every surface by where it is and by
    // nothing else. Each of red, green and blue goes from 0 to 1 and back
    // along one axis of the scene, every `kPositionWave` units. Shown just
    // as it is drawn, at the picture's size, not brought up by FSR 3.
    bool positions = false;
};

// The most panes a picture can have.
constexpr std::size_t kMostPanes = 4;

// A part of the picture, with the scene drawn in it: where its left and top
// are and how wide and high it is, as shares of the picture's width and
// height. A pane's edges are put on whole pixels, the same for two panes
// that meet, so panes that fill the picture between them leave no gap.
struct Pane {
    float left = 0.0F;
    float top = 0.0F;
    float width = 1.0F;
    float height = 1.0F;
    Scene scene;
};

// A whole picture: scenes side by side, each in a pane of its own, as when
// several play on one screen, and what is drawn over all of it. The panes
// do not overlap, and there are no more than kMostPanes. From one picture
// to the next, a scene is taken to go on from the scene that was in the
// same place among the panes, unless it says it jumped.
struct Picture {
    std::vector<Pane> panes;
    // What is drawn flat over the picture, in order, each over those before.
    std::vector<Quad> overlay;
    // How much of its pane's size, each way, a scene is drawn at, from a
    // third to all of it; FSR 3 brings it up to the pane's size, gathering
    // each frame onto those before it. What is drawn over it is always
    // drawn at the picture's own size.
    float render_scale = 1.0F;
    // How much the world is sharpened after that, from 0 to 1 as AMD's FSR
    // 3 measures it: 1 the most, and each 0.1 down a fifth of a stop less,
    // so that 0 is still a little. 0.8 is what AMD's own sample uses.
    float sharpening = 0.8F;
};

} // namespace render
