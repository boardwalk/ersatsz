extends CharacterBody3D
## A ground-bound melee enemy: walks at the player, then stops, winds up, lunges and recovers.
## The behaviour lives in this script on purpose; other enemies can behave differently.
## What they share with the player is the Attack resource and take_damage().

## Emitted once when the grunt is killed or falls out of the world.
signal died

enum State { IDLE, CHASE, WINDUP, STRIKE, RECOVER, STAGGER }

const COIN := preload("res://pickups/coin.tscn")

# Distances are in cells, times in seconds.
@export var max_health := 3
## Coins dropped when killed. Zero drops nothing.
@export var coin_value := 1

@export_group("Chase")
@export var move_speed := 3.5
@export var acceleration := 30.0
## Starts chasing when the player is closer than this.
@export var notice_range := 10.0
## The player must also be within this many cells above or below, so a grunt
## ignores someone on another level of a dungeon.
@export var notice_height := 2.5
## How fast it turns to face the player, in radians per second.
@export var turn_speed := 8.0

@export_group("Strike")
## Its one attack. The lunge covers lunge_speed * active_time cells.
@export var attack: Attack
## Begins the wind-up when the player is closer than this.
@export var strike_range := 2.5
## It stops turning toward the player this long before the lunge, so a late
## sidestep gets out of the way. Zero means it tracks right up to the lunge.
@export var aim_lock_time := 0.2

const COLOR_CALM := Color(0.6, 0.15, 0.2)
const COLOR_WINDUP := Color(1.0, 0.8, 0.1)
const COLOR_STRIKE := Color(1.0, 0.95, 0.85)
const COLOR_SPENT := Color(0.33, 0.3, 0.32)
const HIT_FLASH_TIME := 0.1

var state := State.IDLE
var health := 0
var _state_time := 0.0
var _stagger_time := 0.0
var _flash_left := 0.0
var _target: Node3D
var _material := StandardMaterial3D.new()
var _gravity: float = ProjectSettings.get_setting("physics/3d/default_gravity")

@onready var visual: Node3D = $Visual
@onready var strike_box: StrikeBox = $StrikeBox
@onready var health_label: Label3D = $Health


func _ready() -> void:
	_target = get_tree().get_first_node_in_group("player")
	health = max_health
	health_label.text = str(health)
	# One material per grunt, so each can show its own state.
	$Visual/Body.material_override = _material


func _physics_process(delta: float) -> void:
	if global_position.y < -20.0:
		died.emit()
		queue_free()
		return
	if not is_on_floor():
		velocity.y -= _gravity * delta
	_state_time += delta

	var to_player := Vector3.ZERO
	if is_instance_valid(_target):
		to_player = _target.global_position - global_position
	var flat := Vector3(to_player.x, 0.0, to_player.z)
	var distance := flat.length() if is_instance_valid(_target) else INF
	var noticed := distance < notice_range and absf(to_player.y) < notice_height
	var wanted := Vector3.ZERO

	match state:
		State.IDLE:
			if noticed:
				_enter(State.CHASE)
		State.CHASE:
			_face(flat, delta)
			if not noticed:
				_enter(State.IDLE)
			elif distance < strike_range and absf(to_player.y) < 1.5 and is_on_floor():
				_enter(State.WINDUP)
			else:
				wanted = flat.normalized() * move_speed
		State.WINDUP:
			if _state_time < attack.windup_time - aim_lock_time:
				_face(flat, delta)
			if _state_time >= attack.windup_time:
				_enter(State.STRIKE)
		State.STRIKE:
			strike_box.strike(attack)
			if _state_time >= attack.active_time:
				_enter(State.RECOVER)
		State.RECOVER:
			if _state_time >= attack.recover_time:
				_enter(State.CHASE)
		State.STAGGER:
			if _state_time >= _stagger_time:
				_enter(State.CHASE)

	if state == State.STRIKE:
		# Committed: straight ahead, no steering.
		var forward := -global_transform.basis.z
		velocity.x = forward.x * attack.lunge_speed
		velocity.z = forward.z * attack.lunge_speed
	else:
		var horizontal := Vector2(velocity.x, velocity.z).move_toward(
			Vector2(wanted.x, wanted.z), acceleration * delta)
		velocity.x = horizontal.x
		velocity.z = horizontal.y

	move_and_slide()
	_show_state(delta)


## Anything that hurts the grunt calls this.
func take_damage(hit: Attack) -> void:
	health -= hit.damage
	health_label.text = str(maxi(health, 0))
	_flash_left = HIT_FLASH_TIME
	if health <= 0:
		if coin_value > 0:
			var coin := COIN.instantiate()
			coin.value = coin_value
			coin.position = position
			get_parent().add_child(coin)
		died.emit()
		queue_free()
		return
	# Only a hit that staggers interrupts what the grunt was doing.
	if hit.stagger_time > 0.0:
		_stagger_time = hit.stagger_time
		_enter(State.STAGGER)


func _enter(new_state: State) -> void:
	state = new_state
	_state_time = 0.0
	if state == State.STRIKE:
		strike_box.begin_swing()
	elif state == State.RECOVER:
		# Stop dead so the lunge distance is exactly speed * time.
		velocity.x = 0.0
		velocity.z = 0.0


## Placeholder animation: colour and squash stand in for poses.
func _show_state(delta: float) -> void:
	var color := COLOR_CALM
	var squash := Vector3.ONE
	match state:
		State.WINDUP:
			# Crouch and heat up as the strike approaches.
			var charge := clampf(_state_time / attack.windup_time, 0.0, 1.0)
			color = COLOR_CALM.lerp(COLOR_WINDUP, charge)
			squash = Vector3(1.0 + 0.2 * charge, 1.0 - 0.3 * charge, 1.0 + 0.2 * charge)
		State.STRIKE:
			color = COLOR_STRIKE
			squash = Vector3(0.85, 1.0, 1.4)
		State.RECOVER:
			color = COLOR_SPENT
			squash = Vector3(1.05, 0.85, 1.05)
		State.STAGGER:
			color = COLOR_SPENT
			squash = Vector3(1.15, 0.8, 1.15)
	_flash_left = maxf(_flash_left - delta, 0.0)
	_material.albedo_color = Color.WHITE if _flash_left > 0.0 else color
	visual.scale = squash


func _face(direction: Vector3, delta: float) -> void:
	if direction.length_squared() < 0.0001:
		return
	var wanted_yaw := atan2(-direction.x, -direction.z)
	rotation.y = rotate_toward(rotation.y, wanted_yaw, turn_speed * delta)
