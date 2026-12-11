class_name Room
extends Node3D
## One encounter. The enemies are this node's children; when the last of them
## dies, the child named Gate (if there is one) sinks away and opens the way on.

signal cleared

## How far the gate sinks before it is removed, in cells.
@export var gate_drop := 3.2

var _enemies_left := 0


func _ready() -> void:
	for child in get_children():
		if child.has_signal("died"):
			_enemies_left += 1
			child.died.connect(_on_enemy_died)


func _on_enemy_died() -> void:
	_enemies_left -= 1
	if _enemies_left > 0:
		return
	cleared.emit()
	var gate: Node3D = get_node_or_null("Gate")
	if gate:
		# A tween animates a property over time; here it lowers the gate, then frees it.
		var tween := create_tween()
		tween.tween_property(gate, "position:y", gate.position.y - gate_drop, 0.6)
		tween.tween_callback(gate.queue_free)
