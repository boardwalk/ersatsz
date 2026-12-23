-- Samples for the ExtraField rule of ersatsz-luaucheck. A line that ends in
-- "extra:" and a field's name must be reported for that field, and no other
-- line may be reported.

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
take_props({ text = "a", on_clik = function() end }) -- extra: on_clik
local given: Props = { text = "b", tetx = "c" } -- extra: tetx
local function make_props(): Props
    return { key = "d", kye = "e" } -- extra: kye
end
take_shaded({ offset = { x = 1, y = 1, z = 2 } }) -- extra: z
take_props_or_text({ text = "f", txt = "g" }) -- extra: txt
take_named_or_sized({ kind = "named", name = "h" })
take_named_or_sized({ kind = "named", nmae = "i" }) -- extra: nmae
take_named_or_sized({ kind = "named", size = 1 }) -- extra: size
local entry: host.Entry = {
    frame = function(_facts: host.Facts, _width: number, _height: number) end,
    evnet = function(_e: host.Event): boolean -- extra: evnet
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
