"""Turns a file into a C++ header that holds it as an array.

    embed.py shaders mesh.spv shaders/mesh.h           defines shaders::kMesh
    embed.py fonts NotoSans.ttf fonts/noto_sans.h      defines fonts::kNotoSans

A SPIR-V module is held as 32-bit words, which is how Vulkan takes it; any
other file as bytes. The name comes from the header's: noto_sans gives
kNotoSans. build.py's Ninja file runs this for every .slang file under src/
and every font in FONTS.
"""

import struct
import sys
from pathlib import Path


def main() -> None:
    space, source, header = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    data = source.read_bytes()
    if source.suffix == ".spv":
        if len(data) % 4 != 0 or struct.unpack_from("<I", data)[0] != 0x07230203:
            sys.exit(f"embed.py: {source} is not SPIR-V")
        values = [f"0x{word:08x}" for word in struct.unpack(f"<{len(data) // 4}I", data)]
        kind, per_row = "std::uint32_t", 8
    else:
        values = [str(byte) for byte in data]
        kind, per_row = "std::uint8_t", 24
    name = "k" + "".join(part.capitalize() for part in header.stem.split("_"))
    rows = [
        "    " + ",".join(values[i : i + per_row]) + ","
        for i in range(0, len(values), per_row)
    ]
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text(
        f"// Generated from {source.name} by tools/embed.py. Do not edit.\n"
        "#pragma once\n\n#include <array>\n#include <cstdint>\n\n"
        f"namespace {space} {{\n\n"
        f"inline constexpr std::array<{kind}, {len(values)}> {name} = {{\n"
        + "\n".join(rows)
        + f"\n}};\n\n}} // namespace {space}\n"
    )


if __name__ == "__main__":
    main()
