#!/usr/bin/env python3
"""Check that saved and sent names match the names in the code.

    uv run python tools/check_saved_names.py FILE...

The name of a field in describe() must be the name of its member, and kName must be the
name of its type in snake_case. This finds names that were only changed in one place.
"""

import re
import sys
from pathlib import Path

FIELD = re.compile(r'\bfields\(\s*"([^"]*)",\s*[\w.]*?(\w+)\)')
TYPE = re.compile(r'\bstruct (\w+) \{\s*static constexpr std::string_view kName = "([^"]*)"')


def to_snake_case(name: str) -> str:
    return re.sub(r"(?<!^)(?=[A-Z])", "_", name).lower()


def check_file(path: str) -> list[str]:
    text = Path(path).read_text()
    pairs = [(found, found[1], found[2]) for found in FIELD.finditer(text)]
    pairs += [(found, found[2], to_snake_case(found[1])) for found in TYPE.finditer(text)]
    return [
        f'{path}:{text.count(chr(10), 0, found.start()) + 1}: "{name}" should be "{expected}"'
        for found, name, expected in pairs
        if name != expected
    ]


def main() -> int:
    paths = sys.argv[1:]
    problems = [problem for path in paths for problem in check_file(path)]
    print("\n".join([*problems, f"saved names: {len(problems)} problems in {len(paths)} files"]))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
