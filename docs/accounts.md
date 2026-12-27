# Accounts

A host that saves its world has accounts. An account has a name and a password, and it owns the characters its player made. The first login with a new name creates the account.

## Passwords

The password never leaves the player's machine:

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

An account can have flags, which are words that allow it to do more. `admin` allows everything, such as flying, going back to the start and sending [commands](commands.md). Nobody has it unless it is given to them, and playing on the host itself makes no difference.

## Changing accounts

`ersatsz-store account` works on the folder `world` of a host. While the host is running, it can show accounts but not change them. An admin can then change flags with [commands](commands.md).

| Command | |
|---|---|
| `account FOLDER` | Lists every account with its flags and characters. |
| `account FOLDER NAME` | Shows one account. |
| `account FOLDER NAME flag WORD` | Adds a flag. |
| `account FOLDER NAME unflag WORD` | Removes a flag. |
| `account FOLDER NAME password` | Sets the password to a line from standard input. |

Setting a password needs the host's keys, in `identity.key` next to the folder.
