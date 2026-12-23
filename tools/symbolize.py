"""Show the function, file and line for each frame of a crash in a log.

    uv run tools/symbolize.py LOG [--program PROGRAM]

The log only has the program or library of each frame, and an offset into it.
llvm-symbolizer finds the rest. The program must be the one that wrote the log, with its
debug information, which every build has. For a log from another machine, give the path
of the program on this machine with --program.
"""

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path, PureWindowsPath

# A frame in the log: crash:   #3 "/path/to/ersatsz" 0x1a2b3c
FRAME = re.compile(r'^crash:\s+#(\d+) "(.*)" (0x[0-9a-f]+)$')


def find_symbolizer() -> str:
    """Find llvm-symbolizer, in the LLVM that ERSATSZ_LLVM names or on the path."""
    if root := os.environ.get("ERSATSZ_LLVM"):
        return str(Path(root) / "bin" / "llvm-symbolizer")
    found = shutil.which("llvm-symbolizer")
    if not found:
        sys.exit("symbolize: llvm-symbolizer not found; install LLVM or set ERSATSZ_LLVM")
    return found


def read_image_base(module: str) -> int:
    """Return the address that a Windows program or library was linked for, which
    llvm-symbolizer adds to its addresses. Return 0 for other files, and for files that
    are not on this machine."""
    try:
        with open(module, "rb") as file:
            start = file.read(4096)
    except OSError:
        return 0
    if start[:2] != b"MZ":
        return 0
    # The DOS header has the position of the PE header, which is a 4-byte signature and
    # a 20-byte file header. The optional header follows, with the image base at byte 24
    # in a 64-bit program.
    pe = int.from_bytes(start[0x3C:0x40], "little")
    optional = pe + 4 + 20
    if start[pe : pe + 4] != b"PE\0\0" or start[optional : optional + 2] != b"\x0b\x02":
        return 0
    return int.from_bytes(start[optional + 24 : optional + 32], "little")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("log", type=Path)
    parser.add_argument("--program", type=Path, help="the path of the program on this machine")
    options = parser.parse_args()

    frames = []
    for line in options.log.read_text(errors="replace").splitlines():
        if match := FRAME.match(line):
            number, module, offset = match.groups()
            # Windows logs have paths with backslashes.
            if options.program and PureWindowsPath(module).name == options.program.name:
                module = str(options.program)
            frames.append((number, module, offset))
    if not frames:
        print(f"symbolize: {options.log} has no crash report")
        return 1

    # The first frame is the instruction where the program stopped. The others are
    # return addresses, just after a call, so subtract one to get the line of the call.
    asked = "".join(
        f'"{module}" {hex(read_image_base(module) + int(offset, 16) - (number != "0"))}\n'
        for number, module, offset in frames
    )
    answer = subprocess.run(
        [find_symbolizer(), "--output-style=JSON", "--demangle"],
        input=asked, capture_output=True, text=True, check=True,
    )
    for (number, module, offset), line in zip(frames, answer.stdout.splitlines(), strict=True):
        found = [s for s in json.loads(line).get("Symbol", []) if s.get("FunctionName")]
        if not found:
            print(f"#{number:<3} {offset} in {Path(module).name}")
            continue
        # Inlined functions come innermost first, each on its own line.
        for depth, symbol in enumerate(found):
            where = f"{symbol['FileName']}:{symbol['Line']}" if symbol["FileName"] else module
            lead = f"#{number:<3}" if depth == 0 else "    "
            print(f"{lead} {symbol['FunctionName']}  {where}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
