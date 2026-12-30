#ifndef SHADOW_MAP_GLSL
#define SHADOW_MAP_GLSL
// Sun shadow maps for GPUs without ray tracing (vk_shadowmap.cpp, vk_shadowmap.h). Included by ffp.frag; the whole path is
// behind the specialization constant SHADOW_MAPS, so pipelines built without it (the option off, RT shadows on) are
// unchanged. The map is last frame's (the casters are drawn when the world pass ends), the matrices take this frame's
// camera space to it.
// grass.frag and scatter.frag include it with SHADOW_CLUTTER defined: their own bindings (SHADOW_MAP_BINDING,
// SHADOW_STATE_BINDING), no specialization constant (a flag in their frame decides) and Shadow_Clutter_Factor in place of
// Shadow_Factor.

#ifndef SHADOW_MAP_BINDING
#define SHADOW_MAP_BINDING 5
#define SHADOW_STATE_BINDING 6
#endif

#ifndef SHADOW_CLUTTER
layout(constant_id = 0) const bool SHADOW_MAPS = false;
#endif

// Layers 0..2: static casters per cascade, 3..5: dynamic casters (characters, vehicles, doors), 6: static casters seen from
// straight above (what lies over a surface: a roof).
layout(set = 0, binding = SHADOW_MAP_BINDING) uniform sampler2DArrayShadow shadow_map;
layout(set = 0, binding = SHADOW_STATE_BINDING, std140) uniform ShadowState
{
	mat4 shadow_matrix[3];	// camera space -> light clip of each cascade
	mat4 shadow_roof;		// camera space -> the top-down layer
	vec4 shadow_splits;		// x, y, z: camera depth where each cascade ends; w: where the fade into the bake starts
	vec4 shadow_params;		// x: strength on prelit surfaces (less at night, Shadow_Prelit_Strength), y: readability floor, z: 1 / map size, w: roof margin (depth units)
	vec4 shadow_offsets;	// x, y, z: normal offset per cascade (m, about 1.5 texels), w: 0
};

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

// World up in camera space: the top-down depth grows downward, so its gradient is -up.
vec3 Shadow_Up()
{
	return -normalize(vec3(shadow_roof[0][2], shadow_roof[1][2], shadow_roof[2][2]));
}

// The cascade that holds camera-space point p (moved off its surface along face) and the map's lit fraction there of the
// static and the dynamic casters. False beyond the shadow distance or outside every cascade.
bool Shadow_Cascade_Lit(vec3 p, vec3 face, out float lit_static, out float lit_dynamic)
{
	lit_static = 1.0;
	lit_dynamic = 1.0;
	float depth = abs(p.z);
	if (depth >= shadow_splits.z) {
		return false;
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
		return false;
	}
	lit_static = Shadow_Lit(float(c), lp.xyz);
	lit_dynamic = Shadow_Lit(float(c + 3), lp.xyz);
	return true;
}

// Prelit receivers (vk_shadowmap.h Shadow_Prelit_Blocked): how much of the sun is blocked, 0..1. Outdoors every caster shades the bake;
// under a roof only dynamic casters, where no static caster blocks the sun. facing_up: Shadow_Outdoor_Facing of the
// surface.
float Shadow_Prelit_Blocked(vec3 p, float facing_up, float lit_static, float lit_dynamic)
{
	vec4 rp = shadow_roof * vec4(p, 1.0);
	float outdoor = 1.0;
	if (all(lessThanEqual(abs(rp.xy), vec2(1.0)))) {
		outdoor = Shadow_Lit(6.0, vec3(rp.xy, rp.z - shadow_params.w));
	}
	outdoor *= facing_up;
	float indoor_blocked = (1.0 - lit_dynamic) * lit_static;
	return mix(indoor_blocked, 1.0 - min(lit_static, lit_dynamic), outdoor);
}

// What a prelit pixel's colour is multiplied by (vk_shadowmap.h Shadow_Prelit_Factor).
float Shadow_Prelit_Factor(float blocked)
{
	return max(1.0 - shadow_params.x * blocked, shadow_params.y);
}

// The last stretch of the shadow distance fades into the bake.
float Shadow_Fade(float factor, float depth)
{
	return mix(factor, 1.0, smoothstep(shadow_splits.w, shadow_splits.z, depth));
}

#ifdef SHADOW_CLUTTER

// Grass blades and scatter rubble at camera-space point p: they lie on the ground and carry its baked colour, so they take
// its shadow as up-facing prelit receivers (moved off the ground along up against the ground's own depth in the map).
// No derivatives: blades are thinner than a pixel.
float Shadow_Clutter_Factor(vec3 p)
{
	vec3 up = Shadow_Up();
	float lit_static, lit_dynamic;
	if (!Shadow_Cascade_Lit(p, up, lit_static, lit_dynamic)) {
		return 1.0;
	}
	return Shadow_Fade(Shadow_Prelit_Factor(Shadow_Prelit_Blocked(p, 1.0, lit_static, lit_dynamic)), abs(p.z));
}

#else

// ps_flags.w bits (vk_shadowmap.h)
const int SHADOW_RECEIVE_PRELIT = 2;
const int SHADOW_RECEIVE_LIT = 4;

// Relit world probe shading (ffp.frag Relit_Probe_Shade): the sun's visibility at the pixel (the lit fraction of every
// caster, faded to 1 with the shadow distance; 1 where no cascade holds it), how much of it the maps take off the bake (Shadow_Prelit_Blocked, 0 under a
// roof) and the face normal toward the camera, set by Shadow_Factor for prelit receivers.
float g_sun_visible = 1.0;
float g_sun_blocked = 0.0;
vec3 g_shadow_face = vec3(0.0, 0.0, -1.0);

// Multiplies the pixel's colour. Call it unconditionally (it takes derivatives).
float Shadow_Factor()
{
	int flags = ps_flags.w;
	vec3 p = in_view_position;
	vec3 face = normalize(cross(dFdx(p), dFdy(p)));
	face = dot(face, p) > 0.0 ? -face : face;		// toward the camera
	g_shadow_face = face;
	if ((flags & (SHADOW_RECEIVE_PRELIT | SHADOW_RECEIVE_LIT)) == 0) {
		return 1.0;
	}
	float lit_static, lit_dynamic;
	if (!Shadow_Cascade_Lit(p, face, lit_static, lit_dynamic)) {
		return 1.0;
	}
	float depth = abs(p.z);
	float factor;
	if ((flags & SHADOW_RECEIVE_PRELIT) != 0) {
		g_sun_visible = Shadow_Fade(min(lit_static, lit_dynamic), depth);
		// Only surfaces facing up count as outdoors (Shadow_Outdoor_Facing).
		g_sun_blocked = Shadow_Prelit_Blocked(p, smoothstep(0.2, 0.5, dot(face, Shadow_Up())), lit_static, lit_dynamic);
		factor = Shadow_Prelit_Factor(g_sun_blocked);
	} else {
		// Lit surfaces lose the sun's share of their light: S N.L / (S N.L + 1) (vk_shadowmap.h Shadow_Sun_Share).
		int slot = (flags >> 3) & 3;
		vec3 n = length(in_view_normal) > 1e-6 ? normalize(in_view_normal) : face;
		float s = float(flags >> 8) / 256.0 * max(dot(n, -lights[slot].direction.xyz), 0.0);
		float share = s / (s + 1.0);
		factor = max(1.0 - share * (1.0 - min(lit_static, lit_dynamic)), shadow_params.y);
	}
	return Shadow_Fade(factor, depth);
}

#endif

#endif
