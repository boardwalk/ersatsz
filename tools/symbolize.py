"""Says, of each frame of a crash's trace in a log, the function it was in,
and its file and line: the program writes only the file of each frame and how
far into it, which llvm-symbolizer turns into these.

    uv run tools/symbolize.py LOG [--program PROGRAM]

The program must be the one that wrote the log, with its debug information,
which every build keeps. A log from another machine names the program where
it was there: --program gives where that program is here.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path, PureWindowsPath

# A frame as the program writes it: crash:   #3 "/path/to/ersatsz" 0x1a2b3c
FRAME = re.compile(r'^crash:\s+#(\d+) "(.*)" (0x[0-9a-f]+)$')


def symbolizer() -> str:
    """llvm-symbolizer: the pinned LLVM's if ERSATSZ_LLVM names it, else the
    first on the path."""
    if root := os.environ.get("ERSATSZ_LLVM"):
        return str(Path(root) / "bin" / "llvm-symbolizer")
    found = shutil.which("llvm-symbolizer")
    if not found:
        sys.exit("symbolize: llvm-symbolizer not found; install LLVM or set ERSATSZ_LLVM")
    return found


def linked_at(module: str) -> int:
    """Where a Windows program or library was linked to be loaded, which
    llvm-symbolizer counts its addresses from; 0 for any other file, or one
    that is not here."""
    try:
        with open(module, "rb") as file:
            start = file.read(4096)
    except OSError:
        return 0
    if start[:2] != b"MZ":
        return 0
    # The DOS header says where the PE header is; the image base is 24 bytes
    # into its optional header, which follows the 4-byte signature and the
    # 20-byte file header, in a 64-bit program.
    pe = int.from_bytes(start[0x3C:0x40], "little")
    optional = pe + 4 + 20
    if start[pe : pe + 4] != b"PE\0\0" or start[optional : optional + 2] != b"\x0b\x02":
        return 0
    return int.from_bytes(start[optional + 24 : optional + 32], "little")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("log", type=Path)
    parser.add_argument("--program", type=Path, help="where the program that crashed is here")
    options = parser.parse_args()

    frames = []
    for line in options.log.read_text(errors="replace").splitlines():
        if match := FRAME.match(line):
            number, module, offset = match.groups()
            # A Windows log names files as Windows does, with backslashes.
            if options.program and PureWindowsPath(module).name == options.program.name:
                module = str(options.program)
            frames.append((number, module, offset))
    if not frames:
        print(f"symbolize: {options.log} has no trace of a crash")
        return 1

    # The first frame is the instruction the program stopped at; each after it
    # is where a call returns to, just after the call, and the byte before it
    # is in the line that called.
    asked = "".join(
        f'"{module}" {hex(linked_at(module) + int(offset, 16) - (number != "0"))}\n'
        for number, module, offset in frames
    )
    answer = subprocess.run(
        [symbolizer(), "--output-style=JSON", "--demangle"],
        input=asked, capture_output=True, text=True, check=True,
    )
    for (number, module, offset), line in zip(frames, answer.stdout.splitlines(), strict=True):
        found = [s for s in json.loads(line).get("Symbol", []) if s.get("FunctionName")]
        if not found:
            print(f"#{number:<3} {offset} in {Path(module).name}")
            continue
        # Functions put inside others are listed innermost first, each its own line.
        for depth, symbol in enumerate(found):
            where = f"{symbol['FileName']}:{symbol['Line']}" if symbol["FileName"] else module
            lead = f"#{number:<3}" if depth == 0 else "    "
            print(f"{lead} {symbol['FunctionName']}  {where}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
