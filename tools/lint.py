"""The checks of `build.py lint`, which imports this file.

Most of them only search the text of our files, so they take a moment. Files are named
by their path from the repository's root folder.
"""

from __future__ import annotations

import concurrent.futures
import re
import subprocess
import sys
from pathlib import Path

from tools.common import ROOT, fail, run


def list_scripts() -> list[str]:
    """Return all of our scripts except the generated type files."""
    folders = [ROOT / name for name in ("assets", "checks", "tools")]
    found = [path.relative_to(ROOT) for folder in folders for path in folder.rglob("*.luau")]
    return sorted(path.as_posix() for path in found if "types" not in path.parts)


def list_shaders() -> list[str]:
    return sorted(path.relative_to(ROOT).as_posix() for path in (ROOT / "src").rglob("*.slang"))


# Keeps the session code separate from the game. It may use only SEAM_NAMES from
# SEAM_HEADERS, and nothing from GAME_NAMESPACES. See src/game/seam.h.
SESSION_FILES = ["src/session/*.h", "src/session/*.cpp", "src/client/host_connection.*", "src/client/tape.*"]
SEAM_HEADERS = {"game/seam.h", "game/simulation_types.h", "game/encoding.h"}
SEAM_NAMES = {
    "Input", "Inputs", "Rules", "Snapshot", "Entity", "Simulation", "Runtime",
    "PartId", "Part", "get_part", "merge_inputs", "predict_input", "make_sample_input", "Change", "Look",
    "FollowerWorld",
    "create_follower_world", "prepare_follower_world", "can_encode", "MessageRestorer", "encode", "decode",
}  # fmt: skip
GAME_NAMESPACES = ("sim", "world", "land", "dungeon", "places", "account", "store", "bot", "physics", "view", "render")


def check_seam() -> None:
    """Fail if the session code uses more of the game than SEAM_NAMES."""
    wrong = []
    files = sorted({path for pattern in SESSION_FILES for path in ROOT.glob(pattern)})
    for path in files:
        where = path.relative_to(ROOT).as_posix()
        for number, line in enumerate(path.read_text().splitlines(), start=1):
            code = line.split("//")[0]
            included = re.match(r'\s*#include "([^"]+)"', code)
            if included:
                header = included.group(1)
                if header.split("/")[0] in (*GAME_NAMESPACES, "game", "interface") and (
                    header not in SEAM_HEADERS
                ):
                    wrong.append(f"{where}:{number}: includes {header}")
                continue
            for space in GAME_NAMESPACES:
                if re.search(rf"\b{space}::", code):
                    wrong.append(f"{where}:{number}: uses {space}::")
            for name in re.findall(r"\bgame::(\w+)", code):
                if name not in SEAM_NAMES:
                    wrong.append(f"{where}:{number}: uses game::{name}, which is not in SEAM_NAMES")
    if wrong:
        print("\n".join(wrong))
        fail(
            f"the session code uses parts of the game that it must not, in {len(wrong)} places; "
            "see src/game/seam.h"
        )
    print(f"session code: {len(files)} files, no problems")


# Keeps the code from reading the clock wherever it likes. Each pattern may appear only
# in the files after it. See src/timing/timing.h.
CLOCK_READS = {
    r"\b(steady_clock|system_clock|high_resolution_clock|clock_gettime|gettimeofday|SDL_GetTicks(NS)?"
    r"|SDL_GetPerformanceCounter)\b": ("src/timing/timing.h", "src/bindings/event_time.cpp"),
    r"\btiming::(get_time\b|Clock::)": (
        "src/bindings/event_time.cpp",
        # The frame loop, the server's loop, and the pace of ticks while connecting.
        "src/client/main.cpp",
        "src/client/hosts.cpp",
        "src/client/host_connection.cpp",
    ),
    r"\btiming::get_calendar_seconds\b": ("src/game/world_time.h",),
}


# The view of what collides shows every test of the physics world, because all of them go
# through one class, which remembers them. See src/sim/queries.h.
PHYSICS_QUERIES = {
    r"\bGet(Narrow|Broad)PhaseQuery(NoLock)?\b": ("src/sim/queries.cpp",),
}


