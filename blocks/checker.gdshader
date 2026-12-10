shader_type spatial;
// VERTEX and NORMAL arrive in world space, including for GridMap's instanced cells.
render_mode world_vertex_coords;

// World-space 3D checker. Every grid cell is shaded alternately regardless of which
// mesh it is drawn on, so distances and heights can be read by counting squares.

uniform vec3 color : source_color = vec3(0.5);
/// Edge length of one checker square, in world units. Match the GridMap cell size.
uniform float cell_size = 1.0;
/// How much darker the alternate squares are.
uniform float contrast : hint_range(0.0, 1.0) = 0.18;

varying vec3 world_position;
varying vec3 world_normal;

void vertex() {
	world_position = VERTEX;
	world_normal = NORMAL;
}

void fragment() {
	// Sample slightly inside the surface: faces sit exactly on cell boundaries,
	// where floor() would otherwise flicker between two cells.
	vec3 cell = floor((world_position - normalize(world_normal) * 0.01) / cell_size);
	float alternate = mod(cell.x + cell.y + cell.z, 2.0);
	ALBEDO = color * (1.0 - contrast * alternate);
}
