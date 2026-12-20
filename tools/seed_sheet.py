# /// script
# requires-python = ">=3.11"
# dependencies = ["numpy", "scipy", "pillow"]
# ///
"""Makes a sheet of worlds to choose from: one small picture and a few numbers
for each of a run of seeds, on one page.

    uv run tools/seed_sheet.py                  seeds 1 to 30
    uv run tools/seed_sheet.py --seeds 40-99    other seeds
    uv run tools/seed_sheet.py --across 2048    finer worlds, four times as slow

Build the release generator first (uv run build.py --config release build).
Each world is made on a coarse grid, which is quick and shows the same
continents, ranges and seas a fine grid would; what differs is the small:
lakes, inlets and how sharp the ranges are. The page is written to
build/seeds/seeds.html with its pictures inside it, so it can be sent
somewhere as one file. The full-size pictures and the maps are left beside
it, a folder for each seed.
"""

import argparse
import base64
import html
import io
import json
import re
import subprocess
import sys
from pathlib import Path

from PIL import Image

# Python is not to leave its compiled copy of the tool below in the repository.
sys.dont_write_bytecode = True

import measure_map  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent

# What is shown for each world: the key, what it is called, how many decimal
# places, and Earth's number where there is one to set beside it.
NUMBERS = [
    ("largest", "Largest land, % of all land", 0, "59"),
    # No number of Earth's here: this world has well over twice Earth's land.
    ("continents", "Lands over 1M sq km", 0, ""),
    ("to_sea", "Median km to the sea", 0, "384"),
    ("above_2000", "Land above 2,000 m, %", 1, "6.4"),
    ("peak", "Highest place, m", 0, "8,849"),
    ("level", "Nearly level ground, %", 0, ""),
    ("lakes", "Lakes on the map", 0, ""),
]

PAGE = """<!doctype html>
<html lang="en">
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Worlds to choose from</title>
<style>
  :root {{ color-scheme: light dark; --edge: #8884; --dim: #888; }}
  body {{ font: 15px/1.45 system-ui, sans-serif; margin: 0 auto; padding: 24px; max-width: 1500px; }}
  h1 {{ font-size: 22px; margin: 0 0 4px; }}
  p {{ margin: 4px 0 16px; max-width: 75ch; }}
  label {{ color: var(--dim); }}
  select {{ font: inherit; margin-left: 6px; }}
  #worlds {{ display: grid; grid-template-columns: repeat(auto-fill, minmax(300px, 1fr)); gap: 18px; margin-top: 18px; }}
  .world {{ border: 1px solid var(--edge); border-radius: 8px; overflow: hidden; }}
  .world img {{ display: block; width: 100%; height: auto; }}
  .world h2 {{ font-size: 16px; margin: 10px 12px 4px; }}
  table {{ border-collapse: collapse; width: calc(100% - 24px); margin: 0 12px 10px; }}
  td {{ padding: 1px 0; }}
  td.n {{ text-align: right; font-variant-numeric: tabular-nums; }}
  td.e {{ text-align: right; color: var(--dim); width: 4.5em; font-variant-numeric: tabular-nums; }}
</style>
<h1>Worlds to choose from</h1>
<p>Seeds {first} to {last}, each made on squares of {square:.0f} km. North is up; each world goes round and meets
itself at its edges, east to west and north to south. Green is wet land, tan is dry, white is high.
The grey number in each row is Earth's, where there is one.</p>
<label>Order by
  <select id="order">
    <option value="seed">seed</option>
{options}
  </select>
</label>
<div id="worlds">
{worlds}
</div>
<script>
  const order = document.getElementById("order");
  const worlds = document.getElementById("worlds");
  order.addEventListener("change", () => {{
    const key = order.value;
    const cards = [...worlds.children];
    cards.sort((a, b) => key === "seed"
      ? Number(a.dataset.seed) - Number(b.dataset.seed)
      : Number(b.dataset[key]) - Number(a.dataset[key]));
    cards.forEach((card) => worlds.appendChild(card));
  }});
</script>
</html>
"""


