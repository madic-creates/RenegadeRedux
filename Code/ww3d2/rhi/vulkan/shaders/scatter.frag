#version 460
#extension GL_GOOGLE_include_directive : require

// Procedural scatter (scatter.vert): flat-shaded small rocks and rubble. The colour already has the ground's baked
// light, which has the sun in it: a face turned up like the ground keeps that colour, the sun and the up direction only
// shape the other faces, and the foot where it meets the ground is a little darker. On average a stone is about as
// bright as the ground it lies on (td-555503: before, faces and foot halved it). The grain of the rock under it (the
// detail atlas, td-d21756) keeps that average and brings back its pattern, so a chip on dark streaks is dark too.

layout(location = 0) in vec4 in_color;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec3 in_motion;
layout(location = 3) in float in_height;
layout(location = 4) in vec3 in_to_eye;
layout(location = 5) in vec3 in_view_position;
layout(location = 6) in vec2 in_detail_uv;
layout(location = 7) flat in int in_tile;
layout(location = 8) in float in_detail;
layout(location = 9) in vec3 in_ground_normal;

layout(set = 0, binding = 0, std140) uniform Frame
{
	mat4 view;
	mat4 proj;
	vec4 eye;
	vec4 previous;
	vec4 screen;
	vec4 fog_color;
	vec4 fog;
	vec4 sun;
	vec4 shadow;		// x = 1: sample the sun shadow map (no RT shadows; vk_shadowmap.h Shadow_Clutter_Receives)
};

#define SHADOW_CLUTTER
#define SHADOW_MAP_BINDING 3
#define SHADOW_STATE_BINDING 4
#include "shadow_map.glsl"

// Chip detail atlas (vk_scatter_place.h): tiles of DETAIL_SIZE texels, DETAIL_COLUMNS a row; a texel is half the
// picture's texel over its mean.
layout(set = 0, binding = 5) uniform sampler2D detail_atlas;
const int DETAIL_SIZE = 256;		// SCATTER_DETAIL_SIZE
const int DETAIL_COLUMNS = 8;		// SCATTER_DETAIL_COLUMNS

// Bilinear inside the tile, wrapping as the picture repeats on the ground.
vec3 detail_at(vec2 uv, int tile)
{
	ivec2 origin = ivec2(tile % DETAIL_COLUMNS, tile / DETAIL_COLUMNS) * DETAIL_SIZE;
	vec2 p = fract(uv) * float(DETAIL_SIZE) - 0.5;
	ivec2 i = ivec2(floor(p));
	vec2 f = p - vec2(i);
	ivec2 i0 = (i + DETAIL_SIZE) % DETAIL_SIZE, i1 = (i + 1 + DETAIL_SIZE) % DETAIL_SIZE;
	vec3 a = texelFetch(detail_atlas, origin + ivec2(i0.x, i0.y), 0).rgb;
	vec3 b = texelFetch(detail_atlas, origin + ivec2(i1.x, i0.y), 0).rgb;
	vec3 c = texelFetch(detail_atlas, origin + ivec2(i0.x, i1.y), 0).rgb;
	vec3 d = texelFetch(detail_atlas, origin + ivec2(i1.x, i1.y), 0).rgb;
	// Limited contrast: a single dark texel of the picture became a black dot on a chip.
	return clamp(mix(mix(a, b, f.x), mix(c, d, f.x), f.y) * 2.0, vec3(0.45), vec3(1.6));
}

layout(location = 0) out vec4 out_color;
layout(location = 1) out float out_height;
layout(location = 2) out vec4 out_motion;
layout(location = 3) out vec4 out_reactive;

void main()
{
	vec3 n = normalize(in_normal);
	float light = 0.92 + 0.14 * n.z;		// sky from above
	if (sun.w > 0.5) {
		// Against the ground's own share of the sun (already in the colour, by the ground's normal: a face lying like a
		// sloped ground keeps its colour): more on faces turned to it, less away.
		float facing = dot(n, sun.xyz);
		float ground = max(dot(normalize(in_ground_normal), sun.xyz), 0.0);
		light = 0.92 + 0.14 * n.z + 0.40 * (max(facing, 0.0) - ground) - 0.04 * max(-facing, 0.0);
	}
	float foot = mix(0.80, 1.0, smoothstep(0.0, 0.04, in_height));
	vec3 color = in_color.rgb * light * foot;
	if (in_tile >= 0 && in_detail > 0.0) {
		color *= mix(vec3(1.0), detail_at(in_detail_uv, in_tile), in_detail);
	}
	if (shadow.x > 0.5) {
		color *= Shadow_Clutter_Factor(in_view_position);		// a wall's shadow, as on the ground under it
	}
	out_color = vec4(mix(fog_color.rgb, clamp(color, 0.0, 1.0), in_color.a), 1.0);
	out_height = in_height;
	out_motion = vec4(in_motion, 1.0);
	out_reactive = vec4(0.0);
}
