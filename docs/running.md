# Running the game

```
ersatsz [options]
```

With no options it opens a window and starts at the menu. "The user's folder" below is the game's own folder for the user: `~/.local/share/ersatsz` on Linux, and the usual place on other systems.

## What to play

- `--scene NAME`: `world` is the game (the default). `made` is a single dungeon (`made:SEED` picks the seed, otherwise 1, and `made:crypt:SEED` also picks the plan, and `random` is the other one). `made:testing` is the test ground. `menu` shows the menu.
- `--start E,S`: in the world, new players start E km east and S km south of the middle. Saved characters return to where they were.
- `--map-land`: use the hills, cliffs and sea of the map in the world. Without this the land is flat.
- `--bot`: let a bot play `made`.

### The test ground

`--scene made:testing` is a street with a stand for each thing to try: portals in every orientation, a ramp with a boulder, doors, a chest, a baddie and more. Nothing in it is random, and the planner never puts one in the world. Each stand has a sign. Nearly all portals lead back to the start. Using the orange block at the start makes everything again, so that a trap or a door is ready at once.

To add a stand, add it to the list in `assets/dungeon/stands.luau`. It can have solid parts, pits and objects of any kind. Give every new feature one.

## Playing with others

- `--serve WHERE`: run a server without a window, until it is stopped. WHERE is a port (24642 is the usual one) or ADDRESS:PORT. With only a port, it listens on every address of the machine; `127.0.0.1:24642` lets in only programs on the same machine. It serves the same saved world that you play alone, unless `--keep` says otherwise. It ends with an exit code other than 0 if a script fails or the world cannot be saved, for example because the disk is full. The log says why. It takes 128 clients, and refuses more as full (`kMaxClients` in `src/session/transport.cpp`).
- `--open WHERE`: play as usual and let others join. WHERE is as for `--serve`.
- `--join HOST`: join a server, given as HOST or HOST:PORT.
- `--login NAME`: log the first player in as NAME instead of asking. This is enough if the login was saved on this machine. Without a window, the password is read as a line from standard input.
- `--character NAME`: with `--login`, the character to play. A new one is created if the account has none of that name. The default is the account's first character, or a new one named after the account.
- `--away D,J,L`: simulate a remote host. Messages take D milliseconds each way, plus up to J more at random, and L percent of those that may be lost are lost. The readout shows how far ahead the client is predicting.

A saved world has accounts, and each account can only play its own characters. On your own world, the login page makes a new account if the name is unknown. On a server, an admin has to make it ([accounts.md](accounts.md)). When you log in, the password never leaves the machine: the server gets a proof derived from it, which is saved in `logins.txt` if the player asks for that.

When joining a server, the user's folder (or the one given with `--keep`) holds this machine's key (`identity.key`) and the keys of the servers it has met (`hosts.txt`). A server whose key has changed is refused.

A saved world has the key of its server in it, so it can be moved to another machine as it is. Whoever can read the world's folder can pose as the server.

## Files

- `--keep DIR`: save the world and its players in DIR. The default is the user's folder, or nowhere with `--headless`. `--keep -` saves nothing. Only one program can have a world open at a time.
- `--settings FILE`: read settings from FILE, which is reloaded when it changes. The default is `settings.luau` in the user's folder, or none with `--headless`. `--settings -` uses the defaults.
- `--bindings FILE`: the same for key bindings, with `bindings.luau`.
- `--log FILE`: write the log to FILE. `--log -` writes it to the terminal.

Logs go to `logs` in the user's folder, one file per run, and the newest 20 are kept. Without a window the log goes to the terminal, except for a server. The environment variable `ERSATSZ_LOG` chooses which lines are written, as in `ERSATSZ_LOG=warn,net=debug`:

- A level alone is for everything. `NAME=LEVEL` is for one part of the program and the parts under it: `net` includes `net.pack`. The longest matching name counts.
- The levels are `off`, `error`, `warn`, `info`, `debug` and `trace`. Each includes the ones before it. The default is `info`.

Lines reach the file a little later, except errors, which are written at once. After a crash, the log ends with what failed and a stack trace, which `tools/symbolize.py` turns into functions and lines.

## Changing scripts while a world runs

Change the scripts in `assets`, and when all of them are in place:

```
ersatsz-command localhost NAME '["reload_scripts", {}]'
```

The server reads all of its scripts at once. A second later it and everyone who has joined change to them at the same tick. The log says when. NAME is the account of an admin. A game that nobody can join cannot be told to do this, so host it on `127.0.0.1`. See [commands.md](commands.md).

