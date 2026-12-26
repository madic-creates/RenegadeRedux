#version 450

// Sun shadow map casters (vk_shadowmap.cpp): position only, world x light view-projection of one cascade.

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec2 in_uv;		// alpha-tested casters only (shadow.frag); else read from the default stream

layout(push_constant) uniform ShadowCaster
{
	mat4 world_light;	// object space -> light clip, D3D layout (read as M * v)
	vec4 alpha;			// x: alpha reference 0..1 (alpha-tested casters)
};

layout(location = 0) out vec2 out_uv;

void main()
{
	out_uv = in_uv;
	gl_Position = world_light * vec4(in_position, 1.0);
}
