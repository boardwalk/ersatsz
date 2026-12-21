"""Compares a screenshot with a reference picture, allowing for the small
differences between one graphics device and another.

    uv run tools/compare_images.py RESULT.png REFERENCE.png            exit 1 if they differ
    uv run tools/compare_images.py --update RESULT.png REFERENCE.png   make RESULT the reference

Two devices drawing the same scene agree except along edges, where they round
differently. So a pixel counts as different only when a channel is off by more
than CHANNEL_TOLERANCE, and the pictures match when fewer than PIXEL_TOLERANCE
of the pixels are different.
"""

import shutil
import sys
from pathlib import Path

from PIL import Image, ImageChops

CHANNEL_TOLERANCE = 24  # out of 255
PIXEL_TOLERANCE = 0.001  # of all pixels


def read(path: Path) -> Image.Image:
    """The picture as red, green and blue."""
    try:
        with Image.open(path) as picture:
            return picture.convert("RGB")
    except OSError as error:
        sys.exit(f"compare_images.py: {path} is not a picture that can be read: {error}")


def main() -> None:
    arguments = sys.argv[1:]
    update = arguments[:1] == ["--update"]
    if update:
        arguments = arguments[1:]
    if len(arguments) != 2:
        sys.exit(__doc__)
    result_path, reference_path = map(Path, arguments)
    result = read(result_path)
    if update:
        shutil.copyfile(result_path, reference_path)
        print(f"wrote {reference_path}")
        return

    reference = read(reference_path)
    if result.size != reference.size:
        sys.exit(
            f"compare_images.py: {result_path} is {result.width}x{result.height} but "
            f"{reference_path} is {reference.width}x{reference.height}"
        )
    # How far each pixel is off: its channel that is off the most.
    red, green, blue = ImageChops.difference(result, reference).split()
    off = ImageChops.lighter(ImageChops.lighter(red, green), blue)
    counts = off.histogram()
    different = sum(counts[CHANNEL_TOLERANCE + 1 :])
    worst = max(level for level, count in enumerate(counts) if count)
    pixels = result.width * result.height
    share = different / pixels
    print(
        f"{different} of {pixels} pixels differ from {reference_path.name} "
        f"({share:.3%}); the largest difference is {worst} of 255"
    )
    if share > PIXEL_TOLERANCE:
        sys.exit(
            f"compare_images.py: {result_path} does not match {reference_path}. Look at both; if "
            f"the change is intended, run this script with --update."
        )


if __name__ == "__main__":
    main()
