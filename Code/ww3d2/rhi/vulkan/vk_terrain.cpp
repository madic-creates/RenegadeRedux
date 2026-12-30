/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** Terrain mapping (RhiEnhancement::TERRAIN_MAPPING, OPENW3D_TERRAIN_MAPPING; vk_terrain.h, terrain.glsl): the prelit ground
** of the levels (sand, dirt, grass, snow, gravel; Texture::Terrain by file name) is drawn with the rock shader (ffp.frag
** compiled with ROCK) in its terrain mode (fall[0].x -3). On steep slopes it lays the picture on from the sides at the
** size it has on the flat ground of the same draw (TerrainScaleSum, measured once per draw), and blended layers get an
** edge that follows the pictures. The rock shader's draws (rock, soil lying on rock) stay the rock shader's.
**   - Terrain_Draw: is the current draw such ground; its parameters;
**   - Terrain_Normals: smooth normals of all terrain triangles at a place (the levels' meshes come without any), so the
**     sides take over without steps from triangle to triangle or mesh to mesh.
** Only the picture changes: rays, shadows, collision and the baked light see the level as it is.
*/

#include "vk_device.h"
#include "vk_terrain.h"
#include "ffp_rock_frag.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace vkrhi {

bool Fvf_Texcoord_Offset(DWORD fvf, DWORD set, uint32_t &offset);	// vk_raytrace.cpp

struct TerrainState
{
	VkShaderModule Shader = VK_NULL_HANDLE;
	// Smooth normals, as vk_rocks.cpp makes them for rock: the sum of the terrain triangles' normals at a place (cm).
	struct Cell { float Sum[3]; };
	std::unordered_map<uint64_t, uint32_t> CellOf;
	std::vector<Cell> Cells;
	uint32_t Version = 0;
	struct Mesh { uint64_t Data = 0; uint32_t Version = 0; std::vector<uint32_t> Cell; std::vector<float> Normals; };
	std::unordered_map<uint64_t, Mesh> Meshes;		// by SurfaceShape
	std::unordered_set<uint64_t> Added;				// index ranges already in the normals
	std::unordered_map<uint64_t, float> Scales;		// index range: texture units per metre on its flat ground (0: none seen)
	std::unordered_map<std::string, float> PictureScales;	// the last size found for a picture (draws without flat ground)
};

void Device::Create_Terrain_Resources(void)
{
	Terrain = new TerrainState;
	VkShaderModuleCreateInfo info = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
	info.codeSize = sizeof(ffp_rock_frag_spv);
	info.pCode = ffp_rock_frag_spv;
	if (vkCreateShaderModule(Dev, &info, nullptr, &Terrain->Shader) != VK_SUCCESS) {
		Terrain->Shader = VK_NULL_HANDLE;
		Log("Terrain mapping: shader module failed; off%c", 10);
	}
	// (Read_Option_Flags ran before the module existed at device creation; it reads the flag again on every apply)
	TerrainOn = Enhancement_Wanted(RhiEnhancement::TERRAIN_MAPPING) && Terrain->Shader != VK_NULL_HANDLE;
	Log("Terrain mapping: %s%c", TerrainOn ? "on" : "off", 10);
}

void Device::Destroy_Terrain_Resources(void)
{
	if (Terrain == nullptr) {
		return;
	}
	if (Terrain->Shader != VK_NULL_HANDLE) {
		vkDestroyShaderModule(Dev, Terrain->Shader, nullptr);
	}
	delete Terrain;
	Terrain = nullptr;
	TerrainOn = false;
}

VkShaderModule Device::Terrain_Shader(void) const
{
	return Terrain != nullptr ? Terrain->Shader : VK_NULL_HANDLE;
}

static uint32_t Read_Index(const uint8_t *indices, unsigned index_size, UINT i)
{
	if (index_size == 4) {
		uint32_t index;
		memcpy(&index, indices + size_t(i) * 4, 4);
		return index;
	}
	uint16_t index;
	memcpy(&index, indices + size_t(i) * 2, 2);
	return index;
}

static uint64_t Terrain_Range(uint64_t shape, size_t index_begin, UINT index_count, uint64_t indices_id)
{
	return (shape ^ (uint64_t(index_begin) * 0x9E3779B97F4A7C15ull)) + index_count + (indices_id << 40);
}

// The picture's size (texture units per metre) on the current draw's flat ground, or along its less stretched direction
// without flat ground (vk_terrain.h TerrainScaleSum), measured once per index range; 0 unknown, -1 the draw's coordinates
// cannot be read. Also for rock draws (rock.glsl lays the picture on from the sides with it).
float Device::Terrain_Scale(size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size, UINT index_count, bool layer)
{
	// The picture's stage: 0, or 1 on a lightmapped draw (Surface_Picture_Stage), with its own UV set.
	const int stage = Surface_Picture_Stage();
	if (Terrain == nullptr || stage < 0 || StageStates[stage][D3DTSS_TEXTURETRANSFORMFLAGS] != D3DTTFF_DISABLE) {
		return -1.0f;
	}
	const Texture *texture = static_cast<Texture *>(Textures[stage]);
	uint32_t uv_offset = 0;
	if (!Fvf_Texcoord_Offset(FVF, StageStates[stage][D3DTSS_TEXCOORDINDEX] & 0xFFFF, uv_offset) || uv_offset + 8 > StreamStride) {
		return -1.0f;
	}
	TerrainState &terrain = *Terrain;
	if (terrain.Scales.size() > 100000) {
		terrain.Scales.clear();
	}
	// The picture's size on this draw's flat ground, once per index range.
	const uint64_t range = Terrain_Range(SurfaceShape, index_begin, index_count, Indices->Storage.Id);
	auto found = terrain.Scales.find(range);
	if (found == terrain.Scales.end()) {
		const D3DMATRIX &world = Transforms[D3DTS_WORLD];
		const uint8_t *indices = Indices->Storage.Data.data() + index_begin, *vertices = Stream->Storage.Data.data() + vertex_begin;
		TerrainScaleSum sum;
		for (UINT i = 0; i + 2 < index_count; i += 3) {
			TerrainTriangle t;
			bool good = true;
			for (int c = 0; c < 3 && good; ++c) {
				const uint32_t corner = Read_Index(indices, index_size, i + c) - min_index;
				good = corner < num_vertices;
				if (good) {
					float p[3];
					memcpy(p, vertices + size_t(corner) * StreamStride, sizeof(p));
					memcpy(t.Uv[c], vertices + size_t(corner) * StreamStride + uv_offset, sizeof(t.Uv[c]));
					for (int k = 0; k < 3; ++k) {
						t.P[c][k] = p[0] * world.m[0][k] + p[1] * world.m[1][k] + p[2] * world.m[2][k] + world.m[3][k];
					}
				}
			}
			if (good) {
				sum.Add(t);
			}
		}
		float scale = sum.Scale();
		if (scale > 0.0f) {
			if (terrain.PictureScales.emplace(texture->Name, scale).second && terrain.PictureScales.size() <= 64) {
				Log("Terrain mapping: %s, %.1f m per picture%s%c", texture->Name.c_str(), 1.0f / scale, layer ? " (layer)" : "", 10);
			}
			terrain.PictureScales[texture->Name] = scale;
		} else {
			const auto picture = terrain.PictureScales.find(texture->Name);
			scale = picture != terrain.PictureScales.end() ? picture->second : 0.0f;
		}
		found = terrain.Scales.emplace(range, scale).first;
	}
	return found->second;
}

// Called before rendering begins for the draw, after Rock_Draw said no; SurfaceShape and SurfaceLayerDraw are set.
bool Device::Terrain_Draw(D3DPRIMITIVETYPE type, size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size,
	UINT index_count, RockDrawData &data)
{
	data = RockDrawData();
	if (!TerrainOn || Terrain == nullptr || Terrain->Shader == VK_NULL_HANDLE || !World_Redirect() || !HaveWorldCamera || SurfaceShape == 0 ||
		type != D3DPT_TRIANGLELIST || DrawLighting != RhiDrawLighting::BAKED ||
		TraceMode == RhiTraceMode::SHADOW_ONLY || RenderStates[D3DRS_ALPHATESTENABLE] != 0 || (FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZ ||
		RenderStates[D3DRS_FILLMODE] != D3DFILL_SOLID || memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0) {
		return false;
	}
	// The picture: stage 0's, or stage 1's on a lightmapped draw (terrain.glsl reads it there, fall[2].w).
	const int stage = Surface_Picture_Stage();
	if (stage < 0 || StageStates[stage][D3DTSS_TEXTURETRANSFORMFLAGS] != D3DTTFF_DISABLE) {
		return false;
	}
	// Ground, and rock pictures the rock shader does not take (Bump maps off, or a rock layer over other ground).
	const Texture *texture = static_cast<Texture *>(Textures[stage]);
	if (!texture->Terrain && !texture->Rock.Rock) {
		return false;
	}
	const bool blended = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
	if (!blended && RenderStates[D3DRS_ZWRITEENABLE] == 0) {
		return false;
	}
	const bool layer = blended && SurfaceLayerDraw && RenderStates[D3DRS_SRCBLEND] == D3DBLEND_SRCALPHA && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA;
	if (blended && !layer) {
		return false;
	}
	const float scale = Terrain_Scale(vertex_begin, num_vertices, min_index, index_begin, index_size, index_count, layer);
	if (scale < 0.0f) {
		return false;
	}
	data.Params[0][0] = -3.0f;
	data.Params[0][1] = 1.0f;		// strength
	data.Params[0][2] = scale;
	data.Params[0][3] = layer ? 1.0f : 0.0f;
	static const bool debug = getenv("OPENW3D_TERRAIN_DEBUG") != nullptr && atoi(getenv("OPENW3D_TERRAIN_DEBUG")) != 0;
	data.Params[1][0] = debug ? 1.0f : 0.0f;
	data.PictureStage = stage;
	return true;
}

// Smooth normals (object space xyz, w 0) of the draw's vertices, from all terrain triangles drawn at their places so far.
const float *Device::Terrain_Normals(size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size, UINT index_count)
{
	TerrainState &terrain = *Terrain;
	if (terrain.Cells.size() > 400000) {
		terrain.CellOf.clear();
		terrain.Cells.clear();
		terrain.Meshes.clear();
		terrain.Added.clear();
	}
	const D3DMATRIX &world = Transforms[D3DTS_WORLD];
	TerrainState::Mesh &mesh = terrain.Meshes[SurfaceShape];
	const uint64_t data = Stream->Storage.Version + 1;
	if (mesh.Data != data || mesh.Cell.size() != num_vertices) {
		mesh.Data = data;
		mesh.Version = ~0u;
		mesh.Cell.resize(num_vertices);
		mesh.Normals.assign(size_t(num_vertices) * 4, 0.0f);
		for (UINT v = 0; v < num_vertices; ++v) {
			float p[3];
			memcpy(p, Stream->Storage.Data.data() + vertex_begin + size_t(v) * StreamStride, sizeof(p));
			uint64_t place = 0;
			for (int k = 0; k < 3; ++k) {
				const float at = p[0] * world.m[0][k] + p[1] * world.m[1][k] + p[2] * world.m[2][k] + world.m[3][k];
				place = (place << 21) | (uint64_t(int64_t(std::floor(at * 100.0f + 0.5f)) + (1 << 20)) & 0x1FFFFF);
			}
			const auto cell = terrain.CellOf.emplace(place, uint32_t(terrain.Cells.size()));
			if (cell.second) {
				terrain.Cells.push_back({ { 0.0f, 0.0f, 0.0f } });
			}
			mesh.Cell[v] = cell.first->second;
		}
	}
	const uint64_t range = Terrain_Range(SurfaceShape, index_begin, index_count, Indices->Storage.Id);
	if (terrain.Added.insert(range).second) {
		++terrain.Version;
		const uint8_t *indices = Indices->Storage.Data.data() + index_begin, *vertices = Stream->Storage.Data.data() + vertex_begin;
		for (UINT i = 0; i + 2 < index_count; i += 3) {
			uint32_t corner[3];
			float p[3][3];
			bool good = true;
			for (int c = 0; c < 3 && good; ++c) {
				corner[c] = Read_Index(indices, index_size, i + c) - min_index;
				good = corner[c] < num_vertices;
				if (good) {
					memcpy(p[c], vertices + size_t(corner[c]) * StreamStride, sizeof(p[c]));
				}
			}
			if (!good) {
				continue;
			}
			const float a[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] }, b[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
			const float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
			const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			if (!(length > 1e-8f)) {
				continue;
			}
			const float weight = std::sqrt(length) / length;		// by the triangle's size, not its area (vk_rocks.cpp)
			float w[3];
			for (int k = 0; k < 3; ++k) {
				w[k] = (n[0] * world.m[0][k] + n[1] * world.m[1][k] + n[2] * world.m[2][k]) * weight;
			}
			for (int c = 0; c < 3; ++c) {
				TerrainState::Cell &cell = terrain.Cells[mesh.Cell[corner[c]]];
				for (int k = 0; k < 3; ++k) {
					cell.Sum[k] += w[k];
				}
			}
		}
	}
	if (mesh.Version != terrain.Version) {
		mesh.Version = terrain.Version;
		for (UINT v = 0; v < num_vertices; ++v) {
			const float *sum = terrain.Cells[mesh.Cell[v]].Sum;
			const float length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
			const float n[3] = { length > 1e-12f ? sum[0] / length : 0.0f, length > 1e-12f ? sum[1] / length : 0.0f, length > 1e-12f ? sum[2] / length : 0.0f };
			for (int k = 0; k < 3; ++k) {		// world back to object space (the transpose of the world's rotation)
				mesh.Normals[size_t(v) * 4 + k] = n[0] * world.m[k][0] + n[1] * world.m[k][1] + n[2] * world.m[k][2];
			}
			mesh.Normals[size_t(v) * 4 + 3] = 0.0f;
		}
	}
	return mesh.Normals.data();
}

} // namespace vkrhi
