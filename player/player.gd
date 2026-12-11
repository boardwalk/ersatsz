extends CharacterBody3D

# Distances are in world units, and one grid cell is one unit.
@export_group("Movement")
## Run speed in cells per second.
@export var move_speed := 6.0
@export var acceleration := 40.0

# The jump is described by its shape; launch speed and gravity are derived from it.
# A full-speed jump carries move_speed * (time_to_peak + time_to_fall) cells.
@export_group("Jump")
## Height of the peak above the takeoff point, in cells.
@export var jump_height := 2.5
## Seconds from takeoff to the peak.
@export var jump_time_to_peak := 0.7
## Seconds from the peak back down to takeoff height.
@export var jump_time_to_fall := 0.7

@export_group("Health")
@export var max_health := 50
## Seconds after a hit during which further hits are ignored. The body blinks meanwhile.
@export var invulnerable_time := 1.0

# Heals carried into a dungeon. Resting at a camp refills them.
@export_group("Flask")
@export var flask_uses := 3
## Share of full health restored by one use, so it keeps pace with max_health.
@export_range(0.0, 1.0) var flask_heal := 0.4

# Light, medium and heavy trade a longer wind-up for more damage. Each one is an
# Attack resource, the same kind enemies use. One button picks between them:
# holding it is the wind-up, and releasing swings the strongest attack whose
# wind-up has been held for. The swing then repeats until the player moves.
@export_group("Attacks")
@export var light_attack: Attack
@export var medium_attack: Attack
@export var heavy_attack: Attack
## Fraction of run speed available while attacking. Zero roots the player.
@export var attack_move_scale := 0.0

@export_group("Camera")
@export var mouse_sensitivity := 0.003
## Right-stick turn rate in radians per second.
@export var stick_sensitivity := 3.0
@export var min_pitch := -1.2
@export var max_pitch := 0.4

enum AttackPhase {NONE, CHARGE, WINDUP, ACTIVE, RECOVER}

var health := 0
## Coins carried. They are lost on death and banked by resting at a camp.
var coins := 0
var flask_left := 0
var _attack: Attack
var _attack_phase := AttackPhase.NONE
var _attack_time := 0.0
## True while the current swing is an automatic repeat rather than one the player timed.
var _repeating := false
var _invulnerable_left := 0.0
var _stagger_left := 0.0
var _dead := false

@onready var camera_pivot: Node3D = $CameraPivot
@onready var spring_arm: SpringArm3D = $CameraPivot/SpringArm3D
@onready var visual: Node3D = $Visual
@onready var status_label: Label = $Hud/Status
@onready var sword_pivot: Node3D = $Visual/SwordPivot
@onready var strike_box: StrikeBox = $Visual/StrikeBox


func _ready() -> void:
	Input.mouse_mode = Input.MOUSE_MODE_CAPTURED
	health = max_health
	flask_left = flask_uses
	_show_status()


func _unhandled_input(event: InputEvent) -> void:
	if event is InputEventMouseMotion and Input.mouse_mode == Input.MOUSE_MODE_CAPTURED:
		_turn_camera(-event.relative.x * mouse_sensitivity, -event.relative.y * mouse_sensitivity)
	elif event.is_action_pressed("ui_cancel"):
		Input.mouse_mode = Input.MOUSE_MODE_VISIBLE
	elif event is InputEventMouseButton and event.pressed:
		Input.mouse_mode = Input.MOUSE_MODE_CAPTURED


func _physics_process(delta: float) -> void:
	# Right stick camera.
	var look := Input.get_vector("look_left", "look_right", "look_up", "look_down")
	_turn_camera(-look.x * stick_sensitivity * delta, -look.y * stick_sensitivity * delta)

	# Gravity and jump. Rising and falling use separate gravity so each half of
	# the arc can be timed on its own.
	if not is_on_floor():
		var time := jump_time_to_peak if velocity.y > 0.0 else jump_time_to_fall
		velocity.y -= 2.0 * jump_height / (time * time) * delta
	var staggered := _stagger_left > 0.0

	# Move relative to where the camera is facing. Godot's forward is -Z.
	var input := Input.get_vector("move_left", "move_right", "move_forward", "move_back")
	var direction := Vector3(input.x, 0.0, input.y).rotated(Vector3.UP, camera_pivot.rotation.y)
	var moving := direction.length_squared() > 0.01

	if Input.is_action_just_pressed("heal") and flask_left > 0 and health < max_health and not _dead:
		flask_left -= 1
		health = mini(health + ceili(max_health * flask_heal), max_health)
		_show_status()

	# Moving or jumping calls off a repeating swing, unless the blade is mid-cut.
	if _repeating and _attack_phase != AttackPhase.ACTIVE \
			and (moving or Input.is_action_just_pressed("jump")):
		_end_attack()

	# A press starts charging, from rest or in place of a repeat that has not cut yet.
	var can_charge := _attack_phase == AttackPhase.NONE \
			or (_repeating and _attack_phase == AttackPhase.WINDUP)
	if Input.is_action_just_pressed("attack") and can_charge and not staggered and is_on_floor():
		_begin_charge()
		# A tap swings where the stick points, even if the player was facing elsewhere.
		if moving:
			visual.rotation.y = atan2(-direction.x, -direction.z)

	var attacking := _attack_phase != AttackPhase.NONE
	if Input.is_action_just_pressed("jump") and is_on_floor() and not staggered and not attacking:
		velocity.y = 2.0 * jump_height / jump_time_to_peak

	if _attack_phase == AttackPhase.CHARGE:
		# The stick aims while the button is held; the aim locks on release.
		if moving:
			var aim := atan2(-direction.x, -direction.z)
			visual.rotation.y = lerp_angle(visual.rotation.y, aim, 20.0 * delta)
		_attack = _attack_for_hold(_attack_time)
		if not Input.is_action_pressed("attack"):
			# The time held counts as wind-up, so a full hold cuts at once.
			_attack_phase = AttackPhase.WINDUP
	if attacking:
		_advance_attack(delta, moving)
	attacking = _attack_phase != AttackPhase.NONE

	if _attack_phase == AttackPhase.ACTIVE and _attack.lunge_speed > 0.0:
		var forward := -visual.global_transform.basis.z
		velocity.x = forward.x * _attack.lunge_speed
		velocity.z = forward.z * _attack.lunge_speed
	else:
		# A staggered player stands still: hits never shove anyone around.
		var top_speed := move_speed * (attack_move_scale if attacking else 1.0)
		var target := Vector3.ZERO if staggered else direction * top_speed
		var horizontal := Vector2(velocity.x, velocity.z).move_toward(
			Vector2(target.x, target.z), acceleration * delta)
		velocity.x = horizontal.x
		velocity.z = horizontal.y

	move_and_slide()

	# Face the direction of travel, except mid-attack, when the aim is locked.
	if direction.length_squared() > 0.01 and not attacking and not staggered:
		var facing := atan2(-direction.x, -direction.z)
		visual.rotation.y = lerp_angle(visual.rotation.y, facing, 12.0 * delta)

	# Hit timers, blinking while invulnerable, and falling out of the world.
	_stagger_left = maxf(_stagger_left - delta, 0.0)
	_invulnerable_left = maxf(_invulnerable_left - delta, 0.0)
	visual.visible = _invulnerable_left <= 0.0 or int(_invulnerable_left * 10.0) % 2 == 0
	if global_position.y < -20.0:
		_die()


