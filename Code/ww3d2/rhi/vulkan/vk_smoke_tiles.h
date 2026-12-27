#pragma once

// The volumetric smoke's composite (vk_smoke.cpp, rt_smoke.comp): the march reads the world image around a pixel (heat
// shimmer), so it cannot write it in place. It writes RtOutput and lists the 8 x 8 tiles it changes (a ray meets smoke
// or heat haze) in the RT_TILES_SMOKE tile list, leaving the other tiles unwritten; rt_copy_tiles.comp then copies only
// those tiles back, instead of copying the whole image every frame. Portable, no Vulkan: the tests use it.

#include <cstdint>
#include <cstdlib>

namespace vkrhi {

constexpr uint32_t SMOKE_LIST_TILES = 4;	// added to the march's mode (rt_smoke.comp params.y)

// in_place: the world image can be a storage output (Device::Rt_In_Place); tiles: the tile buffer exists.
// env: OPENW3D_SMOKE_TILE_COPY (0 = copy the whole image, as before).
inline bool Smoke_Tile_Copy(bool in_place, bool tiles, const char *env)
{
	return in_place && tiles && (env == nullptr || atoi(env) != 0);
}

// mode: 0 full resolution, 1 the quarter-size march of the half resolution path (its own image: never lists), 2 the
// full resolution pass of the half resolution path.
inline float Smoke_March_Mode(uint32_t mode, bool list)
{
	return float(mode + (list && mode != 1 ? SMOKE_LIST_TILES : 0));
}

// rt_tiles.glsl RtTiles: a VkDispatchIndirectCommand plus room per list, then the view-projection.
constexpr uint32_t Rt_Tiles_Header_Bytes(uint32_t lists)
{
	return lists * 16 + 64;
}

} // namespace vkrhi
