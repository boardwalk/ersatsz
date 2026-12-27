"""Add files to a rolling release on the Forgejo server that runs this job.

    uv run tools/publish_release.py TAG FILE...

The release called TAG has the builds of one commit, the newest one of the branch. The
first job that finishes for a new commit replaces the release, and the others add to it,
in any order. A job for an older commit publishes nothing. The server, repository, branch
and commit come from the variables that Forgejo Actions sets for every job, and the access
token from RELEASE_TOKEN.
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
BRANCH = os.environ["GITHUB_REF_NAME"]
COMMIT = os.environ["GITHUB_SHA"]
TOKEN = os.environ["RELEASE_TOKEN"]
API = f"{SERVER}/api/v1/repos/{REPOSITORY}"


def send_request(method: str, path: str, *, payload: dict | None = None, body: bytes | None = None,
         content_type: str = "application/json", allowed: int | None = None) -> dict:
    """Send one API request. Any error stops the script, except the one that is allowed."""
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
        if error.code == allowed:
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


def get_commit(path: str) -> str | None:
    """Return the commit that a tag or a branch is at, or None if there is none."""
    commit = send_request("GET", path, allowed=404).get("commit", {})
    return commit.get("sha") or commit.get("id")


def make_release(tag: str) -> dict:
    """Return the release called tag for the commit being built, new or from another job."""
    if get_commit(f"/tags/{tag}") != COMMIT:
        # Delete the release first, because a tag with a release cannot be deleted.
        send_request("DELETE", f"/releases/tags/{tag}", allowed=404)
        send_request("DELETE", f"/tags/{tag}", allowed=404)
    # This makes the tag too. It fails with 409 if the release exists.
    send_request("POST", "/releases", allowed=409, payload={
        "tag_name": tag,
        "target_commitish": COMMIT,
        "name": f"Latest build ({COMMIT[:10]})",
        "body": f"Built automatically from commit {COMMIT}. Replaced by the next commit's builds.",
    })
    return send_request("GET", f"/releases/tags/{tag}")


def main() -> None:
    if len(sys.argv) < 3:
        sys.exit(__doc__)
    tag = sys.argv[1]
    files = [Path(name) for name in sys.argv[2:]]
    for file in files:
        if not file.is_file():
            sys.exit(f"publish_release: {file} is not a file")
    newest = get_commit(f"/branches/{BRANCH}")
    if newest != COMMIT:
        print(f"publish_release: nothing published, because {BRANCH} is now at {newest}")
        return

    release = make_release(tag)
    for file in files:
        # The file already exists if the job is run again.
        for asset in release["assets"]:
            if asset["name"] == file.name:
                send_request("DELETE", f"/releases/{release['id']}/assets/{asset['id']}")
        upload(release["id"], file)
        print(f"added {file.name} ({file.stat().st_size} bytes)")
    print(f"published {SERVER}/{REPOSITORY}/releases/tag/{tag}")


if __name__ == "__main__":
    main()
