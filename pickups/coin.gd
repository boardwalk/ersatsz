extends Area3D
## A pickup worth `value` coins. Whoever touches it and can carry coins takes it.

@export var value := 1

@onready var label: Label3D = $Label


func _ready() -> void:
	label.text = str(value)
	body_entered.connect(_on_body_entered)


func _process(delta: float) -> void:
	$Mesh.rotate_y(3.0 * delta)


func _on_body_entered(body: Node3D) -> void:
	if body.has_method("add_coins"):
		body.add_coins(value)
		queue_free()
