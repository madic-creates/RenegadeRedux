#version 450
#extension GL_GOOGLE_include_directive : require

// Rock displacement (RhiEnhancement::ROCK_DISPLACEMENT, vk_displace.h): displaced rock. The flat triangle is interpolated linearly and each new
// vertex moves outward along the rock's smooth normal by the relief height at its place in the world (the relief map
// rock.glsl's parallax reads, same tiles, shifts and mixing; here without the per-draw bedding, so every rock mesh and the
// soil blended over it move alike). Everything depends on the world place and the smooth normal, both shared at edges
// (vk_rocks.cpp welds the normals by place over all rock meshes), so no cracks open. Only outward: where rock meets meshes
// that are not displaced it pushes into them; at open edges (one rock triangle, w = 0 from vk_rocks.cpp) it does not move at
// all, so rock stays on the water, ground or mesh it meets; nowhere further than the rock's roundness there allows
// (Displace_Place_Reach), nor by more than a share of its distance from the camera (Displace_View_Reach). Fades out with
// distance as Displace_Fade and on walkable rock and ceilings as Displace_Slope_Share.

#include "ffp_common.glsl"

// The height (RockDisplacementHeight, metres) comes per draw in fall[2].x (vk_draw.cpp), so changing it makes no pipeline;
// fall[2].y: the share of the distance a place may move at most (vk_displace.h DISPLACE_NEAR_SHARE).
layout(constant_id = 0) const float FAR_METRES = 40.0;
layout(constant_id = 1) const float PIXELS_PER_SEGMENT = 6.0;

layout(set = 0, binding = 3) uniform sampler2D normal_map;		// the rock relief (vk_rockmap.cpp)

// cw: the generated triangles keep the input winding (D3D front faces, flipped viewport).
layout(triangles, fractional_odd_spacing, cw) in;

layout(location = 0) in vec4 in_diffuse[];
layout(location = 1) in vec4 in_specular[];
layout(location = 2) in vec4 in_tex0[];
layout(location = 3) in vec4 in_tex1[];
layout(location = 4) in vec3 in_view_position[];
layout(location = 5) in vec3 in_motion[];
layout(location = 6) in vec3 in_view_normal[];
layout(location = 7) in vec4 in_rock_normal[];

layout(location = 0) out vec4 out_diffuse;
layout(location = 1) out vec4 out_specular;
layout(location = 2) out vec4 out_tex0;
layout(location = 3) out vec4 out_tex1;
layout(location = 4) out vec3 out_view_position;
layout(location = 5) out vec3 out_motion;
layout(location = 6) out vec3 out_view_normal;
layout(location = 7) out vec4 out_rock_normal;

#define ROCK_RELIEF_MAP normal_map
#include "rock_relief.glsl"

void main()
{
	vec3 w = gl_TessCoord;
	#define LERP(a) (a[0] * w.x + a[1] * w.y + a[2] * w.z)
	out_diffuse = LERP(in_diffuse);
	out_specular = LERP(in_specular);
	out_tex0 = LERP(in_tex0);
	out_tex1 = LERP(in_tex1);
	out_motion = LERP(in_motion);
	out_view_normal = LERP(in_view_normal);
	vec4 rock_normal = LERP(in_rock_normal);
	// w came as how far a place may move out (metres, vk_rocks.cpp): 0 on an open edge (vk_displace.h DisplaceEdges), where
	// rock meets what is not displaced, so the edge stays on it and no gap opens; elsewhere a share of how round the rock is
	// there (Displace_Place_Reach), so small hard-edged boulders and concave corners neither stretch into flaps nor fold, and
	// a share of the distance to the nearest open edge (Displace_Open_Reach), so a thin strip pinned there does not shear;
	// 0 on ceilings and floors (Displace_Place_Move), so the row next to them does not swing out by their reach.
	vec3 position = LERP(in_view_position);
	float distance = length(position);
	// Close to the camera a share of the distance at most (vk_displace.h Displace_View_Reach, the share in fall[2].y), so
	// a low wall right under the camera does not rise over what stands behind it.
	float reach = min(min(rock_normal.w, fall[2].x), distance * fall[2].y);
	rock_normal.w = 0.0;		// (rock.glsl: how far this place moved out, so the rock is mapped where it was)

	// (vk_displace.h Displace_Fade)
	float fade = 1.0 - smoothstep(FAR_METRES * 0.55, FAR_METRES * 0.9, distance);
	if (fade > 0.0 && dot(rock_normal.xyz, rock_normal.xyz) > 1e-6) {
		vec3 n_view = normalize(rock_normal.xyz);
		vec3 world = (inverse_view * vec4(position, 1.0)).xyz;
		vec3 n = normalize((inverse_view * vec4(n_view, 0.0)).xyz);
		// The relief's mip by the size of a segment here: no finer than the mesh can show, the same at both sides of an edge.
		float segment = distance * PIXELS_PER_SEGMENT / max(proj[1][1] * 0.5 * float(stage_misc[1].w), 1.0);
		float lod = Rock_Relief_Lod(segment);
		float height = Rock_Relief_Height(world, n, lod);
		// Walkable rock and the ceilings over it stay where their collision is (vk_displace.h Displace_Slope_Share).
		float slope = 1.0 - smoothstep(0.55, 0.8, abs(n.z));
		rock_normal.w = height * reach * fade * slope;
		position += n_view * rock_normal.w;
	}
	out_rock_normal = rock_normal;
	out_view_position = position;

	vec4 clip = proj * vec4(position, 1.0);
	clip.xy += misc.zw * clip.w;
	gl_Position = clip;
}
