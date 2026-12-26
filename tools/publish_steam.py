"""Upload a Linux package to Steam, and set it live on a beta branch.

    python3 tools/publish_steam.py [--preview] ersatsz-linux-x86_64.tar.gz

With --preview, Steam checks everything but gets no files. This runs in the image
steamcmd/steamcmd and only needs Python. The build account's login has to be saved in
Steam's folder already: see docs/admin.md.
"""

from __future__ import annotations

import os
import subprocess
import sys
import tarfile
import tempfile
from pathlib import Path

ACCOUNT = "ersatsz1"
APP = 5980570
LINUX_DEPOT = 5980571
# Players only get builds from the branch "default", which Steam lets nobody set live
# from a script.
BRANCH = "latest"

BUILD_SCRIPT = """"AppBuild"
{{
    "AppID" "{app}"
    "Desc" "{description}"
    "Preview" "{preview}"
    "SetLive" "{branch}"
    "ContentRoot" "{content}"
    "BuildOutput" "{output}"
    "Depots"
    {{
        "{depot}"
        {{
            "FileMapping"
            {{
                "LocalPath" "*"
                "DepotPath" "."
                "Recursive" "1"
            }}
        }}
    }}
}}
"""


def main() -> None:
    arguments = sys.argv[1:]
    preview = arguments[:1] == ["--preview"]
    if preview:
        arguments = arguments[1:]
    if len(arguments) != 1:
        sys.exit(__doc__)
    archive = Path(arguments[0])
    with tempfile.TemporaryDirectory() as folder:
        packages = Path(folder) / "packages"
        with tarfile.open(archive) as tar:
            tar.extractall(packages, filter="data")
        # The archive has everything in one folder, which players should not see.
        [content] = packages.iterdir()
        output = Path(folder) / "output"
        output.mkdir()
        script = Path(folder) / "build.vdf"
        script.write_text(BUILD_SCRIPT.format(
            app=APP,
            depot=LINUX_DEPOT,
            description=os.environ.get("GITHUB_SHA", "uploaded by hand")[:10],
            preview=int(preview),
            branch="" if preview else BRANCH,
            content=content,
            output=output,
        ))
        result = subprocess.run([
            "steamcmd", "+@ShutdownOnFailedCommand", "1", "+@NoPromptForPassword", "1",
            "+login", ACCOUNT, "+run_app_build", str(script), "+quit",
        ], stdin=subprocess.DEVNULL)
    if result.returncode != 0:
        sys.exit(f"publish_steam: steamcmd failed with {result.returncode}. If it has no saved "
                 "login, log in again as described in docs/admin.md.")


if __name__ == "__main__":
    main()
