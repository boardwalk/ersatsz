# Commands to a running server

`ersatsz-command` logs in to a running server, sends one command and prints the answer. It is built with the game, in the same folder.

```
ersatsz-command localhost dan '["set_tick_rate", {"per_second": 30}]'
{"per_second": 30}
```

The first argument is the server, with `:PORT` if it is not the usual one. The second is an account that the game remembers on this machine. So log in to that world with the game first, and tick "Remember me". The program never asks for a password, and reads the login from the user's folder (`src/user`, which it shares with the game). A world has the same logins when it is played alone and when it is served. The exit code is 0 if the command was done, and the reason is printed if it was not.

| Command | |
|---|---|
| `["list_commands", {}]` | Lists every command, with examples of its fields. |
| `["set_tick_rate", {"per_second": 30}]` | Changes the tick rate for everyone. The world keeps it. See [simulation.md](simulation.md), Tick rate. |
| `["set_send_rate", {"per_second": 20}]` | Changes how often the host sends packets to each client, from 5 to 120 times a second. The world keeps it. See [session.md](session.md), How often the host sends. |
| `["reload_scripts", {}]` | Changes to the scripts in the server's files. See [running.md](running.md). |
| `["set_flag", {"account": "ann", "flag": "admin"}]` | Gives an account a flag. |
| `["remove_flag", {"account": "ann", "flag": "admin"}]` | Takes it away. |

Only accounts with the flag `admin` can send commands. The first admin of a world is made while it is closed, with `ersatsz-store account FOLDER NAME flag admin` ([accounts.md](accounts.md)). A server that saves nothing has no accounts, and anyone who can reach it can send commands.

A game that you play alone does not listen, so it cannot be sent commands. Host it on `127.0.0.1`, where you also need an account with the flag, or change the world with `ersatsz-store` while it is closed.

## How it works

- A command is a value in the notation of [saved-world.md](saved-world.md): a list of its name and its fields. The program sends it in a `Command` message, and gets a `CommandAnswer` with the same number (`src/game/messages.h`). It knows nothing about any command, so new ones do not change it.
- The host checks the flag once for all commands. Then it reads the value into one of the structs in `src/game/commands.h`. A field that is missing, unknown or of the wrong type is an error.
- To add a command, add its struct there, and a `Host::run_command` for it in `src/game/host_commands.cpp`.
- The program must be built with the same messages as the server, or it cannot connect. New commands do not matter for that.
- A mistake in a new script ends the server, as it always does, so `reload_scripts` then gets no answer. The server's log says what was wrong.
