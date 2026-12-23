-- A sheet of text over the picture, to see and check how text is drawn: on a
-- dark panel and on a light one, at sizes from the smallest the interface
-- uses to headings. The "text" picture check draws it (build.py), with
-- --interface text_sample.

local host = require("@host")

local MARGIN = 8
local SIZES = { 10, 12, 14, 16, 20, 26 }
local WORDS = "Sphinx of black quartz, judge my vow. 0123456789"
local SPACING = 1.3

-- Colours as picked, gamma-encoded.
local PANELS = {
    { ground = { 0.1, 0.112, 0.133, 0.85 }, ink = { 0.955, 0.955, 0.945 } },
    { ground = { 0.906, 0.901, 0.881, 0.9 }, ink = { 0.1, 0.1, 0.112 } },
}

local entry: host.Entry = {
    frame = function(_facts: host.Facts, width: number, height: number)
        local panel = (height - 3 * MARGIN) / 2
        local top = MARGIN
        for _, colours in PANELS do
            host.fill(MARGIN, top, width - MARGIN, top + panel, colours.ground)
            local baseline = top + MARGIN
            for _, size in SIZES do
                baseline += size * SPACING
                host.draw_text(2 * MARGIN, baseline, WORDS, size, colours.ink)
            end
            top += panel + MARGIN
        end
    end,
}

return entry
