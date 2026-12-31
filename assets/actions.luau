-- The game's actions, with the buttons that they are bound to until the player changes them.
-- The client reads this once when it starts, and adds its own: the camera, the map, the menus
-- and the window. docs/settings.md explains how buttons are named.
--
-- A press goes to the scripts of the interface first, as an `action` event. If they do not use
-- it, the character's script gets it, as one of its controls.

type Action = {
    -- The same in every script, with at most 16 letters.
    name: string,
    -- A direction is a stick or four buttons.
    kind: ("button" | "direction")?,
    keys: { string },
    -- For the player, in the list of controls.
    help: string,
}

local actions: { Action } = {
    {
        name = "move",
        kind = "direction",
        keys = { "pad:left_stick", "keys:w,a,s,d", "keys:up,left,down,right" },
        help = "run",
    },
    { name = "jump", keys = { "pad:south", "key:space" }, help = "jump, or fly up" },
    { name = "sprint", keys = { "pad:l3", "key:left_shift" }, help = "sprint on by yourself, until you steer again" },
    { name = "use", keys = { "pad:west", "key:e" }, help = "use the object in front of you" },
    { name = "slot_1", keys = { "pad:r1", "key:1" }, help = "use the skill in slot 1" },
    { name = "slot_2", keys = { "pad:r2", "key:2" }, help = "use the skill in slot 2" },
    { name = "slot_3", keys = { "pad:l1", "key:3" }, help = "use the skill in slot 3" },
    { name = "slot_4", keys = { "pad:l2", "key:4" }, help = "use the skill in slot 4" },
    { name = "slot_5", keys = { "key:5" }, help = "use the skill in slot 5" },
    { name = "slot_6", keys = { "key:6" }, help = "use the skill in slot 6" },
    { name = "slot_7", keys = { "key:7" }, help = "use the skill in slot 7" },
    { name = "slot_8", keys = { "key:8" }, help = "use the skill in slot 8" },
    { name = "toggle_inventory", keys = { "pad:back", "key:i" }, help = "open or close the inventory" },
    { name = "toggle_flying", keys = { "pad:north", "key:f" }, help = "start or stop flying, if you are allowed to" },
    { name = "fly_down", keys = { "pad:east", "key:c" }, help = "go lower while flying" },
}

return actions
