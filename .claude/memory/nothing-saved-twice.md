---
name: nothing-saved-twice
description: "2026-12-30: a fact is stored in one place; what the host copies onto an object for scripts (name, account flags) is left out when it is saved; look in the store after adding a value"
metadata:
  type: feedback
---

The host puts facts from elsewhere on a character for the scripts to read, such as its name and its account's flags. An object is saved with all its values, so these copies ended up in the store too, without anyone deciding it. The user noticed by asking about the admin flag, and wanted the name out as well: "it's less obvious when this sort of stuff (duplication, possible stale values) happens when you don't have an explicit schema in front of you, but it doesn't make it less important."

**Why:** a second copy can go stale, and nothing shows that it is there.

**How to apply:** when a value on an object comes from somewhere else, leave it out in `Host::save`. After adding any saved value, look at a real world with `ersatsz-store dump` and ask of each field where its truth is. Say so before building if something has to be saved twice (the `Placement` of a place is, on purpose, because its object may be asleep). See [[no-data-compatibility]], [[engine-and-game]].
