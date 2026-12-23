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

**How to apply:** write all new code this way, everywhere. `build.py lint` checks the paths in `CONVERTED` (build.py): names by a clang-tidy custom check with `tools/function_verbs.txt`, comments by `tools/check_comments.py` (2 lines, 8 for a file's introduction, 20% of files over 50 lines, no sentence starting with What/Whether/How/Where/Which). Convert a folder at a time, client first, then add it to `CONVERTED`. Done: `src/fetch` and all of `src/client` (`reach` is now `host_connection`, `type` is `client_fonts`; the options and default controls moved from the top of `main.cpp` to `docs/running.md`). Then `src/game`, with the comments' reference parts in `docs/saved-world.md`. Then `src/sim`, with the rules of the simulation in `docs/simulation.md`. Then `src/session`, explained in `docs/session.md`. Then `src/net`, explained in `docs/network.md` (`Packer` → `Compressor`, `net/pack.*` → `compression.*`, `came`/`went` → `take_connected`/`take_disconnected`; the handshake uses Noise's own terms). Then `src/record` and `src/store`, with the encoding and the dump format in `docs/saved-world.md` (`record::value_of`/`read` → `make_value`/`read_value`, `cbor_of`/`value_of_cbor` → `write_cbor`/`read_cbor`, `text_of`/`value_of_text` → `write_text`/`read_text`, `as<T>()` → `get_if<T>()`, `Nothing` → `Null`, `record/named.h` → `variant.h`, `store::dump`/`load` → `make_dump`/`load_dump`). Left: `src/land`, `src/render`, `src/dungeon`, `src/view`, `src/interface`, `src/places`, `src/world`, `src/bindings` and the small ones. The verb list must not get words that read as nouns (its header says so): rename the function instead.

In `src/game`: files `kept` → `encoding`, `said` → `messages`, `following` → `follower_world`, `shelf` → `column_store`, `carried` → `simulation_types`, `contents` → `object_messages`. The pair that encodes a type its own way is `encode`/`decode` everywhere, not `kept`/`kept_as`. Field names and `kName` strings are renamed with the code, and lint checks that they match (`tools/check_saved_names.py`); raise the format numbers when they change ([[no-data-compatibility]]). Overrides (`Host::came`, `asked`, `ticked`) are renamed with their base class in `src/session`.

**Checking a rename:** clangd misses generic lambdas and mixes up a local that has the function's name, so compile. Where nothing saved or sent changes, recordings and a saved world written by the old and new builds must be identical; where names change, compare simulation checksums. For `src/net` and `src/session`, also have the old build serve and the new one join, and the other way round (`--serve 127.0.0.1:PORT --keep DIR`, `--headless --join`). `udp.cpp` has a part for Windows: build with `--target windows-x86_64`. Luau scripts and Python are not covered. See [[plain-interface-words]].
