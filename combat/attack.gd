class_name Attack
extends Resource
## One attack, described the same way for the player and for enemies.
## It runs in three phases: wind-up (the telegraph), active (it can hit), recovery (the opening).

# Times are in seconds, speeds in cells per second.
@export var windup_time := 0.3
@export var active_time := 0.12
@export var recover_time := 0.4
@export var damage := 1
## How long the victim loses control. Zero means the hit does not interrupt them.
@export var stagger_time := 0.0
## Forward speed of the attacker during the active phase. Zero means no lunge.
@export var lunge_speed := 0.0
