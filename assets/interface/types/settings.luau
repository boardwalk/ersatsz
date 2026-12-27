--!strict
-- The types of require("@settings"), for the type checker and for editors.
-- `ersatsz-luaucheck --write` generates this file from src/interface.
-- docs/interface.md explains the functions.

export type NumberSetting = {
    kind: "number",
    key: string,
    help: string,
    at_start: boolean,
    value: number,
    default: number,
    min: number,
    max: number,
    whole: boolean,
}
export type BooleanSetting = {
    kind: "boolean",
    key: string,
    help: string,
    at_start: boolean,
    value: boolean,
    default: boolean,
}
export type ChoiceSetting = {
    kind: "choice",
    key: string,
    help: string,
    at_start: boolean,
    value: string,
    default: string,
    names: { string },
}
export type Setting = NumberSetting | BooleanSetting | ChoiceSetting
export type Section = { name: string, help: string, settings: { Setting } }

export type Settings = {
    list: () -> { Section },
    set: (section: string, key: string, value: number | boolean | string, keep: boolean?) -> (boolean, string?),
    count_changes: () -> number,
}

return (nil :: any) :: Settings
