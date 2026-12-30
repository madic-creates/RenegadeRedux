#pragma once

// Which rock draws the rock shader takes (vk_rocks.cpp Rock_Draw, rock.glsl; td-2e4965). The rock shader is made for
// cliff pictures stretched over 15 to 60 metres: it blurs the picture where it is stretched, lays the same picture again
// at 5.3 m by the place in the world and a relief with parallax over it. A rock picture painted by alpha over ground of
// another kind (sand under rock on the M01 intro canyon rim) is a ground texture, already tiled at its own size: there the
// second, smaller copy of its veins and the blur made a marble-like, organic surface whose pattern slid with the view
// (user report M01, 2026-12-28). Such a layer keeps the ground's own bump map (ffp.frag Bump_Factor), like its base. A
// layer over rock alone stays with the rock shader, or it would not fit the rock under it. Portable, no Vulkan: the tests
// use it.

namespace vkrhi {

// blended: the draw is a layer blended by alpha over the surface; other_base: that surface has an opaque base that is not
// rock (Rock_Draw's other_base).
constexpr bool Rock_Layer_Shaded(bool blended, bool other_base)
{
	return !blended || !other_base;
}

// Which stage holds the surface's picture for the rock and terrain shaders (vk_rocks.cpp Rock_Draw, vk_terrain.cpp
// Terrain_Draw, rock.glsl, terrain.glsl; td-c73cb8): stage 0 on unlit prelit draws (the vertex bake), stage 1 on lightmapped
// ones (PrelitMode 2, the menu's default: stage 0 is the lightmap, the draw lit by its material; Rt_Bake_Source says
// LIGHTMAP), whose lightmap multiply stays as it is. -1: neither, the shaders leave it alone. A blended lightmapped layer
// stays out: its alpha comes from the material, not from the vertices the layer edges read.
// lighting: D3DRS_LIGHTING; lightmap_bake: Rt_Bake_Source is LIGHTMAP; blended: alpha blending on.
constexpr int Rock_Picture_Stage(bool lighting, bool lightmap_bake, bool blended)
{
	return lightmap_bake ? (blended ? -1 : 1) : (lighting ? -1 : 0);
}

} // namespace vkrhi
