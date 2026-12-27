#version 460

// Procedural scatter (scatter.vert): flat-shaded small rocks and rubble. The colour already has the ground's baked
// light; the sun and the up direction only shape the faces, and the foot where it meets the ground is darker.

layout(location = 0) in vec4 in_color;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec3 in_motion;
layout(location = 3) in float in_height;
layout(location = 4) in vec3 in_to_eye;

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
};

layout(location = 0) out vec4 out_color;
layout(location = 1) out float out_height;
layout(location = 2) out vec4 out_motion;
layout(location = 3) out vec4 out_reactive;

void main()
{
	vec3 n = normalize(in_normal);
	float light = 0.70 + 0.30 * n.z;		// sky from above
	if (sun.w > 0.5) {
		float facing = dot(n, sun.xyz);
		light = 0.58 + 0.22 * n.z + 0.48 * max(facing, 0.0) - 0.10 * max(-facing, 0.0);
	}
	float foot = mix(0.55, 1.0, smoothstep(0.0, 0.06, in_height));
	vec3 color = in_color.rgb * light * foot;
	out_color = vec4(mix(fog_color.rgb, clamp(color, 0.0, 1.0), in_color.a), 1.0);
	out_height = in_height;
	out_motion = vec4(in_motion, 1.0);
	out_reactive = vec4(0.0);
}
