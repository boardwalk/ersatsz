#include "text/fonts.h"

#include "logging/logging.h"

#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <string>
#include <utility>

namespace text {

namespace {

const logging::Tag kLog("text");

} // namespace

Fonts::Fonts() = default;

Fonts::~Fonts() {
    // The threads use the faces, so stop them first.
    threads_.clear();
}

std::optional<FaceId> Fonts::add(std::span<const std::uint8_t> file) {
    std::unique_ptr<Face> face = Face::read(file);
    if (face == nullptr) {
        return std::nullopt;
    }
    faces_.push_back(std::move(face));
    return static_cast<FaceId>(faces_.size() - 1);
}

const Face& Fonts::get_face(FaceId id) const {
    return *faces_.at(id);
}

std::uint64_t Fonts::make_key(FaceId id, std::uint32_t glyph, Detail detail) {
    return (static_cast<std::uint64_t>(id) << 33U) |
           (static_cast<std::uint64_t>(detail == Detail::Display ? 1U : 0U) << 32U) | glyph;
}

void Fonts::prepare_glyphs(FaceId id, std::u32string_view characters) {
    const Face* face = faces_.at(id).get();
    threads_.emplace_back(
        [this, id, face, wanted = std::u32string(characters)](const std::stop_token& stop) {
            for (const char32_t character : wanted) {
                if (stop.stop_requested()) {
                    return;
                }
                const std::uint32_t glyph = face->find_glyph(character);
                FinishedField made{
                    .key = make_key(id, glyph, Detail::Text),
                    .field = make_field(*face, glyph, Detail::Text),
                };
                const std::scoped_lock lock(finished_mutex_);
                finished_.push_back(std::move(made));
            }
        });
}

const Cell& Fonts::get_cell(FaceId id, std::uint32_t glyph, Detail detail) {
    const std::uint64_t key = make_key(id, glyph, detail);
    if (const auto found = cells_.find(key); found != cells_.end()) {
        return found->second;
    }
    add_finished_fields();
    if (const auto found = cells_.find(key); found != cells_.end()) {
        return found->second;
    }
    return add_field(key, make_field(*faces_.at(id), glyph, detail));
}

void Fonts::add_finished_fields() {
    std::vector<FinishedField> made;
    {
        const std::scoped_lock lock(finished_mutex_);
        made.swap(finished_);
    }
    for (const FinishedField& one : made) {
        // The main thread may have needed it earlier.
        if (!cells_.contains(one.key)) {
            add_field(one.key, one.field);
        }
    }
}

const Cell& Fonts::add_field(std::uint64_t key, const std::optional<Field>& field) {
    Cell cell;
    if (!field) {
        return cells_[key] = cell;
    }
    const auto width = static_cast<std::uint32_t>(field->width);
    const auto height = static_cast<std::uint32_t>(field->height);
    // An empty texel around each field keeps neighbours from showing.
    Page* page = pages_.empty() ? nullptr : &pages_.back();
    if (page != nullptr && page->row_x + width + 1 > kPageTexels) {
        page->row_x = 1;
        page->row_y += page->row_height + 1;
        page->row_height = 0;
    }
    if (page == nullptr || page->row_y + height + 1 > kPageTexels) {
        if (pages_.size() == kMaxPages) {
            if (!was_full_logged_) {
                logging::log_warning(kLog,
                                     "the pages for glyphs are full; new glyphs are not drawn");
                was_full_logged_ = true;
            }
            return cells_[key] = cell;
        }
        page = &pages_.emplace_back();
        page->texels.assign(static_cast<std::size_t>(kPageTexels) * kPageTexels, 0);
        page->high_x = kPageTexels;
        page->high_y = kPageTexels;
    }
    cell = {
        .page = static_cast<std::uint32_t>(pages_.size() - 1),
        .x = page->row_x,
        .y = page->row_y,
        .width = width,
        .height = height,
        .left = field->left,
        .top = field->top,
    };
    for (std::uint32_t row = 0; row < height; ++row) {
        const auto from = field->texels.begin() + (static_cast<std::ptrdiff_t>(row) * width);
        std::copy(from, from + width,
                  page->texels.begin() + (static_cast<std::ptrdiff_t>(cell.y + row) * kPageTexels) +
                      cell.x);
    }
    if (page->low_x >= page->high_x || page->low_y >= page->high_y) {
        page->low_x = cell.x;
        page->low_y = cell.y;
        page->high_x = cell.x + width;
        page->high_y = cell.y + height;
    } else {
        page->low_x = std::min(page->low_x, cell.x);
        page->low_y = std::min(page->low_y, cell.y);
        page->high_x = std::max(page->high_x, cell.x + width);
        page->high_y = std::max(page->high_y, cell.y + height);
    }
    page->row_x += width + 1;
    page->row_height = std::max(page->row_height, height);
    return cells_[key] = cell;
}

std::vector<PageChange> Fonts::take_changes() {
    add_finished_fields();
    std::vector<PageChange> changes;
    for (std::size_t index = 0; index < pages_.size(); ++index) {
        Page& page = pages_[index];
        if (page.low_x >= page.high_x || page.low_y >= page.high_y) {
            continue;
        }
        PageChange change{
            .page = static_cast<std::uint32_t>(index),
            .x = page.low_x,
            .y = page.low_y,
            .width = page.high_x - page.low_x,
            .height = page.high_y - page.low_y,
            .texels = {},
        };
        change.texels.reserve(static_cast<std::size_t>(change.width) * change.height);
        for (std::uint32_t row = change.y; row < change.y + change.height; ++row) {
            const auto from =
                page.texels.begin() + (static_cast<std::ptrdiff_t>(row) * kPageTexels) + change.x;
            change.texels.insert(change.texels.end(), from, from + change.width);
        }
        changes.push_back(std::move(change));
        page.low_x = 0;
        page.low_y = 0;
        page.high_x = 0;
        page.high_y = 0;
    }
    return changes;
}

} // namespace text
