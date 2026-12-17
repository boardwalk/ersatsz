#pragma once

#include "text/face.h"
#include "text/field.h"

#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string_view>
#include <thread>
#include <unordered_map>
#include <vector>

namespace text {

// The fields are packed into square pages of this many texels a side, one
// byte a texel, as many pages as it takes up to the most.
constexpr std::uint32_t kPageTexels = 2048;
constexpr std::uint32_t kMostPages = 8;

// Names a face that Fonts::add has read.
using FaceId = std::uint32_t;

// Where a glyph's field is: on which page, its corner and size there in
// texels, and where that corner is from the pen on the baseline, in texels
// of its field (texels_per_em). A glyph with no outline, such as a space,
// has no field: a width of 0.
struct Cell {
    std::uint32_t page = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    int left = 0;
    int top = 0;
};

// Texels of a page that have changed: `width` by `height` of them, a row at a
// time, to go at `x` and `y`.
struct PageChange {
    std::uint32_t page = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> texels;
};

// The faces text is drawn in, and the fields of their glyphs, made the first
// time each is asked for and kept. Making one takes a fraction of a
// millisecond, so the glyphs that most text is made of can be made ahead, on
// another thread.
class Fonts {
public:
    Fonts();
    ~Fonts();
    Fonts(const Fonts&) = delete;
    Fonts& operator=(const Fonts&) = delete;

    // Reads a face from a font, which must outlast these fonts. Nothing if it
    // is not a font that can be read.
    std::optional<FaceId> add(std::span<const std::uint8_t> file);
    [[nodiscard]] const Face& face(FaceId id) const;

    // Starts making the fields of these characters in a face, on a thread of
    // its own, so that they are ready before they are first drawn.
    void make_ahead(FaceId id, std::u32string_view characters);

    // Where a glyph's field at a detail is: made now, if it has not been
    // yet. If every page is full, the glyph has no field, and is not drawn.
    const Cell& cell(FaceId id, std::uint32_t glyph, Detail detail = Detail::Text);

    // What has changed in the pages since this was last asked: the whole of
    // a page that is new, and what has been added to one since.
    std::vector<PageChange> changes();

private:
    struct Page {
        std::vector<std::uint8_t> texels;
        // Fields are put in rows, left to right: where the next goes, and how
        // tall the row it goes in is so far.
        std::uint32_t row_x = 1;
        std::uint32_t row_y = 1;
        std::uint32_t row_height = 0;
        // The part changed since last asked: from the low corner up to, but
        // not including, the high one. Empty when they meet.
        std::uint32_t low_x = 0;
        std::uint32_t low_y = 0;
        std::uint32_t high_x = 0;
        std::uint32_t high_y = 0;
    };
    // A glyph's field that has been made, and its key: see key_of.
    struct Made {
        std::uint64_t key = 0;
        std::optional<Field> field;
    };

    static std::uint64_t key_of(FaceId id, std::uint32_t glyph, Detail detail);
    // Puts a field in a page, and keeps where.
    const Cell& place(std::uint64_t key, const std::optional<Field>& field);
    // Places what the threads have made since this was last done.
    void take_made();

    std::vector<std::unique_ptr<Face>> faces_;
    std::unordered_map<std::uint64_t, Cell> cells_;
    std::vector<Page> pages_;
    bool said_full_ = false;
    // What the threads making fields ahead have made and not yet had placed.
    std::mutex made_lock_;
    std::vector<Made> made_;
    std::vector<std::jthread> makers_;
};

} // namespace text
