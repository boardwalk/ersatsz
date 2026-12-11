"""Compares a screenshot with a reference picture, allowing for the small
differences between one graphics device and another.

    compare_images.py RESULT.png REFERENCE.png            exit 1 if they differ
    compare_images.py --update RESULT.png REFERENCE.png   make RESULT the reference

Two devices drawing the same scene agree except along edges, where they round
differently. So a pixel counts as different only when a channel is off by more
than CHANNEL_TOLERANCE, and the pictures match when fewer than PIXEL_TOLERANCE
of the pixels are different.

Reads and writes 8-bit RGB PNGs with nothing but the standard library.
"""

import struct
import sys
import zlib
from pathlib import Path

CHANNEL_TOLERANCE = 24  # out of 255
PIXEL_TOLERANCE = 0.001  # of all pixels


def read_png(path: Path) -> tuple[int, int, bytes]:
    """Width, height, and the pixels as rows of red, green and blue bytes."""
    data = path.read_bytes()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        sys.exit(f"compare_images.py: {path} is not a PNG")
    position = 8
    header = None
    compressed = b""
    while position < len(data):
        length, kind = struct.unpack_from(">I4s", data, position)
        body = data[position + 8 : position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            header = struct.unpack(">IIBBBBB", body)
        elif kind == b"IDAT":
            compressed += body
    if header is None or header[2:] != (8, 2, 0, 0, 0):
        sys.exit(f"compare_images.py: {path} is not an 8-bit RGB PNG without interlacing")
    width, height = header[:2]
    stride = width * 3
    raw = zlib.decompress(compressed)

    # Each row is stored as differences from its neighbours, in one of five ways.
    pixels = bytearray()
    previous = bytes(stride)
    for y in range(height):
        start = y * (stride + 1)
        method = raw[start]
        row = bytearray(raw[start + 1 : start + 1 + stride])
        for i in range(stride if method else 0):
            left = row[i - 3] if i >= 3 else 0
            up = previous[i]
            if method == 1:
                predicted = left
            elif method == 2:
                predicted = up
            elif method == 3:
                predicted = (left + up) // 2
            else:
                corner = previous[i - 3] if i >= 3 else 0
                estimate = left + up - corner
                predicted = min(
                    (left, up, corner), key=lambda candidate: abs(estimate - candidate)
                )
            row[i] = (row[i] + predicted) & 0xFF
        pixels += row
        previous = bytes(row)
    return width, height, bytes(pixels)


def write_png(path: Path, width: int, height: int, pixels: bytes) -> None:
    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))

    stride = width * 3
    rows = b"".join(b"\x00" + pixels[y * stride : (y + 1) * stride] for y in range(height))
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 2, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(rows, 9))
        + chunk(b"IEND", b"")
    )


def main() -> None:
    arguments = sys.argv[1:]
    update = arguments[:1] == ["--update"]
    if update:
        arguments = arguments[1:]
    if len(arguments) != 2:
        sys.exit(__doc__)
    result_path, reference_path = map(Path, arguments)
    width, height, result = read_png(result_path)
    if update:
        write_png(reference_path, width, height, result)
        print(f"wrote {reference_path}")
        return

    reference_width, reference_height, reference = read_png(reference_path)
    if (width, height) != (reference_width, reference_height):
        sys.exit(
            f"compare_images.py: {result_path} is {width}x{height} but {reference_path} "
            f"is {reference_width}x{reference_height}"
        )
    different = 0
    worst = 0
    for i in range(0, len(result), 3):
        off = max(abs(result[i + c] - reference[i + c]) for c in range(3))
        worst = max(worst, off)
        different += off > CHANNEL_TOLERANCE
    share = different / (width * height)
    print(
        f"{different} of {width * height} pixels differ from {reference_path.name} "
        f"({share:.3%}); the largest difference is {worst} of 255"
    )
    if share > PIXEL_TOLERANCE:
        sys.exit(
            f"compare_images.py: {result_path} does not match {reference_path}. Look at both; if "
            f"the change is intended, run this script with --update."
        )


if __name__ == "__main__":
    main()
