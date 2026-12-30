-- Each player's health, at the bottom of their part of the window. Says so if they have no
-- device, as when their gamepad has gone.

local host = require("@host")
local ui = require("@game/interface/ui")

local health_bars = {}

local WIDTH = 220
local HEIGHT = 18
local FROM_BOTTOM = 24
local EMPTY = { 0.05, 0.06, 0.08, 0.72 }
local FULL = { 0.72, 0.16, 0.14, 0.95 }

local NOTE_HEIGHT = 22

type Health = { left: number, most: number, has_device: boolean }

-- By the player's place in the list.
local bars: { { window: ui.Window, health: Health } } = {}

local function make_view(health: Health): ui.Node
    local bar = ui.stack({
        width = WIDTH,
        height = HEIGHT,
        ui.space({ width = WIDTH * health.left / health.most, height = HEIGHT, ground = FULL }),
        ui.text({
            `{math.ceil(health.left)} / {health.most}`,
            width = WIDTH,
            height = HEIGHT,
            size = 13,
            align = "center",
        }),
    })
    if health.has_device then
        return bar
    end
    return ui.column({
        ui.text({ "Press a button to go on", width = WIDTH, height = NOTE_HEIGHT, size = 13, align = "center" }),
        bar,
    })
end

local function add_bar(): { window: ui.Window, health: Health }
    local health: Health = { left = 0, most = 1, has_device = true }
    local window = ui.window({
        x = 0,
        y = 0,
        input = false,
        pad = 0,
        ground = EMPTY,
        -- Under every other window.
        level = -1,
        view = function()
            return make_view(health)
        end,
    })
    return { window = window, health = health }
end

local function get_health(player: host.LocalPlayer?): Health?
    if not player then
        return nil
    end
    local left = host.get_value(player.character, "health")
    local most = host.get_value(player.character, "max_health")
    return if left and most then { left = left, most = most, has_device = player.has_device } else nil
end

function health_bars.update(players: { host.LocalPlayer }, width: number, height: number)
    while #bars < #players do
        table.insert(bars, add_bar())
    end
    for index, bar in bars do
        local player: host.LocalPlayer? = players[index]
        local health = get_health(player)
        if player and health then
            bar.window:move(
                (player.left + player.width / 2) * width - WIDTH / 2,
                (player.top + player.height) * height
                    - FROM_BOTTOM
                    - HEIGHT
                    - (if health.has_device then 0 else NOTE_HEIGHT)
            )
            bar.window:open()
            if not ui.is_equal(health, bar.health) then
                bar.health.left = health.left
                bar.health.most = health.most
                bar.health.has_device = health.has_device
                bar.window:refresh()
            end
        else
            bar.window:close()
        end
    end
end

return health_bars
