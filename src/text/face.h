#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// Text: typefaces, the distance fields their glyphs are drawn from, and lines
// of text laid out from them. Nothing here draws; the client hands what this
// makes to the renderer.
namespace text {

// A straight piece of a glyph's outline, from a to b, in pixels with y down.
struct Segment {
    float ax = 0.0F;
    float ay = 0.0F;
    float bx = 0.0F;
    float by = 0.0F;
};

// A glyph's outline at some size: its curves cut into short straight pieces,
// measured from the pen on the baseline; and the whole pixels its outline
// covers, the left and top inclusive and the right and bottom not.
struct Outline {
    std::vector<Segment> segments;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

// One typeface, read from a TrueType or OpenType font. It reads the file
// where it is, which must outlast it. Every call may be made from any thread.
class Face {
public:
    // Nothing if `file` is not a font this can read.
    static std::unique_ptr<Face> read(std::span<const std::uint8_t> file);

    ~Face();
    Face(const Face&) = delete;
    Face& operator=(const Face&) = delete;

    // The glyph that draws a character; or 0, the face's own sign for a
    // character it does not have.
    [[nodiscard]] std::uint32_t glyph(char32_t character) const;

    // In ems: how far a glyph moves the pen on, and how much further, or
    // less far, when `right` follows `left`.
    [[nodiscard]] float advance(std::uint32_t glyph) const;
    [[nodiscard]] float kerning(std::uint32_t left, std::uint32_t right) const;

    // In ems: how far the face's letters reach above the baseline and below
    // it (a negative number), and the gap it asks for between lines.
    [[nodiscard]] float ascent() const;
    [[nodiscard]] float descent() const;
    [[nodiscard]] float line_gap() const;

    // The glyph's outline, at `per_em` pixels to the em. Nothing for a glyph
    // that has none, such as a space.
    [[nodiscard]] std::optional<Outline> outline(std::uint32_t glyph, float per_em) const;

private:
    struct Font;
    explicit Face(std::unique_ptr<Font> font);
    std::unique_ptr<Font> font_;
};

} // namespace text
