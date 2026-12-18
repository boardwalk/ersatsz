---
name: world-is-the-world
description: "2026-12-18: the world is the same for every character; nothing in it (a door, a key) may be there for one character and not for another"
metadata:
  type: feedback
---

The world is the world: no character experiences a differing version of
it. If a door is present, it is present; if it is not, it is not, whoever
is looking at it or acting on it.

**Why:** said by the user on 2026-12-18 after I built doors that were open
only to the character that had opened them (a body filter per character,
in step 2 of [[play-modes-architecture]]). Their words: "Doors should not
be per character ... that shouldn't differ based on who's seeing or
interacting with the door ... The general rule is that the world is the
world. We should not be making any character experience some sort of
differing version of it." They told me to ignore the gameplay implications
(a dungeon solved once is solved for everyone). They allowed that "there
may well be some logic that ends up affecting some characters and not
others, but not this specific door situation."

**How to apply:** anything that can be seen or bumped into is world state,
shared by every character and every player, kept with the world and not
with a player; what a character holds (keys in hand) is the character's.
Do not solve a multiplayer problem by giving each player their own view of
the world. The earlier note that opened doors were "kept per player, a
placeholder against shared dungeons" ([[world-as-pipeline]]) is superseded
by this. Also from the same message: players stopping each other is fine
for now, nothing about it is baked in, and the model is "we're just
sharing a larger simulation".
