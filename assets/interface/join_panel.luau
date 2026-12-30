-- The window for a player who is joining. They press a button on their device,
-- log in, and choose or make a character. It is open while the game says
-- someone is joining, and asks the game for everything they choose.

local host = require("@host")
local ui = require("@game/interface/ui")

local panel = {}

local current: host.Joining = {
    device = "",
    told = "",
    page = "",
    busy = false,
    account = "",
    name = "",
    accounts = {},
    characters = {},
}
-- False until the game has said something since the window closed.
local said = false
-- True on a new page until something on it can be selected.
local wants_focus = false
-- True once a login has failed.
local retries_password = false
local name = ""
local password = ""
local shows_password = false
local remember = false
-- The new character's name.
local called = ""

local window: ui.Window

local function format_played_time(seconds: number): string
    if seconds < 60 then
        return `{seconds} s`
    elseif seconds < 3600 then
        return `{seconds // 60} min`
    end
    return `{seconds // 3600} h {seconds % 3600 // 60} min`
end

local function cancel_joining()
    host.request({ what = "stay_out" })
end

local function make_back_button(): ui.Node
    return ui.button({
        "Back",
        key = "back",
        disabled = current.busy,
        on_click = function()
            host.request({ what = "go_back" })
        end,
    })
end

local function make_field_row(words: string, field: ui.Node): ui.Node
    field.label = words
    return ui.row({ gap = 8, ui.text({ words, width = 90, color = ui.theme.dim }), field })
end

local function send_login()
    host.request({ what = "log_in", name = name, password = password, remember = remember })
    password = ""
end

local function create_account()
    host.request({ what = "create_account" })
end

local function create_character()
    host.request({ what = "join_new", name = called })
end

local function make_device_page(): { ui.Node }
    return {
        ui.text({ "Press a button on the device to use." }),
        ui.button({ "Cancel", key = "cancel", on_click = cancel_joining }),
    }
end

local function make_accounts_page(): { ui.Node }
    local rows: ui.ListProps = { max_height = 200 }
    for _, each in current.accounts do
        table.insert(
            rows,
            ui.button({
                each,
                key = each,
                width = 300,
                disabled = current.busy,
                on_click = function()
                    host.request({ what = "use_saved_login", name = each })
                end,
            })
        )
    end
    return {
        ui.list(rows),
        ui.row({
            gap = 8,
            enter_first = true,
            ui.button({
                "Use another account",
                key = "other",
                disabled = current.busy,
                on_click = function()
                    host.request({ what = "show_login_page" })
                end,
            }),
            make_back_button(),
        }),
    }
end

local function make_login_page(): { ui.Node }
    return {
        make_field_row(
            "Name",
            ui.field({
                key = "name",
                text = name,
                disabled = current.busy,
                on_edit = function(text: string)
                    name = text
                end,
            })
        ),
        make_field_row(
            "Password",
            ui.field({
                key = "password",
                text = password,
                secret = not shows_password,
                disabled = current.busy,
                on_edit = function(text: string)
                    password = text
                end,
                on_enter = send_login,
            })
        ),
        ui.checkbox({
            "Show password",
            key = "show",
            checked = shows_password,
            disabled = current.busy,
            on_change = function(checked: boolean)
                shows_password = checked
                window:refresh()
            end,
        }),
        ui.checkbox({
            "Remember me",
            key = "remember",
            checked = remember,
            disabled = current.busy,
            on_change = function(checked: boolean)
                remember = checked
                window:refresh()
            end,
        }),
        ui.row({
            gap = 8,
            enter_first = true,
            ui.button({ "Log in", key = "go", disabled = current.busy, on_click = send_login }),
            make_back_button(),
        }),
    }
end

local function make_create_page(): { ui.Node }
    return {
        ui.text({ `There's no account called {current.name} yet.` }),
        ui.row({
            gap = 8,
            enter_first = true,
            ui.button({ "Create account", key = "go", disabled = current.busy, on_click = create_account }),
            make_back_button(),
        }),
    }