- A mistake in a script ends the program, as it always does.
- The scripts that make ground are part of this. A place that they now make differently gets new objects, and whoever is now inside something solid is put at the nearest free spot. The log names each one.
- Those of the interface are not sent, but each client reads its own files again when it changes to the new scripts. A mistake in one of them only shows an error in place of the interface.

## Recordings

Every session in a window is recorded to `recordings` in the user's folder, and the newest 20 are kept. A recording holds the messages from the host, with its scripts, the timing of each frame and where the cameras of its own players were, but no input, interface, options or settings. So changing a script does not change old recordings. A recording may not play back correctly in a build with another simulation or other messages.

- `--replay FILE`: play a recording. With `--headless` it runs as fast as it can, using the same settings as a window would.
- `--record FILE`: record to FILE, with or without a window.

F12 marks the frame in the recording and logs its number, which the readout also shows. To draw that frame again:

```
ersatsz --replay FILE --frames N --headless --screenshot FRAME.png
```

## Pictures and checks

- `--headless`: no window. It runs one tick per frame as fast as it can, so the same frame number always shows the same thing, and draws only the last few. A bot plays.
- `--frames N`: exit after N frames.
- `--screenshot FILE.png`: save the last frame.
- `--size WxH`: the size of the picture without a window.
- `--camera Y,P,D`: place the camera at yaw Y and pitch P, in radians, and D metres away. It stays there until it is turned.
- `--open-map`: start with the map open.
- `--game FOLDER`: look for scripts in this folder first, and then in `assets/`. The checks of the engine use it with `checks/small_game`.
- `--interface S`: use the interface script `assets/interface/S.luau` instead of `main.luau`. With `--headless`, this is needed for any interface to be drawn. Players only get their own part, `player.luau`, with `main`. `text_sample` draws a sheet of text.
- `--validate`: turn on Vulkan's validation layers, and fail if they report anything.

`ersatsz-landcheck` is a separate program that checks the land of the world: that it is drawn as one surface with no gaps, at every size of block, and that a character can stand where a new player starts. It exits with 0 if everything was right. Its options are:

- `--map FILE`: the map to make the world from. The default is `assets/world.map`.
- `--start E,S`: where a new player starts, E km east and S km south of the middle of the world. The default is where the world scene starts.
- `--block N`: the size of the nearest blocks of ground, in cells: 2, 4 or 8. The default is 4, as in the game.
- `--levels N`: how many sizes of block to draw, at most 12. The first reaches 384 m, and each one after it twice as far. The default is 11, as in the game.

## Default controls

All of these can be changed under Controls in the menu, or in `bindings.luau`.

The cursor hides once the mouse has been still for 2 seconds, and comes back when it is used (`src/client/cursor.cpp`).

| | Keyboard and mouse | Gamepad |
|---|---|---|
| Move | WASD or arrow keys | left stick |
| Jump, or fly up | Space | bottom face button |
| Sprint on by yourself, turning with the camera, until you use the stick or the keys again | left Shift | click the left stick |
| Fly down | C | right face button |
| Turn the camera | drag with the right button | right stick |
| Zoom | wheel | |
| Look behind the character | click the right button | click the right stick |
| Use what is in front | E | left face button |
| Skills 1 to 4 | 1 to 4 | right bumper, right trigger, left bumper, left trigger |
| Skills 5 to 8 | 5 to 8 | |
| Inventory | I | d-pad down |
| Map | M | d-pad up |
| Fly, or stop flying (admins) | F | top face button |
| Leave, with several players | hold Backspace | hold the back button |
| Full screen | F11 or Alt+Return | |
| Screenshot | F12 | |

In menus, the D-pad or the left stick moves, the bottom face button selects and the right one goes back. Selecting a text field with a gamepad opens a keyboard on the screen:

| Button | Does |
|---|---|
| D-pad or left stick | Move between the keys |
| Bottom face button | Type the key |
| Left face button | Delete |
| Top face button | Space |
| Bumpers | Move the cursor |
| Left trigger | Shift, for one letter; twice locks it |
| Right trigger | Done: go on to the next field or button |
| Right face button | Close the keyboard, and keep the text |

Screenshots are saved to `screenshots` in the user's folder.

Several people can play on one screen. The first can use the keyboard and every gamepad. To add another, choose Add a player in the menu and press something on the device they will use. A player whose gamepad goes away stays in the game, and gets the next gamepad on which somebody presses a button.
