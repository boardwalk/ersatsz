# Reasons for dungeons

A plan from 2026-12-25, on hold. Every dungeon was to have a history that shows in its rooms. The first one is a crypt that was robbed, and is now a hideout for bandits. But players would know the story after a dungeon or two, so rooms and choices come first, and are measured ([measuring-dungeons.md](measuring-dungeons.md)). `git show 33ab073:docs/dungeon-reasons.md` is the full plan.

## What is built

The layout of the crypt (`assets/dungeon/crypt.luau`). Its plan is made by hand, and only its layout is random. The rooms are plain and have the usual baddies. A bot takes 4.5 minutes through every passage.

| Section | Rooms |
|---|---|
| Way in, with a chapel and a caretaker's room | 5 |
| Galleries, with small tombs along them | 9 |
| Lower tombs, behind a sealed door | 8 |
| Great tomb, with a hall before it | 3 |

- The chapel is the largest room of the way in, and the caretaker's room opens off it. The key of the sealed door is there.
- The robbers' tunnel joins a gallery to the way in. It only opens from the gallery's side, so it is a shortcut back.
- The key of the great tomb is in one of the lower tombs.
- A bind point is just behind the sealed door.

## What was decided

- About 10 minutes for perfect play is the middle. Small dungeons can be as short as they are now, and large ones could take an hour. The large ones should be recognisable from outside.
- A history has three facts: what a place was made as, what has happened to it since, and what it is used as now. A fact is only worth having if a player can see it or play it.
- No new assets unless something is really missing.
