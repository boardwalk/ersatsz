"""Publish files as a rolling release on the Forgejo server that runs this job.

    uv run tools/publish_release.py TAG FILE...
    uv run tools/publish_release.py --add TAG FILE...
    uv run tools/publish_release.py --get TAG FILE...

This replaces the release and the tag called TAG with new ones at the commit being
built, so TAG always has the newest build. With --add, the files are added to the
existing release instead, for builds from another job. With --get, they are downloaded
from it, into the current folder. Both fail if TAG is not at the commit being built. The
server, repository and commit come from the variables that Forgejo Actions sets for
every job, and the access token from RELEASE_TOKEN.
"""

from __future__ import annotations

import json
import os
import shutil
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


def send_request(method: str, path: str, *, payload: dict | None = None, body: bytes | None = None,
         content_type: str = "application/json", missing_ok: bool = False) -> dict:
    """Send one API request. Any error stops the script, except a 404 with missing_ok."""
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
    send_request("POST", f"/releases/{release_id}/assets?name={file.name}", body=body,
         content_type=f"multipart/form-data; boundary={boundary}")


def get_release(tag: str) -> dict:
    """Return the release called tag. Stop if it is not for the commit being built."""
    at = send_request("GET", f"/tags/{tag}", missing_ok=True).get("commit", {}).get("sha")
    if at != COMMIT:
        sys.exit(f"publish_release: {tag} is at {at or 'no commit'}, not {COMMIT}, so nothing was "
                 "done. Run this again after the Linux build of this commit is published.")
    return send_request("GET", f"/releases/tags/{tag}")


def download_from_release(tag: str, names: list[str]) -> None:
    urls = {asset["name"]: asset["browser_download_url"] for asset in get_release(tag)["assets"]}
    for name in names:
        if name not in urls:
            sys.exit(f"publish_release: {tag} has no file {name}")
        request = urllib.request.Request(urls[name], headers={"Authorization": f"token {TOKEN}"})
        with urllib.request.urlopen(request) as response, open(name, "wb") as file:
            shutil.copyfileobj(response, file)
        print(f"downloaded {name}")


def add_to_release(tag: str, files: list[Path]) -> None:
    """Add files to the release called tag, if it is for the commit being built."""
    release = get_release(tag)
    for file in files:
        # The file already exists if the job is run again.
        for asset in release["assets"]:
            if asset["name"] == file.name:
                send_request("DELETE", f"/releases/{release['id']}/assets/{asset['id']}")
        upload(release["id"], file)
        print(f"added {file.name} ({file.stat().st_size} bytes)")


def main() -> None:
    arguments = sys.argv[1:]
    option = arguments.pop(0) if arguments[:1] in (["--add"], ["--get"]) else ""
    if len(arguments) < 2:
        sys.exit(__doc__)
    tag = arguments[0]
    if option == "--get":
        download_from_release(tag, arguments[1:])
        return
    files = [Path(name) for name in arguments[1:]]
    for file in files:
        if not file.is_file():
            sys.exit(f"publish_release: {file} is not a file")
    if option == "--add":
        add_to_release(tag, files)
        return

    # Remove the previous build. Delete the release first, because a tag with a release
    # cannot be deleted.
    send_request("DELETE", f"/releases/tags/{tag}", missing_ok=True)
    send_request("DELETE", f"/tags/{tag}", missing_ok=True)

    # Publish as a draft, so that nobody sees the release before its files are attached.
    send_request("POST", "/tags", payload={"tag_name": tag, "target": COMMIT})
    release = send_request("POST", "/releases", payload={
        "tag_name": tag,
        "name": f"Latest build ({COMMIT[:10]})",
        "body": f"Built automatically from commit {COMMIT}. Replaced by every push to main.",
        "draft": True,
    })
    for file in files:
        upload(release["id"], file)
        print(f"uploaded {file.name} ({file.stat().st_size} bytes)")
    send_request("PATCH", f"/releases/{release['id']}", payload={"draft": False})
    print(f"published {SERVER}/{REPOSITORY}/releases/tag/{tag}")


if __name__ == "__main__":
    main()
