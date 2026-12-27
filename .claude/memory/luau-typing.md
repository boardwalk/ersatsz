---
name: luau-typing
description: "2026-12-17: interface scripts strictly type-checked and linted by ersatsz-luaucheck; require is @game/PATH and @host/@settings; types generated from the C++ registrations; tests excluded"
metadata:
  node_type: memory
  type: project
  originSessionId: afa0f28f-d9f1-4bc2-bbd7-c21b4ed0d35c
  modified: 2026-12-18T01:32:20.461Z
---

Decided and built 2026-12-17. The user wants as many scripts as reasonably possible
strictly checked, "just like we have lints for C++", without going overboard. Scripts
that are only tests may be excluded.

- `ersatsz-luaucheck` (`tools/luaucheck`) uses Luau's Analysis and Config. These are
  built as a separate `LuauAnalysis` library, only for this program; the game never
  type-checks.
- It checks every `.luau` under `assets`, in two parts: `assets/interface` by its own
  `.luaurc`, and the rest (kinds, planner; since 2026-12-23) by `assets/.luaurc`:
  strict mode, all lints, and `lintErrors`. `checks/interface` is not checked.
- It runs in `build.py check` and after clang-tidy in `build.py lint`. It takes
  about 0.04 s.
- `require` paths are absolute since 2026-12-26, by the user's wish (like one `-I` in
  C++; "the dot seems like line noise"): `@game/kinds/shared/health`, with `@game` for
  `assets`. `./` is refused. A bare `kinds/...` would break Luau's own rule and so
  editors. `@host`, `@settings`, `@sim`, `@planner`, `@dungeon` are what the game gives. This was chosen so the checker, the game and
  editors (luau-lsp) all resolve the same way.
- The C++ registration tables carry each function's Luau type. `write_host_types()` and
  `settings_types()` write `assets/interface/types/*.luau`; the checker fails if
  those files are stale, and `ersatsz-luaucheck --write` updates them.
- The API is shaped for the checker (2026-12-17, user's go-ahead):
  - `Event` is a union tagged by `kind`, one type per kind (`KeyDown`, `MouseMove`, ...),
    each with only its own fields, from `kEventKinds` in host.cpp. The `repeat` field
    is `repeated`.
  - `Facts` is a record declared by `interface::kFacts` (host.h); the host refuses
    undeclared, wrongly typed or missing facts.
  - Effects carry `color = {...}` as a field, not as numbered entries.
- Luau gotchas: intersections of table types fail checks, so props types are
  written out flat. Misspelt fields in literals are not caught by Luau, so the checker
  adds an ExtraField rule (tested by tools/luaucheck/checks). Untagged unions of tables with
  optional fields refuse literals, so tag them, one member per tag value. Narrowing
  through `a or b` on two tags can leave fields `unknown`, so take tags apart. A
  function that reassigns its own parameters confuses the solver.

**Why:** catch mistakes in scripts before they run, as the C++ lints do.

**How to apply:** new scripts must pass strict mode. Entries declare
`local entry: host.Entry = {...}`. Add new host functions with their type in
`kFunctions`, then run `--write`. Open items are under "Luau types" in `issues.md`.
See [[interface-toolkit]].

**2026-12-19, facts and requests declared once:** what the client tells the scripts is `interface::Facts` (`src/interface/facts.h`: `Menu`, `Joining`, `Character`, `Timing`), and what the scripts ask is `interface::Request`, a variant of small structs each with a `kWhat` name (`src/interface/requests.h`). Each struct says its fields with `describe` (record/fields.h); the host turns them to and from Lua tables through `record::Value`, and `write_host_types()` writes their Luau types from the same `describe` (a tagged union for `Request`), so `ersatsz-luaucheck` refuses a misspelt request name or field (tried: `what = "qiut"`, `adress =`). Scripts ask with `host.request({ what = "login", name = ..., password = ..., remember = ... })`. A stage gives its facts in `Stage::tell(interface::Facts&)` and takes `Stage::request(const interface::Request&)`. To add a fact or a request: add the field or struct there, run `build/<config>/bin/ersatsz-luaucheck --write`. The toolkit has `win:focus_first()` and `ui.is_equal(a, b)` (deep equality, for "has the fact changed"). Requests are not recorded any more (see [[frame-capture]]).

**2026-12-23, kinds and the planner typed:** the user wanted to look at these scripts and know what the arguments and return values are. A kind is `local types = require("@sim")`, `local door: types.Kind<Door> = {...}`, where `Door` lists what it carries; the planner is `types.Planner` from `@planner`. The types, with words on each function, are `assets/types/sim.luau` and `planner.luau`, written from `kFunctions` and the text beside it in `src/sim/scripts.cpp` (`get_script_types`) and `src/game/planner.cpp` (`Planner::get_script_types`); they are the one place the scripts' API is described. `require` there gives only those, and nothing (nil) when run. Limits, by design: what another object carries is `any`, and a kind is taken at its word about what it carries. See [[things-and-partitions]], [[game-planner]].
