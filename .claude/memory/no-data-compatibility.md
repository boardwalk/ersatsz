---
name: no-data-compatibility
description: "2026-12-23, standing rule: never keep old saved worlds, recordings or network formats readable; rename and reshape saved and sent data freely, for the several years of development left"
metadata:
  type: feedback
---

Existing data does not need to be kept. When a saved or sent name, field or layout has a better form, change it. Only saved worlds have a number to raise, so that an old one is moved aside rather than misread. Do not write migrations, aliases, readers for old forms, or keep an old word in a string because a file uses it.

**Why:** the user said on 2026-12-23 that several years of development are left, and that trying to retain data is counterproductive. It was said after a rename had left the old words in saves and messages.

**How to apply:** when renaming code, rename the matching strings (`kName`, `describe` fields, store keys) in the same change, and raise `kFormat` (`src/game/host.cpp`) if what is saved in a world changes. **Do not touch `session::kBuild`**, and recordings have no number: the user stopped both on 2026-12-24 ([[no-guards-before-release]]). This is about formats: it is not leave to delete the user's own files. See [[plain-code-language]], [[no-unused-support]], [[discard-over-keep]].
