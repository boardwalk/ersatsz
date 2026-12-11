"""Turns a SPIR-V file into a C++ header that holds it as an array.

    embed_spirv.py mesh.spv shaders/mesh.h   defines shaders::kMesh

build.py's Ninja file runs this for every .slang file under src/.
"""

import struct
import sys
from pathlib import Path


def main() -> None:
    source, header = Path(sys.argv[1]), Path(sys.argv[2])
    data = source.read_bytes()
    if len(data) % 4 != 0 or struct.unpack_from("<I", data)[0] != 0x07230203:
        sys.exit(f"embed_spirv.py: {source} is not SPIR-V")
    words = struct.unpack(f"<{len(data) // 4}I", data)
    name = "k" + "".join(part.capitalize() for part in header.stem.split("_"))
    rows = [
        "    " + ", ".join(f"0x{word:08x}" for word in words[i : i + 8]) + ","
        for i in range(0, len(words), 8)
    ]
    header.parent.mkdir(parents=True, exist_ok=True)
    header.write_text(
        f"// Generated from {source.name} by tools/embed_spirv.py. Do not edit.\n"
        "#pragma once\n\n#include <array>\n#include <cstdint>\n\n"
        "namespace shaders {\n\n"
        f"inline constexpr std::array<std::uint32_t, {len(words)}> {name} = {{\n"
        + "\n".join(rows)
        + "\n};\n\n} // namespace shaders\n"
    )


if __name__ == "__main__":
    main()
