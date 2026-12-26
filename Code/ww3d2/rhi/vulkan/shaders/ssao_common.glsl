// Screen-space AO (vk_ssao.cpp / vk_ssao.h): push constants and view-space reconstruction shared by ssao.comp,
// ssao_blur.comp and ssao_apply.comp.

layout(push_constant) uniform Constants
{
	mat4 inverse_proj;	// clip -> view (D3D row-vector layout, read as column-major: inverse_proj * clip works)
	vec4 size;			// x, y = AO size (half resolution), z, w = render size
	vec4 params;		// x = radius (m), y = projection scale (AO pixels at 1 m per metre), z = max radius (AO pixels), w = noise seed
	vec4 apply;			// x = strength, y = floor, z = debug (1: show the factor), w = blur depth tolerance
	vec4 fade;			// x, y = near fade start / end (m), z = 1: the reactive mask is valid, w = occlusion dead zone
	vec4 up;			// xyz = world up in view space (the ground normal of grass pixels)
} pc;

// View-space position of a render pixel centre (render pixel coordinates) at depth d.
vec3 ssao_view_at(vec2 render_pixel, float d)
{
	vec2 uv = render_pixel / pc.size.zw;
	vec4 v = pc.inverse_proj * vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, d, 1.0);
	return v.xyz / v.w;
}

bool ssao_sky(float d)
{
	return d >= 0.999999;
}
