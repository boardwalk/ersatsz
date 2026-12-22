---
name: key-bindings
description: "2026-12-22: actions bound in bindings.luau, matched in C++ (src/bindings), layers per player; the agreed design, the four steps, and what is still hard-coded until step 2"
metadata:
  type: project
---

Agreed 2026-12-21: C++ matches bindings, the bindings are plain data in a Luau file beside `settings.luau`, and scripts will be able to define and answer actions. The user wants it "pretty flexible": many actions (use item 1 to 20), combinations (L1 + Cross), tap and hold, layers for open interface elements, sticks rebindable, analog a proper part of it.

**Order of work:** 1. actions, layers and the file; 2. tap, hold and modifiers; 3. actions defined by scripts; 4. the editor.

**Step 1, built 2026-12-22:** `src/bindings` (`Layer`, `Action`, `Player`), the game's actions declared in `src/client/controls.h`, checks in `ersatsz-bindingscheck`, `--bindings FILE|-`. An action is a kind of `settings::Setting`: `src/settings` can now hold several files (`settings::File`), so rewriting, live reload and keeping only changes are shared. Only buttons and directions exist; the wheel is two buttons that also say how far. The map layer lies over the world layer, and what the map does not bind falls through. The window layer comes before the interface, which is told `{ kind = "action", name = "show_settings" }`.

**Still by button until step 2,** because they are a hold, a tap or a drag: leaving (Backspace / Back held 1 s), going back to the start (R / Back let go), turning the camera by dragging with the right mouse button, a right click swinging it behind. Return / south to join also stays until joining changes.

**Decided for later:**
- The most modifiers held wins. A button acts at once unless something is also bound to holding it or it is a modifier; only then does its own action wait for release.
- `look` takes a stick's rate and the mouse's movement separately, so that mouse look does not depend on the frame rate.
- One set of bindings for everyone, for now. Keys bound by position, shown by the letter on the player's keyboard.
- Keyboard and gamepad always both active, no mode; hints show the last device used, per player; drift or a nudged mouse is not use.
- Alone, every device is the player's. With two or more, each keeps the device they joined with. Joining becomes "Add a player" in the menu, then a press on the device to use; when the others leave, all devices go back to the one left.
- The editor: actions in groups, only the device in hand with its own button names, warns of conflicts, resets one or all, sticks get swap and invert. F1 and basic menu navigation stay fixed so nobody is locked out.

**Why:** the user rejected keeping it in the settings file or wholly in scripts; bzr's keymap refused a whole file for one unknown name, and saved keymaps never got new defaults.

**How to apply:** a new control is an `Action` in `controls.h`, never a key tested where it is used. See [[luau-typing]], [[camera-rework]], [[bzr-camera-source]].
