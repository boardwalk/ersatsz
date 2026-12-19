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

-- What the client says of how things stand (interface::kFacts).
export type Facts = {
    -- the frame's number, which --frames takes to play a recording up to it
    frame: number,
    -- a few lines from the scene: where the character is, and how the game is going
    status: { string },
    -- while the game is at its menu: what the menu has to say of what was last asked, 1 if it is busy with it, and where a host was last joined
    menu: { string }?,
    -- while a player is saying who they are and choosing a character to join as: what they play with, if that is known; what they were told of what they last asked; the page they are at, accounts, login, characters or name; 1 if the game is busy with what they asked; the account they are, once known; and the name an account was last asked for by
    joining: { string }?,
    -- the accounts remembered on this machine that they may choose from, by name
    accounts: { string }?,
    -- their account's characters, a line each of four numbers and a name: the character's number, the sites it has been through, the seconds it has been played, 1 if someone is playing it now, and what it is called
    characters: { string }?,
    -- frames a second, over the last half second; it and the times below come after that
    fps: number?,
    -- how long drawing a frame took, of which these two
    drawing_ms: number?,
    -- waiting on the graphics card
    gpu_ms: number?,
    -- waiting on the screen
    screen_ms: number?,
    -- how long a tick of the game takes
    tick_ms: number?,
}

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
    request: (what: string, value: number?, text: string?) -> (),
}

return (nil :: any) :: Host
