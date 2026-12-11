class_name StrikeBox
extends Area3D
## The volume an attack hits. Its collision mask decides who can be hit.
## Each swing hurts a given body at most once.

var _already_hit: Array[Node3D] = []


func begin_swing() -> void:
	_already_hit.clear()


## Call every physics frame of the active phase.
func strike(attack: Attack) -> void:
	for body in get_overlapping_bodies():
		if body in _already_hit or not body.has_method("take_damage"):
			continue
		_already_hit.append(body)
		body.take_damage(attack)
