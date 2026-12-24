-- Tests of the rule against fields that a type does not name. Each line with a
-- mistake is marked with the field that must be reported.

local host = require("@host")

type Props = { key: string?, text: string?, on_click: (() -> ())? }
type Shaded = { text: string?, offset: { x: number, y: number }? }
type Named = { kind: "named", name: string? }
type Sized = { kind: "sized", size: number? }

local function take_props(_props: Props) end
local function take_shaded(_props: Shaded) end
local function take_props_or_text(_props: Props | string) end
local function take_named_or_sized(_props: Named | Sized) end

-- Tables that must match a type.
take_props({ text = "a", on_clik = function() end }) -- wrong: on_clik
local given: Props = { text = "b", tetx = "c" } -- wrong: tetx
local function make_props(): Props
    return { key = "d", kye = "e" } -- wrong: kye
end
take_shaded({ offset = { x = 1, y = 1, z = 2 } }) -- wrong: z
take_props_or_text({ text = "f", txt = "g" }) -- wrong: txt
take_named_or_sized({ kind = "named", name = "h" })
take_named_or_sized({ kind = "named", nmae = "i" }) -- wrong: nmae
take_named_or_sized({ kind = "named", size = 1 }) -- wrong: size
local entry: host.Entry = {
    frame = function(_facts: host.Facts, _width: number, _height: number) end,
    evnet = function(_e: host.Event): boolean -- wrong: evnet
        return false
    end,
}

-- Tables that may have any field.
take_props({ text = "j", on_click = function() end })
take_props_or_text("k")
local map: { [string]: number } = { anything = 1 }
local loose: any = { whatever = 1 }
local plain = { free = 1 }

return { given, make_props, entry, map, loose, plain }
