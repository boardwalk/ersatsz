"""Check that the functions of Luau scripts and shaders start with a verb.

    python tools/check_function_names.py FILE...

Run by `build.py lint`, which checks C++ with clang-tidy instead. All three use the
verbs in function_verbs.txt. These functions are not checked:

- functions in a Luau table, such as `step = function`, and `on_...`, which are named
  after the event that calls them
- the entry points of shaders, which are named after their stage
- shader functions that start with a capital, which AMD's headers call
"""

import re
import sys
from pathlib import Path

VERBS = Path(__file__).with_name("function_verbs.txt")
PREFIXES = ("is", "has", "can", "should")
# The widgets of the interface toolkit are named after what they show.
WIDGETS = {
    f"ui.{name}"
    for name in ("row", "column", "stack", "list", "text", "space", "button",
                 "checkbox", "slider", "menu", "picker", "field", "echo", "window")
}  # fmt: skip

# `function NAME(`, `local function NAME(`, `local NAME = function(`, and `NAME =
# function(` outside a table, for a name that was declared earlier.
LUAU = re.compile(
    r"^\s*(?:local\s+)?function\s+(?P<a>[\w.:]+)|^\s*local\s+(?P<b>\w+)[^=\n]*=\s*function\b"
    r"|^(?P<c>\w+)\s*=\s*function\b",
    re.MULTILINE,
)
# `TYPE NAME(...) {`, with or without a semantic before the brace.
SLANG = re.compile(
    r"^[ \t]*(?:static[ \t]+|inline[ \t]+)*(?!else\b|return\b)[A-Za-z_][\w<>, ]*[ \t]+"
    r"(?P<a>[a-z_]\w*)\s*\([^;{}]*\)\s*(?::\s*\w+\s*)?\{",
    re.MULTILINE,
)
ENTRY_POINT = re.compile(r'\[shader\("\w+"\)\]\]?\s*(\[[^\]]*\]\s*)*$')


def find_functions(source: str, luau: bool) -> list[tuple[int, str]]:
    """Find the line and name of each function that must start with a verb."""
    functions = []
    for found in (LUAU if luau else SLANG).finditer(source):
        group = next(name for name, text in found.groupdict().items() if text)
        if luau or not ENTRY_POINT.search(source, 0, found.start()):
            line = source.count("\n", 0, found.start(group)) + 1
            functions.append((line, found[group]))
    return functions


def check_file(path: str, verbs: set[str]) -> list[str]:
    luau = path.endswith(".luau")
    starts = {*verbs, *PREFIXES, "on"} if luau else {*verbs, *PREFIXES}
    return [
        f"{path}:{line}: {name} does not start with a verb"
        for line, name in find_functions(Path(path).read_text(), luau)
        if name not in WIDGETS and re.split(r"[.:]", name)[-1].split("_")[0] not in starts
    ]


def main() -> int:
    lines = VERBS.read_text().splitlines()
    verbs = {line for line in lines if line and not line.startswith("#")}
    paths = sys.argv[1:]
    problems = [problem for path in paths for problem in check_file(path, verbs)]
    print("\n".join([*problems, f"function names: {len(problems)} problems in {len(paths)} files"]))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
