-- Measures text for the toolkit, and remembers the results.

local host = require("@host")

local measuring = {}

local widths: { [number]: { [string]: number } } = {}
local widths_count = 0
local lines: { [number]: { ascent: number, descent: number } } = {}

-- Returns the width of a line of text.
function measuring.measure(words: string, size: number): number
    if widths_count > 4096 then
        widths, widths_count = {}, 0
    end
    local at_size = widths[size]
    if not at_size then
        at_size = {}
        widths[size] = at_size
    end
    local width = at_size[words]
    if not width then
        width = host.measure(words, size)
        at_size[words] = width
        widths_count += 1
    end
    return width
end

-- Returns how far a line reaches above its baseline and below it.
function measuring.get_line_metrics(size: number): (number, number)
    local line = lines[size]
    if not line then
        local ascent, descent = host.get_metrics(size)
        line = { ascent = ascent, descent = descent }
        lines[size] = line
    end
    return line.ascent, line.descent
end

return measuring
