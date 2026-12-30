-- The window that lists what a player's character holds, with buttons to use or drop each
-- object. The game goes on behind it.

local host = require("@host")
local ui = require("@game/interface/ui")

local panel = {}

local WIDTH = 230
local BUTTON_WIDTH = 110
local DETAIL_SIZE = 12

-- `id` is the number of the object, and `values` has a line for each of its values.
type Row = { id: string, object: host.Object, kind: string, values: { string } }
-- `faced` is the kind of the object that the character would use, if there is one.
type Shown = { faced: string?, rows: { Row } }

local shown: Shown = { rows = {} }
-- It opens in the next frame, because only a frame can read objects.
local is_wanted = false
local is_map_open = false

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
            host.send_request(what, { object = row.object })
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
    is_wanted = false
    window:close()
end

window = ui.window({
    title = "Inventory",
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

local function read_shown(): Shown
    local character = host.get_character()
    local rows: { Row } = {}
    for _, object in host.get_held(character) do
        table.insert(rows, read_row(object))
    end
    local usable: host.Object? = character.usable
    return { faced = if usable then usable.kind else nil, rows = rows }
end

-- Returns false if it did nothing, as it does while the map is open.
function panel.toggle(): boolean
    if is_wanted then
        close()
        return true
    end
    is_wanted = not is_map_open
    return is_wanted
end

function panel.update(map_open: boolean)
    is_map_open = map_open
    if not is_wanted then
        return
    end
    if map_open then
        close()
        return
    end
    local now = read_shown()
    local is_opening = not window:is_open()
    if not is_opening and ui.is_equal(now, shown) then
        return
    end
    local is_fewer = #now.rows < #shown.rows
    shown = now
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
