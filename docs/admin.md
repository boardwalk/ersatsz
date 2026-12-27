# Running the services

Things that are done by hand, outside the game's code.

## Steam

The workflow `Publish to Steam` uploads the game and sets it live on the branch `latest` (`.forgejo/workflows/steam.yml` and `tools/publish_steam.py`). It is started by hand on the Actions page:

1. Push, and wait for the workflow `CI`, which makes the release `latest` with the Linux package.
2. Run the workflows `Windows` and `macOS` on `main`, which add their packages to that release.
3. Run `Publish to Steam` on `main`, which uploads the release.

Players only get builds from the branch `default`. Steam does not let a script set that one live, so it is done on the [Builds page](https://partner.steamgames.com/apps/builds/5980570).

| | |
|---|---|
| App | 5980570 |
| Linux depot | 5980571 |
| Windows depot | 5980572 |
| Mac depot | 5980573 |
| Build account | `ersatsz1` |

A build on Steam only has the depots that were in its upload. So if a package is missing, the workflow fails and uploads nothing.

These settings in Steamworks have to be right, and only count once they are published:

- Each depot is for its own system, 64-bit, and is in the packages that players own. When the Linux depot was marked 32-bit, Steam skipped it and started the download again and again, with `0 mounted depots` in `~/.local/share/Steam/logs/content_log.txt`.
- The launch options are `ersatsz` for 64-bit Linux, `ersatsz.exe` for 64-bit Windows and `ersatsz.app` for macOS.
- The Linux runtime is Steam Linux Runtime 4, which CI builds in.

### Logging in

CI does not know the password. The login is saved in the volume `ersatsz-steam-login` on the runner's machine. If the job says `Cached credentials not found`, or Steam refuses the login, log in again there. This asks for the password and a Steam Guard code:

```sh
sudo podman run -it --rm -v ersatsz-steam-login:/root/.local/share/Steam \
    docker.io/steamcmd/steamcmd:ubuntu-24 +login ersatsz1 +quit
```

Then run the failed job again on the Actions page.

The volume must be listed under `valid_volumes` in the runner's `config.yml`, which is in the repository `morph`. The runner reads that file only when it starts.

### Downloading the packages

Forgejo does not let a job's own token download releases from a private repository. So the workflow uses an authorized integration, which is in the Forgejo settings of the user who owns the repository, under `Authorized Integrations`. It lets `steam.yml` on `main` read this repository. Its audience is written in `steam.yml`; it is not a secret.

### When an upload fails

- `Cached credentials not found`: log in again, as above.
- `404` after `downloading …`: the release does not have that package, so run the workflow that makes it. If it is the Linux package, the authorized integration may be missing or not match.
- `Failed to commit build for AppID 5980570 : Failure`, after everything was uploaded: Steam could not set the build live. Check on the Builds page that the branch `latest` exists. The build itself is usually there, and can be set live by hand.

A new app has no button for making branches until a build is live on `default`.

### Trying an upload

With `--preview`, Steam checks everything but gets no files. Run this on the runner's machine, in this repository, with all three packages from the release `latest` in `build/dist`:

```sh
sudo podman run --rm -v ersatsz-steam-login:/root/.local/share/Steam -v $PWD:/r:ro \
    --entrypoint sh docker.io/steamcmd/steamcmd:ubuntu-24 -c \
    'apt-get update && apt-get install -y python3 &&
     python3 /r/tools/publish_steam.py --preview /r/build/dist'
```

Without `--preview`, it uploads the packages in `build/dist` and sets them live on `latest`.
