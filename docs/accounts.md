# Accounts

A host that saves its world has accounts. An account has a name and a password, and it owns the characters its player made.

## Creating accounts

Logging in to a server with an unknown name does not create an account. It gets the same answer as a wrong password. There are three ways to make one:

- An account with the flag `admin` or `accounts` sends the [command](commands.md) `create_account` to the running server. A website for players would do the same.
- `ersatsz-store account FOLDER NAME create` makes one while the world is closed, such as the first admin's.
- A player whose own program runs the world, alone or as the host, can make one on the login page.

A new password must be hard to guess. There are no rules about digits or symbols. zxcvbn estimates how many guesses someone needs who tries common passwords, names, words, dates and patterns first, and it must be at least ten million (`is_strong_password` in `src/account/password.h`). Two or three ordinary words are enough.

With the command, the server gets the password itself, over the encrypted connection. It checks it, saves only the hash described below, and never logs it. On the login page, the player's own program checks it.

## Passwords

When someone logs in, the password never leaves their machine:

1. The host has a **realm**, a random number that it made with its world. It sends the realm to the client.
2. The client combines the realm with the key that the host showed when it connected (`make_client_realm`).
3. From that, the name and the password, the client computes a **proof** (`make_proof`) with Argon2id. This takes about 0.1 seconds and 32 MB on purpose.
4. The client sends the proof, and the host compares its hash with the one it saved.

This has several effects:

- The same password gives a different proof for each name and each host.
- A host that pretends to be another one shows a different key, so it only gets proofs that are useless elsewhere.
- Someone who reads what a host has saved finds only hashes of proofs, and cannot log in with them.
- Someone who gets a proof would have to try passwords one at a time, slowly, to find the password.
- The host does no slow work when someone logs in.

The cryptography is from Monocypher: Argon2id for the proof, and BLAKE2b for the hashes.

## Names

Account names have 3 to 24 letters, digits, hyphens and underscores, and are saved in lower case. Character names have 2 to 16 letters, with single spaces, hyphens or apostrophes between them. Two characters on a host cannot have names that differ only in case.

## Flags

An account can have flags, which are words that allow it to do more. `admin` allows everything, such as flying and sending [commands](commands.md). `accounts` only allows creating accounts and setting passwords, but not the password of an account that has a flag. It is for a service that makes accounts for players. Nobody has a flag unless it is given to them, and playing on the host itself makes no difference.

The host puts the flags of an account on its characters, as the value `account_flags`, when they join and whenever the flags change. So a script decides what a flag allows: flying is a few lines in `assets/kinds/character.luau`, and the engine knows nothing about it. Everyone can see the flags of a character. A world that keeps no accounts gives everyone `admin`.

## Changing accounts

`ersatsz-store account` works on the folder `world` of a host. While the host is running, it can show accounts but not change them. An admin can then change flags and passwords with [commands](commands.md).

| Command | |
|---|---|
| `account FOLDER` | Lists every account with its flags and characters. |
| `account FOLDER NAME` | Shows one account. |
| `account FOLDER NAME flag WORD` | Adds a flag. |
| `account FOLDER NAME unflag WORD` | Removes a flag. |
| `account FOLDER NAME create` | Makes an account. The password is a line from standard input. |
| `account FOLDER NAME password` | Sets the password to a line from standard input. |

The flags are `admin` and `accounts`.
