--!strict
-- What require("@settings") gives the interface's scripts, for the type
-- checker and for editors. Written by `ersatsz-luaucheck --write` from
-- src/interface/settings_script.cpp: change it there.

-- A setting, by its kind.
export type NumberSetting = {
    kind: "number",
    key: string,
    help: string,
    at_start: boolean,
    value: number,
    default: number,
    min: number,
    max: number,
}
export type TruthSetting = {
    kind: "truth",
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
export type Setting = NumberSetting | TruthSetting | ChoiceSetting
export type Section = { name: string, help: string, settings: { Setting } }

export type Settings = {
    list: () -> { Section },
    set: (section: string, key: string, value: number | boolean | string, keep: boolean?) -> (boolean, string?),
    changes: () -> number,
}

return (nil :: any) :: Settings
