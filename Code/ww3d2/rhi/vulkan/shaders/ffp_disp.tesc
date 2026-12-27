#version 450
#extension GL_GOOGLE_include_directive : require

// Rock displacement (RhiEnhancement::ROCK_DISPLACEMENT, vk_displace.h): tessellation levels for displaced rock. Passes the vertex stage's outputs
// through (location 7: the rock's smooth normal, view space) and picks each edge's level from its on-screen length, as
// Displace_Edge_Level: it depends only on the edge's two end points, so neighbouring patches agree and no cracks open.
// From FAR_METRES on the rock stays one triangle.

#include "ffp_common.glsl"

layout(vertices = 3) out;

layout(constant_id = 0) const float PIXELS_PER_SEGMENT = 6.0;
layout(constant_id = 1) const float MAX_LEVEL = 32.0;
layout(constant_id = 2) const float FAR_METRES = 40.0;

layout(location = 0) in vec4 in_diffuse[];
layout(location = 1) in vec4 in_specular[];
layout(location = 2) in vec4 in_tex0[];
layout(location = 3) in vec4 in_tex1[];
layout(location = 4) in vec3 in_view_position[];
layout(location = 5) in vec3 in_motion[];
layout(location = 6) in vec3 in_view_normal[];
layout(location = 7) in vec4 in_rock_normal[];

layout(location = 0) out vec4 out_diffuse[];
layout(location = 1) out vec4 out_specular[];
layout(location = 2) out vec4 out_tex0[];
layout(location = 3) out vec4 out_tex1[];
layout(location = 4) out vec3 out_view_position[];
layout(location = 5) out vec3 out_motion[];
layout(location = 6) out vec3 out_view_normal[];
layout(location = 7) out vec4 out_rock_normal[];

float Edge_Level(vec3 a, vec3 b)
{
	// (vk_displace.h Displace_Edge_Level) stage_misc[1].w: viewport height (pixels); proj[1][1]: cot(fov_y / 2).
	float distance = 0.5 * (length(a) + length(b));
	if (distance >= FAR_METRES) {
		return 1.0;
	}
	// An edge wholly behind the camera or wholly past one side of the view stays one segment: decided by the edge alone,
	// so both patches at it still agree. (The margin: displacement may lift it a little into the view.)
	vec4 ca = proj * vec4(a, 1.0), cb = proj * vec4(b, 1.0);
	const float margin = 1.2;
	if ((ca.w <= 0.0 && cb.w <= 0.0) || (ca.x > margin * ca.w && cb.x > margin * cb.w) || (ca.x < -margin * ca.w && cb.x < -margin * cb.w) ||
		(ca.y > margin * ca.w && cb.y > margin * cb.w) || (ca.y < -margin * ca.w && cb.y < -margin * cb.w)) {
		return 1.0;
	}
	float pixels = length(a - b) / max(distance, 0.1) * proj[1][1] * 0.5 * float(stage_misc[1].w);
	return clamp(pixels / PIXELS_PER_SEGMENT, 1.0, MAX_LEVEL);
}

void main()
{
	out_diffuse[gl_InvocationID] = in_diffuse[gl_InvocationID];
	out_specular[gl_InvocationID] = in_specular[gl_InvocationID];
	out_tex0[gl_InvocationID] = in_tex0[gl_InvocationID];
	out_tex1[gl_InvocationID] = in_tex1[gl_InvocationID];
	out_view_position[gl_InvocationID] = in_view_position[gl_InvocationID];
	out_motion[gl_InvocationID] = in_motion[gl_InvocationID];
	out_view_normal[gl_InvocationID] = in_view_normal[gl_InvocationID];
	out_rock_normal[gl_InvocationID] = in_rock_normal[gl_InvocationID];
	if (gl_InvocationID == 0) {
		// Outer level i belongs to the edge opposite vertex i.
		vec3 p0 = in_view_position[0], p1 = in_view_position[1], p2 = in_view_position[2];
		float e0 = Edge_Level(p1, p2), e1 = Edge_Level(p2, p0), e2 = Edge_Level(p0, p1);
		gl_TessLevelOuter[0] = e0;
		gl_TessLevelOuter[1] = e1;
		gl_TessLevelOuter[2] = e2;
		gl_TessLevelInner[0] = max(e0, max(e1, e2));
	}
}
