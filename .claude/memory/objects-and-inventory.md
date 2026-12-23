---
name: objects-and-inventory
description: 2026-12-23 settlement paused until it has a reason; the inventory (a generic list of what a character holds), using and dropping objects all built 2026-12-23; things are called "objects"
metadata:
  type: project
---

Said by the user on 2026-12-23, after the planner was committed. Agreed the same day; the rename came first.

- **The settlement waits:** "give a settlement a reason before we add one."
- **An inventory:** the player sees and handles what their character holds, starting with keys, and can drop one. Generic rather than specific: everything carried "and all the details of those things"; icons and detail panels as things firm up. The generic list may stay as a debug view for those with the admin flag.
- **A few basic verbs to build on:** "move item from one owner to another, or use item or use item on another item." They asked whether objects should respond to messages from the player, and were not sure.
- **Terminology:** "We should probably call them objects": what the code calls a thing (unique id, kind, place, optional attributes).
- **Doors are to be used to open them:** "the ritual of having to actually use a door to open it, makes sense to me." A door vanishing in one frame is presentation, left for now.

**Why:** you can't tell what you hold except by remembering, and can't put a key down.

**How to apply:** see [[things-and-partitions]] for ownership (give, whole turns) which "move" rests on, [[modes-and-commands]] for actions belonging in the tick, [[game-planner]] for the paused settlement.

**Agreed 2026-12-23, my proposal, the user said yes to it and to both questions:**
- Not messages: they may go unheard, take a tick more, and never reach what is held. A kind's script gets `used = function(self, sim, who, with)` beside `step`, run as a whole turn when a player uses the object. The object acted on decides: "use key on door" is the door's `used`, with the key as `with`.
- Two verbs: give (to a character, an object or the ground; dropping needs no script) and use (with another, or not).
- Using a door finds the key if you hold it; opening uses the key up (one key, one door). A key is picked up by using it, not by walking over it.
- Use is E or the pad's west button, on the nearest usable object in reach in front, which is brightened. The inventory is I or d-pad down: kind, id and every attribute, with Use and Drop; the game goes on while it is open; one player at a time at first.
- Order: rename (done 2026-12-23), use and doors (built 2026-12-23), then the inventory with drop (built 2026-12-23).

**Using, as built:** `sim::Input` has `use` and `with`, ids and not a button, asked once (`merged` keeps one, `going_on` drops it where the last input is repeated). `Objects::take_turns(uses)` gives the used objects their turns first, refusing what is out of reach (`kUseReach`, 1.75 m from 0.8 m over the feet to the nearest of its box), in another's hands, or used with what the character does not hold. `Simulation::to_use(who)` is what they would use: the client brightens it and asks for it, and the bot uses it. A script needs `step`, `used` or both; `key.luau` and `door.luau` have only `used`. `sim::Kind::usable` and `used` for C++ kinds. `CHECK_CHECKSUM` `0cdb150774ff540c`, world format still 12.

**The inventory, as built:** `kOpenInventory` (I, d-pad down) in the world layer; `kCloseInventory` (I) in a layer of its own, which `WindowControls` in `src/client/main.cpp` hears and gives the interface as an action, as it does show_menu. `LevelStage::looking_in_` is the one seat that has it open; `interface_may_take` keeps the window to that player's device. `interface::Inventory` is the fact (objects with kind, id and every attribute in words, and `before`, the kind of what is in front); `use_object`, `drop_object` and `close_inventory` the requests; `assets/interface/inventory_panel.luau` the window. Use asks for what is in front to be used with the object, or the object by itself if nothing is. `sim::Input::drop` is an id, asked once as `use` is; `Objects::take_turns(uses, drops)` gives it to the ground with no script, only from the hands of who asks. It lies 0.8 m in front (at the feet, it was hidden inside the character), or under the feet at an edge or a step, or is not dropped with no ground within 64 m (`Partition::put_down_at`). `kBuild` and recordings 18.

**To see it without a display:** `--headless` hears no devices, has a bot play, and runs the interface only for the last frames. A temporary patch to `main.cpp` that pushes SDL key and gamepad events by frame number, turns the bot off and draws every frame shows real presses in a screenshot, a second player's gamepad included. Undo it after.

**The rename:** `sim::Object`, `Objects`, `ObjectId`, `sim/object.h`, `sim/objects.*`; a script's variable for one is `object`. "Thing" in the code is now only plain English. World format 12, `session::kBuild` and recordings 16, since names in what is kept and sent changed. Memory notes from before say "thing".
