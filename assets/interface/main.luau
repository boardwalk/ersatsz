-- The interface in the game's window: how things stand, in a panel at the
-- top left, shown while the setting interface.readout says so; the
-- settings panel (settings_panel.luau), which F1 or whatever is bound to
-- show_settings opens and closes; and the window a player who is joining chooses
-- a character in (join_panel.luau).
--
-- What the client gives each frame is host.Facts (types/host.luau, written
-- from src/interface/facts.h).

local host = require("@host")
local settings = require("@settings")
local ui = require("./ui")
local settings_panel = require("./settings_panel")
local controls_panel = require("./controls_panel")
local join_panel = require("./join_panel")
local main_menu = require("./main_menu")

local SIZE = 13

-- What the client last told the interface.
local facts: host.Facts = { frame = 0, status = {}, may_add_player = false }

local function lines_of(): { string }
    local lines: { string } = {}
    local timing = facts.timing
    if timing then
        table.insert(lines, string.format("frame %d   %.0f fps", facts.frame, timing.fps))
        table.insert(
            lines,
            string.format(
                "drawing %.1f ms: %.1f on the GPU, %.1f on the screen",
                timing.drawing_ms,
                timing.gpu_ms,
                timing.screen_ms
            )
        )
        table.insert(lines, string.format("a tick takes %.3f ms", timing.tick_ms))
    else
        table.insert(lines, string.format("frame %d", facts.frame))
    end
    for _, line in facts.status do
        table.insert(lines, line)
    end
    return lines
end

local readout = ui.window({
    anchor = "top_left",
    input = false,
    margin = 6,
    pad = 6,
    ground = { 0.05, 0.06, 0.08, 0.72 },
    view = function(): ui.Node
        local column: ui.GroupProps = { gap = 0 }
        for _, line in lines_of() do
            table.insert(column, ui.text({ line, size = SIZE, color = { 0.88, 0.89, 0.86 } }))
        end
        return ui.column(column)
    end,
})

-- Whether the setting interface.readout asks for the readout: not unless
-- it is set true.
local function readout_wanted(): boolean
    for _, section in settings.list() do
        if section.name == "interface" then
            for _, setting in section.settings do
                if setting.kind == "truth" and setting.key == "readout" then
                    return setting.value
                end
            end
        end
    end
    return false
end

-- The readout shown or hidden as the settings were when last looked at.
local seen: number? = nil
local function follow_readout()
    local changes = settings.changes()
    if changes == seen then
        return
    end
    seen = changes
    if readout_wanted() then
        if not readout:is_open() then
            readout:open()
        end
    elseif readout:is_open() then
        readout:close()
    end
end

local entry: host.Entry = {
    frame = function(given: host.Facts, width: number, height: number)
        facts = given
        follow_readout()
        readout:refresh()
        settings_panel.frame(given.may_add_player)
        controls_panel.frame(given.controls)
        join_panel.frame(given.joining)
        main_menu.frame(given.menu)
        ui.frame(width, height)
    end,
    event = function(e: host.Event): boolean
        if e.kind == "key_down" and not e.repeated then
            if e.name == "f1" then
                settings_panel.toggle()
                return true
            end
        elseif e.kind == "action" and e.name == "show_settings" then
            settings_panel.toggle()
            return true
        end
        return ui.event(e)
    end,
}

return entry
