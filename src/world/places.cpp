#include "world/places.h"

#include "world/made_dungeon.h"
#include "world/pieces.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace world {

namespace {

// What the text of places and of a player begins with, and which way of
// writing them it is.
constexpr std::string_view kPlacesHeading = "ersatsz-places";
constexpr std::string_view kPlayerHeading = "ersatsz-player";
constexpr std::uint32_t kWritten = 1;
constexpr std::uint32_t kPlayerWritten = 3;
constexpr std::string_view kUnlockedHeading = "ersatsz-locks";
constexpr std::uint32_t kUnlockedWritten = 1;

// The ids of a site's locks and groups: its number, and which of them.
constexpr std::uint64_t id_of(std::uint32_t number, std::size_t which) {
    return (std::uint64_t{number} << 16U) | which;
}

// Whether two squares overlap, seen from above: each from `low`, the far
// side not in it.
bool overlap(Cell a_low, Cell a_high, Cell b_low, Cell b_high) {
    return a_low.x < b_high.x && b_low.x < a_high.x && a_low.z < b_high.z && b_low.z < a_high.z;
}

bool overlap(const Box& box, Cell low, Cell high) {
    return overlap(box.low, box.low + box.size, low, high);
}

// The cells a piece takes up, seen from above: from its lowest corner to
// the one past its highest.
Box cells_of(const Piece& piece) {
    const Bounds over = bounds(piece);
    const Cell low = cell_of(over.low);
    const Cell high = cell_of(moved(over.low, over.size)) + Cell(1, 0, 1);
    return {.low = {low.x, 0, low.z}, .size = {high.x - low.x, 0, high.z - low.z}};
}

Box joined(const Box& a, const Box& b) {
    const Cell low = {std::min(a.low.x, b.low.x), 0, std::min(a.low.z, b.low.z)};
    const Cell high = {std::max(a.low.x + a.size.x, b.low.x + b.size.x), 0,
                       std::max(a.low.z + a.size.z, b.low.z + b.size.z)};
    return {.low = low, .size = high - low};
}

// Text, written: words and numbers with a space between.
class Writer {
public:
    void word(std::string_view word) {
        if (!text_.empty() && text_.back() != '\n') {
            text_ += ' ';
        }
        text_ += word;
    }
    void line() {
        text_ += '\n';
    }
    void number(std::int64_t value) {
        word(std::to_string(value));
    }
    void whole(std::uint64_t value) {
        word(std::to_string(value));
    }
    // A float, in as many figures as read it back exactly.
    void real(float value) {
        std::array<char, 32> text{};
        std::snprintf(text.data(), text.size(), "%.9g", static_cast<double>(value));
        word(text.data());
    }
    void cell(Cell cell) {
        number(cell.x);
        number(cell.y);
        number(cell.z);
    }
    void box(const Box& box) {
        cell(box.low);
        cell(box.size);
    }
    void position(const Position& position) {
        number(position.sector.x);
        number(position.sector.y);
        number(position.sector.z);
        real(position.offset.x);
        real(position.offset.y);
        real(position.offset.z);
    }
    // How many there are, and each of them.
    template <typename Each> void list(const std::vector<Each>& each) {
        whole(each.size());
        for (const Each one : each) {
            if constexpr (std::is_signed_v<Each>) {
                number(one);
            } else {
                whole(one);
            }
        }
    }
    [[nodiscard]] std::string text() && {
        return std::move(text_);
    }

private:
    std::string text_;
};

// Text, read back: words and numbers, anything between them that is
// space. Once anything is not as it should be, nothing more is read.
class Reader {
public:
    explicit Reader(std::string_view text) : text_(text) {}

    [[nodiscard]] bool good() const {
        return good_;
    }

    std::string_view word() {
        while (at_ < text_.size() && is_space(text_[at_])) {
            ++at_;
        }
        const std::size_t from = at_;
        while (at_ < text_.size() && !is_space(text_[at_])) {
            ++at_;
        }
        if (from == at_) {
            good_ = false;
        }
        return text_.substr(from, at_ - from);
    }
    void expect(std::string_view expected) {
        if (word() != expected) {
            good_ = false;
        }
    }
    template <typename Number> Number number() {
        const std::string_view text = word();
        Number value{};
        const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
        if (error != std::errc() || end != text.data() + text.size()) {
            good_ = false;
        }
        return value;
    }
    float real() {
        const std::string text(word());
        char* end = nullptr;
        const float value = std::strtof(text.c_str(), &end);
        if (text.empty() || end != text.c_str() + text.size()) {
            good_ = false;
        }
        return value;
    }
    Cell cell() {
        const auto x = number<std::int32_t>();
        const auto y = number<std::int32_t>();
        const auto z = number<std::int32_t>();
        return {x, y, z};
    }
    Box box() {
        const Cell low = cell();
        const Cell size = cell();
        return {.low = low, .size = size};
    }
    Position position() {
        Position position;
        position.sector.x = number<std::int32_t>();
        position.sector.y = number<std::int32_t>();
        position.sector.z = number<std::int32_t>();
        position.offset.x = real();
        position.offset.y = real();
        position.offset.z = real();
        return position;
    }
    // How many of something follow: no more than could be there.
    std::size_t count() {
        const auto count = number<std::size_t>();
        if (count > text_.size()) {
            good_ = false;
            return 0;
        }
        return count;
    }

private:
    static bool is_space(char c) {
        return c == ' ' || c == '\n' || c == '\t' || c == '\r';
    }

