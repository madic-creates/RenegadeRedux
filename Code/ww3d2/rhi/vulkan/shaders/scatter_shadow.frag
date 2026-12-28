#version 460

// Contact shadow of a scatter chip (scatter.vert with shape.z = 1, td-d21756): a soft dark spot on the ground under it, so
// it sits on the surface instead of hovering over strongly patterned rock. Blended as colour * (1 - alpha) (vk_grass.cpp
// kind 4); faded by fog like the chip. Strength: SCATTER_CONTACT_STRENGTH (vk_scatter_place.h).

layout(location = 0) in vec4 in_color;		// w = fog factor
layout(location = 6) in vec2 in_detail_uv;	// on the spot, -1..1

layout(location = 0) out vec4 out_color;

const float STRENGTH = 0.55;		// SCATTER_CONTACT_STRENGTH

void main()
{
	float r = length(in_detail_uv);
	float a = STRENGTH * (1.0 - smoothstep(0.25, 1.0, r));
	out_color = vec4(0.0, 0.0, 0.0, a * in_color.a);
}
