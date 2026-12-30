--!strict
-- The types of require("@host"), for the type checker and for editors.
-- `ersatsz-luaucheck --write` generates this file from src/interface.
-- docs/interface.md explains the functions.

local types = require("@sim")

-- An object in the world, as the scripts of kinds see others. It can only be read in `frame`.
export type Object = types.Object
-- `x` and `y` are in points, at the top of the object. `distance` is from the
-- character, in metres. It is `hidden` behind something solid.
export type InView = { object: Object, x: number, y: number, distance: number, hidden: boolean }

-- {r, g, b, a} from 0 to 1, in sRGB. `a` is 1 if it is left out.
export type Color = { number }
-- Effects under text. Sizes are in points.
export type Outline = { color: Color, width: number? }
export type Shadow = { color: Color, x: number?, y: number?, softness: number? }
export type Glow = { color: Color, width: number? }
export type Effects = { outline: Outline?, shadow: Shadow?, glow: Glow? }

-- Changes how an object is drawn. `tint` is mixed in, with `a` as how much.
export type Style = { tint: Color? }

-- Information from the game: see src/interface/facts.h.
export type LocalPlayer = {
    character: number,
    left: number,
    top: number,
    width: number,
    height: number,
    has_device: boolean,
}
export type Menu = {
    told: string,
    busy: boolean,
    address: string,
}
export type Character = {
    number: number,
    name: string,
    done: number,
    played: number,
    playing: boolean,
}
export type Joining = {
    device: string,
    told: string,
    page: string,
    busy: boolean,
    account: string,
    name: string,
    accounts: { string },
    characters: { Character },
}
export type Attribute = {
    name: string,
    value: string,
}
export type HeldObject = {
    id: number,
    kind: string,
    carrying: { Attribute },
}
export type Inventory = {
    whose: string,
    character: number,
    objects: { HeldObject },
}
export type Bound = {
    label: string,
    way: string,
    shared: string,
    needed: boolean,
}
export type DeviceBindings = {
    label: string,
    changed: boolean,
    bound: { Bound },
}
export type Control = {
    layer: string,
    name: string,
    title: string,
    help: string,
    keyboard: DeviceBindings,
    gamepad: DeviceBindings,
}
export type ControlGroup = {
    name: string,
    help: string,
    controls: { Control },
}
export type Listening = {
    prompt: string,
    left: number,
}
export type Controls = {
    device: string,
    told: string,
    groups: { ControlGroup },
    listening: Listening?,
}
export type Timing = {
    fps: number,
    drawing_ms: number,
    gpu_ms: number,
    screen_ms: number,
    tick_ms: number,
}
export type Facts = {
    frame: number,
    seconds: number,
    status: { string },
    players: { LocalPlayer },
    menu: Menu?,
    joining: Joining?,
    inventory: Inventory?,
    may_add_player: boolean,
    may_leave: boolean,
    controls: Controls?,
    timing: Timing?,
}

-- Requests to the game: see src/interface/requests.h.
export type Request =
    | { what: "play" }
    | { what: "quit" }
    | { what: "leave_game" }
    | { what: "host_server", address: string }
    | { what: "connect", address: string }
    | { what: "cancel" }
    | { what: "add_player" }
    | { what: "show_login_page" }
    | { what: "use_saved_login", name: string }
    | { what: "log_in", name: string, password: string, remember: boolean }
    | { what: "create_account" }
    | { what: "join", character: number }
    | { what: "show_name_page" }
    | { what: "join_new", name: string }
    | { what: "go_back" }
    | { what: "stay_out" }
    | { what: "show_controls" }
    | { what: "close_controls" }
    | { what: "bind", layer: string, name: string, device: string, which: number }
    | { what: "stop_binding" }
    | { what: "set_way", layer: string, name: string, device: string, which: number, way: string }
    | { what: "unbind", layer: string, name: string, device: string, which: number }
    | { what: "reset_control", layer: string, name: string, device: string }
    | { what: "reset_controls", device: string }
    | { what: "swap_sticks" }
    | { what: "use_object", id: number }
    | { what: "drop_object", id: number }
    | { what: "close_inventory" }

-- Events from the player's devices.
export type MouseMove = { kind: "mouse_move", x: number, y: number }
export type MouseDown = { kind: "mouse_down", name: string, x: number, y: number }
export type MouseUp = { kind: "mouse_up", name: string, x: number, y: number }
export type Wheel = { kind: "wheel", x: number, y: number }
export type KeyDown = { kind: "key_down", name: string, shift: boolean, ctrl: boolean, alt: boolean, repeated: boolean }
export type KeyUp = { kind: "key_up", name: string, shift: boolean, ctrl: boolean, alt: boolean, repeated: boolean }
export type PadDown = { kind: "pad_down", name: string, repeated: boolean }
export type PadUp = { kind: "pad_up", name: string }
export type PadAxis = { kind: "pad_axis", name: string, value: number }
export type Action = { kind: "action", name: string, pad: boolean }
export type Text = { kind: "text", text: string }
export type Event =
    MouseMove
    | MouseDown
    | MouseUp
    | Wheel
    | KeyDown
    | KeyUp
    | PadDown
    | PadUp
    | PadAxis
    | Action
    | Text

-- The table that the entry script returns.
export type Entry = {
    frame: (facts: Facts, width: number, height: number) -> (),
    event: ((event: Event) -> boolean)?,
}

export type Host = {
    fill: (left: number, top: number, right: number, bottom: number, color: Color) -> (),
    draw_text: (x: number, baseline: number, words: string, size: number, color: Color, effects: Effects?) -> number,
    measure: (words: string, size: number) -> number,
    get_metrics: (size: number) -> (number, number),
    clip: (left: number, top: number, right: number, bottom: number) -> (),
    unclip: () -> (),
    set_text_input: (wanted: boolean) -> (),
    get_object: (id: number) -> Object,
    get_objects_in_view: (character: Object, reach: number) -> { InView },
    add_style: (character: Object, object: Object, style: Style) -> (),
    request: (asked: Request) -> (),
}

return (nil :: any) :: Host