    std::string_view text_;
    std::size_t at_ = 0;
    bool good_ = true;
};

PlacedSite made(std::uint32_t number, const Placement& placement) {
    const Site& site = placement.site;
    PlacedSite placed;
    placed.number = number;
    placed.placement = placement;
    placed.dungeon = made_site(site, placement.seed).dungeon;
    for (std::size_t lock = 0; lock < placed.dungeon.locks.size(); ++lock) {
        placed.dungeon.locks.at(lock).id = id_of(number, lock);
    }
    placed.hole = cutting_air(site.envelope, site.cutting);
    placed.extent = site_extent(site);
    for (auto& [chunk, pieces] : by_chunk(placed.dungeon.pieces)) {
        Box over = cells_of(pieces.front());
        for (const Piece& piece : pieces) {
            over = joined(over, cells_of(piece));
        }
        placed.groups.push_back({
            .id = id_of(number, placed.groups.size()),
            .over = over,
            .pieces = std::move(pieces),
        });
    }
    return placed;
}

} // namespace

const PlacedSite& Places::add(const Placement& placement) {
    const auto number = static_cast<std::uint32_t>(sites_.size() + 1);
    return sites_.emplace_back(made(number, placement));
}

PlacedNear Places::near(Cell low, Cell high) const {
    PlacedNear nearby;
    for (const PlacedSite& site : sites_) {
        if (!overlap(site.extent, low, high)) {
            continue;
        }
        for (const PlacedSite::Group& group : site.groups) {
            if (overlap(group.over, low, high)) {
                nearby.groups.push_back(&group);
            }
        }
        for (const Portal& portal : site.dungeon.portals) {
            if (overlap(portal_reach(portal), low, high)) {
                nearby.portals.push_back(portal);
            }
        }
        for (const Lock& lock : site.dungeon.locks) {
            const Cell key = cell_of(lock.key);
            if (overlap(lock.door, low, high) || overlap(key, key + Cell(1, 0, 1), low, high)) {
                nearby.locks.push_back(lock);
            }
        }
    }
    return nearby;
}

std::vector<Box> Places::extents() const {
    std::vector<Box> extents;
    extents.reserve(sites_.size());
    for (const PlacedSite& site : sites_) {
        extents.push_back(site.extent);
    }
    return extents;
}

std::vector<Box> Places::marks() const {
    std::vector<Box> marks;
    for (const PlacedSite& site : sites_) {
        for (const Box& mark : site_marks(site.placement.site)) {
            marks.push_back(mark);
        }
    }
    return marks;
}

std::string Places::written() const {
    Writer out;
    out.word(kPlacesHeading);
    out.whole(kWritten);
    out.line();
    out.word("sites");
    out.whole(sites_.size());
    out.line();
    for (const PlacedSite& placed : sites_) {
        const Site& site = placed.placement.site;
        const Cutting& cutting = site.cutting;
        out.word("site");
        out.whole(placed.placement.seed);
        out.box(site.envelope);
        out.number(cutting.length);
        out.number(cutting.top);
        out.list(cutting.rims);
        out.number(cutting.back);
        out.cell(cutting.out);
        out.number(cutting.plinth_bottom);
        out.position(cutting.approach);
        out.whole(site.tower.size());
        for (const Box& box : site.tower) {
            out.box(box);
        }
        out.line();
    }
    return std::move(out).text();
}

