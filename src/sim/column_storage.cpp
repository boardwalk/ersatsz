#include "sim/objects.h"

#include <algorithm>
#include <map>
#include <memory>
#include <ranges>
#include <utility>

namespace sim {

namespace {

// Contents stay stored after a column wakes, so that a simulation restored to
// an earlier tick loads the same ones.
class MemoryStorage final : public ColumnStorage {
public:
    [[nodiscard]] ColumnContents load(world::Sector column) override {
        const auto found = columns_.find(column);
        return found == columns_.end()
                   ? ColumnContents{.column = column, .values = {}, .objects = {}}
                   : found->second;
    }

    void save(ColumnContents contents, bool replace) override {
        ColumnContents& existing = columns_[contents.column];
        if (replace) {
            existing = std::move(contents);
            return;
        }
        existing.column = contents.column;
        existing.objects.append_range(std::views::as_rvalue(contents.objects));
        std::ranges::sort(existing.objects, {}, &Object::id);
    }

private:
    std::map<world::Sector, ColumnContents> columns_;
};

class EmptyStorage final : public ColumnStorage {
public:
    [[nodiscard]] ColumnContents load(world::Sector column) override {
        return {.column = column, .values = {}, .objects = {}};
    }
    void save(ColumnContents /*contents*/, bool /*replace*/) override {}
};

} // namespace

std::unique_ptr<ColumnStorage> make_memory_storage() {
    return std::make_unique<MemoryStorage>();
}

ColumnStorage& get_empty_storage() {
    static EmptyStorage nobody;
    return nobody;
}

} // namespace sim
