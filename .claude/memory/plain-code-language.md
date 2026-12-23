---
name: plain-code-language
description: "2026-12-23: function names start with a verb, comments are short, few and plain; enforced by build.py lint folder by folder (CONVERTED); delete a comment when a good name says it"
metadata:
  type: feedback
---

The user finds the code's older style hard to read ("Yoda speak"): names like `curl_begun`, `pressed_of`, and long comments such as "Whether libcurl has been begun, which it is when first wanted". They would write `initialize_curl` and nothing more.

- Every function says what it does and starts with a verb, whether it has an effect or not. Yes-or-no functions may start with `is_`, `has_`, `can_`, `should_`.
- **Delete a comment if a good name says it.** Keep one only for a reason the code cannot show. Never squeeze the old sentences into fewer lines just to pass.
- Types, variables and log messages get plain words too (`StageShare` became `StageEventFilter`), though the lint does not cover them.

**Why:** odd grammar and names that only sometimes have a verb hurt the readability of the code; the user wanted it measured objectively.

**How to apply:** write all new code this way, everywhere. `build.py lint` checks the paths in `CONVERTED` (build.py): names by a clang-tidy custom check with `tools/function_verbs.txt`, comments by `tools/check_comments.py` (2 lines, 8 for a file's introduction, 20% of files over 50 lines, no sentence starting with What/Whether/How/Where/Which). Convert a folder at a time, client first, then add it to `CONVERTED`. Done: `src/fetch` and all of `src/client` (`reach` is now `host_connection`, `type` is `client_fonts`; the options and default controls moved from the top of `main.cpp` to `docs/running.md`). Next: another folder, the user's choice. Luau scripts and Python are not covered. See [[plain-interface-words]].
