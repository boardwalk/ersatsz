---
name: key-bindings
description: "2026-12-22: actions bound in bindings.luau, matched in C++ (src/bindings), layers per player; the agreed design; all built but actions defined by scripts, which wait for a panel that needs them"
metadata:
  type: project
---

Agreed 2026-12-21: C++ matches bindings, the bindings are plain data in a Luau file beside `settings.luau`, and scripts will be able to define and answer actions. The user wants it "pretty flexible": many actions (use item 1 to 20), combinations (L1 + Cross), tap and hold, layers for open interface elements, sticks rebindable, analog a proper part of it.

**Order of work:** 1. actions, layers and the file; 2. tap, hold and modifiers; 3. actions defined by scripts; 4. the editor.

**Step 1, built 2026-12-22:** `src/bindings` (`Layer`, `Action`, `Player`), the game's actions declared in `src/client/controls.h`, checks in `ersatsz-bindingscheck`, `--bindings FILE|-`. An action is a kind of `settings::Setting`: `src/settings` can now hold several files (`settings::File`), so rewriting, live reload and keeping only changes are shared. The wheel is two buttons that also say how far. The map layer lies over the world layer, and what the map does not bind falls through. The window layer comes before the interface, which is told `{ kind = "action", name = "toggle_menu" }`.

**Step 2, built 2026-12-22:** `"pad:l1+south"`, `(tap)` under 0.3 s, `(hold)` 0.35 s, `(hold 1)` for a time of its own; the most held along wins within the highest layer that has a match. A button acts at once unless it is also bound to being held or is held along with something in a layer in force; then its own action waits for release, and is dropped if it was used. Directions never wait. Sticks can have buttons held along too. The mouse looks as `"mouse:right+motion"` (kind `Look`), refused with nothing held, since a pointer held for good needs to know when the interface wants it. Leaving, going back, the right-drag and the right click are actions now; `Stage::holds_mouse` says when the window holds the pointer. A `Player` in each seat, and one a device in main.cpp for the window layer, both given every layer so that each knows what is held for what.

**Devices, built 2026-12-22:** alone, every device is the player's (one `bindings::Player` hears them all). "Add a player" in the menu (F1 / Options) asks for a press on the device to use, which the stage hears itself (`Page::Device`, `claims`); Escape or a pad's east goes back. If the one taken was the first player's last used, they have the next free one pressed. With two or more each has their own; when one is left, all are theirs again. Joining by Return / south is gone.

**The editor, built 2026-12-22:** "Controls" in the menu. `bindings::Editor` (`src/bindings/editor.*`) has all the logic and is checked in `ersatsz-bindingscheck`; it hears what is pressed itself, tells `interface::Controls` and answers requests; `controls_panel.luau` draws, and since 2026-12-28 also keeps the page (which device, which action is edited), so every request names its action and device. One kind of device at a time, and every change and reset is only for that one. Waits 5 s for a press; F1 cannot be bound. What replaces a hold is still a hold. The last gamepad button for toggle_menu cannot be removed. Sharing a button is warned of, not refused; world and map sharing one is not a conflict. Names on buttons: `src/bindings/labels.*`, by gamepad type and keyboard layout. "Invert look" is the setting `camera.stick_invert`.

**Order changed 2026-12-22,** the user agreeing: step 3 (script actions) waits for the first panel that needs it, such as an inventory; the editor must then list them too.

**Decided for later:**
- One set of bindings for everyone, for now. Keys bound by position, shown by the letter on the player's keyboard.
- Keyboard and gamepad always both active, no mode; hints show the last device used, per player; drift or a nudged mouse is not use.

**Why:** the user rejected keeping it in the settings file or wholly in scripts; bzr's keymap refused a whole file for one unknown name, and saved keymaps never got new defaults.

**Step 3, built 2026-12-30:** the game's actions are a list in `assets/actions.luau`, read by the client from its own files at startup (`src/client/game_actions.*`), before `bindings.luau`, or saved keys would be dropped as unknown. One rule: a press goes to the interface first, and to the character's script if nobody uses it. The names went from the sample that trains the wire's compression: 7 to 18 bytes more in a packet while a button is held, 3 to 5 fewer while walking.

**How to apply:** a new control of the game is a line in `assets/actions.luau`; only what the client carries out itself is an `Action` in `controls.h`. Never test a key where it is used. See [[luau-typing]], [[camera-rework]], [[bzr-camera-source]].

**Escape, 2026-12-24:** `toggle_menu` is bound to Escape as well as Start by default, since the user could not find a way out of the game without a gamepad (F1 was built in, but nothing said so). Going back is an action too, `go_back` in the layer `menus` (Escape and the pad's east), after the user asked why it was not "treated as a normal event": each device's `menu_player` in `WindowControls` offers it to the interface first, and if no window uses it, the press goes on to the other bindings, so Escape opens the menu. No state about open windows is kept. The last gamepad button for `go_back` cannot be removed, like that of `toggle_menu`. Arrows, the D-pad and Tab stay fixed in the toolkit. The editor can bind Escape too (the user's idea): to cancel, wait 5 s, or go back with the other kind of device.

**Cleaned up 2026-12-27,** at the user's wish, after the actions had grown one by one: one action that toggles instead of one to open and one to close (`toggle_inventory`, `toggle_map`), one `look`, `zoom_in` and `zoom_out` for the camera and the map (the map has no layer of its own any more), and names that say what the player gets (`reset_camera`, was look_behind). The inventory is on the share button, and `return_to_start` (was the world's go_back) has no gamepad button any more. The same day `select` (south, Return, Space, keypad Enter) joined `go_back` in `menus`: it was fixed in the toolkit. The user likes good pairs of verbs: The third round: `toggle_menu`, `toggle_flying` and `fly_down` (were show_menu, fly, down). Names are never kept to spare saved bindings. Select and Go back were chosen over Activate and Back, and over Confirm and Cancel, since leaving the settings does not undo them. It passes on in the same way, so South still jumps with no window open; while typing, Return goes to the field.
