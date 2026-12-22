--!strict
-- What require("@host") gives the interface's scripts, for the type checker
-- and for editors. Written by `ersatsz-luaucheck --write` from
-- src/interface/host.cpp and host.h: change it there.

-- A colour as it is picked, {r, g, b, a}, each from 0 to 1; a is 1 if it is
-- left out.
export type Color = { number }
-- What host.text may draw under a line of text, with sizes in points.
export type Outline = { color: Color, width: number? }
export type Shadow = { color: Color, x: number?, y: number?, softness: number? }
export type Glow = { color: Color, width: number? }
export type Effects = { outline: Outline?, shadow: Shadow?, glow: Glow? }

-- What the client says of how things stand: Facts, and what it is made of
-- (src/interface/facts.h, which says what each is).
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
export type Timing = {
    fps: number,
    drawing_ms: number,
    gpu_ms: number,
    screen_ms: number,
    tick_ms: number,
}
export type Facts = {
    frame: number,
    status: { string },
    menu: Menu?,
    joining: Joining?,
    may_add_player: boolean,
    timing: Timing?,
}

-- What a script may ask of the game, with host.request
-- (src/interface/requests.h, which says what each is).
export type Request =
    | { what: "play" }
    | { what: "quit" }
    | { what: "host", address: string }
    | { what: "connect", address: string }
    | { what: "cancel" }
    | { what: "add_player" }
    | { what: "login_page" }
    | { what: "login_saved", name: string }
    | { what: "login", name: string, password: string, remember: boolean }
    | { what: "join", character: number }
    | { what: "name_page" }
    | { what: "join_new", name: string }
    | { what: "back" }
    | { what: "stay_out" }

-- An event from the player's devices, a type for each kind, with only the
-- fields of that kind: see interface::Event.
export type MouseMove = { kind: "mouse_move", x: number, y: number }
export type MouseDown = { kind: "mouse_down", name: string, x: number, y: number }
export type MouseUp = { kind: "mouse_up", name: string, x: number, y: number }
export type Wheel = { kind: "wheel", x: number, y: number }
export type KeyDown = { kind: "key_down", name: string, repeated: boolean, shift: boolean, ctrl: boolean, alt: boolean }
export type KeyUp = { kind: "key_up", name: string, repeated: boolean, shift: boolean, ctrl: boolean, alt: boolean }
export type PadDown = { kind: "pad_down", name: string }
export type PadUp = { kind: "pad_up", name: string }
export type PadAxis = { kind: "pad_axis", name: string, value: number }
export type Action = { kind: "action", name: string }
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

-- What an entry gives back.
export type Entry = {
    frame: (facts: Facts, width: number, height: number) -> (),
    event: ((event: Event) -> boolean)?,
}

export type Host = {
    fill: (left: number, top: number, right: number, bottom: number, color: Color) -> (),
    text: (x: number, baseline: number, words: string, size: number, color: Color, effects: Effects?) -> number,
    measure: (words: string, size: number) -> number,
    metrics: (size: number) -> (number, number, number),
    clip: (left: number, top: number, right: number, bottom: number) -> (),
    unclip: () -> (),
    text_input: (wanted: boolean) -> (),
    request: (asked: Request) -> (),
}

return (nil :: any) :: Host
