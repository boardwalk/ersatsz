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

// Fields are packed into square pages.
constexpr std::uint32_t kPageTexels = 2048;
constexpr std::uint32_t kMaxPages = 8;

using FaceId = std::uint32_t;

// The place of a field on a page, in texels. The width is 0 for empty glyphs.
// `left` and `top` are relative to the pen on the baseline.
struct Cell {
    std::uint32_t page = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    int left = 0;
    int top = 0;
};

// Texels to copy to the page at x and y.
struct PageChange {
    std::uint32_t page = 0;
    std::uint32_t x = 0;
    std::uint32_t y = 0;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> texels;
};

// Makes the fields of glyphs when they are first needed, and keeps them.
class Fonts {
public:
    Fonts();
    ~Fonts();
    Fonts(const Fonts&) = delete;
    Fonts& operator=(const Fonts&) = delete;

    // `file` must outlive this. Returns nothing if it is not a font.
    std::optional<FaceId> add(std::span<const std::uint8_t> file);
    [[nodiscard]] const Face& get_face(FaceId id) const;

    // Makes the fields on another thread, before they are needed.
    void prepare_glyphs(FaceId id, std::u32string_view characters);

    // Returns an empty cell if all pages are full.
    const Cell& get_cell(FaceId id, std::uint32_t glyph, Detail detail = Detail::Text);

    // Returns the changes since the last call.
    std::vector<PageChange> take_changes();

private:
    struct Page {
        std::vector<std::uint8_t> texels;
        // The next free place, and the height of the row so far.
        std::uint32_t row_x = 1;
        std::uint32_t row_y = 1;
        std::uint32_t row_height = 0;
        // The box of texels that have changed.
        std::uint32_t low_x = 0;
        std::uint32_t low_y = 0;
        std::uint32_t high_x = 0;
        std::uint32_t high_y = 0;
    };
    struct FinishedField {
        std::uint64_t key = 0;
        std::optional<Field> field;
    };

    static std::uint64_t make_key(FaceId id, std::uint32_t glyph, Detail detail);
    const Cell& add_field(std::uint64_t key, const std::optional<Field>& field);
    void add_finished_fields();

    std::vector<std::unique_ptr<Face>> faces_;
    std::unordered_map<std::uint64_t, Cell> cells_;
    std::vector<Page> pages_;
    bool was_full_logged_ = false;
    std::mutex finished_mutex_;
    std::vector<FinishedField> finished_;
    std::vector<std::jthread> threads_;
};

} // namespace text
