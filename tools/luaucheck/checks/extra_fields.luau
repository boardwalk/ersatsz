-- ersatsz-luaucheck's own check of its ExtraField rule (tools/luaucheck): a
-- line that ends in a comment "extra:" and a field's name must be reported
-- for that field, and no other line may be. Apart from that the script must
-- check clean.

local host = require("@host")

type Props = { key: string?, text: string?, on_click: (() -> ())? }
type Shaded = { text: string?, offset: { x: number, y: number }? }
type Named = { kind: "named", name: string? }
type Sized = { kind: "sized", size: number? }

local function take(_props: Props) end
local function shade(_props: Shaded) end
local function maybe(_props: Props | string) end
local function either(_props: Named | Sized) end

-- Tables written where a table type is expected.
take({ text = "a", on_clik = function() end }) -- extra: on_clik
local given: Props = { text = "b", tetx = "c" } -- extra: tetx
local function made(): Props
    return { key = "d", kye = "e" } -- extra: kye
end
shade({ offset = { x = 1, y = 1, z = 2 } }) -- extra: z
maybe({ text = "f", txt = "g" }) -- extra: txt
either({ kind = "named", name = "h" })
either({ kind = "named", nmae = "i" }) -- extra: nmae
either({ kind = "named", size = 1 }) -- extra: size
local entry: host.Entry = {
    frame = function(_facts: host.Facts, _width: number, _height: number) end,
    evnet = function(_e: host.Event): boolean -- extra: evnet
        return false
    end,
}

-- Tables that may have any field, or are not checked against a type.
take({ text = "j", on_click = function() end })
maybe("k")
local map: { [string]: number } = { anything = 1 }
local loose: any = { whatever = 1 }
local plain = { free = 1 }

return { given, made, entry, map, loose, plain }
