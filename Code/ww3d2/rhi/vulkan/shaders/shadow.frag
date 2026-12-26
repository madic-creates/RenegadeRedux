#version 450

// Alpha-tested sun shadow casters (fences, grates, foliage): the stage-0 texture's alpha decides (vk_shadowmap.cpp).
// Opaque casters use no fragment shader.

layout(set = 0, binding = 0) uniform sampler2D caster_texture;

layout(push_constant) uniform ShadowCaster
{
	mat4 world_light;
	vec4 alpha;
};

layout(location = 0) in vec2 in_uv;

void main()
{
	if (texture(caster_texture, in_uv).a < alpha.x) {
		discard;
	}
}
