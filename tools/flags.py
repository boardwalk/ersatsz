"""The compiler flags for our own code, and those of each configuration."""

from __future__ import annotations

WARNINGS = [
    "-Wall",
    "-Wextra",
    "-Wpedantic",
    "-Wconversion",
    "-Wsign-conversion",
    "-Wdouble-promotion",
    "-Wshadow",
    "-Wold-style-cast",
    "-Wcast-qual",
    "-Wundef",
    "-Wimplicit-fallthrough",
    "-Werror",
]

# The simulation has to produce the same bits on every machine. These apply to
# all of our code, not only src/sim, because an inline function from a sim
# header is compiled with the flags of whichever file includes it.
#   -ffp-contract=off  never fuse a*b+c into one instruction. ARM would, x86
#                      usually would not, and the two round differently.
#   -fno-fast-math     never reorder or approximate floating-point arithmetic.
DETERMINISM = ["-ffp-contract=off", "-fno-fast-math"]

CONFIGS = {
    # Slightly optimised, with assertions. Without optimisation, reading the map and
    # making the land take many times as long.
    "debug": ["-Og", "-g"],
    "release": ["-O2", "-g", "-DNDEBUG"],
    "asan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=address,undefined",
             "-fno-sanitize-recover=all"],
    "tsan": ["-O1", "-g", "-fno-omit-frame-pointer", "-fsanitize=thread"],
    # Release with Tracy. Never ship it, because it listens for the profiler. It only
    # accepts connections from this machine and does not announce itself.
    "profile": ["-O2", "-g", "-DNDEBUG", "-DTRACY_ENABLE", "-DTRACY_ONLY_LOCALHOST",
                "-DTRACY_NO_BROADCAST"],
}
SANITIZER_PREFIX = "-fsanitize="


def get_protection_flags(config: str) -> list[str]:
    """Return the flags that stop a program at mistakes, such as an index past the end of
    a vector. The fast checks cost at most 2%."""
    mode = "EXTENSIVE" if config == "debug" else "FAST"
    return [f"-D_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_{mode}", "-fstack-protector-strong"]
