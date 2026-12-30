-- The parts of a dungeon fit together, and each of its keys has a lock. A mistake may
-- be in only one dungeon of many.

local types = require("@check")

type Set = { kind: string, seeds: number }

local SETS: { Set } = {
    { kind = "random", seeds = 64 },
    { kind = "crypt", seeds = 24 },
}

-- An error in a script stops the game, so many are made.
local MADE = 500

local function has_overlap(a: types.Box, b: types.Box): boolean
    local low = vector.max(a.low, b.low)
    local high = vector.min(a.low + a.size, b.low + b.size)
    return low.x < high.x and low.y < high.y and low.z < high.z
end

local function has_overlaps(boxes: { types.Box }): boolean
    local sorted = table.clone(boxes)
    table.sort(sorted, function(a: types.Box, b: types.Box)
        return a.low.x < b.low.x
    end)
    for index, box in sorted do
        for other = index + 1, #sorted do
            if sorted[other].low.x >= box.low.x + box.size.x then
                break
            end
            if has_overlap(box, sorted[other]) then
                return true
            end
        end
    end
    return false
end

local function is_in_any(boxes: { types.Box }, position: vector): boolean
    for _, box in boxes do
        if vector.clamp(position, box.low, box.low + box.size) == position then
            return true
        end
    end
    return false
end

-- Each key place has a lock of its own, and says where the door of that is.
local function has_matching_locks(dungeon: types.Dungeon): boolean
    local doors: { [number]: vector } = {}
    local count = 0
    for _, object in dungeon.objects do
        local lock = if object.kind == "lock" then object.values.lock else nil
        if lock then
            if doors[lock] then
                return false
            end
            doors[lock] = object.position
            count += 1
        end
    end
    for _, object in dungeon.objects do
        if object.kind == "key_place" then
            local lock = object.values.lock
            if doors[lock] ~= object.position + object.values.door_offset then
                return false
            end
            doors[lock] = nil
            count -= 1
        end
    end
    return count == 0
end

-- Keys, chests and spawners stand on a floor, not in the rock or in the air.
local function has_objects_in_place(dungeon: types.Dungeon, air: { types.Box }): boolean
    for _, object in dungeon.objects do
        if object.kind == "key_place" or object.kind == "chest" or object.kind == "spawner" then
            local middle = object.position + (object.values.size or vector.zero) / 2
            -- A little to one side, as it may be on the line between two boxes.
            local above = vector.create(middle.x + 0.1, object.position.y + 0.3, middle.z + 0.1)
            local below = above - vector.create(0, 0.5, 0)
            if
                not is_in_any(air, above)
                or is_in_any(dungeon.pieces, above)
                or not is_in_any(dungeon.pieces, below)
            then
                return false
            end
        end
    end
    return true
end

-- Only the box for the rooms is filled with rock.
local function is_inside(dungeon: types.Dungeon, air: { types.Box }): boolean
    for _, box in air do
        local low = box.low - dungeon.low
        local high = low + box.size
        if vector.max(low, vector.zero) ~= low or vector.min(high, dungeon.size) ~= high then
            return false
        end
    end
    return true
end

-- A client makes the dungeon for itself, whatever it made before.
local function is_same(a: types.Dungeon, b: types.Dungeon): boolean
    for index, piece in a.pieces do
        local other = b.pieces[index]
        if not other or piece.low ~= other.low or piece.size ~= other.size then
            return false
        end
    end
    for index, object in a.objects do
        local other = b.objects[index]
        if not other or object.kind ~= other.kind or object.position ~= other.position then
            return false
        end
    end
    return #a.pieces == #b.pieces and #a.objects == #b.objects
end

local function check_parts(check: types.Check, dungeon: types.Dungeon, name: string)
    local air: { types.Box } = {}
    for _, space in dungeon.spaces do
        table.move(space, 1, #space, #air + 1, air)
    end
    check.expect(is_inside(dungeon, air), `{name} has its rooms inside the box for them`)
    check.expect(not has_overlaps(air), `{name} has rooms that do not overlap`)
    check.expect(not has_overlaps(dungeon.pieces), `{name} has no two pieces in one place`)
    check.expect(has_matching_locks(dungeon), `{name} has a key for each lock, and a lock for each key`)
    check.expect(has_objects_in_place(dungeon, air), `{name} has its objects on floors`)
end

return function(check: types.Check)
    local firsts: { types.Dungeon } = {}
    for index, set in SETS do
        firsts[index] = check.make_dungeon(set.kind, 1)
        for seed = 1, set.seeds do
            local name = `{set.kind}:{seed}`
            check_parts(check, check.make_dungeon(set.kind, seed), name)
        end
    end
    for seed = 1000, 999 + MADE do
        check.make_dungeon("random", seed)
    end
    for index, set in SETS do
        local again = check.make_dungeon(set.kind, 1)
        check.expect(is_same(firsts[index], again), `{set.kind}:1 is the same when it is made again`)
    end
end