end

local function make_characters_page(): { ui.Node }
    local rows: ui.ListProps = { max_height = 200 }
    for _, character in current.characters do
        local about = `{character.done} {if character.done == 1 then "dungeon" else "dungeons"} done, played {format_played_time(character.played)}`
        table.insert(
            rows,
            ui.button({
                if character.playing then `{character.name}: being played` else `{character.name}: {about}`,
                key = character.number,
                width = 300,
                disabled = current.busy or character.playing,
                on_click = function()
                    host.request({ what = "join", character = character.number })
                end,
            })
        )
    end
    local nodes: { ui.Node } = {}
    if #current.characters > 0 then
        table.insert(nodes, ui.list(rows))
    end
    table.insert(
        nodes,
        ui.row({
            gap = 8,
            enter_first = true,
            ui.button({
                "New character",
                key = "new",
                disabled = current.busy,
                on_click = function()
                    host.request({ what = "show_name_page" })
                end,
            }),
            make_back_button(),
        })
    )
    return nodes
end

local function make_name_page(): { ui.Node }
    return {
        make_field_row(
            "Name",
            ui.field({
                key = "called",
                text = called,
                disabled = current.busy,
                on_edit = function(text: string)
                    called = text
                end,
                on_enter = create_character,
            })
        ),
        ui.row({
            gap = 8,
            enter_first = true,
            ui.button({ "Create", key = "go", disabled = current.busy, on_click = create_character }),
            make_back_button(),
        }),
    }
end

local function get_title(): string
    if current.page == "characters" then
        return `{current.account}'s characters`
    elseif current.page == "name" then
        return "New character"
    elseif current.page == "create" then
        return "New account"
    elseif current.page == "accounts" then
        return "Choose an account"
    elseif current.page == "device" then
        return "Add a player"
    end
    return "Log in"
end

local function make_view(): ui.Node
    local column: ui.GroupProps = { gap = 8 }
    -- Tells players apart when several join.
    if current.device ~= "" and (current.page == "accounts" or current.page == "login") then
        table.insert(column, ui.text({ `Log in to play with {current.device}.`, color = ui.theme.dim }))
    end
    local rows = if current.page == "accounts"
        then make_accounts_page()
        elseif current.page == "characters" then make_characters_page()
        elseif current.page == "name" then make_name_page()
        elseif current.page == "create" then make_create_page()
        elseif current.page == "device" then make_device_page()
        else make_login_page()
    for _, row in rows do
        table.insert(column, row)
    end
    if current.told ~= "" then
        table.insert(column, ui.text({ current.told, color = { 0.95, 0.7, 0.4 } }))
    end
    return ui.column(column)
end

window = ui.window({
    title = "Log in",
    modal = true,
    level = 30,
    view = make_view,
    on_close = cancel_joining,
    on_back = function()
        if not current.busy then
            host.request({ what = "go_back" })
        end
    end,
})

function panel.update(joining: host.Joining?)
    if joining == nil then
        if window:is_open() then
            window:close()
        end
        said = false
        return
    end
    local turned = false
    if not said or not ui.is_equal(joining, current) then
        said = true
        turned = current.page ~= joining.page
        if current.busy and not joining.busy and not turned and joining.page == "login" then
            retries_password = true
        end
        if turned and joining.page == "login" then
            name = joining.name
            password = ""
            shows_password = false
        elseif turned and joining.page == "name" then
            called = ""
        end
        current = joining
        window.title = get_title()
        if window:is_open() then
            window:refresh()
        end
    end
    if not window:is_open() then
        name = joining.name
        password = ""
        shows_password = false
        remember = false
        called = ""
        window:open()
        wants_focus = true
    end
    wants_focus = wants_focus or turned
    if wants_focus and not current.busy then
        wants_focus = false
        window:focus_first()
    elseif retries_password then
        -- The login was refused, and the password is what most people got wrong.
        window:focus_first("password")
    end
    retries_password = false
end

return panel
