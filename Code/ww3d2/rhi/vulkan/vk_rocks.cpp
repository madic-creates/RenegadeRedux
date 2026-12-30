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
** Natural rock (part of "Bump maps"; OPENW3D_ROCKS=0 turns it off, OPENW3D_ROCK_DEPTH scales the relief): the cliffs,
** mountains and cave walls of the prelit levels are drawn with ffp.frag compiled with ROCK (rock.glsl). Their pictures are
** stretched over 15 to 60 metres; the shader keeps their colour and large shapes and adds, by the place in the world, the
** same picture at a natural size and a relief with parallax (vk_rockmap.cpp computes it in the background at startup).
**   - Rock_Kind: which pictures are rock (by file name), how bedded it is and whether snow lies on it;
**   - Rock_Draw: is the current draw such a surface, or soil blended over one (its edge then follows the relief);
**     a rock picture blended over ground of another kind is not (vk_rock_layer.h: it keeps the ground's bump map);
**   - with ray tracing the relief's normal goes out in the motion target (rgb, a = 2 + lit by the sun) and
**     rt_relight.comp and rt_dynlight.comp light it; without, the shader lights it itself.
** The geometry stays as it is: rays, shadows, reflections and collision see the flat triangles and the level's picture.
*/

#include "vk_device.h"
#include "vk_rock_layer.h"
#include "vk_rockmap.h"
#include "ffp_rock_frag.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>

namespace vkrhi {

// The share of the distance to an open edge a place may move out (vk_displace.h Displace_Open_Reach), the same for the rock
// (Rock_Normals) and the chips lifted with it (Rock_Place). OPENW3D_ROCK_DISPLACEMENT_OPEN for experiments: 100 = no limit.
static float Rock_Open_Share(void)
{
	static const float share = getenv("OPENW3D_ROCK_DISPLACEMENT_OPEN") ? std::max(float(atof(getenv("OPENW3D_ROCK_DISPLACEMENT_OPEN"))), 0.0f) :
		DISPLACE_OPEN_SHARE;
	return share;
}

const unsigned ROCK_MAP_SIZE = 2048;		// rock.glsl ROCK_TEXELS

struct RockState
{
	std::future<std::vector<std::vector<uint16_t>>> Making;
	GpuImage Map;
	VkShaderModule Shader = VK_NULL_HANDLE;
	float Depth = 1.0f;
	bool Failed = false;
	// Surfaces of several layers (Device::SurfaceShape): what the opaque one and the ones over it are.
	enum { BASE_ROCK = 1, BASE_OTHER = 2, SOIL_OVER = 4 };
	struct Layers { uint8_t Seen = 0; uint32_t Frame = 0; };
	std::unordered_map<uint64_t, Layers> Shapes;
	// The levels' meshes come without normals. Smooth ones, the sum of all rock triangles at a place whatever mesh they
	// belong to, only decide from which sides the relief is laid on: it then runs on over edges and from mesh to mesh.
	// Solid, Weight and Edges (rock displacement, vk_displace.h Displace_Place_Reach): of opaque rock only (Displace_Feeds),
	// the sum of its weighted normals, the summed weights of those unit normals and the summed world lengths of the faces'
	// edges at the place, over Corners of them.
	struct Cell { float Sum[3]; float Solid[3]; float Weight; float Edges; uint32_t Corners; };
	std::unordered_map<uint64_t, uint32_t> CellOf;		// place (cm)
	std::vector<Cell> Cells;
	uint32_t Version = 0;		// counts added triangle lists
	struct Mesh { uint64_t Data = 0; uint32_t Version = 0; std::vector<uint32_t> Cell; std::vector<float> Normals; };
	std::unordered_map<uint64_t, Mesh> Meshes;		// by buffer and vertex range
	std::unordered_set<uint64_t> Added;				// index ranges already in the normals
	std::unordered_set<uint64_t> AddedSolid;		// index ranges already in Solid, Weight, Edges and the open edges
	DisplaceEdges Edges;							// rock displacement: which places lie on an open edge of opaque rock (vk_displace.h)
};

bool Rock_Kind(const std::string &name, RockKind &kind)
{
	auto has = [&name](std::initializer_list<const char *> words) {
		return std::any_of(words.begin(), words.end(), [&name](const char *word) { return name.find(word) != std::string::npos; });
	};
	kind = RockKind();
	// Backdrops, masonry, gravel and ground that only sound like rock.
	if (has({ "bck", "djam", "cht_", "0201mountn", "cemnt", "cmnt", "cement", "rckwin", "l03_rock02", "church", "lavarck", "rocket", "rokt", "crocket", "tibgrnd", "floor" })) {
		return false;
	}
	if (!has({ "mtn", "_mnt", "snwmnt", "cliff", "rock", "rck", "cave" })) {
		return false;
	}
	kind.Rock = true;
	kind.Bedded = has({ "l10_cliff", "lv8_rock" }) ? 0.75f : has({ "botcliff" }) ? 0.65f : has({ "l05_rckwall", "l03_rock01", "bshrck", "l11_rock" }) ? 0.45f :
		has({ "cc_mnt1", "cave" }) ? 0.30f : 0.15f;
	kind.Depth = has({ "cave" }) ? 0.26f : has({ "mossrock", "lvrock", "bshrck", "grn_rck" }) ? 0.24f : 0.30f;
	kind.Snow = has({ "snw", "l02_mnt02" }) ? 1.0f : 0.0f;
	return true;
}

void Device::Create_Rock_Resources(void)
{
	const char *on = getenv("OPENW3D_ROCKS");
	if (GroundDetail <= 0.0f || (on != nullptr && atoi(on) == 0)) {
		return;
	}
	VkFormatProperties format = {};
	vkGetPhysicalDeviceFormatProperties(Ctx->Physical, VK_FORMAT_R16G16_UNORM, &format);
	if ((format.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) == 0) {
		Log("Rock: no filtered 16 bit textures; off%c", 10);
		return;
	}
	Rocks = new RockState;
	const char *depth = getenv("OPENW3D_ROCK_DEPTH");
	Rocks->Depth = depth != nullptr ? std::min(std::max(float(atof(depth)), 0.0f), 3.0f) : 1.0f;
	VkShaderModuleCreateInfo info = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
	info.codeSize = sizeof(ffp_rock_frag_spv);
	info.pCode = ffp_rock_frag_spv;
	if (vkCreateShaderModule(Dev, &info, nullptr, &Rocks->Shader) != VK_SUCCESS) {
		Rocks->Shader = VK_NULL_HANDLE;
		Rocks->Failed = true;
		return;
	}
	Rocks->Making = std::async(std::launch::async, []() {
		std::vector<std::vector<uint16_t>> levels;
		Make_Rock_Relief(ROCK_MAP_SIZE, levels);
		return levels;
	});
	Log("Rock: relief of cliffs and caves on (depth %.2f)%c", Rocks->Depth, 10);
}

void Device::Destroy_Rock_Resources(void)
{
	if (Rocks == nullptr) {
		return;
	}
	if (Rocks->Making.valid()) {
		Rocks->Making.wait();
	}
	GpuImage &map = Rocks->Map;
	if (map.Image != VK_NULL_HANDLE) {
		if (map.View) vkDestroyImageView(Dev, map.View, nullptr);
		if (map.AttachmentView && map.AttachmentView != map.View) vkDestroyImageView(Dev, map.AttachmentView, nullptr);
		Destroy_Vma_Image(map.Image, map.Allocation);
	}
	if (Rocks->Shader != VK_NULL_HANDLE) {
		vkDestroyShaderModule(Dev, Rocks->Shader, nullptr);
	}
	delete Rocks;
	Rocks = nullptr;
}

// Smooth normals (object space xyz) of the draw's vertices; w how far displacement may move the place (metres, 0 on an
// open edge).
const float *Device::Rock_Normals(size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size, UINT index_count)
{
	RockState &rocks = *Rocks;
	if (rocks.Cells.size() > 300000) {
		rocks.CellOf.clear();
		rocks.Cells.clear();
		rocks.Meshes.clear();
		rocks.Added.clear();
		rocks.AddedSolid.clear();
		rocks.Edges.Clear();
	}
	const D3DMATRIX &world = Transforms[D3DTS_WORLD];
	uint64_t key = SurfaceShape;
	RockState::Mesh &mesh = rocks.Meshes[key];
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
			const auto cell = rocks.CellOf.emplace(place, uint32_t(rocks.Cells.size()));
			if (cell.second) {
				rocks.Cells.push_back({ { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, 0.0f, 0.0f, 0u });
			}
			mesh.Cell[v] = cell.first->second;
		}
	}
	const uint64_t range = (key ^ (uint64_t(index_begin) * 0x9E3779B97F4A7C15ull)) + index_count + (Indices->Storage.Id << 40);
	// Rock blended over a base feeds only the normals: its base may not be rock and does not move (Displace_Feeds).
	const int picture_stage = std::max(Surface_Picture_Stage(), 0);		// (Rock_Draw found one)
	const DisplaceFeeds feeds = Displace_Feeds(static_cast<Texture *>(Textures[picture_stage])->Rock.Rock, RenderStates[D3DRS_ALPHABLENDENABLE] != 0);
	const bool add_normals = feeds.Normals && rocks.Added.insert(range).second;
	const bool add_solid = feeds.Reach && rocks.AddedSolid.insert(range).second;
	if (add_normals || add_solid) {
		++rocks.Version;
		const uint8_t *indices = Indices->Storage.Data.data() + index_begin, *vertices = Stream->Storage.Data.data() + vertex_begin;
		for (UINT i = 0; i + 2 < index_count; i += 3) {
			uint32_t corner[3] = {};
			float p[3][3];
			bool good = true;
			for (int c = 0; c < 3; ++c) {
				if (index_size == 4) {
					memcpy(&corner[c], indices + size_t(i + c) * 4, 4);
				} else {
					uint16_t index;
					memcpy(&index, indices + size_t(i + c) * 2, 2);
					corner[c] = index;
				}
				corner[c] -= min_index;
				good = good && corner[c] < num_vertices;
				if (good) {
					memcpy(p[c], vertices + size_t(corner[c]) * StreamStride, sizeof(p[c]));
				}
			}
			if (!good) {
				continue;
			}
			if (add_solid) {
				// With the edges' world lengths: how far a place lies from an open edge (vk_displace.h Displace_Open_Reach).
				float side[3];
				for (int c = 0; c < 3; ++c) {
					const float *p0 = p[c], *p1 = p[(c + 1) % 3];
					const float d[3] = { p1[0] - p0[0], p1[1] - p0[1], p1[2] - p0[2] };
					float sum = 0.0f;
					for (int k = 0; k < 3; ++k) {
						const float at = d[0] * world.m[0][k] + d[1] * world.m[1][k] + d[2] * world.m[2][k];
						sum += at * at;
					}
					side[c] = std::sqrt(sum);
				}
				rocks.Edges.Add_Triangle(mesh.Cell[corner[0]], mesh.Cell[corner[1]], mesh.Cell[corner[2]], side[0], side[1], side[2]);
			}
			const float a[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] }, b[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
			const float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
			const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
			if (!(length > 1e-8f)) {
				continue;
			}
			const float weight = std::sqrt(length) / length;		// by the triangle's size, not its area: no single large one decides
			float w[3], at[3][3];
			for (int k = 0; k < 3; ++k) {
				w[k] = (n[0] * world.m[0][k] + n[1] * world.m[1][k] + n[2] * world.m[2][k]) * weight;
				for (int c = 0; c < 3; ++c) {
					at[c][k] = p[c][0] * world.m[0][k] + p[c][1] * world.m[1][k] + p[c][2] * world.m[2][k];
				}
			}
			const float w_length = std::sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
			float edge[3];		// edge[c]: from corner c to the next one
			for (int c = 0; c < 3; ++c) {
				const float *a0 = at[c], *a1 = at[(c + 1) % 3];
				edge[c] = std::sqrt((a1[0] - a0[0]) * (a1[0] - a0[0]) + (a1[1] - a0[1]) * (a1[1] - a0[1]) + (a1[2] - a0[2]) * (a1[2] - a0[2]));
			}
			for (int c = 0; c < 3; ++c) {
				RockState::Cell &cell = rocks.Cells[mesh.Cell[corner[c]]];
				for (int k = 0; k < 3 && add_normals; ++k) {
					cell.Sum[k] += w[k];
				}
				if (!add_solid) {
					continue;
				}
				for (int k = 0; k < 3; ++k) {
					cell.Solid[k] += w[k];
				}
				cell.Weight += w_length;
				cell.Edges += edge[c] + edge[(c + 2) % 3];		// the corner's two edges
				cell.Corners += 2;
			}
		}
	}
	if (mesh.Version != rocks.Version) {
		mesh.Version = rocks.Version;
		for (UINT v = 0; v < num_vertices; ++v) {
			// w: how far the place may move out (rock displacement, metres): not at all on an open edge of opaque rock,
			// where rock meets what is not displaced, nor where no opaque rock lies (a rock layer blended over sand);
			// elsewhere by how round the rock is there (vk_displace.h Displace_Place, Displace_Place_Reach) and by how far the
			// nearest open edge is (Displace_Open_Reach: no shear from the pinned edge to its neighbours); none on ceilings
			// and floors (Displace_Place_Move: the slope share, so the rows next to them do not swing out by their reach).
			const RockState::Cell &cell = rocks.Cells[mesh.Cell[v]];
			const DisplacePlace place = Displace_Place(cell.Sum, cell.Solid, cell.Weight, cell.Edges, cell.Corners,
				rocks.Edges.Open_Distance(mesh.Cell[v]), Rock_Open_Share());
			for (int k = 0; k < 3; ++k) {		// world back to object space (the transpose of the world's rotation)
				mesh.Normals[size_t(v) * 4 + k] = place.Normal[0] * world.m[k][0] + place.Normal[1] * world.m[k][1] + place.Normal[2] * world.m[k][2];
			}
			mesh.Normals[size_t(v) * 4 + 3] = place.Reach;
		}
	}
	return mesh.Normals.data();
}

// The smooth normal (world) and reach of the rock at a world place (ground clutter on displaced rock, td-3972f5): the
// welded cell Rock_Normals keys by the place in centimetres, or one a centimetre off (the scatter turns the corners by the
// world transform itself and may round the other way). False where no rock was drawn yet.
bool Device::Rock_Place(const float world[3], DisplacePlace &place) const
{
	place = DisplacePlace();
	if (Rocks == nullptr) {
		return false;
	}
	const RockState &rocks = *Rocks;
	int64_t at[3];
	for (int k = 0; k < 3; ++k) {
		at[k] = int64_t(std::floor(world[k] * 100.0f + 0.5f));
	}
	for (int i = 0; i < 27; ++i) {
		const int offset[3] = { i % 3 == 2 ? -1 : i % 3, (i / 3) % 3 == 2 ? -1 : (i / 3) % 3, i / 9 == 2 ? -1 : i / 9 };		// (0, 0, 0) first
		uint64_t key = 0;
		for (int k = 0; k < 3; ++k) {
			key = (key << 21) | (uint64_t(at[k] + offset[k] + (1 << 20)) & 0x1FFFFF);
		}
		const auto found = rocks.CellOf.find(key);
		if (found == rocks.CellOf.end()) {
			continue;
		}
		const RockState::Cell &cell = rocks.Cells[found->second];
		place = Displace_Place(cell.Sum, cell.Solid, cell.Weight, cell.Edges, cell.Corners, rocks.Edges.Open_Distance(found->second),
			Rock_Open_Share());
		return true;
	}
	return false;
}

VkImageView Device::Rock_Map_View(void) const
{
	return Rocks != nullptr && !Rocks->Failed && !Rocks->Making.valid() ? Rocks->Map.View : VK_NULL_HANDLE;
}

// VK_NULL_HANDLE while the rock relief is off (bump maps or ground detail off) and there is no terrain mapping's copy of
// the module (vk_terrain.cpp, the same code): a manifest entry recorded in a session with it on then is skipped by the
// prebuild instead of dereferencing Rocks.
VkShaderModule Device::Rock_Shader(void) const
{
	return Rocks != nullptr && Rocks->Shader != VK_NULL_HANDLE ? Rocks->Shader : Terrain_Shader();
}

// Uploads the relief, made by a thread since the start. Outside rendering.
GpuImage *Device::Rock_Map(void)
{
	RockState &rocks = *Rocks;
	if (rocks.Failed) {
		return nullptr;
	}
	if (rocks.Making.valid()) {
		const std::vector<std::vector<uint16_t>> levels = rocks.Making.get();
		rocks.Failed = !Create_Image(rocks.Map, VK_FORMAT_R16G16_UNORM, ROCK_MAP_SIZE, ROCK_MAP_SIZE, unsigned(levels.size()),
			VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
		for (unsigned level = 0; level < levels.size() && !rocks.Failed; ++level) {
			const unsigned size = ROCK_MAP_SIZE >> level;
			Upload_Level(rocks.Map, level, D3DFMT_A8R8G8B8, reinterpret_cast<const uint8_t *>(levels[level].data()), size * 4, size, size);	// (copied as it is: 4 bytes a texel)
		}
	}
	return rocks.Failed || rocks.Map.View == VK_NULL_HANDLE ? nullptr : &rocks.Map;
}

// Called before rendering begins for the draw; SurfaceShape and SurfaceLayerDraw are set.
// Is the current draw a lightmapped level surface (Rt_Bake_Source LIGHTMAP: PrelitMode 2, stage 0 the lightmap, lit by its
// material)? Such draws get a SurfaceShape when opaque and the rock and terrain shaders take their stage 1 picture.
// OPENW3D_ROCK_LIGHTMAPPED=0: they stay out, as before td-c73cb8 (before/after captures on one exe).
bool Device::Lightmapped_Surface(void)
{
	static const bool lightmapped_on = getenv("OPENW3D_ROCK_LIGHTMAPPED") == nullptr || atoi(getenv("OPENW3D_ROCK_LIGHTMAPPED")) != 0;
	return lightmapped_on && RenderStates[D3DRS_LIGHTING] != 0 && Rt_Bake_Source((FVF & D3DFVF_DIFFUSE) != 0).kind == RelitBake::LIGHTMAP;
}

// The stage whose picture the rock and terrain shaders take on the current draw (vk_rock_layer.h Rock_Picture_Stage): 0 on
// unlit prelit draws, 1 on lightmapped ones (PrelitMode 2: stage 0 the lightmap), -1 neither or no usable picture there.
int Device::Surface_Picture_Stage(void)
{
	const bool lightmap = Lightmapped_Surface();
	if (!lightmap && RenderStates[D3DRS_LIGHTING] != 0) {
		return -1;		// (Rock_Picture_Stage says so too; skips the texture checks)
	}
	const int stage = Rock_Picture_Stage(RenderStates[D3DRS_LIGHTING] != 0, lightmap, RenderStates[D3DRS_ALPHABLENDENABLE] != 0);
	if (stage < 0 || Textures[stage] == nullptr || Textures[stage]->GetType() != D3DRTYPE_TEXTURE ||
		(StageStates[stage][D3DTSS_TEXCOORDINDEX] >> 16) != 0 || StageStates[stage][D3DTSS_COLOROP] == D3DTOP_DISABLE) {
		return -1;
	}
	return stage;
}

bool Device::Rock_Draw(D3DPRIMITIVETYPE type, RockDrawData &data)
{
	data = RockDrawData();
	if (Rocks == nullptr || !World_Redirect() || !HaveWorldCamera || SurfaceShape == 0 || type != D3DPT_TRIANGLELIST ||
		DrawLighting != RhiDrawLighting::BAKED || TraceMode == RhiTraceMode::SHADOW_ONLY ||
		RenderStates[D3DRS_ALPHATESTENABLE] != 0 || (FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZ ||
		memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0) {
		return false;
	}
	// The picture: stage 0's, or stage 1's on a lightmapped draw (rock.glsl reads it there, fall[2].w; the lightmap's
	// multiply in stage 0 stays).
	const int stage = Surface_Picture_Stage();
	if (stage < 0) {
		return false;
	}
	const Texture *texture = static_cast<Texture *>(Textures[stage]);
	const RockKind &kind = texture->Rock;
	const bool blended = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
	if (!blended && RenderStates[D3DRS_ZWRITEENABLE] == 0) {
		return false;
	}
	if (Rocks->Shapes.size() > 20000) {
		Rocks->Shapes.clear();
	}
	RockState::Layers &layers = Rocks->Shapes[SurfaceShape];
	const bool by_alpha = blended && SurfaceLayerDraw && RenderStates[D3DRS_SRCBLEND] == D3DBLEND_SRCALPHA && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA;
	bool cover = false, other_base = false;
	if (!blended) {
		layers.Seen |= kind.Rock ? RockState::BASE_ROCK : RockState::BASE_OTHER;
	} else {
		if (!by_alpha) {
			return false;
		}
		const bool on_rock = (layers.Seen & RockState::BASE_ROCK) != 0;
		other_base = (layers.Seen & RockState::BASE_OTHER) != 0;
		if (!kind.Rock && on_rock) {
			layers.Seen |= RockState::SOIL_OVER;
			cover = !other_base && !texture->Cracked && !texture->Tiberium && !texture->Crystal && !texture->Water && !texture->Fall && !texture->Creek;
		}
	}
	// A rock picture painted over ground of another kind keeps the ground's bump map (vk_rock_layer.h).
	if ((!kind.Rock && !cover) || (kind.Rock && !Rock_Layer_Shaded(blended, other_base)) || Rock_Map() == nullptr) {
		return false;
	}
	const bool lit_later = RtTlasValid && Rt_Relight_On() && RtRelightBump > 0.0f && Object_Motion_Attached() && !other_base && (blended || Writes_Object_Motion());
	data.Params[0][0] = cover ? -2.0f : -1.0f;
	data.Params[0][1] = lit_later ? 1.0f : 0.0f;
	data.Params[0][2] = kind.Bedded;
	data.Params[0][3] = (cover ? 0.3f : kind.Depth) * Rocks->Depth;
	data.Params[1][0] = kind.Snow;
	data.Params[1][1] = !blended && (layers.Seen & RockState::SOIL_OVER) ? 1.0f : 0.0f;
	data.Params[1][2] = other_base ? 1.0f : 0.0f;
	data.PictureStage = stage;
	return true;
}

} // namespace vkrhi
