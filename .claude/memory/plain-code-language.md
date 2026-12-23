---
name: plain-code-language
description: "2026-12-23: function names start with a verb, and comments, messages and docs are short and plain; build.py lint checks names and comments; the whole repository was converted; delete a comment when a good name says it"
metadata:
  type: feedback
---

The user finds the code's older style hard to read ("Yoda speak"): names like `curl_begun`, `pressed_of`, and long comments such as "Whether libcurl has been begun, which it is when first wanted". They would write `initialize_curl` and nothing more.

- Every function says what it does and starts with a verb, whether it has an effect or not. Yes-or-no functions may start with `is_`, `has_`, `can_`, `should_`.
- **Delete a comment if a good name says it.** Keep one only for a reason the code cannot show. Never squeeze the old sentences into fewer lines just to pass.
- Types, variables and log messages get plain words too (`StageShare` became `StageEventFilter`), though the lint does not cover them.

**Why:** odd grammar and names that only sometimes have a verb hurt the readability of the code; the user wanted it measured objectively.

**How to apply:** write everything new this way: code, comments, messages, Python, CI files and docs. `build.py lint` checks `src`, `checks`, `tools`, the scripts and the shaders: C++ names by a clang-tidy custom check with `tools/function_verbs.txt`, names in scripts and shaders by `tools/check_function_names.py`, comments by `tools/check_comments.py` (2 lines, 8 for a file's introduction, 20% of files over 50 lines, no sentence starting with What/Whether/How/Where/Which). There is no lint for messages, Python or docs.

The whole repository was converted by 2026-12-23, ending with the messages, the Python and the docs, because the user wanted "the awkward wording to be gone entirely, at least as of this pass". The renames are in the git history. `docs/game.md` is the user's own file: leave it alone. The user's answers in `docs/world-scale-and-travel.md` are in their own words: never reword them.

- A message stands alone and is in the present tense. A check's message states what should be true, except in the simulation check, where it states the fault. Failures say "could not ...".
- Check each reworded text against the code it describes. Several first attempts read well and were wrong.
- Widgets (`ui.button`), functions in a Lua table (`step = function`), `on_...`, shader entry points and AMD's own functions keep their names.
- The types under `assets/**/types` are generated: run `ersatsz-luaucheck --write` after changing a script function's description.

**Checking a rename:** clangd misses generic lambdas and mixes up a local that has the function's name, so compile. It also misses code that this machine does not compile: build `--target windows-x86_64` and `--config profile`, and read the Mac blocks. clangd must get its own TMPDIR that is removed: killed, it leaves its files in /tmp (47 GB on 2026-12-23). Field names and `kName` strings are renamed with the code (`tools/check_saved_names.py` checks that they match), and the format numbers are raised ([[no-data-compatibility]]). Where nothing saved or sent changes, compare recordings and a saved world from the old and new builds. For shaders, compare the SPIR-V without debug names, and for `build.py` the generated Ninja files. See [[plain-interface-words]].
