#include "look_checks.h"

#include "expect.h"
#include "game/object_messages.h"
#include "sim/object.h"

#include <optional>
#include <string_view>

namespace simcheck {

bool check_looks() {
    Expect expect;
    const sim::Kinds kinds = game::load_kinds();
    const auto get_look = [&](std::string_view kind, const sim::Values& values = {}) {
        const auto found = kinds.find(kind);
        return found != kinds.end() ? found->second->get_look(values) : std::nullopt;
    };
    const world::Vec3 box(0.5F, 3.0F, 2.0F);
    const std::optional<sim::Look> door = get_look("door", {{"box", box}, {"lock", 1.0}});
    const std::optional<sim::Look> key = get_look("key", {{"lock", 1.0}});
    const std::optional<sim::Look> other_key = get_look("key", {{"lock", 2.0}});
    expect(door && door->parts.size() == 1 && door->parts.front().size == box &&
               door->parts.front().middle == box * 0.5F,
           "a door does not look as large as it is");
    expect(door && key && other_key && key->parts.front().color == door->parts.front().color &&
               key->parts.front().color != other_key->parts.front().color,
           "a key does not have the colour of its own door only");
    const std::optional<sim::Look> character = get_look("character");
    const std::optional<sim::Look> baddie = get_look("baddie");
    expect(character && baddie && character->parts.size() == 2 && character->parts != baddie->parts,
           "a baddie does not look different from a character");
    // A script is asked again only if a value that it read has changed.
    expect(door && sim::is_look_current(*door, {{"box", box}, {"lock", 1.0}, {"site", 3.0}}) &&
               !sim::is_look_current(*door, {{"box", box}, {"lock", 2.0}}) &&
               !sim::is_look_current(*door, {{"box", box}}),
           "a door's look does not depend on just its box and its lock");
    expect(baddie && sim::is_look_current(*baddie, {{"attack", 12.0}}),
           "a baddie's look depends on values that it does not use");
    const std::optional<sim::Look> hurt = get_look("baddie", {{"health", 10.0}});
    const std::optional<sim::Look> dead = get_look("baddie", {{"health", 0.0}});
    expect(baddie && hurt && dead && hurt->parts == baddie->parts && dead->parts != baddie->parts,
           "a dead baddie does not look different from a living one");
    expect(!get_look("spawner"), "a spawner has a look, so no marker shows it");
    return expect.is_good();
}

} // namespace simcheck