def generator() -> Path:
    found = sorted(ROOT.glob("build/*-release/bin/ersatsz-mapgen"))
    if not found:
        sys.exit("seed_sheet.py: no generator; run: uv run build.py --config release build")
    return found[0]


def make_world(seed: int, across: int, folder: Path) -> dict[str, float]:
    """Makes one world, and gives its numbers."""
    made = subprocess.run(
        [generator(), "--seed", str(seed), "--across", str(across), "--pixels", "1024",
         "--out", str(folder)],
        capture_output=True,
        text=True,
    )
    if made.returncode != 0:
        sys.exit(f"seed_sheet.py: seed {seed} failed:\n{made.stdout[-600:]}{made.stderr[-600:]}")
    _, numbers = measure_map.measure_ours(folder / "world.map")
    numbers["peak"] = float(re.findall(r"highest\s+(\d+) m", made.stdout)[-1])
    numbers["lakes"] = float(re.search(r"(\d+) lakes", made.stdout).group(1))
    numbers["continents"] = numbers["lands_huge"]
    (folder / "numbers.json").write_text(json.dumps(numbers, indent=1) + "\n")
    return numbers


def small_picture(path: Path) -> str:
    """The picture, smaller and as text that can sit inside a page."""
    picture = Image.open(path).convert("RGB").resize((512, 512), Image.LANCZOS)
    packed = io.BytesIO()
    picture.save(packed, format="JPEG", quality=82)
    return "data:image/jpeg;base64," + base64.b64encode(packed.getvalue()).decode()


def card(seed: int, numbers: dict[str, float], picture: str) -> str:
    rows = "\n".join(
        f'    <tr><td>{html.escape(what)}</td><td class="n">{numbers[key]:,.{places}f}</td>'
        f'<td class="e">{earth}</td></tr>'
        for key, what, places, earth in NUMBERS
    )
    data = " ".join(f'data-{key}="{numbers[key]:.3f}"' for key, _, _, _ in NUMBERS)
    return (
        f'<div class="world" data-seed="{seed}" {data}>\n'
        f'  <a href="{seed}/relief.png"><img src="{picture}" alt="The world of seed {seed}"></a>\n'
        f"  <h2>Seed {seed}</h2>\n  <table>\n{rows}\n  </table>\n</div>"
    )


def main() -> None:
    parser = argparse.ArgumentParser(description="Make a sheet of worlds to choose from.")
    parser.add_argument("--seeds", default="1-30", help="first and last seed, as 1-30")
    parser.add_argument("--across", type=int, default=1024, help="squares in the grid each way")
    parser.add_argument("--out", type=Path, default=ROOT / "build" / "seeds")
    args = parser.parse_args()
    first, _, last = args.seeds.partition("-")
    seeds = range(int(first), int(last or first) + 1)

    cards = []
    for seed in seeds:
        folder = args.out / str(seed)
        folder.mkdir(parents=True, exist_ok=True)
        numbers = make_world(seed, args.across, folder)
        cards.append(card(seed, numbers, small_picture(folder / "relief.png")))
        print(f"seed {seed}: largest land {numbers['largest']:.0f}%, "
              f"highest {numbers['peak']:.0f} m, {numbers['lakes']:.0f} lakes", flush=True)

    options = "\n".join(
        f'    <option value="{key}">{html.escape(what.lower())}</option>'
        for key, what, _, _ in NUMBERS
    )
    page = PAGE.format(
        first=seeds[0],
        last=seeds[-1],
        square=measure_map.WORLD_KM / args.across,
        options=options,
        worlds="\n".join(cards),
    )
    sheet = args.out / "seeds.html"
    sheet.write_text(page)
    print(f"wrote {sheet}")


if __name__ == "__main__":
    main()
