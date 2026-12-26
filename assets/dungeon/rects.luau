-- Rectangles on the ground, from one corner to the other.

export type Rect = { west: number, north: number, east: number, south: number }

local rects = {}

function rects.make(west: number, north: number, east: number, south: number): Rect
    return { west = west, north = north, east = east, south = south }
end

-- Makes one from any two opposite corners.
function rects.make_between(a: vector, b: vector): Rect
    local low, high = vector.min(a, b), vector.max(a, b)
    return rects.make(low.x, low.z, high.x, high.z)
end

function rects.has_point(list: { Rect }, x: number, z: number): boolean
    for _, rect in list do
        if x >= rect.west and x < rect.east and z >= rect.north and z < rect.south then
            return true
        end
    end
    return false
end

-- Returns what is left of the rectangles without `hole`.
function rects.remove(list: { Rect }, hole: Rect): { Rect }
    local left = {}
    for _, rect in list do
        local west, east = math.max(rect.west, hole.west), math.min(rect.east, hole.east)
        local north, south = math.max(rect.north, hole.north), math.min(rect.south, hole.south)
        if west >= east or north >= south then
            table.insert(left, rect)
            continue
        end
        local around = {
            rects.make(rect.west, rect.north, rect.east, north),
            rects.make(rect.west, south, rect.east, rect.south),
            rects.make(rect.west, north, west, south),
            rects.make(east, north, rect.east, south),
        }
        for _, part in around do
            if part.west < part.east and part.north < part.south then
                table.insert(left, part)
            end
        end
    end
    return left
end

-- Returns rectangles that cover the same ground without overlapping.
function rects.split(list: { Rect }): { Rect }
    local separate: { Rect } = {}
    for _, rect in list do
        local left = { rect }
        for _, other in separate do
            left = rects.remove(left, other)
        end
        for _, part in left do
            table.insert(separate, part)
        end
    end
    return separate
end

return rects
