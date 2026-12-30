-- Rows and buttons that the menus and the login window share.

local ui = require("@game/interface/ui")

local forms = {}

function forms.make_field_row(words: string, field: ui.Node): ui.Node
    field.label = words
    return ui.row({ gap = 8, ui.text({ words, width = 90, color = ui.theme.dim }), field })
end

-- One of the wide buttons of a menu.
function forms.make_choice(words: string, key: string, on_click: (ui.Node) -> ()): ui.Node
    return ui.button({ words, key = key, width = 220, on_click = on_click })
end

-- The button that goes on, and Back.
function forms.make_buttons(
    words: string,
    key: string,
    on_click: (ui.Node) -> (),
    on_back: (ui.Node) -> (),
    disabled: boolean?
): ui.Node
    return ui.row({
        gap = 8,
        enter_first = true,
        ui.button({ words, key = key, disabled = disabled, on_click = on_click }),
        ui.button({ "Back", key = "back", disabled = disabled, on_click = on_back }),
    })
end

return forms
