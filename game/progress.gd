extends Node
## What the player keeps between runs. Registered as the autoload "Progress",
## so it outlives the level being reloaded on death or rest.

## Coins brought back to a camp. Carried coins live on the player until then.
var banked_coins := 0
