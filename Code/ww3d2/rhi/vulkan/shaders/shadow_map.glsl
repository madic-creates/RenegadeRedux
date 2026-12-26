#ifndef SHADOW_MAP_GLSL
#define SHADOW_MAP_GLSL
// Sun shadow maps for GPUs without ray tracing (vk_shadowmap.cpp, vk_shadowmap.h). Included by ffp.frag; the whole path is
// behind the specialization constant SHADOW_MAPS, so pipelines built without it (the option off, RT shadows on) are
// unchanged. The map is last frame's (the casters are drawn when the world pass ends), the matrices take this frame's
// camera space to it.

layout(constant_id = 0) const bool SHADOW_MAPS = false;

// Layers 0..2: static casters per cascade, 3..5: dynamic casters (characters, vehicles, doors), 6: static casters seen from
// straight above (what lies over a surface: a roof).
layout(set = 0, binding = 5) uniform sampler2DArrayShadow shadow_map;
layout(set = 0, binding = 6, std140) uniform ShadowState
{
	mat4 shadow_matrix[3];	// camera space -> light clip of each cascade
	mat4 shadow_roof;		// camera space -> the top-down layer
	vec4 shadow_splits;		// x, y, z: camera depth where each cascade ends; w: where the fade into the bake starts
	vec4 shadow_params;		// x: strength on prelit surfaces, y: readability floor, z: 1 / map size, w: roof margin (depth units)
	vec4 shadow_offsets;	// x, y, z: normal offset per cascade (m, about 1.5 texels), w: 0
};

// ps_flags.w bits (vk_shadowmap.h)
const int SHADOW_RECEIVE_PRELIT = 2;
const int SHADOW_RECEIVE_LIT = 4;

// 3 x 3 taps of the hardware 2 x 2 comparison: a soft edge about 4 texels wide.
float Shadow_Lit(float layer, vec3 p)
{
	vec2 uv = p.xy * 0.5 + 0.5;
	float sum = 0.0;
	for (int y = -1; y <= 1; ++y) {
		for (int x = -1; x <= 1; ++x) {
			sum += texture(shadow_map, vec4(uv + vec2(x, y) * shadow_params.z, layer, p.z));
		}
	}
	return sum / 9.0;
}

// Multiplies the pixel's colour. Call it unconditionally (it takes derivatives).
float Shadow_Factor()
{
	int flags = ps_flags.w;
	vec3 p = in_view_position;
	vec3 face = normalize(cross(dFdx(p), dFdy(p)));
	if ((flags & (SHADOW_RECEIVE_PRELIT | SHADOW_RECEIVE_LIT)) == 0) {
		return 1.0;
	}
	face = dot(face, p) > 0.0 ? -face : face;		// toward the camera
	float depth = abs(p.z);
	if (depth >= shadow_splits.z) {
		return 1.0;
	}
	// The cascades were fitted to last frame's camera: a pixel at the edge of one may lie just outside it, then the next
	// (coarser) one serves.
	int c = depth < shadow_splits.x ? 0 : depth < shadow_splits.y ? 1 : 2;
	vec4 lp = vec4(2.0);
	for (; c < 3; ++c) {
		lp = shadow_matrix[c] * vec4(p + face * shadow_offsets[c], 1.0);
		if (all(lessThanEqual(abs(lp.xy), vec2(0.995))) && lp.z >= 0.0 && lp.z <= 1.0) {
			break;
		}
	}
	if (c >= 3) {
		return 1.0;
	}
	float lit_static = Shadow_Lit(float(c), lp.xyz);
	float lit_dynamic = Shadow_Lit(float(c + 3), lp.xyz);
	float factor;
	if ((flags & SHADOW_RECEIVE_PRELIT) != 0) {
		// Outdoors every caster shades the bake; under a roof only dynamic casters, where no static caster blocks the sun
		// (vk_shadowmap.h Shadow_Prelit_Blocked).
		vec4 rp = shadow_roof * vec4(p, 1.0);
		float outdoor = 1.0;
		if (all(lessThanEqual(abs(rp.xy), vec2(1.0)))) {
			outdoor = Shadow_Lit(6.0, vec3(rp.xy, rp.z - shadow_params.w));
		}
		// Only surfaces facing up (Shadow_Outdoor_Facing): the top-down depth grows downward, so its gradient is -up.
		vec3 up = -normalize(vec3(shadow_roof[0][2], shadow_roof[1][2], shadow_roof[2][2]));
		outdoor *= smoothstep(0.2, 0.5, dot(face, up));
		float indoor_blocked = (1.0 - lit_dynamic) * lit_static;
		float blocked = mix(indoor_blocked, 1.0 - min(lit_static, lit_dynamic), outdoor);
		factor = max(1.0 - shadow_params.x * blocked, shadow_params.y);
	} else {
		// Lit surfaces lose the sun's share of their light: S N.L / (S N.L + 1) (vk_shadowmap.h Shadow_Sun_Share).
		int slot = (flags >> 3) & 3;
		vec3 n = length(in_view_normal) > 1e-6 ? normalize(in_view_normal) : face;
		float s = float(flags >> 8) / 256.0 * max(dot(n, -lights[slot].direction.xyz), 0.0);
		float share = s / (s + 1.0);
		factor = max(1.0 - share * (1.0 - min(lit_static, lit_dynamic)), shadow_params.y);
	}
	return mix(factor, 1.0, smoothstep(shadow_splits.w, shadow_splits.z, depth));
}

#endif
