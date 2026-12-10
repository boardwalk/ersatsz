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

@export_group("Camera")
@export var mouse_sensitivity := 0.003
## Right-stick turn rate in radians per second.
@export var stick_sensitivity := 3.0
@export var min_pitch := -1.2
@export var max_pitch := 0.4

@onready var camera_pivot: Node3D = $CameraPivot
@onready var spring_arm: SpringArm3D = $CameraPivot/SpringArm3D
@onready var visual: Node3D = $Visual


func _ready() -> void:
	Input.mouse_mode = Input.MOUSE_MODE_CAPTURED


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
	if Input.is_action_just_pressed("jump") and is_on_floor():
		velocity.y = 2.0 * jump_height / jump_time_to_peak

	# Move relative to where the camera is facing. Godot's forward is -Z.
	var input := Input.get_vector("move_left", "move_right", "move_forward", "move_back")
	var direction := Vector3(input.x, 0.0, input.y).rotated(Vector3.UP, camera_pivot.rotation.y)
	var target := direction * move_speed
	var horizontal := Vector2(velocity.x, velocity.z).move_toward(
		Vector2(target.x, target.z), acceleration * delta)
	velocity.x = horizontal.x
	velocity.z = horizontal.y

	move_and_slide()

	# Face the direction of travel.
	if direction.length_squared() > 0.01:
		var facing := atan2(-direction.x, -direction.z)
		visual.rotation.y = lerp_angle(visual.rotation.y, facing, 12.0 * delta)

func _turn_camera(yaw: float, pitch: float) -> void:
	camera_pivot.rotation.y += yaw
	spring_arm.rotation.x = clampf(spring_arm.rotation.x + pitch, min_pitch, max_pitch)
