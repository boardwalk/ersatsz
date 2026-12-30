-- The menu that the game starts with: play, host a server, connect to one,
-- controls, settings or quit. It is open while the game says it is at its
-- menu, and hidden while a window opened from it shows.

local host = require("@host")
local ui = require("@game/interface/ui")
local controls_panel = require("@game/interface/controls_panel")
local settings_panel = require("@game/interface/settings_panel")

local menu = {}

-- Or "host" or "connect".
local page = "choices"
local told = ""
local busy = false
local where = "24642"
local address = ""
local shown: host.Menu? = nil
-- True once the address of the last server has been filled in.
local offered = false
-- The choice that hid the menu, which gets the focus when it is back.
local chosen: string? = nil

local window: ui.Window

local function set_page(to: string)
    page = to
    window.title = if to == "host" then "Host a server" elseif to == "connect" then "Connect to a server" else "ersatsz"
end

-- Going back selects the choice that opened the page.
local function open_page(to: string)
    local from = page
    set_page(to)
    told = ""
    window:refresh()
    window:focus_first(from)
end

local function make_back_button(): ui.Node
    return ui.button({
        "Back",
        key = "back",
        on_click = function()
            open_page("choices")
        end,
    })
end

local function make_field_row(words: string, field: ui.Node): ui.Node
    field.label = words
    return ui.row({ gap = 8, ui.text({ words, width = 90, color = ui.theme.dim }), field })
end

local function connect()
    host.request({ what = "connect", address = address })
end

local function make_choices_page(): { ui.Node }
    return {
        ui.button({
            "Play",
            key = "play",
            width = 220,
            on_click = function()
                host.request({ what = "play" })
            end,
        }),
        ui.button({
            "Host a server",
            key = "host",
            width = 220,
            on_click = function()
                open_page("host")
            end,
        }),
        ui.button({
            "Connect to a server",
            key = "connect",
            width = 220,
            on_click = function()
                open_page("connect")
            end,
        }),
        ui.button({
            "Controls",
            key = "controls",
            width = 220,
            on_click = function()
                chosen = "controls"
                controls_panel.open()
            end,
        }),
        ui.button({
            "Settings",
            key = "settings",
            width = 220,
            on_click = function()
                chosen = "settings"
                settings_panel.open()
            end,
        }),
        ui.button({
            "Quit",
            key = "quit",
            width = 220,
            on_click = function()
                host.request({ what = "quit" })
            end,
        }),
    }
end

local function start_server()
    host.request({ what = "host_server", address = where })
end

local function make_host_page(): { ui.Node }
    return {
        make_field_row(
            "Address",
            ui.field({
                key = "where",
                text = where,
                on_edit = function(text: string)
                    where = text
                end,
                on_enter = start_server,
            })
        ),
        ui.row({
            gap = 8,
            enter_first = true,
            ui.button({
                "Host",
                key = "go",
                on_click = start_server,
            }),
            make_back_button(),
        }),
    }
end

local function make_connect_page(): { ui.Node }
    if busy then
        return {
            ui.button({
                "Cancel",
                key = "cancel",
                on_click = function()
                    host.request({ what = "cancel" })
                end,
            }),
        }
    end
    return {
        make_field_row(
            "Address",
            ui.field({
                key = "address",
                text = address,
                on_edit = function(text: string)
                    address = text
                end,
                on_enter = connect,
            })
        ),
        ui.row({
            gap = 8,
            enter_first = true,
            ui.button({ "Connect", key = "go", on_click = connect }),
            make_back_button(),
        }),
    }
end

local function make_view(): ui.Node
    local column: ui.GroupProps = { gap = 8 }
    local rows = if page == "host" then make_host_page() elseif page == "connect" then make_connect_page() else make_choices_page()
    for _, row in rows do
        table.insert(column, row)
    end
    if told ~= "" then
        table.insert(column, ui.text({ told, color = if busy then ui.theme.dim else { 0.95, 0.7, 0.4 } }))
    end
    return ui.column(column)
end

window = ui.window({
    title = "ersatsz",
    modal = true,
    level = 20,
    view = make_view,
    on_back = function()
        if page ~= "choices" and not busy then
            open_page("choices")
        end
    end,
})

function menu.update(given: host.Menu?, away: boolean)
    if given == nil then
        if window:is_open() then
            window:close()
        end
        shown = nil
        return
    end
    -- The address is left out, since the field has it as the player types.
    if shown == nil or given.told ~= shown.told or given.busy ~= shown.busy then
        local turned = shown ~= nil and given.busy ~= shown.busy
        shown = given
        told = given.told
        busy = given.busy
        if not offered then
            offered = true
            address = given.address
        end
        if busy then
            set_page("connect")
        end
        if window:is_open() then
            window:refresh()
            if turned then
                window:focus_first("go")
            end
        end
    end
    if away then
        window:close()
    elseif not window:is_open() then
        window:open()
        window:focus_first(chosen)
        chosen = nil
    end
end

return menu