def find_misplaced(sources: list[str], patterns: dict[str, tuple[str, ...]]) -> list[str]:
    """Return a line for each match of a pattern outside the files listed for it."""
    wrong = []
    for where in sources:
        text = (ROOT / where).read_text()
        for pattern, allowed in patterns.items():
            if where in allowed:
                continue
            for found in re.finditer(pattern, text):
                number = text.count("\n", 0, found.start()) + 1
                wrong.append(f"{where}:{number}: uses {found[0]}")
    return wrong


def check_physics_queries(sources: list[str]) -> None:
    """Fail if a file tests the physics world without sim::Queries."""
    wrong = find_misplaced(sources, PHYSICS_QUERIES)
    if wrong:
        print("\n".join(wrong))
        fail("use sim::Queries to test the physics world, or the view of what collides misses it")
    print(f"physics queries: {len(sources)} files, no problems")


def check_clock_reads(sources: list[str]) -> None:
    """Fail if a file reads the clock that is not listed in CLOCK_READS."""
    wrong = find_misplaced(sources, CLOCK_READS)
    if wrong:
        print("\n".join(wrong))
        fail(
            f"the clock is read in {len(wrong)} places where it must not be; pass the frame's time, "
            "or use Stopwatch or Deadline from src/timing/timing.h"
        )
    print(f"clock reads: {len(sources)} files, no problems")


# The engine must not know the game's objects. It may only name the kinds that it has a
# part in. The ordinary words also have other meanings in the engine, such as a key of
# the keyboard, so they are only wrong as the kind of an object.
ENGINE_KINDS = {"character", "partition", "portal"}
ORDINARY_WORDS = {"door", "dungeon", "key", "lock"}


def check_game_names(sources: list[str]) -> None:
    """Fail if the engine names a kind of object of the game."""
    kinds = {path.stem for path in (ROOT / "assets" / "kinds").glob("*.luau")} - ENGINE_KINDS
    words = sorted(kinds - ORDINARY_WORDS)
    plain = "|".join(words).replace("_", "[ _]")
    # As in kBindPoint.
    joined = "|".join(word.title().replace("_", "") for word in words)
    quoted = "|".join(sorted(kinds))
    patterns = {
        rf"(?<![a-z])({plain})s?(?![a-z])|({joined})s?(?![a-z])": (),
        rf'\bkind\b\W{{1,6}}"({quoted})"|\bmake_object_message\(\s*"\w+"': (),
    }
    engine = [name for name in sources if name.startswith("src/")]
    wrong = find_misplaced(engine, patterns)
    if wrong:
        print("\n".join(wrong))
        fail(
            f"the engine names objects of the game in {len(wrong)} places; let a script in "
            "assets/kinds decide, see docs/checks.md"
        )
    print(f"game names: {len(engine)} files, no problems")


# The most lines a file may have, and the ceilings of files that were longer when this
# was added. Split a file that reaches its limit, or decide to raise its ceiling.
MAX_LINES = 1000
LINE_CEILINGS = {
    "src/render/renderer.cpp": 2950,
    "checks/world/main.cpp": 2050,
    "checks/host/main.cpp": 1700,
    "build.py": 1150,
    "assets/interface/ui.luau": 1650,
    "src/sim/sim.cpp": 1440,
    "src/game/host.cpp": 1250,
    "src/client/seat.cpp": 1100,
    "src/sim/objects.cpp": 1200,
    "src/interface/host.cpp": 1150,
    "src/land/map_land.cpp": 1150,
}
# A ceiling must come down once a file is this far below it.
MAX_LINES_TO_SPARE = 100


