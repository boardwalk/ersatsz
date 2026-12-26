---
name: steam-uploads
description: 2026-12-26 — CI uploads each good Linux build of main to Steam, live on the beta branch `latest`; the login is a volume on the runner; Windows and Mac not uploaded yet
metadata:
  type: project
---

Asked for by the user on 2026-12-26: CI uploads the package to Steamworks after the checks, as a step of its own, with their build account. Built as the job `steam` in `ci.yml` and `tools/publish_steam.py`.

- The build account's password is not in CI. The user logs in once by hand on the runner's machine, and the volume `ersatsz-steam-login` keeps the login. Valve does not say when it expires. The runner has to list the volume in `valid_volumes`, like the build cache ([[builds-on-request]]).
- The Linux job hands the package over in the CI cache volume (`/cache/packages`), not through the release: in Forgejo 17.0.3 a job's token gets a 404 for release downloads of a private repository, because only the API and git check what the job may do.
- The image `steamcmd/steamcmd` was chosen over `cm2network/steampipe`, which looked unmaintained.
- Steam does not let a script set the branch `default` live, so releasing to players stays a click in Steamworks.
- Installed from Steam and played by the user on 2026-12-26, on the development machine. Not tried on a Steam Deck yet.
- **Open:** Linux only so far. Valve's docs do not say if a depot that is left out of an upload is carried over from the build before; try it before adding Windows and the Mac.
