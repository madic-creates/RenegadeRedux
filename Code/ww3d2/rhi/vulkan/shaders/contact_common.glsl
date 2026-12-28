// Screen-space contact shadows (vk_contact_shadows.cpp / vk_contact_shadows.h): push constants and view-space
// reconstruction shared by contact_shadows.comp and contact_shadows_apply.comp.

layout(push_constant) uniform Constants
{
	mat4 inverse_proj;	// clip -> view (D3D row-vector layout, read as column-major: inverse_proj * clip works)
	mat4 proj;			// view -> clip (same layout)
	vec4 size;			// x, y = render size, z = 1: shadow map visibility and roof layer valid, w = noise seed (0: fixed dither)
	vec4 sun;			// xyz = direction toward the sun in view space (normalised), w = sun height weight (Contact_Sun_Weight)
	vec4 up;			// xyz = world up in view space (the ground normal of grass pixels), w = 1: the reactive mask is valid
	vec4 apply;			// x = strength, y = floor, z = debug (1: show the factor), w = filter depth tolerance
	vec4 fade;			// x, y = near fade start / end (m), z, w = far fade start / end (m)
} pc;

// View-space position of a render pixel position (render pixel coordinates, centre = + 0.5) at depth d.
vec3 contact_view_at(vec2 render_pixel, float d)
{
	vec2 uv = render_pixel / pc.size.xy;
	vec4 v = pc.inverse_proj * vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
	return v.xyz / v.w;
}

bool contact_sky(float d)
{
	return d >= 0.999999;
}
