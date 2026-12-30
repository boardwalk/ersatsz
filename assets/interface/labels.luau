-- Labels over objects: a name on a dark panel, with a stripe down the left side whose
-- colour says what the object is to the player, and its health.

local host = require("@host")
local health = require("@game/kinds/shared/health")

local labels = {}

type Label = { name: string, stripe: host.Color }

local STRIPES = {
    player = { 0.36, 0.6, 0.93 },
    enemy = { 0.86, 0.2, 0.16 },
}

-- Labels fade out over the last metres of this.
local REACH = 30
local FADE_METRES = 5
local FADE_SECONDS = 0.25
-- A player's own label is hidden with at least this share of their health.
local HEALTHY = 0.9

local SIZE = 14
-- Everything is measured in the height of a capital letter, which is this share of the size.
local CAPITAL = 0.714 * SIZE
local STRIPE = 0.3 * CAPITAL
local SIDE = 1.0 * CAPITAL
local ABOVE = 0.75 * CAPITAL
local BELOW = 0.9 * CAPITAL
local BAR_GAP = 0.6 * CAPITAL
local BAR = 0.5 * CAPITAL
local BAR_BELOW = 0.75 * CAPITAL
-- The least width of a label with a bar.
local BAR_LABEL = 12 * CAPITAL
-- Between the label and the object.
local GAP = 6

-- Colours are blended in linear light, where a dark one has to be more opaque than it looks.
local GROUND = { 0.03, 0.03, 0.05, 0.86 }
local TEXT = { 0.92, 0.92, 0.9, 1 }
local EMPTY = { 0, 0, 0, 0.9 }
local FULL = { 0.78, 0.08, 0.08, 1 }

-- `opacity` goes from 0 to 1.
type Shown = { opacity: number, label: Label }
-- By the player's place in the list, and then by object.
local shown: { { [host.Object]: Shown } } = {}
local has_started = false

local function make_label(object: host.Object): Label?
    if object.kind == "character" then
        return { name = object.name or "Character", stripe = STRIPES.player }
    elseif object.kind == "baddie" and not health.is_dead(object) then
        return { name = "Baddie", stripe = STRIPES.enemy }
    end
    return nil
end

-- Returns nil for an object without health.
local function get_health_share(object: host.Object): number?
    local left: number?, most: number? = object.health, object.max_health
    return if left and most then math.clamp(left / most, 0, 1) else nil
end

local function apply_opacity(color: host.Color, opacity: number): host.Color
    return { color[1], color[2], color[3], color[4] * opacity }
end

-- Draws it over a point, but inside the player's part of the window if it can.
local function draw_label(label: Label, share: number?, x: number, y: number, opacity: number, box: { number })
    local words = host.measure(label.name, SIZE)
    local width = STRIPE + 2 * SIDE + words
    local height = ABOVE + CAPITAL + BELOW
    if share then
        width = math.max(width, BAR_LABEL)
        height = ABOVE + CAPITAL + BAR_GAP + BAR + BAR_BELOW
    end
    -- On whole points, so that its parts move together.
    local left = math.round(math.max(box[1], math.min(x - width / 2, box[3] - width)))
    local top = math.round(math.max(box[2], math.min(y - GAP - height, box[4] - height)))
    local right = left + width
    local baseline = top + ABOVE + CAPITAL
    host.fill(left + STRIPE, top, right, top + height, apply_opacity(GROUND, opacity))
    host.fill(left, top, left + STRIPE, top + height, { label.stripe[1], label.stripe[2], label.stripe[3], opacity })
    host.draw_text(left + STRIPE + (width - STRIPE - words) / 2, baseline, label.name, SIZE, apply_opacity(TEXT, opacity))
    if share then
        local from, to = left + STRIPE + SIDE, right - SIDE
        local middle = from + (to - from) * share
        local bar_top = baseline + BAR_GAP
        host.fill(middle, bar_top, to, bar_top + BAR, apply_opacity(EMPTY, opacity))
        host.fill(from, bar_top, middle, bar_top + BAR, apply_opacity(FULL, opacity))
    end
end

local function draw_for_player(
    player: host.LocalPlayer,
    before: { [host.Object]: Shown },
    seconds: number,
    width: number,
    height: number
): { [host.Object]: Shown }
    local now: { [host.Object]: Shown } = {}
    local own = host.get_object(player.character)
    local box = {
        player.left * width,
        player.top * height,
        (player.left + player.width) * width,
        (player.top + player.height) * height,
    }
    host.clip(box[1], box[2], box[3], box[4])
    for _, seen in host.get_objects_in_view(own, REACH) do
        local object = seen.object
        local last: Shown? = before[object]
        local label = make_label(object)
        local share = get_health_share(object)
        local is_wanted = label ~= nil
            and not seen.hidden
            and not (object == own and (share == nil or share >= HEALTHY))
        -- One that is no longer wanted fades out as it was.
        local drawn = label or (last and last.label)
        if drawn then
            local goal = if is_wanted then 1 else 0
            local opacity = if last then last.opacity else 0
            local step = seconds / FADE_SECONDS
            opacity = if has_started then math.clamp(goal, opacity - step, opacity + step) else goal
            if opacity > 0 then
                now[object] = { opacity = opacity, label = drawn }
                local nearness = math.clamp((REACH - seen.distance) / FADE_METRES, 0, 1)
                draw_label(drawn, share, seen.x, seen.y, opacity * nearness, box)
            end
        end
    end
    host.unclip()
    return now
end

function labels.draw(players: { host.LocalPlayer }, seconds: number, width: number, height: number)
    local now: { { [host.Object]: Shown } } = {}
    for index, player in players do
        now[index] = draw_for_player(player, shown[index] or {}, seconds, width, height)
    end
    shown = now
    has_started = has_started or #players > 0
end

return labels
