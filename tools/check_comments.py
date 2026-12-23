"""Check that comments in C++, Luau and Slang are short, few and plainly worded.

    python tools/check_comments.py FILE...

Run by `build.py lint` on the code that PLAIN_CODE in build.py lists.
"""

import re
import sys
from pathlib import Path

MAX_LINES = 2
# The comment that introduces a file may be longer.
MAX_INTRODUCTION_LINES = 8
# Comment lines as a share of all lines but blank ones and the introduction.
# Shorter files are left out: two comments in a small header would exceed it.
MAX_SHARE = 0.20
MIN_LINES_FOR_SHARE = 50

# Sentences that start like this describe a thing ("What is pressed") where a
# verb or a name would do ("Get the pressed key").
OPENERS = ("What", "Whether", "How", "Where", "Which")
WORDS = ("begun", "nought", "but for", "let go")

STRING = re.compile(r'"(?:\\.|[^"\\])*"')
OPENER = re.compile(rf"(?:^|[.:;] )({'|'.join(OPENERS)})\b(?![^.]*\?)")
WORD = re.compile(rf"\b({'|'.join(WORDS)})\b", re.IGNORECASE)
IGNORED = re.compile(r"//\s*(NOLINT|clang-format )|--!")


def find_comments(lines: list[str], marker: str) -> list[tuple[int, list[str], bool]]:
    """The comments of a file, which start with a marker: the line each starts
    on, its text, and whether it has lines of its own rather than following
    code."""
    comments: list[tuple[int, list[str], bool]] = []
    continues = False
    for number, line in enumerate(lines, start=1):
        code, start, text = STRING.sub('""', line).partition(marker)
        alone = bool(start) and not code.strip()
        if not start or IGNORED.match(start + text):
            continues = False
        elif alone and continues:
            comments[-1][1].append(text.strip())
        else:
            comments.append((number, [text.strip()], alone))
            continues = alone
    return comments


def is_introduction(lines: list[str], start: int) -> bool:
    return all(not line.strip() or line.startswith("#") for line in lines[: start - 1])


def check_file(path: str) -> list[str]:
    lines = Path(path).read_text().splitlines()
    problems = []
    counted = 0
    total = sum(bool(line.strip()) for line in lines)
    marker = "--" if path.endswith(".luau") else "//"
    for start, text, alone in find_comments(lines, marker):
        longest = MAX_LINES
        if alone and is_introduction(lines, start):
            longest = MAX_INTRODUCTION_LINES
            total -= len(text)
        elif alone:
            counted += len(text)
        if len(text) > longest:
            problems.append(f"{path}:{start}: comment of {len(text)} lines, over {longest}")
        whole = " ".join(text)
        for opener in OPENER.findall(whole):
            problems.append(f'{path}:{start}: comment sentence starts with "{opener}"')
        for word in WORD.findall(whole):
            problems.append(f'{path}:{start}: comment says "{word}"')
    if total >= MIN_LINES_FOR_SHARE and counted / total > MAX_SHARE:
        problems.append(f"{path}: {counted / total:.0%} comments, over {MAX_SHARE:.0%}")
    return problems


def main() -> int:
    paths = sys.argv[1:]
    problems = [problem for path in paths for problem in check_file(path)]
    print("\n".join([*problems, f"comments: {len(problems)} problems in {len(paths)} files"]))
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
