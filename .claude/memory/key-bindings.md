---
name: key-bindings
description: "2026-12-22: actions bound in bindings.luau, matched in C++ (src/bindings), layers per player; the agreed design and the four steps, of which 1 and 2 are built"
metadata:
  type: project
---

Agreed 2026-12-21: C++ matches bindings, the bindings are plain data in a Luau file beside `settings.luau`, and scripts will be able to define and answer actions. The user wants it "pretty flexible": many actions (use item 1 to 20), combinations (L1 + Cross), tap and hold, layers for open interface elements, sticks rebindable, analog a proper part of it.

**Order of work:** 1. actions, layers and the file; 2. tap, hold and modifiers; 3. actions defined by scripts; 4. the editor.

**Step 1, built 2026-12-22:** `src/bindings` (`Layer`, `Action`, `Player`), the game's actions declared in `src/client/controls.h`, checks in `ersatsz-bindingscheck`, `--bindings FILE|-`. An action is a kind of `settings::Setting`: `src/settings` can now hold several files (`settings::File`), so rewriting, live reload and keeping only changes are shared. The wheel is two buttons that also say how far. The map layer lies over the world layer, and what the map does not bind falls through. The window layer comes before the interface, which is told `{ kind = "action", name = "show_settings" }`.

**Step 2, built 2026-12-22:** `"pad:l1+south"`, `(tap)` under 0.3 s, `(hold)` 0.35 s, `(hold 1)` for a time of its own; the most held along wins within the highest layer that has a match. A button acts at once unless it is also bound to being held or is held along with something in a layer in force; then its own action waits for release, and is dropped if it was used. Directions never wait. Sticks can have buttons held along too. The mouse looks as `"mouse:right+motion"` (kind `Look`), refused with nothing held, since a pointer held for good needs to know when the interface wants it. Leaving, going back, the right-drag and the right click are actions now; `Stage::holds_mouse` says when the window holds the pointer. A `Player` in each seat, and one a device in main.cpp for the window layer, both given every layer so that each knows what is held for what.

Only Return / south to join is still by button, until joining changes.

**Decided for later:**
- One set of bindings for everyone, for now. Keys bound by position, shown by the letter on the player's keyboard.
- Keyboard and gamepad always both active, no mode; hints show the last device used, per player; drift or a nudged mouse is not use.
- Alone, every device is the player's. With two or more, each keeps the device they joined with. Joining becomes "Add a player" in the menu, then a press on the device to use; when the others leave, all devices go back to the one left.
- The editor: actions in groups, only the device in hand with its own button names, warns of conflicts, resets one or all, sticks get swap and invert. F1 and basic menu navigation stay fixed so nobody is locked out.

**Why:** the user rejected keeping it in the settings file or wholly in scripts; bzr's keymap refused a whole file for one unknown name, and saved keymaps never got new defaults.

**How to apply:** a new control is an `Action` in `controls.h`, never a key tested where it is used. See [[luau-typing]], [[camera-rework]], [[bzr-camera-source]].
