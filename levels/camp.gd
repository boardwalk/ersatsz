extends Area3D
## A safe spot. Walking onto it makes the player rest: carried coins are banked,
## health and flask refill, and the world resets.


func _ready() -> void:
	body_entered.connect(_on_body_entered)


func _on_body_entered(body: Node3D) -> void:
	if body.has_method("rest"):
		body.rest()
