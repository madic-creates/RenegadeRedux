#version 460
#extension GL_GOOGLE_include_directive : require

// Procedural scatter (scatter.vert): flat-shaded small rocks and rubble. The colour already has the ground's baked
// light, which has the sun in it: a face turned up like the ground keeps that colour, the sun and the up direction only
// shape the other faces, and the foot where it meets the ground is a little darker. On average a stone is about as
// bright as the ground it lies on (td-555503: before, faces and foot halved it).

layout(location = 0) in vec4 in_color;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec3 in_motion;
layout(location = 3) in float in_height;
layout(location = 4) in vec3 in_to_eye;
layout(location = 5) in vec3 in_view_position;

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

layout(location = 0) out vec4 out_color;
layout(location = 1) out float out_height;
layout(location = 2) out vec4 out_motion;
layout(location = 3) out vec4 out_reactive;

void main()
{
	vec3 n = normalize(in_normal);
	float light = 0.92 + 0.14 * n.z;		// sky from above
	if (sun.w > 0.5) {
		// Against the ground's own share of the sun (already in the colour): more on faces turned to it, less away.
		float facing = dot(n, sun.xyz);
		light = 0.92 + 0.14 * n.z + 0.40 * (max(facing, 0.0) - max(sun.z, 0.0) * n.z) - 0.04 * max(-facing, 0.0);
	}
	float foot = mix(0.80, 1.0, smoothstep(0.0, 0.04, in_height));
	vec3 color = in_color.rgb * light * foot;
	if (shadow.x > 0.5) {
		color *= Shadow_Clutter_Factor(in_view_position);		// a wall's shadow, as on the ground under it
	}
	out_color = vec4(mix(fog_color.rgb, clamp(color, 0.0, 1.0), in_color.a), 1.0);
	out_height = in_height;
	out_motion = vec4(in_motion, 1.0);
	out_reactive = vec4(0.0);
}
