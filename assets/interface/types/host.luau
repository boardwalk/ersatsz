--!strict
-- What require("@host") gives the interface's scripts, for the type checker
-- and for editors. Written by `ersatsz-luaucheck --write` from
-- src/interface/host.cpp: change it there.

-- A colour as it is picked, {r, g, b, a}, each from 0 to 1; a is 1 if it is
-- left out.
export type Color = { number }
-- What host.text may draw under a line of text: each a colour, with its
-- sizes in points.
export type Outline = { [number]: number, width: number? }
export type Shadow = { [number]: number, x: number?, y: number?, softness: number? }
export type Glow = { [number]: number, width: number? }
export type Effects = { outline: Outline?, shadow: Shadow?, glow: Glow? }

-- What the client says of how things stand, by name.
export type Fact = number | string | { string }
export type Facts = { [string]: Fact }

-- An event from the player's devices. Every field is there; those that say
-- nothing of this kind are "", 0 or false.
export type Event = {
    kind: string,
    name: string,
    text: string,
    x: number,
    y: number,
    value: number,
    repeated: boolean,
    shift: boolean,
    ctrl: boolean,
    alt: boolean,
}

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
}

return (nil :: any) :: Host