## Steps the current attack through wind-up, active and recovery, and poses the blade.
func _advance_attack(delta: float, moving: bool) -> void:
	_attack_time += delta
	if _attack_phase == AttackPhase.WINDUP and _attack_time >= _attack.windup_time:
		_attack_phase = AttackPhase.ACTIVE
		_attack_time = 0.0
		strike_box.begin_swing()
	elif _attack_phase == AttackPhase.ACTIVE and _attack_time >= _attack.active_time:
		_attack_phase = AttackPhase.RECOVER
		_attack_time = 0.0
	elif _attack_phase == AttackPhase.RECOVER and _attack_time >= _attack.recover_time:
		# Swing again at the same strength, unless the player is holding for a
		# new one or has started moving.
		if Input.is_action_pressed("attack"):
			_begin_charge()
		elif moving:
			_end_attack()
			return
		else:
			_attack_phase = AttackPhase.WINDUP
			_attack_time = 0.0
			_repeating = true
	if _attack_phase == AttackPhase.ACTIVE:
		strike_box.strike(_attack)

	# Placeholder animation: the blade rises through the wind-up, chops down while
	# active, and hangs low in recovery. A thicker blade is a stronger attack.
	sword_pivot.visible = true
	sword_pivot.scale = Vector3(_attack.damage, _attack.damage, 1.0)
	match _attack_phase:
		AttackPhase.CHARGE:
			# Rises for as long as there is a stronger attack to hold for.
			sword_pivot.rotation.x = lerpf(0.4, 1.9,
				minf(_attack_time / heavy_attack.windup_time, 1.0))
		AttackPhase.WINDUP:
			sword_pivot.rotation.x = lerpf(0.4, 1.9,
				minf(_attack_time / _attack.windup_time, 1.0))
		AttackPhase.ACTIVE:
			sword_pivot.rotation.x = lerpf(1.9, -0.3, _attack_time / _attack.active_time)
		AttackPhase.RECOVER:
			sword_pivot.rotation.x = -0.6


func _begin_charge() -> void:
	_attack_phase = AttackPhase.CHARGE
	_attack_time = 0.0
	_attack = light_attack
	_repeating = false


## The strongest attack whose wind-up fits in the time the button was held.
func _attack_for_hold(held: float) -> Attack:
	if held >= heavy_attack.windup_time:
		return heavy_attack
	if held >= medium_attack.windup_time:
		return medium_attack
	return light_attack


func _end_attack() -> void:
	_attack_phase = AttackPhase.NONE
	_repeating = false
	sword_pivot.visible = false


## Anything that hurts the player calls this.
func take_damage(hit: Attack) -> void:
	if _invulnerable_left > 0.0 or _dead:
		return
	health -= hit.damage
	_show_status()
	if health <= 0:
		_die()
		return
	_invulnerable_left = invulnerable_time
	# Only a hit that staggers interrupts the player's own attack.
	if hit.stagger_time > 0.0:
		_stagger_left = hit.stagger_time
		_end_attack()


func add_coins(amount: int) -> void:
	coins += amount
	_show_status()


## Camps call this. Resting banks the carried coins and restarts the level, which
## refills health and flask and brings every enemy back.
func rest() -> void:
	if _dead or (coins == 0 and health == max_health and flask_left == flask_uses):
		return
	Progress.banked_coins += coins
	_dead = true
	get_tree().reload_current_scene.call_deferred()


## Death restarts the level too, but the carried coins are lost.
func _die() -> void:
	if _dead:
		return
	_dead = true
	get_tree().reload_current_scene.call_deferred()


func _show_status() -> void:
	status_label.text = "HP %d / %d\nFlask %d\nCoins %d   Banked %d" % [
		maxi(health, 0), max_health, flask_left, coins, Progress.banked_coins]

func _turn_camera(yaw: float, pitch: float) -> void:
	camera_pivot.rotation.y += yaw
	spring_arm.rotation.x = clampf(spring_arm.rotation.x + pitch, min_pitch, max_pitch)