std::optional<Places> Places::read(std::string_view text) {
    Reader in(text);
    in.expect(kPlacesHeading);
    if (in.number<std::uint32_t>() != kWritten) {
        return std::nullopt;
    }
    in.expect("sites");
    const std::size_t count = in.count();
    Places places;
    for (std::size_t at = 0; at < count && in.good(); ++at) {
        in.expect("site");
        Placement placement;
        placement.seed = in.number<std::uint64_t>();
        Site& site = placement.site;
        Cutting& cutting = site.cutting;
        site.envelope = in.box();
        cutting.length = in.number<std::int32_t>();
        cutting.top = in.number<std::int32_t>();
        cutting.rims.resize(in.count());
        for (std::int32_t& rim : cutting.rims) {
            rim = in.number<std::int32_t>();
        }
        cutting.back = in.number<std::int32_t>();
        cutting.out = in.cell();
        cutting.plinth_bottom = in.number<std::int32_t>();
        cutting.approach = in.position();
        site.tower.resize(in.count());
        for (Box& box : site.tower) {
            box = in.box();
        }
        if (!in.good()) {
            return std::nullopt;
        }
        try {
            places.add(placement);
        } catch (const std::exception&) {
            // A site its dungeon cannot be made in, as a newer rule has it.
            return std::nullopt;
        }
    }
    if (!in.good()) {
        return std::nullopt;
    }
    return places;
}

std::string written(const Player& player) {
    Writer out;
    out.word(kPlayerHeading);
    out.whole(kPlayerWritten);
    out.line();
    out.word("number");
    out.whole(player.number);
    out.line();
    out.word("start");
    out.position(player.start);
    out.line();
    out.word("sites");
    out.list(player.sites);
    out.line();
    out.word("entered");
    out.whole(player.entered);
    out.line();
    out.word("done");
    out.whole(player.done);
    out.line();
    out.word("feet");
    out.whole(player.feet ? 1 : 0);
    if (player.feet) {
        out.position(*player.feet);
    }
    out.line();
    out.word("keys");
    out.list(player.keys);
    out.line();
    // Where they have been, a line for each stay: where, since, how long.
    out.word("trail");
    out.whole(player.trail.played);
    out.whole(player.trail.stays.size());
    out.line();
    for (const Stay& stay : player.trail.stays) {
        out.cell(stay.at);
        out.whole(stay.since);
        out.whole(stay.seconds);
        out.line();
    }
    return std::move(out).text();
}

std::optional<Player> read_player(std::string_view text) {
    Reader in(text);
    in.expect(kPlayerHeading);
    const auto version = in.number<std::uint32_t>();
    if (version < 1 || version > kPlayerWritten) {
        return std::nullopt;
    }
    Player player;
    in.expect("number");
    player.number = in.number<std::uint64_t>();
    in.expect("start");
    player.start = in.position();
    in.expect("sites");
    player.sites.resize(in.count());
    for (std::uint32_t& site : player.sites) {
        site = in.number<std::uint32_t>();
    }
    if (version >= 2) {
        in.expect("entered");
        player.entered = in.number<std::size_t>();
    }
    in.expect("done");
    player.done = in.number<std::size_t>();
    if (version < 2) {
        player.entered = player.done;
    }
    in.expect("feet");
    if (in.number<std::uint32_t>() == 1) {
        player.feet = in.position();
    }
    const auto ids = [&in](std::string_view name, std::vector<std::uint64_t>& read) {
        in.expect(name);
        read.resize(in.count());
        for (std::uint64_t& id : read) {
            id = in.number<std::uint64_t>();
        }
    };
    ids("keys", player.keys);
    if (version < 3) {
        // The doors they had opened, when doors were a player's own.
        std::vector<std::uint64_t> doors;
        ids("doors", doors);
    }
    if (version >= 2) {
        in.expect("trail");
        player.trail.played = in.number<std::uint32_t>();
        player.trail.stays.resize(in.count());
        for (Stay& stay : player.trail.stays) {
            stay.at = in.cell();
            stay.since = in.number<std::uint32_t>();
            stay.seconds = in.number<std::uint32_t>();
            if (stay.since + std::uint64_t{stay.seconds} > player.trail.played) {
                return std::nullopt;
            }
        }
    }
    if (!in.good() || player.done > player.sites.size() || player.entered > player.sites.size() ||
        player.done > player.entered) {
        return std::nullopt;
    }
    return player;
}

std::string written(const Unlocked& unlocked) {
    Writer out;
    out.word(kUnlockedHeading);
    out.whole(kUnlockedWritten);
    out.line();
    out.word("taken");
    out.list(unlocked.taken);
    out.line();
    out.word("opened");
    out.list(unlocked.opened);
    out.line();
    return std::move(out).text();
}

std::optional<Unlocked> read_unlocked(std::string_view text) {
    Reader in(text);
    in.expect(kUnlockedHeading);
    if (in.number<std::uint32_t>() != kUnlockedWritten) {
        return std::nullopt;
    }
    Unlocked unlocked;
    const auto ids = [&in](std::string_view name, std::vector<std::uint64_t>& read) {
        in.expect(name);
        read.resize(in.count());
        for (std::uint64_t& id : read) {
            id = in.number<std::uint64_t>();
        }
    };
    ids("taken", unlocked.taken);
    ids("opened", unlocked.opened);
    if (!in.good()) {
        return std::nullopt;
    }
    return unlocked;
}

} // namespace world
