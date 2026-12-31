---
name: server-deployment
description: "2026-12-30: the workflow `Deploy the server` replaces the server on the runner's machine with the release `latest`, through the socket of the system's podman; the user wants it plain: no trial start and no way back"
metadata:
  type: project
---

Asked for by the user on 2026-12-30: a workflow started by hand that downloads the latest release, builds an image and replaces the running server container. How it works, and what is done by hand the first time: docs/admin.md, The server.

- Tried first with a small workflow: a job of the runner gets the system's podman when it mounts `/run/podman/podman.sock` (already in `valid_volumes`).
- The user: "Let's skip the steps where we check if the new release will work. I don't want to be too intricate about this." So no trial start and no rollback.
- Players are disconnected; "we'll figure out the administrative stuff around restarts later".
- It led to dropping remembered server keys ([[play-modes-architecture]]).
- To try the steps without the runner: `podman system service` on a scratch socket, and the job's image with that socket. The package has to be built in CI's image, because one built here needs a newer glibc than Debian has.

See [[steam-uploads]], [[builds-on-request]].
