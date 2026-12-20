---
name: nothing-in-the-repo-from-testing
description: 2026-12-20: testing of any kind creates nothing in the repository, empty directories included; checks and my own scripts write to temporary folders
metadata:
  type: feedback
---

Testing must create nothing in the repository: no files, no empty directories. What a check or a trial run writes goes in a temporary folder.

**Why:** on 2026-12-20 the user found 1,505 empty directories at the top of the repo ("what are all these empty garbage directories in my repo?"). A measuring script of mine in the scratchpad had done `cd` into the repo and then `mkdir -p $D/$NAME.c$i` unquoted; a zsh loop (`set -- $spec`, which zsh does not split) gave it a name with spaces, so the pieces became relative paths in the repo. Git does not show empty directories, so `git status` stayed clean and I did not see them. The user then said: "can we not create anything in our repo during any testing? empty dirs or otherwise? it seems like that should be happen in temp directories."

**How to apply:**
- Checks in the repo write under the system's temp folder. `build.py check` uses a folder it removes on success and names on failure; `ersatsz-viewcheck` saves wrong pictures under temp. A new check or tool that writes anything follows this. My reading, not said by the user: the build's own products under `build/` and the root `compile_commands.json` are building, not testing, and stay.
- My own scripts live in and write to the scratchpad only, by absolute path. Do not `cd` into the repo in a script that also makes files; quote every variable; in zsh split a string with `${=spec}` or pass the words separately.
- After a run of my own, look for strays with `find . -maxdepth 1 -newer MARKER` or `find . -maxdepth 1 -type d -empty`, since `git status` does not show empty directories or ignored files.
- Do not `import build` or the tools from a script without `python -B`: it leaves `__pycache__` in the repo.

Related: [[logging]] (running without writing to the user's own folder), [[verifying-builds]].
