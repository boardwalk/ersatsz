"""Upload the packages in a folder to Steam as one build, and set it live on a beta branch.

    python3 tools/publish_steam.py [--preview] FOLDER

The packages are the archives from `build.py package`, under the names they got there. A
build only has the systems that are in its upload, so nothing is uploaded if a package is
missing. With --preview, Steam checks everything but gets no files.

This runs in the image steamcmd/steamcmd and only needs Python. The build account's login
has to be saved in Steam's folder already: see docs/admin.md.
"""

from __future__ import annotations

import os
import subprocess
import sys
import tarfile
import tempfile
import zipfile
from pathlib import Path

ACCOUNT = "ersatsz1"
APP = 5980570
DEPOTS = {
    "ersatsz-linux-x86_64.tar.gz": 5980571,
    "ersatsz-windows-x86_64.zip": 5980572,
    "ersatsz-macos-arm64.zip": 5980573,
}
# Players only get builds from the branch "default", which Steam lets nobody set live
# from a script.
BRANCH = "latest"

BUILD_SCRIPT = """"AppBuild"
{{
    "AppID" "{app}"
    "Desc" "{description}"
    "Preview" "{preview}"
    "SetLive" "{branch}"
    "BuildOutput" "{output}"
    "Depots"
    {{
{depots}
    }}
}}
"""
DEPOT_SECTION = """        "{depot}"
        {{
            "ContentRoot" "{content}"
            "FileMapping"
            {{
                "LocalPath" "*"
                "DepotPath" "."
                "Recursive" "1"
            }}
        }}"""


def unpack_package(archive: Path, target: Path) -> Path:
    """Unpack a package, and return the folder with the game's files."""
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive) as zipped:
            for entry in zipped.infolist():
                path = zipped.extract(entry, target)
                # Python leaves out the mode, without which a Mac app cannot start.
                if mode := entry.external_attr >> 16 & 0o777:
                    os.chmod(path, mode)
    else:
        with tarfile.open(archive) as tar:
            tar.extractall(target, filter="data")
    # The archive has everything in one folder, which players should not see, unless it is
    # a Mac app.
    [content] = target.iterdir()
    return target if content.suffix == ".app" else content


def main() -> None:
    arguments = sys.argv[1:]
    preview = arguments[:1] == ["--preview"]
    if preview:
        arguments = arguments[1:]
    if len(arguments) != 1:
        sys.exit(__doc__)
    packages = [Path(arguments[0]) / name for name in DEPOTS]
    missing = [package.name for package in packages if not package.is_file()]
    if missing:
        sys.exit(f"publish_steam: {arguments[0]} does not have {' or '.join(missing)}, so nothing "
                 "was uploaded. Run the workflow that makes it.")
    with tempfile.TemporaryDirectory() as folder:
        sections = []
        for package in packages:
            print(f"publish_steam: uploading {package.name}", flush=True)
            depot = DEPOTS[package.name]
            content = unpack_package(package, Path(folder) / str(depot))
            sections.append(DEPOT_SECTION.format(depot=depot, content=content))
        output = Path(folder) / "output"
        output.mkdir()
        script = Path(folder) / "build.vdf"
        script.write_text(BUILD_SCRIPT.format(
            app=APP,
            description=os.environ.get("GITHUB_SHA", "uploaded by hand")[:10],
            preview=int(preview),
            branch="" if preview else BRANCH,
            output=output,
            depots="\n".join(sections),
        ))
        result = subprocess.run([
            "steamcmd", "+@ShutdownOnFailedCommand", "1", "+@NoPromptForPassword", "1",
            "+login", ACCOUNT, "+run_app_build", str(script), "+quit",
        ], stdin=subprocess.DEVNULL)
    if result.returncode != 0:
        sys.exit(f"publish_steam: steamcmd failed with {result.returncode}. See docs/admin.md for "
                 "the usual reasons.")


if __name__ == "__main__":
    main()
