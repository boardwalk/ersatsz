---
name: modes-and-commands
description: 2026-12-19 the user's rules for flying and the like — a mode is a toggle that changes a character's rules inside the simulation, uniform, no special cases, not made tight; toggles are commands to the server, the tick carries only per-tick actions
metadata:
  type: project
---

**Replaced 2026-12-30, by the user's steer:** no modes, messages or permission checks for flying in the engine. "All we need here to handle flying is Account level values accessible to kind scripts": the host puts the account's flags on the character (`account_flags`), and the character's script allows flying from an ordinary button. That someone can see who is an admin does not matter: "Our defense should not be obscurity." The character switches off its collisions itself (`body_radius = 0`). Returning to the start was removed: "we shouldn't be supporting it". Other such powers are to be done the same way. Still true from below: flying is a debug mode, uniform and not made tight.

Decided by the user on 2026-12-19, while working out how the camera goes on the wire. Built the same day: `sim::Controller::modes` with `sim::kFlying`, read by the character step (`fly`), set by `Simulation::mode` between ticks; the client asks with `host::Mode{seat, mode, on}`, the host checks the admin flag and tells followers `host::Moded`; `sim::kDown` is the one new action flag, `sim::kFlySpeed` the one speed. The client has no flying code left but the F key that asks.

**What the user said**
- Flying "is essentially a debug mode, and I would really like to not have to build special cases." Flyers should be "part of the simulation ... just ones that follow flying mode rules. Such as no collision". Other modes will come, "such as invulnerability", and "I would like all of that stuff to be handled uniformly."
- "it seems far simpler to just have it be a toggle that changes the rules of the character. There doesn't need to be any taking off. There doesn't need to be any landing. Hell, if the player gets themselves falling through the world or something, I don't actually fucking care. Again, I want to emphasize, this is a debug mode. We do not need to make it super freaking tight."
- Speed: "If something silly like camera zoom affects player speed, that should simply not be a thing ... The rule for character speed should be uniform. it should be based on the character's overall state and the position of the joystick."
- Toggling a mode "would actually be akin to sending a console command to the server, not reacting to a button push." What goes in a tick "is a set of actions that the player wants to perform on that tick", pre-resolved from the bindings into flags, compact; "special actions like toggling flying are a different class of thing."
- When I proposed skipping ground-making for flyers and a host-side landing rule: "It sounds like you're trying to special case flyers again, and I, again, don't think we should do that."

**Why:** special cases for a debug convenience had spread through the host, the wire, the client and were about to reach the camera message and recordings.

**How to apply:** a mode is per-character state in the simulation, read by the step rules; everything else treats a flyer as any character (ground, prediction, drawing, camera, recording). No rule exists only to make a debug mode safe or pleasant. A mode is turned on and off by a command the client sends the host, checked against the account's flags ([[permissions-with-accounts]]); a key on the client only sends that command. See [[discard-over-keep]], [[game-apart-from-netcode]], [[play-modes-architecture]].

**What flying does and does not do, as built (kept here, not in issues.md, since it is left loose on purpose):** a flyer takes keys it flies through and goes through portals; it stops flying wherever it is, inside the ground or not, going as fast as it was; it is drawn and followed by the ordinary follow camera, which cannot move out far enough to see the whole land unless the camera's `farthest` setting is raised.
