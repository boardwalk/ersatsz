#include "interface/events.h"

#include "lua.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace interface {

namespace {

// The fields that scripts get for each kind of event.
enum EventField : std::uint8_t {
    kName = 1U << 0U,
    kText = 1U << 1U,
    kPosition = 1U << 2U, // x and y
    kValue = 1U << 3U,
    kKeys = 1U << 4U, // shift, ctrl and alt
    kPad = 1U << 5U,
    kRepeated = 1U << 6U,
};
struct EventKind {
    std::string_view kind;
    std::string_view type;
    unsigned fields;
};
constexpr std::array kEventKinds{
    EventKind{.kind = "mouse_move", .type = "MouseMove", .fields = kPosition},
    EventKind{.kind = "mouse_down", .type = "MouseDown", .fields = kName | kPosition},
    EventKind{.kind = "mouse_up", .type = "MouseUp", .fields = kName | kPosition},
    EventKind{.kind = "mouse_hide", .type = "MouseHide", .fields = 0U},
    EventKind{.kind = "wheel", .type = "Wheel", .fields = kPosition},
    EventKind{.kind = "key_down", .type = "KeyDown", .fields = 0U | kName | kRepeated | kKeys},
    EventKind{.kind = "key_up", .type = "KeyUp", .fields = 0U | kName | kRepeated | kKeys},
    EventKind{.kind = "pad_down", .type = "PadDown", .fields = kName | kRepeated},
    EventKind{.kind = "pad_up", .type = "PadUp", .fields = kName},
    EventKind{.kind = "pad_axis", .type = "PadAxis", .fields = kName | kValue},
    EventKind{.kind = "action", .type = "Action", .fields = kName | kPad},
    EventKind{.kind = "text", .type = "Text", .fields = kText},
};

const EventKind* find_event_kind(std::string_view kind) {
    const auto* found = std::ranges::find(kEventKinds, kind, &EventKind::kind);
    return found == kEventKinds.end() ? nullptr : found;
}

} // namespace

void push_event(lua_State* L, const Event& event) {
    const EventKind* kind = find_event_kind(event.kind);
    const unsigned fields = kind == nullptr ? 0U : kind->fields;
    lua_createtable(L, 0, 5);
    const auto text = [&](const char* key, const std::string& value) {
        lua_pushlstring(L, value.data(), value.size());
        lua_setfield(L, -2, key);
    };
    const auto number = [&](const char* key, float value) {
        lua_pushnumber(L, static_cast<double>(value));
        lua_setfield(L, -2, key);
    };
    const auto boolean = [&](const char* key, bool value) {
        lua_pushboolean(L, value ? 1 : 0);
        lua_setfield(L, -2, key);
    };
    text("kind", event.kind);
    if ((fields & kName) != 0U) {
        text("name", event.name);
    }
    if ((fields & kText) != 0U) {
        text("text", event.text);
    }
    if ((fields & kPosition) != 0U) {
        number("x", event.x);
        number("y", event.y);
    }
    if ((fields & kValue) != 0U) {
        number("value", event.value);
    }
    if ((fields & kKeys) != 0U) {
        boolean("shift", event.shift);
        boolean("ctrl", event.ctrl);
        boolean("alt", event.alt);
    }
    if ((fields & kPad) != 0U) {
        boolean("pad", event.pad);
    }
    if ((fields & kRepeated) != 0U) {
        boolean("repeated", event.repeated);
    }
}

std::string write_event_types() {
    std::string types;
    for (const EventKind& kind : kEventKinds) {
        types += "export type ";
        types += kind.type;
        types += " = { kind: \"";
        types += kind.kind;
        types += '"';
        const auto field = [&](unsigned which, std::string_view text) {
            if ((kind.fields & which) != 0U) {
                types += text;
            }
        };
        field(kName, ", name: string");
        field(kText, ", text: string");
        field(kPosition, ", x: number, y: number");
        field(kValue, ", value: number");
        field(kKeys, ", shift: boolean, ctrl: boolean, alt: boolean");
        field(kPad, ", pad: boolean");
        field(kRepeated, ", repeated: boolean");
        types += " }\n";
    }
    types += "export type Event =\n";
    for (const EventKind& kind : kEventKinds) {
        types += &kind == kEventKinds.data() ? "    " : "    | ";
        types += kind.type;
        types += '\n';
    }
    return types;
}

} // namespace interface
