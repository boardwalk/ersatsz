-- The window that lists what a player's character holds, with buttons to use or drop each
-- object. The game goes on behind it. Only one player at a time can have it open, and
-- nobody else can use the interface meanwhile.

local host = require("@host")
local ui = require("@game/interface/ui")

local panel = {}

local WIDTH = 230
local BUTTON_WIDTH = 110
local DETAIL_SIZE = 12

-- `id` is the number of the object, and `values` has a line for each of its values.
type Row = { id: string, object: host.Object, kind: string, values: { string } }
-- `faced` is the kind of the object that the character would use, if there is one.
type Shown = { title: string, faced: string?, rows: { Row } }

local shown: Shown = { title = "Inventory", rows = {} }
-- The character whose inventory is open.
local owner: host.Object? = nil
local facts: host.Facts? = nil

local window: ui.Window

local function get_use_key(row: Row): string
    return `use {row.id}`
end
local function get_drop_key(row: Row): string
    return `drop {row.id}`
end

local function make_row(row: Row): ui.Node
    local about: ui.GroupProps = {
        gap = 2,
        width = WIDTH,
        ui.row({
            gap = 8,
            ui.text({ row.kind }),
            ui.text({ `#{row.id}`, size = DETAIL_SIZE, color = ui.theme.dim }),
        }),
    }
    for _, line in row.values do
        table.insert(about, ui.text({ line, size = DETAIL_SIZE, color = ui.theme.dim }))
    end
    local function ask(what: string): (ui.Node) -> ()
        return function(_)
            if owner then
                host.send_request(owner, what, { object = row.object })
            end
        end
    end
    return ui.row({
        key = row.id,
        gap = 8,
        ui.column(about),
        ui.button({
            if shown.faced then `Use on {shown.faced}` else "Use",
            key = get_use_key(row),
            width = BUTTON_WIDTH,
            on_click = ask("use"),
        }),
        ui.button({ "Drop", key = get_drop_key(row), on_click = ask("drop") }),
    })
end

local function make_view(): ui.Node
    if #shown.rows == 0 then
        return ui.text({ "Nothing", width = WIDTH, color = ui.theme.dim })
    end
    local rows: ui.ListProps = { max_height = 420, gap = 10 }
    for _, row in shown.rows do
        table.insert(rows, make_row(row))
    end
    return ui.list(rows)
end

local function close()
    owner = nil
    host.limit_input(nil)
    window:close()
end

window = ui.window({
    title = shown.title,
    -- Off centre, so that the character can be seen.
    anchor = "right",
    margin = 24,
    modal = true,
    level = 15,
    view = make_view,
    on_close = close,
    on_back = close,
})

local function format_value(value: any): string
    if type(value) == "boolean" then
        return if value then "yes" else "no"
    elseif type(value) == "vector" then
        return string.format("%.2f, %.2f, %.2f", value.x, value.y, value.z)
    elseif type(value) == "userdata" then
        return `object {value}`
    end
    return tostring(value)
end

local function read_row(object: host.Object): Row
    local values: { string } = {}
    for name, value in host.get_values(object) do
        table.insert(values, `{name}: {format_value(value)}`)
    end
    table.sort(values)
    return { id = tostring(object), object = object, kind = object.kind, values = values }
end

local function read_shown(character: host.Object, players: number): Shown
    local rows: { Row } = {}
    for _, object in host.get_held(character) do
        table.insert(rows, read_row(object))
    end
    local usable: host.Object? = character.usable
    local name: string? = character.name
    return {
        title = if players > 1 then `{name or "Player"}'s inventory` else "Inventory",
        faced = if usable then usable.kind else nil,
        rows = rows,
    }
end

-- Returns nil if they are not here, or cannot have it open now.
local function find_player(character: host.Object): host.LocalPlayer?
    if facts and not facts.joining then
        for _, player in facts.players do
            if host.get_object(player.character) == character and not player.is_map_open then
                return player
            end
        end
    end
    return nil
end

-- Opens it for the player of a character, or closes it. Returns false if it did nothing.
function panel.toggle(character: number?): boolean
    if owner then
        close()
        return true
    end
    local object = if character then host.get_object(character) else nil
    if not object or not find_player(object) then
        return false
    end
    -- It opens in the next frame, because only a frame can read objects.
    owner = object
    host.limit_input(object)
    return true
end

function panel.update(given: host.Facts)
    facts = given
    if not owner then
        return
    end
    if not find_player(owner) then
        close()
        return
    end
    local now = read_shown(owner, #given.players)
    local is_opening = not window:is_open()
    if not is_opening and ui.is_equal(now, shown) then
        return
    end
    local is_fewer = #now.rows < #shown.rows
    shown = now
    window.title = now.title
    if is_opening then
        window:open()
        window:focus_first()
        return
    end
    window:refresh()
    if is_fewer then
        window:focus_first()
    end
end

return panel
