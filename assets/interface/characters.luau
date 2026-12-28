-- Steps through the characters of UTF-8 text. Positions are byte counts from the
-- start of the text.

local characters = {}

-- Tells whether a position is inside a character.
local function is_continuation(text: string, at: number): boolean
    local byte = string.byte(text, at + 1)
    return byte ~= nil and byte >= 0x80 and byte < 0xC0
end

function characters.find_previous(text: string, at: number): number
    if at <= 0 then
        return 0
    end
    at -= 1
    while at > 0 and is_continuation(text, at) do
        at -= 1
    end
    return at
end

function characters.find_next(text: string, at: number): number
    if at >= #text then
        return #text
    end
    at += 1
    while at < #text and is_continuation(text, at) do
        at += 1
    end
    return at
end

return characters
