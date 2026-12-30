-- Lists of objects in a value, which can hold no table: their ids, separated by commas.

local id_lists = {}

-- `object` can be an object or its id.
function id_lists.has_object(list: string?, object: any): boolean
    return list ~= nil and string.find("," .. list .. ",", "," .. tostring(object) .. ",", 1, true) ~= nil
end

-- Returns the list with the object at the end, if it is not in there yet.
function id_lists.add(list: string?, object: any): string
    if list == nil then
        return tostring(object)
    end
    return if id_lists.has_object(list, object) then list else `{list},{object}`
end

return id_lists
