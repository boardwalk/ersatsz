# Settings and bindings

The client has two files that the player can edit: `settings.luau` and `bindings.luau`. `docs/running.md` says where they are. Both are Luau scripts that return a table of sections:

```lua
return {
    camera = {
        stick_speed = 3,
    },
}
```

The script can compute values, but it has no functions to call, and it is stopped after 0.25 seconds.

## How the files are handled

- When the client starts, it writes each file again, with every setting and its description. A setting at its default is commented out, so a new default reaches everyone who did not change it. Other comments are lost, and a computed value is replaced by its result.
- A file with an error is left as it is, and the defaults are used.
- While the client runs, it checks the files twice a second and applies changes. A setting marked `(at start)` waits for the next start.
- A value that is not allowed is logged, and the setting keeps its value.

## Declaring a setting

A setting is declared once, where it is used:

```cpp
const settings::Section kSection("camera", "How the camera moves.");
const settings::Number kStickSpeed(kSection, "stick_speed", 2.5F, 0.1F, 10.0F,
                                   "radians a second the right stick turns it");
```

A number declared with `settings::Digits::Whole` is rounded to a whole one.

`kStickSpeed.get()` returns the value. Only the main thread may use settings. Code that computes something from them can check `count_changes()` on the section to know when to do it again.

The simulation must never use a setting, because it has to do the same on every machine. The tick rate is a setting of the host only, which reads it when a world starts and tells its clients.

## Bindings

`bindings.luau` works the same way. Its sections are layers, such as playing in the world or using the map, and its settings are actions. An action has a list of bindings:

```lua
return {
    world = {
        jump = { "pad:west", "key:space" },
    },
}
```

The comment at the top of the file explains the names. Keys are named by their place on a US keyboard, so a binding is in the same place on every keyboard.

```cpp
const bindings::Layer kWorld("world", "Playing in the world.");
const bindings::Action kJump(kWorld, "jump", bindings::Kind::Button,
                             {"pad:south", "key:space"}, "jump");
```

## Which action a button does

- The highest active layer that has a binding for the button gets it. In that layer, the binding with the most modifiers is used. With L1 held, South does what `pad:l1+south` is bound to, if there is such a binding.
- A button belongs to that layer until it is released. A button that opens the map does nothing in the map until it is pressed again.
- An action normally starts when the button is pressed. If the button is also bound to being held, or is a modifier in an active layer, its own action waits until the button is released. It is skipped if the button was used for something else by then.
- Directions never wait.
- A button counts as held until a tick has seen it, so a short tap is not lost.
