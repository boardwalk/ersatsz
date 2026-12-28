"""Compare a screenshot with a reference picture, allowing small differences between
graphics devices.

    uv run tools/compare_images.py RESULT.png REFERENCE.png            exit 1 if they differ
    uv run tools/compare_images.py --update RESULT.png REFERENCE.png   make RESULT the reference

Two devices draw the same scene almost identically, except along edges and thin lines, which
they can round to the next pixel. So each pixel is compared with the range of colors that the
other picture has there and one pixel around it, both ways round: a line may be one pixel off,
but not missing or added. A pixel counts as different if one of its channels is outside that
range by more than CHANNEL_TOLERANCE. The pictures match if the share of different pixels is
below PIXEL_TOLERANCE.
"""

import shutil
import sys
from pathlib import Path

from PIL import Image, ImageChops, ImageFilter

CHANNEL_TOLERANCE = 24  # out of 255
# Of all pixels: 46 in a picture of 640x360. An AMD GPU and Mesa's software device
# differ in at most 24, with thin lines in motion, and the smallest thing that must be
# noticed, the character on the map, covers 90.
PIXEL_TOLERANCE = 0.0002


def read_picture(path: Path) -> Image.Image:
    """Read a picture as red, green and blue."""
    try:
        with Image.open(path) as picture:
            return picture.convert("RGB")
    except OSError as error:
        sys.exit(f"compare_images.py: {path} could not be read as a picture: {error}")


def measure_outside(picture: Image.Image, other: Image.Image) -> Image.Image:
    """Return how far each pixel is outside the colors of `other` around it."""
    lowest = other.filter(ImageFilter.MinFilter(3))
    highest = other.filter(ImageFilter.MaxFilter(3))
    return ImageChops.lighter(
        ImageChops.subtract(picture, highest), ImageChops.subtract(lowest, picture)
    )


def main() -> None:
    arguments = sys.argv[1:]
    update = arguments[:1] == ["--update"]
    if update:
        arguments = arguments[1:]
    if len(arguments) != 2:
        sys.exit(__doc__)
    result_path, reference_path = map(Path, arguments)
    result = read_picture(result_path)
    if update:
        shutil.copyfile(result_path, reference_path)
        print(f"wrote {reference_path}")
        return

    reference = read_picture(reference_path)
    if result.size != reference.size:
        sys.exit(
            f"compare_images.py: {result_path} is {result.width}x{result.height} but "
            f"{reference_path} is {reference.width}x{reference.height}"
        )
    # The largest difference of each pixel in any channel.
    outside = ImageChops.lighter(
        measure_outside(result, reference), measure_outside(reference, result)
    )
    red, green, blue = outside.split()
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
