-- The layout that the settings and the controls share: sections on the left, the rows
-- of one of them on the right, and under those the help of one row.

local ui = require("@game/interface/ui")

export type Row = {
    key: string,
    title: string,
    help: string,
    changed: boolean,
    -- Has the row's key, or something in it does.
    control: ui.Node,
}
export type Section = {
    title: string,
    help: string,
    changed: boolean,
    make_rows: () -> { Row },
}
export type LayoutProps = {
    title_width: number,
    list_height: number,
    -- Runs when up is pressed on the first section (-1), or down on the last (1).
    on_end: ((number) -> ())?,
}
export type Layout = {
    -- Set this once the window is made.
    window: ui.Window?,
    make_view: ({ Section }) -> ui.Node,
    -- Call every frame. Returns true if the window has to be refreshed.
    update: () -> boolean,
    -- From the rows back to the sections. Returns false if the focus was not in a row.
    go_back: () -> boolean,
    -- Gives the focus to the row with this key, or else to the sections.
    focus: (string?) -> (),
}

local sections = {}

sections.ROW_HEIGHT = 32
sections.ROWS_WIDTH = 418

local LIST_WIDTH = 150
local GAP = 12
local HELP_SIZE = 12
local HELP_HEIGHT = 72
local CURRENT: ui.Color = { 1, 1, 1, 0.05 }
local PICKER = "sections"

sections.WIDTH = LIST_WIDTH + GAP + sections.ROWS_WIDTH

local function format_title(title: string, changed: boolean): string
    return if changed then title .. " *" else title
end

function sections.make_layout(props: LayoutProps): Layout
    local shown = 1
    -- The row whose help is shown. Without one, the section's help is.
    local current: string? = nil
    local rows: { Row } = {}
    local nodes: { ui.Node } = {}
    local layout: Layout

    local function focus(key: string?)
        if layout.window then
            layout.window:focus_first(key or PICKER)
        end
    end

    local function make_row(row: Row): ui.Node
        return ui.row({
            key = row.key,
            height = sections.ROW_HEIGHT,
            gap = 8,
            ground = if row.key == current then CURRENT else nil,
            ui.space({ width = 0 }),
            ui.text({ format_title(row.title, row.changed), width = props.title_width }),
            row.control,
        })
    end

    local function make_help(section: Section): ui.Node
        local help = section.help
        for _, row in rows do
            if row.key == current then
                help = row.help
            end
        end
        local lines: ui.GroupProps = { gap = 2, height = HELP_HEIGHT }
        for line in string.gmatch(help, "[^\n]+") do
            table.insert(lines, ui.text({ line, size = HELP_SIZE, color = ui.theme.dim }))
        end
        return ui.column(lines)
    end

    local function make_picker(given: { Section }): ui.Node
        local titles: { string } = {}
        for _, section in given do
            table.insert(titles, format_title(section.title, section.changed))
        end
        return ui.picker({
            key = PICKER,
            choices = titles,
            selected = shown,
            on_change = function(index: number)
                shown, current = index, nil
                if layout.window then
                    layout.window:refresh()
                end
            end,
            on_enter = function()
                if rows[1] then
                    focus(rows[1].key)
                end
            end,
            on_end = props.on_end,
        })
    end

    local function find_focused_row(): string?
        for i, node in nodes do
            if ui.has_focus(node) then
                return rows[i].key
            end
        end
        return nil
    end

    -- The row under the mouse, or the one with the focus if that moved last.
    local function find_current(): string?
        if not ui.is_pointing() then
            return find_focused_row()
        end
        for i, node in nodes do
            if ui.get_state(node).hovered then
                return rows[i].key
            end
        end
        return current
    end

    layout = {
        window = nil :: ui.Window?,
        make_view = function(given: { Section }): ui.Node
            shown = math.clamp(shown, 1, math.max(1, #given))
            local section = given[shown]
            if section == nil then
                return ui.space({ width = sections.WIDTH })
            end
            rows, nodes = section.make_rows(), {}
            -- With its own key, each section starts at the top.
            local list: ui.ListProps = { key = shown, width = sections.ROWS_WIDTH, height = props.list_height }
            for _, row in rows do
                local node = make_row(row)
                table.insert(nodes, node)
                table.insert(list, node)
            end
            return ui.row({
                key = "layout",
                gap = GAP,
                ui.column({
                    width = LIST_WIDTH,
                    fill_across = true,
                    make_picker(given),
                    ui.space({ fill = true }),
                    ui.text({ "* changed from the default", size = HELP_SIZE, color = ui.theme.dim }),
                }),
                ui.column({ gap = 10, ui.list(list), make_help(section) }),
            })
        end,
        update = function(): boolean
            local found = find_current()
            local moved = found ~= current
            current = found
            return moved
        end,
        go_back = function(): boolean
            if find_focused_row() == nil then
                return false
            end
            focus(nil)
            return true
        end,
        focus = focus,
    }
    return layout
end

return sections
