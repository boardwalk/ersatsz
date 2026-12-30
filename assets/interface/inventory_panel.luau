-- The window that lists what a player's character holds, with buttons to use
-- or drop each object. It is open while the game gives it an inventory, and
-- the game goes on behind it.

local host = require("@host")
local ui = require("@game/interface/ui")

local panel = {}

local WIDTH = 230
local BUTTON_WIDTH = 110
local DETAIL_SIZE = 12

local current: host.Inventory = { whose = "", character = 0, objects = {} }
-- The kind of the object that the character faces, if it can be used.
local faced: string? = nil

local window: ui.Window

local function get_use_key(object: host.HeldObject): string
    return `use {object.id}`
end
local function get_drop_key(object: host.HeldObject): string
    return `drop {object.id}`
end

local function make_row(object: host.HeldObject): ui.Node
    local about: ui.GroupProps = {
        gap = 2,
        width = WIDTH,
        ui.row({
            gap = 8,
            ui.text({ object.kind }),
            ui.text({ `#{object.id}`, size = DETAIL_SIZE, color = ui.theme.dim }),
        }),
    }
    for _, attribute in object.carrying do
        local words = `{attribute.name}: {attribute.value}`
        table.insert(about, ui.text({ words, size = DETAIL_SIZE, color = ui.theme.dim }))
    end
    return ui.row({
        key = object.id,
        gap = 8,
        ui.column(about),
        ui.button({
            if faced then `Use on {faced}` else "Use",
            key = get_use_key(object),
            width = BUTTON_WIDTH,
            on_click = function()
                host.request({ what = "use_object", id = object.id })
            end,
        }),
        ui.button({
            "Drop",
            key = get_drop_key(object),
            on_click = function()
                host.request({ what = "drop_object", id = object.id })
            end,
        }),
    })
end

local function make_view(): ui.Node
    if #current.objects == 0 then
        return ui.text({ "Nothing", width = WIDTH, color = ui.theme.dim })
    end
    local rows: ui.ListProps = { max_height = 420, gap = 10 }
    for _, object in current.objects do
        table.insert(rows, make_row(object))
    end
    return ui.list(rows)
end

local function ask_to_close()
    host.request({ what = "close_inventory" })
end

window = ui.window({
    title = "Inventory",
    -- Off centre, so that the character can be seen.
    anchor = "right",
    margin = 24,
    modal = true,
    level = 15,
    view = make_view,
    on_close = ask_to_close,
    on_back = ask_to_close,
})

-- Returns false if it was not open.
function panel.close(): boolean
    if not window:is_open() then
        return false
    end
    ask_to_close()
    return true
end

function panel.update(inventory: host.Inventory?)
    if inventory == nil then
        if window:is_open() then
            window:close()
        end
        return
    end
    local opening = not window:is_open()
    local usable: host.Object? = host.get_object(inventory.character).usable
    local kind = if usable then usable.kind else nil
    if not opening and kind == faced and ui.is_equal(inventory, current) then
        return
    end
    faced = kind
    local fewer = #inventory.objects < #current.objects
    current = inventory
    window.title = if current.whose ~= "" then `{current.whose}'s inventory` else "Inventory"
    if opening then
        window:open()
        window:focus_first()
        return
    end
    window:refresh()
    if fewer then
        window:focus_first()
    end
end

return panel
