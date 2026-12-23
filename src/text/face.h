#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <vector>

// Fonts, the distance fields that glyphs are drawn from, and the layout of
// text. The renderer does the drawing.
namespace text {

// A straight line from a to b, in pixels, with y down.
struct Segment {
    float ax = 0.0F;
    float ay = 0.0F;
    float bx = 0.0F;
    float by = 0.0F;
};

// Curves are split into segments. Positions are relative to the pen on the
// baseline. The box includes its left and top but not its right and bottom.
struct Outline {
    std::vector<Segment> segments;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
};

// A TrueType or OpenType font. Safe to use from any thread.
class Face {
public:
    // `file` must outlive the face. Returns null if it is not a font.
    static std::unique_ptr<Face> read(std::span<const std::uint8_t> file);

    ~Face();
    Face(const Face&) = delete;
    Face& operator=(const Face&) = delete;

    // Returns 0 if the font does not have the character.
    [[nodiscard]] std::uint32_t find_glyph(char32_t character) const;

    // These are all in ems. The descent is negative.
    [[nodiscard]] float get_advance(std::uint32_t glyph) const;
    [[nodiscard]] float get_kerning(std::uint32_t left, std::uint32_t right) const;

    [[nodiscard]] float get_ascent() const;
    [[nodiscard]] float get_descent() const;
    [[nodiscard]] float get_line_gap() const;

    // Returns nothing for empty glyphs, such as a space.
    [[nodiscard]] std::optional<Outline> make_outline(std::uint32_t glyph, float per_em) const;

private:
    struct Font;
    explicit Face(std::unique_ptr<Font> font);
    std::unique_ptr<Font> font_;
};

} // namespace text
