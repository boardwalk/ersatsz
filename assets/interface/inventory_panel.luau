-- What a player's character holds, while its player looks at that: each
-- object with its kind, its id and all it carries, to be used or put down.
-- The game goes on behind it, and the window stays until its player closes
-- it.
--
--   local panel = require("./inventory_panel")
--   panel.frame(facts.inventory)   once a frame: open while there is one, and
--                                  as it says
--   panel.close()                  asks for it to be closed, and gives whether
--                                  it was open

local host = require("@host")
local ui = require("./ui")

local panel = {}

local WIDTH = 230
local BUTTON_WIDTH = 110
local DETAIL_SIZE = 12

-- What the game last said of it.
local now: host.Inventory = { whose = "", before = "", objects = {} }

local window: ui.Window

-- The keys of an object's buttons, by which one is given the focus.
local function use_key(object: host.HeldObject): string
    return `use {object.id}`
end
local function drop_key(object: host.HeldObject): string
    return `drop {object.id}`
end

local function row(object: host.HeldObject): ui.Node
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
            if now.before ~= "" then `Use on {now.before}` else "Use",
            key = use_key(object),
            width = BUTTON_WIDTH,
            on_click = function()
                host.request({ what = "use_object", id = object.id })
            end,
        }),
        ui.button({
            "Drop",
            key = drop_key(object),
            on_click = function()
                host.request({ what = "drop_object", id = object.id })
            end,
        }),
    })
end

local function view(): ui.Node
    if #now.objects == 0 then
        return ui.text({ "Nothing", width = WIDTH, color = ui.theme.dim })
    end
    local rows: ui.ListProps = { max_height = 420, gap = 10 }
    for _, object in now.objects do
        table.insert(rows, row(object))
    end
    return ui.list(rows)
end

local function ask_to_close()
    host.request({ what = "close_inventory" })
end

window = ui.window({
    title = "Inventory",
    -- To one side, so that the character can be seen.
    anchor = "right",
    margin = 24,
    modal = true,
    level = 15,
    view = view,
    on_close = ask_to_close,
    on_back = ask_to_close,
})

function panel.close(): boolean
    if not window:is_open() then
        return false
    end
    ask_to_close()
    return true
end

function panel.frame(inventory: host.Inventory?)
    if inventory == nil then
        if window:is_open() then
            window:close()
        end
        return
    end
    local opening = not window:is_open()
    if not opening and ui.same(inventory, now) then
        return
    end
    local fewer = #inventory.objects < #now.objects
    now = inventory
    window.title = if now.whose ~= "" then `{now.whose}'s inventory` else "Inventory"
    if opening then
        window:open()
        window:focus_first()
        return
    end
    window:refresh()
    if fewer then
        -- What had the focus may be what has gone.
        window:focus_first()
    end
end

return panel
