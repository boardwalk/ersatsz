# Checks

`uv run build.py check` runs all of them in a few seconds. There are two kinds.

- **Checks of the engine** are C++ programs in `checks`, one for each part of `src`.
- **Checks of the game** are Luau scripts in `checks/game`. `ersatsz-gamecheck` runs them against the scripts in `assets/kinds`.

The engine is what is in `src`. The game is the engine with the scripts in `assets`. So a check of what a door, a key or a baddie does belongs in `checks/game`, and the engine and its checks should not know that there are any. Some older checks in `checks/sim`, `checks/host` and `checks/dungeon` still do, and are being moved or removed.

## When to add one

Add a check for a mistake that nobody would notice by playing for a minute: machines that disagree, an object that is lost, a world that cannot be opened, a dungeon that cannot be finished, or something that goes wrong once in 20 dungeons. How much a hit hurts is not one of these. Break the script on purpose once, to see that the check fails.

## Checks of the game

Each script in `checks/game` returns a function, which gets a `check`:

```lua
local types = require("@check")

return function(check: types.Check)
    local world = check.make_world({ { low = vector.create(-10, -1, -10), size = vector.create(20, 1, 20) } })
    local who = world:add_character(vector.zero)
    world:add_object("key", vector.create(1, 0, 0), { lock = 0 })
    world:step(4)
    check.expect(#world:find_objects("key") == 1, "there is a key")
end
```

Every world is separate, and starts empty apart from its ground. `checks/game/types/check.luau` lists everything that a check can do. An object is made in the step after `add_object`, and what it makes itself takes another step.
