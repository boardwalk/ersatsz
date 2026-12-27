---
name: steam-uploads
description: 2026-12-26 — the workflow `Publish to Steam`, run by hand, uploads the release `latest` (Linux, Windows, Mac) to Steam's beta branch `latest`; the Steam login is a volume on the runner, the downloads use an authorized integration
metadata:
  type: project
---

Asked for by the user on 2026-12-26: CI uploads the package to Steamworks after the checks, as a step of its own, with their build account. First a job in `ci.yml` after every push; the same day, once Windows joined, the user wanted it as a workflow of its own, run by hand (`steam.yml`, `tools/publish_steam.py`).

- The build account's password is not in CI. The user logs in once by hand on the runner's machine, and the volume `ersatsz-steam-login` keeps the login. Valve does not say when it expires. The runner has to list the volume in `valid_volumes`, like the build cache ([[builds-on-request]]).
- The workflow downloads the packages from the release `latest`. A job's own token cannot: in Forgejo 17 the API and git look up the token's repository, but release downloads go through the web pages, which see a stranger and answer 404 (read in the source, 2026-12-26). So it uses an authorized integration of the user's, limited to `steam.yml` on `main`; its audience in the workflow is not a secret. The packages went through the CI cache volume before that, which the Mac cannot reach.
- The image `steamcmd/steamcmd` was chosen over `cm2network/steampipe`, which looked unmaintained.
- Steam does not let a script set the branch `default` live, so releasing to players stays a click in Steamworks.
- Installed from Steam and played by the user on 2026-12-26, on the development machine, and the same day on real Windows. Not tried on a Steam Deck yet.
- **Tried 2026-12-26:** a depot left out of an upload is not carried over; the build only lists the depots that were sent. So an upload has every system's package, all of the same commit, and fails if one is missing (the user's wish). One depot for all systems would not work, as an upload replaces everything in its depot.
- **The Mac**, added 2026-12-26 after Windows worked. Valve requires new Mac apps to be notarized, which needs a paid Apple account; ours is only signed ad hoc, and the box for it in Steamworks is left unchecked. Other developers report that it starts anyway, because Steam does not mark its files as downloaded. It did start from Steam the same day, but crashed on Play: `ditto` had put a `._NAME` file of macOS attributes beside every file, which only a Mac's own unpacking removes, and the game loaded them as scripts. Packed without them since. See [[mac-build]], [[windows-build]].
