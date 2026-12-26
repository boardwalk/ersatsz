---
name: steam-uploads
description: 2026-12-26 — the workflow `Publish to Steam`, run by hand, uploads Linux and Windows of one commit, live on the beta branch `latest`; the login is a volume on the runner; the Mac waits
metadata:
  type: project
---

Asked for by the user on 2026-12-26: CI uploads the package to Steamworks after the checks, as a step of its own, with their build account. First a job in `ci.yml` after every push; the same day, once Windows joined, the user wanted it as a workflow of its own, run by hand (`steam.yml`, `tools/publish_steam.py`).

- The build account's password is not in CI. The user logs in once by hand on the runner's machine, and the volume `ersatsz-steam-login` keeps the login. Valve does not say when it expires. The runner has to list the volume in `valid_volumes`, like the build cache ([[builds-on-request]]).
- The builds leave their packages in the CI cache volume (`/cache/packages/<commit>`, kept a week), not through the release: in Forgejo 17.0.3 a job's token gets a 404 for release downloads of a private repository, because only the API and git check what the job may do.
- The image `steamcmd/steamcmd` was chosen over `cm2network/steampipe`, which looked unmaintained.
- Steam does not let a script set the branch `default` live, so releasing to players stays a click in Steamworks.
- Installed from Steam and played by the user on 2026-12-26, on the development machine, and the same day on real Windows. Not tried on a Steam Deck yet.
- **Tried 2026-12-26:** a depot left out of an upload is not carried over; the build only lists the depots that were sent. So an upload has every system's package, all of the same commit, and fails if one is missing (the user's wish). One depot for all systems would not work, as an upload replaces everything in its depot.
- **The Mac waits, by the user's decision (2026-12-26): Windows first.** Valve requires new Mac apps to be notarized, which needs a paid Apple account, and its package is made on another machine, so it has to reach the runner's cache somehow. See [[mac-build]], [[windows-build]].
