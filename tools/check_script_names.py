"""Check that the functions of Luau scripts start with a verb.

    python tools/check_script_names.py FILE...

Run by `build.py lint`. The verbs are those of the C++ code, in
function_verbs.txt. Functions in a table, such as `step = function`, are left
out: they are named after the event that calls them.
"""

import re
import sys
from pathlib import Path

VERBS = Path(__file__).with_name("function_verbs.txt")
PREFIXES = ("is", "has", "can", "should")
# The toolkit's widgets are named after what they put on the screen.
WIDGETS = {
    f"ui.{name}"
    for name in ("row", "column", "stack", "list", "text", "space", "button",
                 "checkbox", "slider", "menu", "field", "window")
}  # fmt: skip

# `function NAME(`, `local function NAME(`, `local NAME = function(`, and
# `NAME = function(` outside any table, for one declared before.
FUNCTION = re.compile(
    r"^\s*(?:local\s+)?function\s+([\w.:]+)|^\s*local\s+(\w+)[^=]*=\s*function\b"
    r"|^(\w+)\s*=\s*function\b",
    re.MULTILINE,
)


def check_file(path: str, verbs: set[str]) -> list[str]:
    source = Path(path).read_text()
    problems = []
    for found in FUNCTION.finditer(source):
        name = found[1] or found[2] or found[3]
        # `panel.on_back` runs when something happens, like the table functions.
        last = re.split(r"[.:]", name)[-1]
        if name not in WIDGETS and last.split("_")[0] not in {*verbs, *PREFIXES, "on"}:
            line = source.count("\n", 0, found.start(found.lastindex or 0)) + 1
            problems.append(f"{path}:{line}: {name} does not start with a verb")
    return problems


def main() -> int:
    lines = VERBS.read_text().splitlines()
    verbs = {line for line in lines if line and not line.startswith("#")}
    paths = sys.argv[1:]
    problems = [problem for path in paths for problem in check_file(path, verbs)]
    print("\n".join([*problems, f"script names: {len(problems)} problems in {len(paths)} files"]))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
