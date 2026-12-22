"""Publish files as a rolling release on the Forgejo instance running this job.

    uv run tools/publish_release.py TAG FILE...
    uv run tools/publish_release.py --add TAG FILE...

Any existing release and tag called TAG are replaced by new ones at the commit
being built, so TAG always points at the newest build. With --add, the files
are put in the release that is there, for a build made apart from the one that
published it; it fails if TAG is not at the commit being built. The server, repository
and commit come from the variables Forgejo Actions sets for every job, and the
access token from RELEASE_TOKEN.
"""

from __future__ import annotations

import json
import os
import sys
import urllib.error
import urllib.request
import uuid
from pathlib import Path

SERVER = os.environ["GITHUB_SERVER_URL"].rstrip("/")
REPOSITORY = os.environ["GITHUB_REPOSITORY"]
COMMIT = os.environ["GITHUB_SHA"]
TOKEN = os.environ["RELEASE_TOKEN"]
API = f"{SERVER}/api/v1/repos/{REPOSITORY}"


def call(method: str, path: str, *, payload: dict | None = None, body: bytes | None = None,
         content_type: str = "application/json", missing_ok: bool = False) -> dict:
    """One API request. Stops the script on any error, except a 404 when missing_ok."""
    if payload is not None:
        body = json.dumps(payload).encode()
    request = urllib.request.Request(API + path, data=body, method=method)
    request.add_header("Authorization", f"token {TOKEN}")
    request.add_header("Accept", "application/json")
    if body is not None:
        request.add_header("Content-Type", content_type)
    try:
        with urllib.request.urlopen(request) as response:
            text = response.read().decode()
    except urllib.error.HTTPError as error:
        if error.code == 404 and missing_ok:
            return {}
        detail = error.read().decode(errors="replace")
        sys.exit(f"publish_release: {method} {path} failed with HTTP {error.code}: {detail}")
    return json.loads(text) if text.strip() else {}


def upload(release_id: int, file: Path) -> None:
    boundary = uuid.uuid4().hex
    body = (
        f"--{boundary}\r\n"
        f'Content-Disposition: form-data; name="attachment"; filename="{file.name}"\r\n'
        f"Content-Type: application/octet-stream\r\n\r\n"
    ).encode() + file.read_bytes() + f"\r\n--{boundary}--\r\n".encode()
    call("POST", f"/releases/{release_id}/assets?name={file.name}", body=body,
         content_type=f"multipart/form-data; boundary={boundary}")


def add(tag: str, files: list[Path]) -> None:
    """Put files in the release called tag, if it is of the commit being built."""
    at = call("GET", f"/tags/{tag}", missing_ok=True).get("commit", {}).get("sha")
    if at != COMMIT:
        sys.exit(f"publish_release: {tag} is of {at or 'no commit'}, not {COMMIT}, so nothing was "
                 "added: run this again once the Linux build of this commit is published")
    release = call("GET", f"/releases/tags/{tag}")
    for file in files:
        # There already, if the job is run again.
        for asset in release["assets"]:
            if asset["name"] == file.name:
                call("DELETE", f"/releases/{release['id']}/assets/{asset['id']}")
        upload(release["id"], file)
        print(f"added {file.name} ({file.stat().st_size} bytes)")


def main() -> None:
    arguments = sys.argv[1:]
    adding = arguments[:1] == ["--add"]
    if adding:
        arguments = arguments[1:]
    if len(arguments) < 2:
        sys.exit(__doc__)
    tag = arguments[0]
    files = [Path(name) for name in arguments[1:]]
    for file in files:
        if not file.is_file():
            sys.exit(f"publish_release: {file} is not a file")
    if adding:
        add(tag, files)
        return

    # Remove the previous build. The release goes first: a tag with a release cannot be deleted.
    call("DELETE", f"/releases/tags/{tag}", missing_ok=True)
    call("DELETE", f"/tags/{tag}", missing_ok=True)

    # Publish as a draft, so nobody sees the release before its files are attached.
    call("POST", "/tags", payload={"tag_name": tag, "target": COMMIT})
    release = call("POST", "/releases", payload={
        "tag_name": tag,
        "name": f"Latest build ({COMMIT[:10]})",
        "body": f"Built automatically from commit {COMMIT}. Replaced by every push to main.",
        "draft": True,
    })
    for file in files:
        upload(release["id"], file)
        print(f"uploaded {file.name} ({file.stat().st_size} bytes)")
    call("PATCH", f"/releases/{release['id']}", payload={"draft": False})
    print(f"published {SERVER}/{REPOSITORY}/releases/tag/{tag}")


if __name__ == "__main__":
    main()
