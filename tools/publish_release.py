"""Publish files as a rolling release on the Forgejo instance running this job.

    uv run tools/publish_release.py TAG FILE...

Any existing release and tag called TAG are replaced by new ones at the commit
being built, so TAG always points at the newest build. The server, repository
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


def main() -> None:
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    tag = sys.argv[1]
    files = [Path(name) for name in sys.argv[2:]]
    for file in files:
        if not file.is_file():
            sys.exit(f"publish_release: {file} is not a file")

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