def check_lengths(sources: list[str]) -> None:
    """Fail if a file is longer than its limit, or a ceiling is higher than needed."""
    tools = [path.relative_to(ROOT).as_posix() for path in (ROOT / "tools").glob("*.py")]
    files = ["build.py", *tools, *sources, *list_scripts(), *list_shaders()]
    missing = sorted(LINE_CEILINGS.keys() - files)
    wrong = [f"{name}: is in LINE_CEILINGS, but there is no such file" for name in missing]
    for name in files:
        lines = len((ROOT / name).read_text().splitlines())
        limit = LINE_CEILINGS.get(name, MAX_LINES)
        if lines > limit:
            wrong.append(f"{name}: has {lines} lines, but its limit is {limit}")
        elif name in LINE_CEILINGS and lines <= MAX_LINES:
            wrong.append(f"{name}: has {lines} lines, so it no longer needs a ceiling")
        elif name in LINE_CEILINGS and limit - lines > MAX_LINES_TO_SPARE:
            wrong.append(f"{name}: has {lines} lines, so lower its ceiling of {limit}")
    if wrong:
        print("\n".join(wrong))
        fail(f"{len(wrong)} problems with the lengths of files; see LINE_CEILINGS in tools/lint.py")
    print(f"lengths: {len(files)} files, no problems")


def run_check(script: str, files: list[str]) -> None:
    """Run another of the checks in tools/, and stop if it fails."""
    run([sys.executable, f"tools/{script}", *files])


def check_text(sources: list[str]) -> None:
    """Run every check that only reads the files. `sources` is all of our C++."""
    check_seam()
    check_clock_reads(sources)
    check_physics_queries(sources)
    check_game_names(sources)
    check_lengths(sources)
    others = [*list_scripts(), *list_shaders()]
    run_check("check_comments.py", [*sources, *others])
    # clang-tidy checks the names in C++.
    run_check("check_function_names.py", others)
    run_check("check_saved_names.py", [name for name in sources if name.startswith("src/")])


# Functions that return a boolean may also start with one of PREFIXES. Names from
# libraries and base classes are allowed.
NAMING_CHECK = """
CustomChecks:
  - Name: function-starts-with-verb
    Query: |
      match functionDecl(
        isExpansionInFileMatching("(^|/)(src|checks|tools)/"),
        unless(isImplicit()), unless(isMain()),
        unless(cxxConstructorDecl()), unless(cxxDestructorDecl()), unless(cxxConversionDecl()),
        unless(cxxMethodDecl(isOverride())), unless(cxxMethodDecl(ofClass(isLambda()))),
        unless(matchesName("::operator[^:]*$")),
        unless(matchesName("::(VERBS)(_[a-z0-9_]*)?$")),
        unless(allOf(returns(booleanType()), matchesName("::(PREFIXES)_[a-z0-9_]*$")))
      ).bind("function")
    Diagnostic:
      - BindName: function
        Message: "function name must start with a verb from tools/function_verbs.txt"
        Level: Warning
"""


def write_tidy_config(folder: Path) -> Path:
    """Write .clang-tidy with the naming check added, and return its path."""
    listed = (ROOT / "tools" / "function_verbs.txt").read_text().splitlines()
    verbs = [line for line in listed if line and not line.startswith("#")]
    check = (
        NAMING_CHECK.replace("VERBS", "|".join(verbs))
        .replace("PREFIXES", "is|has|can|should")
    )
    config = folder / "clang-tidy.yaml"
    config.write_text((ROOT / ".clang-tidy").read_text() + check)
    return config


def run_clang_tidy(clang_tidy: Path, out_dir: Path, sources: list[str]) -> None:
    """Check the C++ files. `out_dir` has their compile_commands.json."""
    config = write_tidy_config(out_dir)

    def check_source(source: str) -> subprocess.CompletedProcess[str]:
        return subprocess.run(
            [str(clang_tidy), "--quiet", "--experimental-custom-checks", f"--config-file={config}",
             "--checks=custom-*", "-p", str(out_dir), source],
            cwd=ROOT, capture_output=True, text=True,
        )  # fmt: skip

    failed = 0
    with concurrent.futures.ThreadPoolExecutor() as pool:
        for result in pool.map(check_source, sources):
            if result.returncode != 0 or result.stdout.strip():
                failed += 1
                print(result.stdout + result.stderr, end="")
    if failed:
        fail(f"clang-tidy: problems in {failed} of {len(sources)} files")
    print(f"clang-tidy: {len(sources)} files, no problems")
