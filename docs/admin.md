# Running the services

Things that are done by hand, outside the game's code.

## Steam

CI uploads every good Linux build of `main` to Steam and sets it live on the branch `latest` (the job `steam` in `.forgejo/workflows/ci.yml`, and `tools/publish_steam.py`). Players only get builds from the branch `default`. Steam does not let a script set that one live, so it is done on the [Builds page](https://partner.steamgames.com/apps/builds/5980570).

| | |
|---|---|
| App | 5980570 |
| Linux depot | 5980571 |
| Build account | `ersatsz1` |

These settings in Steamworks have to be right, and only count once they are published:

- The depot is for Linux, 64-bit. When it was marked 32-bit, Steam skipped it and started the download again and again, with `0 mounted depots` in `~/.local/share/Steam/logs/content_log.txt`.
- The launch option is `ersatsz`, for 64-bit Linux.
- The Linux runtime is Steam Linux Runtime 4, which CI builds in.

### Logging in

CI does not know the password. The login is saved in the volume `ersatsz-steam-login` on the runner's machine. If the job says `Cached credentials not found`, or Steam refuses the login, log in again there. This asks for the password and a Steam Guard code:

```sh
sudo podman run -it --rm -v ersatsz-steam-login:/root/.local/share/Steam \
    docker.io/steamcmd/steamcmd:ubuntu-24 +login ersatsz1 +quit
```

Then run the failed job again on the Actions page.

The volume must be listed under `valid_volumes` in the runner's `config.yml`, which is in the repository `morph`. The runner reads that file only when it starts.

### When an upload fails

- `Cached credentials not found`: log in again, as above.
- `Failed to commit build for AppID 5980570 : Failure`, after everything was uploaded: Steam could not set the build live. Check on the Builds page that the branch `latest` exists. The build itself is usually there, and can be set live by hand.

A new app has no button for making branches until a build is live on `default`.

### Trying an upload

With `--preview`, Steam checks everything but gets no files. Run this on the runner's machine, in this repository, after `uv run build.py package`:

```sh
sudo podman run --rm -v ersatsz-steam-login:/root/.local/share/Steam -v $PWD:/r:ro \
    --entrypoint sh docker.io/steamcmd/steamcmd:ubuntu-24 -c \
    'apt-get update && apt-get install -y python3 &&
     python3 /r/tools/publish_steam.py --preview /r/build/dist/ersatsz-linux-x86_64.tar.gz'
```

Without `--preview`, it uploads the package and sets it live on `latest`.
