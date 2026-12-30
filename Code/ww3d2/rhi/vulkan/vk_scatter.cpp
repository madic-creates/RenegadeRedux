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
** Ground clutter (RhiEnhancement::GROUND_CLUTTER, INI GroundClutter, --ground-clutter on|off, OPENW3D_GROUND_CLUTTER;
** on by default; effective only with grass on). Density setting GroundClutterDensity (1 low, 2 high; env
** OPENW3D_GROUND_CLUTTER_DENSITY), Scatter_Clutter_Density. Switching either on Apply re-plants (REBUILD_SCATTER,
** Device::Rebuild_Scatter): the scatter state is made again and filled from the next draws, no pipeline is rebuilt.
** OPENW3D_GROUND_CLUTTER_LOG logs walls, planting times and the GPU time of the draws.
**
** Small rocks and rubble made in scatter.vert from a seed, no map data. Rides on the grass system: the static level
** draws it records (Grass_Record_Draw) are the ground and the walls.
**   - Scatter_Add_Walls: steep triangles of a static draw seen for the first time are walls (pictures of concrete,
**     brick, metal: anything that is not soil, foliage, water, glow or tiberium) or cliffs (Texture::Rock), in a grid of
**     SCATTER_WALL_CELL metres.
**   - Scatter_Plant: ground draws (soil and rock pictures, Texture::Detail > 0, and grass) are scattered once, within
**     a CPU budget per frame (vk_grass_budget.h, as grass; a large triangle pauses inside, ScatterCursor): small rocks
**     on rock ground, a few on soil, more in the band at the foot of a cliff; rubble in the band at the foot of a wall
**     (vk_scatter_place.h), coloured from the wall's picture. Not under floors and roads (the grass cover), nor on
**     narrow strips between walls (Scatter_On_Strip: the top of a thin rock fin, a shelf on a cliff). The colour
**     is the picture under them (a small CPU copy, Scatter_Picture) times the ground's baked light, so the draw needs
**     no texture of its own; the grain of the picture comes from a detail atlas (Scatter_Picture, Scatter_Before_Pass), and a
**     contact shadow is drawn under each chip (Scatter_Draw). Snow and ice ground gets more than soil (Scatter_Ground_Density).
**   - Ground lit at run time (C&C_Glacier_Flying has no prelit level geometry): with the probe on, Grass_Record_Draw
**     records such level draws too (GrassDraw::Lit, no grass on them); their light is the fixed function light of the
**     draw's lamps and material at each corner (Grass_Draw_Lighting, Scatter_Corner_Light), captured while the ground
**     is still to be planted.
**   - Pictures blended over the ground (sand or gravel painted over soil on Islands and Field, ice over snowy rock on
**     C&C_Glacier_Flying): the topmost SCATTER_MAX_LAYERS later passes over the same triangles tint the instances
**     toward their picture's mean by their vertex alpha (baked colour on prelit ground), one over the other. Grass and
**     tiberium layers do not (Scatter_Layer_Colours).
**   - Scatter_Draw: all instances live in one write-once buffer, in cells of SCATTER_CELL metres per kind; the cells
**     in view go into one indirect draw per kind (two draws a frame), inside the grass pass (same attachments: the
**     height above the ground lets the ray traced lighting light them like the ground below).
** Not in collision, not in the ray tracing scene.
*/

#include "vk_device.h"
#include "vk_grass_budget.h"
#include "vk_grass_foot.h"
#include "vk_scatter_place.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

namespace {

const float SCATTER_CELL = 6.0f;				// metres
const float SCATTER_WALL_CELL = 2.0f;			// metres
const size_t SCATTER_MAX_INSTANCES = 600000;	// 36 bytes each (Device::ScatterInstance)
const float SCATTER_DISTANCE = 60.0f;			// metres: none beyond
const float SCATTER_FULL = 18.0f;				// metres: all within, then thinning out
const uint32_t SCATTER_VERTICES[2] = { 60, 36 };	// rock, rubble (scatter.vert)
const uint32_t SCATTER_SHADOW_VERTICES = 24;		// a contact shadow: 8 triangles around the middle (scatter.vert)
const double SCATTER_PLANT_BUDGET_MS = 1.0;		// per frame (capture stills plant at once, Grass_Plant_Budget)
// Most candidates between looks at the clock inside one ground triangle: each also tests the floors and roads in its
// cover cell (work counted after the step), which can be many.
const uint32_t SCATTER_CANDIDATE_STEP = 64;

// Instances per square metre, relative to the density setting (ground classes: vk_scatter_place.h).
const float DENSITY_CLIFF_FOOT = 3.0f;
const float DENSITY_WALL_FOOT = 5.0f;

int64_t Cell_Of(float x, float y, float size)
{
	const uint32_t cx = uint32_t(int32_t(std::floor(x / size))), cy = uint32_t(int32_t(std::floor(y / size)));
	return int64_t((uint64_t(cx) << 32) | cy);
}

// Ground and walls kept in grids of SCATTER_WALL_CELL metres: a triangle's box grown by the band.
template <typename Visit>
void Scatter_Cells_Around(const float *p, Visit visit)
{
	const float lo_x = std::min(p[0], std::min(p[3], p[6])) - SCATTER_WALL_BAND, hi_x = std::max(p[0], std::max(p[3], p[6])) + SCATTER_WALL_BAND;
	const float lo_y = std::min(p[1], std::min(p[4], p[7])) - SCATTER_WALL_BAND, hi_y = std::max(p[1], std::max(p[4], p[7])) + SCATTER_WALL_BAND;
	if (!(hi_x - lo_x < 400.0f) || !(hi_y - lo_y < 400.0f)) {
		return;
	}
	const int x0 = int(std::floor(lo_x / SCATTER_WALL_CELL)), x1 = int(std::floor(hi_x / SCATTER_WALL_CELL));
	const int y0 = int(std::floor(lo_y / SCATTER_WALL_CELL)), y1 = int(std::floor(hi_y / SCATTER_WALL_CELL));
	for (int y = y0; y <= y1; ++y) {
		for (int x = x0; x <= x1; ++x) {
			visit(Cell_Of((float(x) + 0.5f) * SCATTER_WALL_CELL, (float(y) + 0.5f) * SCATTER_WALL_CELL, SCATTER_WALL_CELL));
		}
	}
}


// A blended pass over the same triangles as 'base': the same vertices and world, index for index the same triangles.
template <typename Draw>
bool Scatter_Same_Triangles(const Draw &base, const Draw &layer)
{
	if (!layer.Blend || layer.Ground == nullptr || layer.Vertices != base.Vertices || layer.FirstVertex != base.FirstVertex ||
		layer.NumVertices != base.NumVertices || layer.MinIndex != base.MinIndex || layer.IndexCount != base.IndexCount ||
		layer.Wide != base.Wide || layer.Indices != base.Indices || memcmp(&layer.World, &base.World, sizeof(base.World)) != 0) {
		return false;
	}
	const size_t size = layer.Wide ? 4 : 2;
	return layer.StartIndex == base.StartIndex ||
		memcmp(base.Indices->Data.data() + size_t(base.StartIndex) * size, layer.Indices->Data.data() + size_t(layer.StartIndex) * size, size_t(base.IndexCount) * size) == 0;
}

}

struct ScatterItem { Device::GrassTuft Tuft; int8_t Rock[4]; int Kind; };

namespace {

// The light of a ground corner lit at run time (GrassDraw::Lighting): its normal (or the triangle's, 'n') turned by the
// draw's world transform, its vertex colour as the material's where the material takes it.
template <typename Draw>
void Scatter_Corner_Light(const Draw &draw, const uint8_t *vertex, const float *point, const float *n, float out[3])
{
	ScatterLighting lighting = *draw.Lighting;
	float normal[3] = { n[0], n[1], n[2] };
	if (draw.NormalOffset != 0) {
		float local[3];
		memcpy(local, vertex + draw.NormalOffset, sizeof(local));
		const D3DMATRIX &w = draw.World;
		for (int c = 0; c < 3; ++c) {
			normal[c] = local[0] * w.m[0][c] + local[1] * w.m[1][c] + local[2] * w.m[2][c];
		}
		const float length = std::sqrt(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
		if (length > 1e-6f && std::isfinite(length)) {
			for (float &c : normal) c /= length;
		} else {
			memcpy(normal, n, sizeof(normal));
		}
	}
	if (draw.VertexColorOffset != 0 && (lighting.AmbientFromVertex || lighting.DiffuseFromVertex)) {
		const uint8_t *bgra = vertex + draw.VertexColorOffset;		// D3DCOLOR in memory: blue, green, red, alpha
		const float rgb[3] = { float(bgra[2]) / 255.0f, float(bgra[1]) / 255.0f, float(bgra[0]) / 255.0f };
		if (lighting.AmbientFromVertex) memcpy(lighting.MaterialAmbient, rgb, sizeof(rgb));
		if (lighting.DiffuseFromVertex) memcpy(lighting.MaterialDiffuse, rgb, sizeof(rgb));
	}
	Scatter_Lit_Light(lighting, point, normal, out);
}

// The corners' normals of a ground triangle with vertex normals, turned by the draw's world transform: facing up?
template <typename Draw>
bool Scatter_Normals_Face_Up(const uint8_t *const vertex_of[3], const Draw &draw)
{
	float normals[9];
	const D3DMATRIX &w = draw.World;
	for (int k = 0; k < 3; ++k) {
		float local[3];
		memcpy(local, vertex_of[k] + draw.NormalOffset, sizeof(local));
		normals[k * 3] = local[0] * w.m[0][0] + local[1] * w.m[1][0] + local[2] * w.m[2][0];
		normals[k * 3 + 1] = local[0] * w.m[0][1] + local[1] * w.m[1][1] + local[2] * w.m[2][1];
		normals[k * 3 + 2] = local[0] * w.m[0][2] + local[1] * w.m[1][2] + local[2] * w.m[2][2];
	}
	return vkrhi::Scatter_Normals_Face_Up(normals);
}

}
// Tile: its place in the chip detail atlas (Scatter_Detail_Tile_Origin), -1 none.
struct ScatterPicture { unsigned W = 0, H = 0; std::vector<uint32_t> Argb; float Mean[3] = { 0.5f, 0.5f, 0.5f }; int Tile = -1; };
// A ground triangle, for bands; Top: the pictures blended over it (Tops of them, in drawing order; TopPic the pictures,
// Top their mean colours), TopAlpha their corners' alpha. Rock: on opaque rock (OnRock), the smooth normal and reach of its
// corners' places (Device::Rock_Place), by which its chips ride on displaced rock (td-3972f5).
struct ScatterGround
{
	float P[9], N[3], Uv[6], Light[9]; const ScatterPicture *Pic; int Tops; const float *Top[SCATTER_MAX_LAYERS]; float TopAlpha[SCATTER_MAX_LAYERS][3];
	const ScatterPicture *TopPic[SCATTER_MAX_LAYERS];
	bool OnRock; DisplacePlace Rock[3];
};
// The band at the foot of walls that turned up after the ground there was planted: walls First.. of one draw.
// A large ground triangle can pause in the middle (Cursor, Walls: its band in steps, ScatterCursor).
struct ScatterBand
{
	uint32_t First = 0; std::vector<uint32_t> Grounds; size_t Next = 0; uint32_t Random = 1; double Ms = 0.0; std::string Name; std::vector<ScatterItem> Items;
	bool InGround = false; ScatterCursor Cursor; std::vector<uint32_t> Walls;
};
// The triangle planting paused in (InTriangle): its ground, how far its own scatter and its band are, its walls.
struct ScatterSurface
{
	bool Done = false; uint32_t Next = 0; uint32_t Random = 0; double Ms = 0.0; std::vector<ScatterItem> Items;
	bool InTriangle = false; ScatterGround Ground = {}; ScatterCursor Base, Band; std::vector<uint32_t> Walls;
};

struct ScatterState
{
	float Density = SCATTER_DENSITY_HIGH;	// per square metre on rock ground (Scatter_Clutter_Density)
	VkBuffer Buffer = VK_NULL_HANDLE;
	VmaAllocation Allocation = nullptr;
	uint8_t *Mapped = nullptr;
	size_t Used = 0;				// instances stored
	struct Cell { float Centre[3]; float Radius; uint32_t First, Count; int Kind; };
	std::vector<Cell> Cells;
	struct Wall { float P[9]; bool Rock; uint8_t Color[3]; float Green[3]; };	// Green: grass painted on its corners (vk_grass_foot.h)
	std::vector<Wall> Walls;
	std::unordered_map<int64_t, std::vector<uint32_t>> WallCells;
	std::unordered_set<uint64_t> WallDraws;		// static draws whose walls are in (Scatter_Add_Walls once per draw)
	std::unordered_map<uint64_t, ScatterSurface> Surfaces;
	using Picture = ScatterPicture;
	std::vector<ScatterGround> Ground;
	std::vector<ScatterBand> Bands;		// waiting, oldest first
	std::unordered_map<int64_t, std::vector<uint32_t>> GroundCells;
	std::unordered_map<const Texture *, Picture> Pictures;
	double Spent = 0.0;				// planting time of this frame
	uint64_t SpentFrame = ~0ull;
	std::vector<VkDrawIndirectCommand> Commands[2];
	VkQueryPool Queries = VK_NULL_HANDLE;
	bool QueryWritten[2] = {};		// per frame in flight (Device::FRAME_COUNT)
	double GpuMs = 0.0, CpuMs = 0.0;
	uint64_t Drawn = 0, DrawCalls = 0;
	uint32_t Logged = 0;
	// Chip detail atlas (vk_scatter_place.h SCATTER_DETAIL_SIZE): the pictures' tiles, uploaded before the pass when changed.
	GpuImage Detail;
	int DetailTiles = 0;
	std::vector<std::pair<int, std::vector<uint32_t>>> DetailPending;		// tiles still to upload
	std::vector<VkDrawIndirectCommand> ShadowCommands;
};

namespace {

// The first level of a picture at most 'size' texels across, as A8R8G8B8.
bool Scatter_Read_Level(Texture *texture, unsigned size, std::vector<uint32_t> &argb, unsigned &width, unsigned &height)
{
	UINT level = 0;
	D3DSURFACE_DESC desc = {};
	while (level + 1 < texture->Levels && SUCCEEDED(texture->GetLevelDesc(level, &desc)) && desc.Width > size && desc.Height > size) {
		++level;
	}
	CpuImage src;
	if (!texture->Get_Level_Image(level, src) || src.Width == 0 || src.Height == 0) {
		return false;
	}
	argb.assign(size_t(src.Width) * src.Height, 0);
	const CpuImage dst = { D3DFMT_A8R8G8B8, src.Width, src.Height, src.Width * 4, reinterpret_cast<uint8_t *>(argb.data()) };
	if (FAILED(Load_Image_From_Image(dst, nullptr, src, nullptr, RHI_FILTER_NONE, 0))) {
		return false;
	}
	width = src.Width;
	height = src.Height;
	return true;
}

// A small CPU copy of a picture (about 64 texels across) and its mean colour, to colour instances without a texture.
const ScatterState::Picture &Scatter_Picture(ScatterState &s, Texture *texture)
{
	auto found = s.Pictures.find(texture);
	if (found != s.Pictures.end()) {
		return found->second;
	}
	ScatterState::Picture &picture = s.Pictures[texture];
	if (texture->Is_Render_Target() || texture->Levels == 0) {
		return picture;
	}
	std::vector<uint32_t> argb;
	unsigned src_width = 0, src_height = 0;
	if (!Scatter_Read_Level(texture, 64, argb, src_width, src_height)) {
		return picture;
	}
	double sum[3] = {};
	for (uint32_t c : argb) {
		sum[0] += (c >> 16) & 0xFF;
		sum[1] += (c >> 8) & 0xFF;
		sum[2] += c & 0xFF;
	}
	for (int k = 0; k < 3; ++k) {
		picture.Mean[k] = float(sum[k] / double(argb.size()) / 255.0);
	}
	picture.W = src_width;
	picture.H = src_height;
	picture.Argb.swap(argb);
	// Its tile of chip detail: the picture (a finer level) resampled to the tile, each texel over the mean.
	std::vector<uint32_t> fine;
	unsigned fine_width = 0, fine_height = 0;
	if (s.DetailTiles < SCATTER_DETAIL_TILES && Scatter_Read_Level(texture, SCATTER_DETAIL_SIZE, fine, fine_width, fine_height)) {
		picture.Tile = s.DetailTiles++;
		std::vector<uint32_t> tile(size_t(SCATTER_DETAIL_SIZE) * SCATTER_DETAIL_SIZE);
		for (unsigned y = 0; y < SCATTER_DETAIL_SIZE; ++y) {
			const unsigned sy = y * fine_height / SCATTER_DETAIL_SIZE;
			for (unsigned x = 0; x < SCATTER_DETAIL_SIZE; ++x) {
				const unsigned sx = x * fine_width / SCATTER_DETAIL_SIZE;
				tile[size_t(y) * SCATTER_DETAIL_SIZE + x] = Scatter_Detail_Texel(fine[size_t(sy) * fine_width + sx], picture.Mean);
			}
		}
		s.DetailPending.emplace_back(picture.Tile, std::move(tile));
	}
	return picture;
}

}

void Device::Create_Scatter(void)
{
	// Grass resources are made (this is called from Create_Grass_Resources and Rebuild_Scatter only while they are).
	if (Scatter != nullptr || !Enhancement_Wanted(RhiEnhancement::GROUND_CLUTTER)) {
		return;
	}
	int level = Rhi_Get_Ground_Clutter_Density();
	if (const char *density = getenv("OPENW3D_GROUND_CLUTTER_DENSITY")) {
		if (density[0] != 0) {
			level = atoi(density);
		}
	}
	Scatter = new ScatterState;
	Scatter->Density = Scatter_Clutter_Density(level);
	Log("Ground clutter: on, %s, %.1f per square metre on rock ground, up to %.0f m, %s%c", level <= 1 ? "low" : "high", Scatter->Density,
		SCATTER_DISTANCE, MultiDrawIndirect ? "one indirect draw per kind" : "no multi-draw indirect: a draw per cell", 10);
}

void Device::Scatter_Clear(void)
{
	if (Scatter == nullptr) {
		return;
	}
	if (Scatter->Buffer != VK_NULL_HANDLE) {
		Frames[FrameIndex].DeferredBuffers.emplace_back(Scatter->Buffer, Scatter->Allocation);
	}
	Scatter->Buffer = VK_NULL_HANDLE;
	Scatter->Allocation = nullptr;
	Scatter->Mapped = nullptr;
	Scatter->Used = 0;
	Scatter->Cells.clear();
	Scatter->Walls.clear();
	Scatter->WallCells.clear();
	Scatter->WallDraws.clear();
	Scatter->Ground.clear();
	Scatter->Bands.clear();
	Scatter->GroundCells.clear();
	Scatter->Surfaces.clear();
	Scatter->Pictures.clear();
	Scatter->DetailTiles = 0;		// (the old tiles stay in the image until new ones replace them: no instance uses them)
	Scatter->DetailPending.clear();
}

void Device::Destroy_Scatter(void)
{
	if (Scatter == nullptr) {
		return;
	}
	if (Scatter->Buffer != VK_NULL_HANDLE) {		// the device is idle here
		vmaDestroyBuffer(Allocator, Scatter->Buffer, Scatter->Allocation);
	}
	if (Scatter->Queries != VK_NULL_HANDLE) {
		vkDestroyQueryPool(Dev, Scatter->Queries, nullptr);
	}
	Destroy_Image_Deferred(Scatter->Detail);
	delete Scatter;
	Scatter = nullptr;
}

// Is this ground draw still to be planted (its light is captured while it is)?
bool Device::Scatter_Needs_Light(uint64_t key) const
{
	if (Scatter == nullptr) {
		return false;
	}
	const auto surface = Scatter->Surfaces.find(key);
	return surface == Scatter->Surfaces.end() || !surface->second.Done;
}

// The lamps and material of the current draw, for ground lit at run time (Scatter_Corner_Light).
std::shared_ptr<const ScatterLighting> Device::Grass_Draw_Lighting(void) const
{
	auto lighting = std::make_shared<ScatterLighting>();
	const DWORD global = RenderStates[D3DRS_AMBIENT];
	lighting->Ambient[0] = float((global >> 16) & 0xFF) / 255.0f;
	lighting->Ambient[1] = float((global >> 8) & 0xFF) / 255.0f;
	lighting->Ambient[2] = float(global & 0xFF) / 255.0f;
	const float ambient[3] = { Material.Ambient.r, Material.Ambient.g, Material.Ambient.b };
	const float diffuse[3] = { Material.Diffuse.r, Material.Diffuse.g, Material.Diffuse.b };
	const float emissive[3] = { Material.Emissive.r, Material.Emissive.g, Material.Emissive.b };
	memcpy(lighting->MaterialAmbient, ambient, sizeof(ambient));
	memcpy(lighting->MaterialDiffuse, diffuse, sizeof(diffuse));
	memcpy(lighting->MaterialEmissive, emissive, sizeof(emissive));
	const bool vertex_colors = RenderStates[D3DRS_COLORVERTEX] != 0;
	lighting->AmbientFromVertex = vertex_colors && RenderStates[D3DRS_AMBIENTMATERIALSOURCE] == D3DMCS_COLOR1;
	lighting->DiffuseFromVertex = vertex_colors && RenderStates[D3DRS_DIFFUSEMATERIALSOURCE] == D3DMCS_COLOR1;
	for (int i = 0; i < 8; ++i) {
		if (!LightEnabled[i]) {
			continue;
		}
		const D3DLIGHT9 &light = Lights[i];
		ScatterLamp &lamp = lighting->Lamp[lighting->Lamps++];
		lamp.Directional = light.Type == D3DLIGHT_DIRECTIONAL;
		const float lamp_diffuse[3] = { light.Diffuse.r, light.Diffuse.g, light.Diffuse.b };
		const float lamp_ambient[3] = { light.Ambient.r, light.Ambient.g, light.Ambient.b };
		const float direction[3] = { light.Direction.x, light.Direction.y, light.Direction.z };
		const float position[3] = { light.Position.x, light.Position.y, light.Position.z };
		memcpy(lamp.Diffuse, lamp_diffuse, sizeof(lamp_diffuse));
		memcpy(lamp.Ambient, lamp_ambient, sizeof(lamp_ambient));
		memcpy(lamp.Direction, direction, sizeof(direction));
		memcpy(lamp.Position, position, sizeof(position));
		lamp.Range = light.Range;
		lamp.Attenuation[0] = light.Attenuation0;
		lamp.Attenuation[1] = light.Attenuation1;
		lamp.Attenuation[2] = light.Attenuation2;
	}
	return lighting;
}

// Steep triangles of a static draw seen for the first time: walls (rubble at their foot) and cliffs (rocks).
void Device::Scatter_Add_Walls(const GrassDraw &draw)
{
	if (Scatter == nullptr || draw.Ground == nullptr || !Scatter->WallDraws.insert(draw.Key).second) {
		return;
	}
	const bool rock = draw.Ground->Rock.Rock;
	static const bool log_scatter = getenv("OPENW3D_GROUND_CLUTTER_LOG") != nullptr;
	// Masonry: anything static and steep that is not soil, foliage, water, glass-like glow or tiberium (most building
	// pictures have no Detail class, so that alone is not enough).
	const Texture &t = *draw.Ground;
	const bool masonry = !rock && !(t.Detail > 0.0f) && t.Tree == 0 && !t.Water && !t.Fall && !t.Creek && !t.Glow && !t.Halo &&
		!t.Crystal && !t.Tiberium && t.Sky == 0 && !t.SelfLit && !t.Name.empty();
	if (!rock && !masonry) {
		if (log_scatter) {
			Log("Scatter: not a wall: %s (detail %.2f)%c", draw.Ground->Name.c_str(), draw.Ground->Detail, 10);
		}
		return;		// neither masonry nor cliff (glass, foliage, signs, unknown)
	}
	const size_t walls_before = Scatter->Walls.size();
	const uint8_t *vertices = draw.Vertices->Data.data() + size_t(draw.FirstVertex) * draw.Stride;
	const uint8_t *indices = draw.Indices->Data.data() + size_t(draw.StartIndex) * (draw.Wide ? 4 : 2);
	const ScatterState::Picture *picture = nullptr;
	for (uint32_t t = 0; t < draw.IndexCount / 3; ++t) {
		ScatterState::Wall wall;
		const uint8_t *vertex_of[3];
		Grass_Triangle(vertices, indices, draw.Wide, draw.Stride, draw.NumVertices, draw.MinIndex, draw.World, t, wall.P, vertex_of);
		float n[3], area;
		if (!Scatter_Normal(wall.P, n, area) || !Scatter_Is_Wall(n) || area < 0.05f) {
			continue;
		}
		const float *p = wall.P;
		const float lo_x = std::min(p[0], std::min(p[3], p[6])) - SCATTER_WALL_BAND, hi_x = std::max(p[0], std::max(p[3], p[6])) + SCATTER_WALL_BAND;
		const float lo_y = std::min(p[1], std::min(p[4], p[7])) - SCATTER_WALL_BAND, hi_y = std::max(p[1], std::max(p[4], p[7])) + SCATTER_WALL_BAND;
		if (!(hi_x - lo_x < 200.0f) || !(hi_y - lo_y < 200.0f)) {
			continue;
		}
		if (picture == nullptr) {
			picture = &Scatter_Picture(*Scatter, draw.Ground);
		}
		wall.Rock = rock;
		for (int k = 0; k < 3; ++k) {
			wall.Green[k] = Grass_Green_At(wall.P + k * 3);
		}
		for (int k = 0; k < 3; ++k) {
			wall.Color[k] = uint8_t(std::lround(std::min(picture->Mean[k], 1.0f) * 255.0f));
		}
		const uint32_t id = uint32_t(Scatter->Walls.size());
		Scatter->Walls.push_back(wall);
		const int x0 = int(std::floor(lo_x / SCATTER_WALL_CELL)), x1 = int(std::floor(hi_x / SCATTER_WALL_CELL));
		const int y0 = int(std::floor(lo_y / SCATTER_WALL_CELL)), y1 = int(std::floor(hi_y / SCATTER_WALL_CELL));
		for (int y = y0; y <= y1; ++y) {
			for (int x = x0; x <= x1; ++x) {
				Scatter->WallCells[Cell_Of((float(x) + 0.5f) * SCATTER_WALL_CELL, (float(y) + 0.5f) * SCATTER_WALL_CELL, SCATTER_WALL_CELL)].push_back(id);
			}
		}
	}
	// Grass planted before these walls turned up is cut short at their foot now.
	Scatter_Shorten_Grass(uint32_t(walls_before));
	// Ground planted before these walls turned up gets their band later, within the planting budget (Scatter_Plant).
	if (Scatter->Walls.size() > walls_before && !Scatter->Ground.empty()) {
		ScatterBand band;
		band.First = uint32_t(walls_before);
		for (size_t id = walls_before; id < Scatter->Walls.size(); ++id) {
			Scatter_Cells_Around(Scatter->Walls[id].P, [&](int64_t key) {
				const auto cell = Scatter->GroundCells.find(key);
				if (cell != Scatter->GroundCells.end()) {
					band.Grounds.insert(band.Grounds.end(), cell->second.begin(), cell->second.end());
				}
			});
		}
		std::sort(band.Grounds.begin(), band.Grounds.end());
		band.Grounds.erase(std::unique(band.Grounds.begin(), band.Grounds.end()), band.Grounds.end());
		band.Random = uint32_t(draw.Key ^ (draw.Key >> 32)) | 1u;
		band.Name = draw.Ground->Name;
		if (!band.Grounds.empty()) {
			Scatter->Bands.push_back(std::move(band));
		}
	}
	if (log_scatter) {
		Log("Scatter: %zu %s triangles of %s%c", Scatter->Walls.size() - walls_before, rock ? "cliff" : "wall", draw.Ground->Name.c_str(), 10);
	}
}

void Device::Scatter_Add_Ground(const ScatterGround &ground)
{
	const uint32_t id = uint32_t(Scatter->Ground.size());
	Scatter->Ground.push_back(ground);
	Scatter_Cells_Around(ground.P, [&](int64_t cell) { Scatter->GroundCells[cell].push_back(id); });
}

// Walls (from number 'first' on) whose cells touch the triangle's box grown by the band.
void Device::Scatter_Near_Walls(const float *p, uint32_t first, std::vector<uint32_t> &out)
{
	out.clear();
	Scatter_Cells_Around(p, [&](int64_t key) {
		const auto cell = Scatter->WallCells.find(key);
		if (cell != Scatter->WallCells.end()) {
			for (uint32_t id : cell->second) {
				if (id >= first) {
					out.push_back(id);
				}
			}
		}
	});
	std::sort(out.begin(), out.end());
	out.erase(std::unique(out.begin(), out.end()), out.end());
}

// Short grass at the wall foot (vk_scatter_place.h Scatter_Grass_Shorten): the share of a tuft's height cut at ground
// point 'p' by the walls from number 'first' on that are bare there, as its normal[3]; 0 without the clutter. A wall is in
// every cell its box grown by the band touches, so the point's own cell holds all walls near enough.
int8_t Device::Scatter_Grass_Short_At(const float *p, uint32_t first) const
{
	if (Scatter == nullptr) {
		return 0;
	}
	const auto cell = Scatter->WallCells.find(Cell_Of(p[0], p[1], SCATTER_WALL_CELL));
	if (cell == Scatter->WallCells.end()) {
		return 0;
	}
	float cut = 0.0f;
	for (uint32_t id : cell->second) {
		const ScatterState::Wall &wall = Scatter->Walls[id];
		if (id >= first && Scatter_Near_Wall(p, wall.P)) {
			// Not where the wall itself is green: the grass goes on up its foot there (Grass_Plant_Foot).
			cut = std::max(cut, Scatter_Grass_Shorten(Scatter_Point_Triangle_Distance(p, wall.P)) * Grass_Wall_Bare(p, wall.P, wall.Green));
		}
	}
	return Scatter_Grass_Shorten_Byte(cut);
}

// Walls from number 'first' on turned up after grass near them was planted: that grass is cut short now (patches planted
// in part, too). Only grass cells whose box touches a wall cell with one of the new walls are looked at.
void Device::Scatter_Shorten_Grass(uint32_t first)
{
	if (Scatter == nullptr || first >= Scatter->Walls.size()) {
		return;
	}
	auto new_wall_near = [&](float lo_x, float lo_y, float hi_x, float hi_y) {
		if (!(hi_x - lo_x < 400.0f) || !(hi_y - lo_y < 400.0f)) {
			return true;
		}
		const int x0 = int(std::floor(lo_x / SCATTER_WALL_CELL)), x1 = int(std::floor(hi_x / SCATTER_WALL_CELL));
		const int y0 = int(std::floor(lo_y / SCATTER_WALL_CELL)), y1 = int(std::floor(hi_y / SCATTER_WALL_CELL));
		for (int y = y0; y <= y1; ++y) {
			for (int x = x0; x <= x1; ++x) {
				const auto cell = Scatter->WallCells.find(Cell_Of((float(x) + 0.5f) * SCATTER_WALL_CELL, (float(y) + 0.5f) * SCATTER_WALL_CELL, SCATTER_WALL_CELL));
				if (cell != Scatter->WallCells.end() && !cell->second.empty() && cell->second.back() >= first) {
					return true;		// ids go up within a cell
				}
			}
		}
		return false;
	};
	for (auto &entry : GrassPatches) {
		GrassPatch &patch = entry.second;
		if (patch.Crystal) {
			continue;
		}
		for (GrassTuft &tuft : patch.Planted) {
			tuft.normal[3] = std::max(tuft.normal[3], Scatter_Grass_Short_At(tuft.position, first));
		}
		if (patch.Buffer == VK_NULL_HANDLE || patch.Short.size() != patch.Alive.size()) {
			continue;
		}
		GrassTuft *mapped = reinterpret_cast<GrassTuft *>(patch.Mapped);
		for (const GrassCell &cell : patch.Cells) {
			if (!new_wall_near(cell.Centre[0] - cell.Radius, cell.Centre[1] - cell.Radius, cell.Centre[0] + cell.Radius, cell.Centre[1] + cell.Radius)) {
				continue;
			}
			for (uint32_t i = cell.First; i < cell.First + cell.Count; ++i) {
				if (!patch.Alive[i]) {
					continue;
				}
				const int8_t cut = Scatter_Grass_Short_At(&patch.Roots[size_t(i) * 3], first);
				if (cut > patch.Short[i]) {
					patch.Short[i] = cut;
					mapped[i].normal[3] = cut;
					patch.Touched = true;
				}
			}
		}
	}
}

// The clutter goes or is planted again (Rebuild_Scatter): all grass grows back to full height; walls that come again
// cut it again (Scatter_Add_Walls).
void Device::Scatter_Unshorten_Grass(void)
{
	for (auto &entry : GrassPatches) {
		GrassPatch &patch = entry.second;
		if (patch.Crystal) {
			continue;
		}
		for (GrassTuft &tuft : patch.Planted) {
			tuft.normal[3] = 0;
		}
		if (patch.Buffer == VK_NULL_HANDLE) {
			continue;
		}
		GrassTuft *mapped = reinterpret_cast<GrassTuft *>(patch.Mapped);
		for (size_t i = 0; i < patch.Short.size(); ++i) {
			if (patch.Short[i] != 0) {
				patch.Short[i] = 0;
				mapped[i].normal[3] = 0;
				patch.Touched = true;
			}
		}
	}
}

// The band at the foot of 'walls' on one ground triangle: the nearest wall decides, rubble at masonry, rocks at a
// cliff; fewer further out. In steps of at most 'max_candidates'; returns the work done (candidates times walls tested,
// plus the cover tests).
uint32_t Device::Scatter_Band_Step(const ScatterGround &g, const std::vector<uint32_t> &walls, uint32_t &random, ScatterCursor &cursor,
	uint32_t max_candidates, std::vector<ScatterItem> &out)
{
	ScatterState &s = *Scatter;
	const float band_density = s.Density * std::max(DENSITY_CLIFF_FOOT, DENSITY_WALL_FOOT);
	uint32_t cover_tests = 0;
	const uint32_t candidates = Scatter_Triangle_Step(g.P, band_density, random, cursor, max_candidates, [&](const float *point, const float *b) {
		const ScatterState::Wall *nearest = nullptr;
		float best = SCATTER_WALL_BAND;
		for (uint32_t id : walls) {
			const ScatterState::Wall &wall = s.Walls[id];
			if (Scatter_Near_Wall(point, wall.P)) {
				const float d = Scatter_Point_Triangle_Distance(point, wall.P);
				if (d < best) {
					best = d;
					nearest = &wall;
				}
			}
		}
		if (nearest == nullptr) {
			return;
		}
		const float wanted = (nearest->Rock ? DENSITY_CLIFF_FOOT : DENSITY_WALL_FOOT) / std::max(DENSITY_CLIFF_FOOT, DENSITY_WALL_FOOT);
		const float falloff = 1.0f - best / SCATTER_WALL_BAND;
		if (Scatter_Unit(random) < wanted * falloff * falloff * 1.6f) {
			cover_tests += Scatter_Emit(g, point, b, nearest->Rock ? 0 : 1, nearest->Rock ? nullptr : nearest->Color, random, out);
		}
	});
	return uint32_t(1 + walls.size()) * candidates + cover_tests;
}

// One instance at 'point' (barycentric 'b') on a ground triangle, unless it lies under a floor or road or on a narrow
// strip between walls (Scatter_On_Strip: the top of a thin rock fin, a shelf on a cliff). Returns the floors, roads
// and walls tested (work).
uint32_t Device::Scatter_Emit(const ScatterGround &g, const float *point, const float *b, int kind, const uint8_t *wall_color, uint32_t &random,
	std::vector<ScatterItem> &out)
{
	const auto cell = GrassCoverCells.find(Cell_Of(point[0], point[1], 4.0f));		// GRASS_COVER_CELL
	uint32_t tests = 0;
	if (cell != GrassCoverCells.end()) {
		for (uint32_t id : cell->second) {
			++tests;
			if (Grass_Covered(GrassCover[id].P, point)) {
				return tests;
			}
		}
	}
	// A wall is in every cell its box grown by the band touches, so the point's own cell holds all walls in reach.
	const auto walls = Scatter->WallCells.find(Cell_Of(point[0], point[1], SCATTER_WALL_CELL));
	if (walls != Scatter->WallCells.end()) {
		tests += uint32_t(walls->second.size());
		const bool strip = Scatter_On_Strip(point, g.N, [&](auto visit) {
			for (uint32_t id : walls->second) {
				visit(Scatter->Walls[id].P);
			}
		});
		if (strip) {
			return tests;
		}
	}
	const ScatterState::Picture &picture = *g.Pic;
	ScatterItem item = {};
	GrassTuft &tuft = item.Tuft;
	float uv[2] = {}, light[3] = {};
	for (int k = 0; k < 3; ++k) {
		uv[0] += b[k] * g.Uv[k * 2];
		uv[1] += b[k] * g.Uv[k * 2 + 1];
		for (int c = 0; c < 3; ++c) {
			light[c] += b[k] * g.Light[k * 3 + c];
		}
	}
	// The picture that shows most where it lies: its detail tile textures the chip (scatter.frag), at least
	// DETAIL_MIN_TEXELS_PER_METRE (scatter.vert); its colour is then the ground's around it, without a tile half the texel there.
	const ScatterPicture *shown = &picture;
	for (int i = 0; i < g.Tops; ++i) {
		const float a = b[0] * g.TopAlpha[i][0] + b[1] * g.TopAlpha[i][1] + b[2] * g.TopAlpha[i][2];
		if (a > 0.5f && g.TopPic[i] != nullptr) {
			shown = g.TopPic[i];
		}
	}
	const uint8_t uv_scale = shown->Tile >= 0 ? Scatter_Pack_Uv_Scale(Scatter_Uv_Per_Metre(g.P, g.Uv)) : 0;
	const bool detail = uv_scale != 0;
	float color[3] = { picture.Mean[0], picture.Mean[1], picture.Mean[2] };
	if (!picture.Argb.empty() && detail) {
		// The ground's own colour where it lies (3 by 3 texels: one is noisy), so a chip on a dark streak is dark; the
		// detail brings the grain on top.
		const float fu = uv[0] - std::floor(uv[0]), fv = uv[1] - std::floor(uv[1]);
		const int cx = int(std::min(unsigned(fu * float(picture.W)), picture.W - 1)), cy = int(std::min(unsigned(fv * float(picture.H)), picture.H - 1));
		float sum[3] = {};
		for (int dy = -1; dy <= 1; ++dy) {
			for (int dx = -1; dx <= 1; ++dx) {
				const size_t x = size_t((cx + dx + int(picture.W)) % int(picture.W)), y = size_t((cy + dy + int(picture.H)) % int(picture.H));
				const uint32_t c = picture.Argb[y * picture.W + x];
				sum[0] += float((c >> 16) & 0xFF);
				sum[1] += float((c >> 8) & 0xFF);
				sum[2] += float(c & 0xFF);
			}
		}
		for (int c = 0; c < 3; ++c) {
			color[c] = sum[c] / (9.0f * 255.0f);
		}
	} else if (!picture.Argb.empty()) {
		const float fu = uv[0] - std::floor(uv[0]), fv = uv[1] - std::floor(uv[1]);
		const uint32_t c = picture.Argb[size_t(std::min(unsigned(fv * float(picture.H)), picture.H - 1)) * picture.W + std::min(unsigned(fu * float(picture.W)), picture.W - 1)];
		// Half the texel, half the picture's mean: a single texel is noisy at this size.
		color[0] = 0.5f * color[0] + 0.5f * float((c >> 16) & 0xFF) / 255.0f;
		color[1] = 0.5f * color[1] + 0.5f * float((c >> 8) & 0xFF) / 255.0f;
		color[2] = 0.5f * color[2] + 0.5f * float(c & 0xFF) / 255.0f;
	}
	Scatter_Blend_Layers(color, g.Top, g.TopAlpha, g.Tops, b);
	float wall[3] = {};
	if (wall_color != nullptr) {		// rubble: what fell from the wall, lying on this ground
		for (int c = 0; c < 3; ++c) {
			wall[c] = float(wall_color[c]) / 255.0f;
		}
	}
	float lit[3];
	Scatter_Instance_Color(color, wall_color != nullptr ? wall : nullptr, light, lit);
	memcpy(tuft.position, point, 12);
	tuft.uv[0] = uv[0];
	tuft.uv[1] = uv[1];
	for (int c = 0; c < 3; ++c) {
		tuft.normal[c] = int8_t(std::lround(g.N[c] * 127.0f));
	}
	tuft.normal[3] = Scatter_Tile_Byte(detail ? shown->Tile : -1);
	uint32_t packed = 0xFF000000u;
	for (int c = 0; c < 3; ++c) {
		// D3DCOLOR order (B8G8R8A8 in the vertex format): red in bits 16..23.
		const uint32_t v = uint32_t(std::lround(lit[c] * 255.0f));
		packed |= v << (16 - 8 * c);
	}
	tuft.color = packed;
	tuft.seed = Scatter_Pack_Seed(uint8_t(Scatter_Next(random) >> 8), uv_scale);
	if (g.OnRock) {		// where the rock under it moves out (scatter.vert, vk_displace.h Displace_Place_At)
		const DisplacePlace place = Displace_Place_At(g.Rock, b);
		Displace_Pack_Place(place.Normal, place.Reach, item.Rock);
	}
	item.Kind = kind;
	out.push_back(item);
	return tests;
}

// Scatters one ground draw, in steps within the frame's planting budget; true once complete.
bool Device::Scatter_Plant_Surface(ScatterSurface &surface, const GrassDraw &draw, const GrassDraw *const tops[], int top_count)
{
	ScatterState &s = *Scatter;
	const auto start = std::chrono::steady_clock::now();
	auto step_ms = [&start]() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
	const double budget = Grass_Plant_Budget(SCATTER_PLANT_BUDGET_MS, false, GrassPlantAtOnce);
	if (surface.Random == 0) {
		surface.Random = uint32_t(draw.Key ^ (draw.Key >> 32)) | 1u;
	}
	const int surface_kind = Detail_Surface_For_Name(draw.Ground->Name.c_str());
	const bool snow = surface_kind == DETAIL_SURFACE_SNOW || surface_kind == DETAIL_SURFACE_ICE || draw.Ground->Rock.Snow > 0.0f;
	const float *top_colour[SCATTER_MAX_LAYERS] = {};
	const ScatterPicture *top_picture[SCATTER_MAX_LAYERS] = {};
	for (int i = 0; i < top_count; ++i) {
		top_picture[i] = &Scatter_Picture(s, tops[i]->Ground);
		top_colour[i] = top_picture[i]->Mean;
	}
	const float base_density = s.Density * Scatter_Ground_Density(draw.Ground->Rock.Rock, snow, draw.Type >= 0);
	const ScatterState::Picture &picture = Scatter_Picture(s, draw.Ground);
	const uint8_t *vertices = draw.Vertices->Data.data() + size_t(draw.FirstVertex) * draw.Stride;
	const uint8_t *indices = draw.Indices->Data.data() + size_t(draw.StartIndex) * (draw.Wide ? 4 : 2);
	const uint32_t triangles = draw.IndexCount / 3;
	uint32_t random = surface.Random;
	uint32_t work = 0;
	uint32_t t = surface.Next;
	bool paused = false;
	// Looks at the clock once GRASS_PLANT_STEP work is done; true: stop for this frame.
	auto pause = [&]() {
		if (work < GRASS_PLANT_STEP) {
			return false;
		}
		if (Grass_Plant_Pause(work, s.Spent + step_ms(), budget)) {
			return true;
		}
		work = 0;
		return false;
	};
	while (t < triangles && (surface.InTriangle || s.Used + surface.Items.size() < SCATTER_MAX_INSTANCES)) {
		if (!surface.InTriangle) {
			if (pause()) {
				paused = true;
				break;
			}
			++work;
			float p[9];
			const uint8_t *vertex_of[3];
			Grass_Triangle(vertices, indices, draw.Wide, draw.Stride, draw.NumVertices, draw.MinIndex, draw.World, t, p, vertex_of);
			float n[3], area;
			if (!Scatter_Normal(p, n, area) || !Scatter_Is_Ground(n)) {
				++t;
				continue;
			}
			if (draw.Lit && draw.NormalOffset != 0 && !Scatter_Normals_Face_Up(vertex_of, draw)) {
				++t;		// a cave roof
				continue;
			}
			if (n[2] < 0.0f) {
				for (float &c : n) c = -c;
			}
			ScatterGround &g = surface.Ground;
			memcpy(g.P, p, sizeof(p));
			memcpy(g.N, n, sizeof(n));
			for (int k = 0; k < 3; ++k) {
				const float *corner_uv = reinterpret_cast<const float *>(vertex_of[k] + draw.UvOffset);
				g.Uv[k * 2] = corner_uv[0];
				g.Uv[k * 2 + 1] = corner_uv[1];
				if (draw.Lighting != nullptr) {
					Scatter_Corner_Light(draw, vertex_of[k], p + k * 3, n, g.Light + k * 3);
					continue;
				}
				if (draw.ColorOffset != 0) {
					Scatter_Vertex_Light(vertex_of[k] + draw.ColorOffset, g.Light + k * 3);
				} else {
					g.Light[k * 3] = g.Light[k * 3 + 1] = g.Light[k * 3 + 2] = 1.0f;
				}
			}
			g.Pic = &picture;
			// Opaque rock: its places' smooth normals and reach, so chips move out with it where it is displaced. Its places
			// are in by now (Rock_Normals ran when it was drawn); a place not found does not move.
			g.OnRock = false;
			if (draw.Ground->Rock.Rock) {
				for (int k = 0; k < 3; ++k) {
					g.OnRock = Rock_Place(p + k * 3, g.Rock[k]) || g.OnRock;
				}
			}
			g.Tops = top_count;
			for (int i = 0; i < top_count; ++i) {
				const GrassDraw &top = *tops[i];
				g.Top[i] = top_colour[i];
				g.TopPic[i] = top_picture[i];
				// Without a vertex colour the layer's coverage comes from its picture's alpha: left out (no tint).
				const uint32_t alpha_offset = Scatter_Layer_Alpha_Offset(top.Lit, top.VertexColorOffset, top.ColorOffset);
				for (int k = 0; k < 3; ++k) {
					g.TopAlpha[i][k] = 0.0f;
				}
				if (alpha_offset != 0 && t < top.IndexCount / 3) {
					float q[9];
					const uint8_t *corner[3];
					Grass_Triangle(top.Vertices->Data.data() + size_t(top.FirstVertex) * top.Stride,
						top.Indices->Data.data() + size_t(top.StartIndex) * (top.Wide ? 4 : 2), top.Wide, top.Stride, top.NumVertices,
						top.MinIndex, top.World, t, q, corner);
					for (int k = 0; k < 3; ++k) {
						g.TopAlpha[i][k] = float(corner[k][alpha_offset + 3]) / 255.0f;
					}
				}
			}
			Scatter_Add_Ground(g);		// for walls that turn up later
			Scatter_Near_Walls(p, 0, surface.Walls);
			surface.Base = ScatterCursor();
			surface.Band = ScatterCursor();
			surface.InTriangle = true;
		}
		// Its own scatter, then its band, in steps: a large triangle can take milliseconds and pauses inside.
		const ScatterGround &g = surface.Ground;
		while (!Scatter_Cursor_Done(surface.Base) && !(paused = pause())) {
			work += Scatter_Triangle_Step(g.P, base_density, random, surface.Base, SCATTER_CANDIDATE_STEP,
				[&](const float *point, const float *b) { work += Scatter_Emit(g, point, b, 0, nullptr, random, surface.Items); });
		}
		const uint32_t band_step = std::min(Scatter_Step_Candidates(GRASS_PLANT_STEP, uint32_t(1 + surface.Walls.size())), SCATTER_CANDIDATE_STEP);
		while (!paused && !surface.Walls.empty() && !Scatter_Cursor_Done(surface.Band) && !(paused = pause())) {
			work += Scatter_Band_Step(g, surface.Walls, random, surface.Band, band_step, surface.Items);
		}
		if (paused) {
			break;
		}
		surface.InTriangle = false;
		++t;
	}
	surface.Next = t;
	surface.Random = random;
	const double ms = step_ms();
	s.Spent += ms;
	surface.Ms += ms;
	if (paused) {
		return false;
	}
	static const bool log_scatter = getenv("OPENW3D_GROUND_CLUTTER_LOG") != nullptr;
	if (log_scatter) {
		size_t kinds[2] = {};
		for (const ScatterItem &item : surface.Items) {
			++kinds[item.Kind];
		}
		std::string under;
		for (int i = 0; i < top_count; ++i) {
			under += (i == 0 ? " under " : ", ") + tops[i]->Ground->Name;
		}
		Log("Scatter: %s%s%s planted in %.2f ms: %zu rocks, %zu rubble (%zu instances in all, %zu walls)%c", draw.Ground->Name.c_str(),
			draw.Lit ? " (lit)" : "", under.c_str(), surface.Ms, kinds[0], kinds[1], s.Used, s.Walls.size(), 10);
	}
	Scatter_Store(surface.Items, random);
	std::vector<ScatterItem>().swap(surface.Items);
	surface.Done = true;
	return true;
}

// A completed surface's instances into the shared buffer: in cells per kind, in random order within each (distance
// thins out the last ones of a cell, as with grass).
void Device::Scatter_Store(std::vector<ScatterItem> &items, uint32_t random)
{
	ScatterState &s = *Scatter;
	if (items.empty()) {
		return;
	}
	if (s.Buffer == VK_NULL_HANDLE) {
		if (!Create_Static_Buffer(SCATTER_MAX_INSTANCES * sizeof(ScatterInstance), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0, STATIC_GRASS, s.Buffer, s.Allocation, s.Mapped)) {
			Log("Scatter: instance buffer could not be created%c", 10);
			s.Used = SCATTER_MAX_INSTANCES;		// no more planting
			return;
		}
	}
	for (size_t i = items.size(); i > 1; --i) {
		std::swap(items[i - 1], items[Scatter_Next(random) % i]);
	}
	std::unordered_map<int64_t, std::vector<uint32_t>> cells[2];
	for (size_t i = 0; i < items.size(); ++i) {
		cells[items[i].Kind][Cell_Of(items[i].Tuft.position[0], items[i].Tuft.position[1], SCATTER_CELL)].push_back(uint32_t(i));
	}
	ScatterInstance *out = reinterpret_cast<ScatterInstance *>(s.Mapped);
	const size_t begin = s.Used;
	for (int kind = 0; kind < 2; ++kind) {
		for (const auto &entry : cells[kind]) {
			const uint32_t count = uint32_t(std::min(entry.second.size(), SCATTER_MAX_INSTANCES - s.Used));
			if (count == 0) {
				break;
			}
			ScatterState::Cell cell;
			cell.First = uint32_t(s.Used);
			cell.Count = count;
			cell.Kind = kind;
			float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
			for (uint32_t i = 0; i < count; ++i) {
				const ScatterItem &item = items[entry.second[i]];
				GrassTuft tuft = item.Tuft;
				tuft.rank = uint16_t(uint64_t(i) * 65535u / count);
				out[s.Used].Tuft = tuft;
				memcpy(out[s.Used].Rock, item.Rock, sizeof(item.Rock));
				++s.Used;
				for (int c = 0; c < 3; ++c) {
					lo[c] = std::min(lo[c], tuft.position[c]);
					hi[c] = std::max(hi[c], tuft.position[c]);
				}
			}
			float radius = 0.0f;
			for (int c = 0; c < 3; ++c) {
				cell.Centre[c] = (lo[c] + hi[c]) * 0.5f;
				radius += (hi[c] - lo[c]) * (hi[c] - lo[c]) * 0.25f;
			}
			cell.Radius = std::sqrt(radius) + 0.5f;
			s.Cells.push_back(cell);
		}
	}
	vmaFlushAllocation(Allocator, s.Allocation, VkDeviceSize(begin * sizeof(ScatterInstance)), VkDeviceSize((s.Used - begin) * sizeof(ScatterInstance)));
}

/*
** Once a frame, before the grass pass: walls of new draws are in already (Grass_Draw); scatter the ground draws not
** done yet within the budget. True if there is anything to draw.
*/
bool Device::Scatter_Plant(void)
{
	if (Scatter == nullptr) {
		return false;
	}
	ScatterState &s = *Scatter;
	if (s.SpentFrame != FrameNumber) {
		static const bool log_scatter = getenv("OPENW3D_GROUND_CLUTTER_LOG") != nullptr;
		if (log_scatter && s.Spent > 0.0) {
			Log("Scatter: planting took %.2f ms in frame %llu%c", s.Spent, (unsigned long long)s.SpentFrame, 10);
		}
		s.SpentFrame = FrameNumber;
		s.Spent = 0.0;
	}
	const double budget = Grass_Plant_Budget(SCATTER_PLANT_BUDGET_MS, false, GrassPlantAtOnce);
	static const bool log_bands = getenv("OPENW3D_GROUND_CLUTTER_LOG") != nullptr;
	// Bands of late walls first (they are what the camera just came close to).
	while (!s.Bands.empty() && Grass_Plant_May_Start(s.Spent, budget)) {
		ScatterBand &band = s.Bands.front();
		const auto start = std::chrono::steady_clock::now();
		auto step_ms = [&start]() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
		uint32_t work = 0;
		bool paused = false;
		auto pause = [&]() {
			if (work < GRASS_PLANT_STEP) {
				return false;
			}
			if (Grass_Plant_Pause(work, s.Spent + step_ms(), budget)) {
				return true;
			}
			work = 0;
			return false;
		};
		while (band.Next < band.Grounds.size() && (band.InGround || s.Used + band.Items.size() < SCATTER_MAX_INSTANCES)) {
			const ScatterGround &g = s.Ground[band.Grounds[band.Next]];
			if (!band.InGround) {
				if (pause()) {
					paused = true;
					break;
				}
				++work;
				Scatter_Near_Walls(g.P, band.First, band.Walls);
				band.Cursor = ScatterCursor();
				band.InGround = true;
			}
			// A large ground triangle in the band pauses inside (candidates times walls tested can take milliseconds).
			const uint32_t band_step = std::min(Scatter_Step_Candidates(GRASS_PLANT_STEP, uint32_t(1 + band.Walls.size())), SCATTER_CANDIDATE_STEP);
			while (!band.Walls.empty() && !Scatter_Cursor_Done(band.Cursor) && !(paused = pause())) {
				work += Scatter_Band_Step(g, band.Walls, band.Random, band.Cursor, band_step, band.Items);
			}
			if (paused) {
				break;
			}
			band.InGround = false;
			++band.Next;
		}
		const double ms = step_ms();
		s.Spent += ms;
		band.Ms += ms;
		if (paused) {
			break;
		}
		if (log_bands) {
			Log("Scatter: %zu instances at the foot of %s's walls on %zu ground triangles, %.2f ms%c", band.Items.size(), band.Name.c_str(), band.Grounds.size(), band.Ms, 10);
		}
		Scatter_Store(band.Items, band.Random);
		s.Bands.erase(s.Bands.begin());
	}
	for (size_t i = 0; i < GrassDraws.size(); ++i) {
		const GrassDraw &draw = GrassDraws[i];
		if (draw.Blend || draw.UvOffset == 0 || draw.Ground == nullptr || draw.Ground->Tiberium ||
			!(draw.Ground->Detail > 0.0f || draw.Type >= 0) || s.Used >= SCATTER_MAX_INSTANCES || (draw.Lit && draw.Lighting == nullptr)) {
			continue;
		}
		ScatterSurface &surface = s.Surfaces[draw.Key];
		if (surface.Done) {
			continue;
		}
		if (!Grass_Plant_May_Start(s.Spent, budget)) {
			break;		// on in the next frame
		}
		// The pictures blended over it colour the instances: sand or gravel painted over soil (Islands, Field), ice over
		// snowy rock (C&C_Glacier_Flying). Such a layer is a later pass over the same vertices, with the same indices or
		// its own copy of them (then not the same Key). Not grass or tiberium layers (Scatter_Layer_Colours).
		size_t picked[SCATTER_MAX_LAYERS];
		int top_count = 0;
		for (size_t m = i + 1; m < GrassDraws.size(); ++m) {
			const GrassDraw &layer = GrassDraws[m];
			if (Scatter_Layer_Colours(layer.Type, layer.Ground != nullptr && layer.Ground->Tiberium) && Scatter_Same_Triangles(draw, layer)) {
				Scatter_Keep_Layer(picked, top_count, m);
			}
		}
		const GrassDraw *tops[SCATTER_MAX_LAYERS] = {};
		for (int k = 0; k < top_count; ++k) {
			tops[k] = &GrassDraws[picked[k]];
		}
		static const bool log_layers = getenv("OPENW3D_GROUND_CLUTTER_LOG") != nullptr;
		if (log_layers && surface.Next == 0 && !surface.InTriangle) {
			const ScatterPicture &base = Scatter_Picture(s, draw.Ground);
			Log("Scatter ground: %s (tile %d, mean %.2f %.2f %.2f, rock %.2f), %d layers%c", draw.Ground->Name.c_str(), base.Tile, base.Mean[0], base.Mean[1],
				base.Mean[2], draw.Ground->Rock.Rock, top_count, 10);
			for (int k = 0; k < top_count; ++k) {
				const ScatterPicture &top = Scatter_Picture(s, tops[k]->Ground);
				Log("  layer %s (tile %d, mean %.2f %.2f %.2f), alpha offset %u%c", tops[k]->Ground->Name.c_str(), top.Tile, top.Mean[0], top.Mean[1], top.Mean[2],
					Scatter_Layer_Alpha_Offset(tops[k]->Lit, tops[k]->VertexColorOffset, tops[k]->ColorOffset), 10);
			}
		}
		Scatter_Plant_Surface(surface, draw, tops, top_count);
	}
	return !s.Cells.empty();
}

// Inside the grass pass: the cells in view, one indirect draw per kind.
// First the contact shadows (shadow_pipeline, blended onto the ground; skipped without it), then the chips over them.
void Device::Scatter_Draw(VkCommandBuffer cmd, VkPipeline pipeline, VkPipeline shadow_pipeline, VkDeviceSize frame_offset, VkDeviceSize frame_size,
	const VkDescriptorImageInfo &shadow_map, const VkDescriptorBufferInfo &shadow_state, const float eye[3], const D3DMATRIX &v, const D3DMATRIX &proj)
{
	ScatterState &s = *Scatter;
	if (s.Buffer == VK_NULL_HANDLE || pipeline == VK_NULL_HANDLE) {
		return;
	}
	static const bool log_scatter = getenv("OPENW3D_GROUND_CLUTTER_LOG") != nullptr;
	const auto start = std::chrono::steady_clock::now();
	const float side_x = std::sqrt(1.0f + proj.m[0][0] * proj.m[0][0]), side_y = std::sqrt(1.0f + proj.m[1][1] * proj.m[1][1]);
	uint64_t drawn = 0;
	for (auto &commands : s.Commands) {
		commands.clear();
	}
	for (const ScatterState::Cell &cell : s.Cells) {
		const float d[3] = { cell.Centre[0] - eye[0], cell.Centre[1] - eye[1], cell.Centre[2] - eye[2] };
		const float distance = std::max(std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) - cell.Radius, 0.0f);
		if (distance >= SCATTER_DISTANCE) {
			continue;
		}
		float c[3];
		for (int k = 0; k < 3; ++k) {
			c[k] = cell.Centre[0] * v.m[0][k] + cell.Centre[1] * v.m[1][k] + cell.Centre[2] * v.m[2][k] + v.m[3][k];
		}
		const float ahead = c[2] * proj.m[2][3];		// W3D's camera looks along -z
		if (ahead < -cell.Radius || std::fabs(c[0] * proj.m[0][0]) > ahead + cell.Radius * side_x ||
			std::fabs(c[1] * proj.m[1][1]) > ahead + cell.Radius * side_y) {
			continue;
		}
		const float keep = distance <= SCATTER_FULL ? 1.0f : std::pow(SCATTER_FULL / distance, 1.2f);
		const uint32_t count = std::min(cell.Count, uint32_t(std::ceil(float(cell.Count) * keep * 1.15f)));
		if (count == 0) {
			continue;
		}
		s.Commands[cell.Kind].push_back({ SCATTER_VERTICES[cell.Kind], count, 0, cell.First });
		drawn += count;
	}
	// The contact shadows: every instance in view, one flat spot each (SCATTER_SHADOW_VERTICES).
	s.ShadowCommands.clear();
	if (shadow_pipeline != VK_NULL_HANDLE) {
		for (const auto &commands : s.Commands) {
			for (VkDrawIndirectCommand command : commands) {
				command.vertexCount = SCATTER_SHADOW_VERTICES;
				s.ShadowCommands.push_back(command);
			}
		}
	}
	const size_t total = s.Commands[0].size() + s.Commands[1].size() + s.ShadowCommands.size();
	VkDeviceSize offset = 0;
	uint8_t *ring = total > 0 && MultiDrawIndirect ? Allocate_Ring(total * sizeof(VkDrawIndirectCommand), 16, offset) : nullptr;
	const bool timed = log_scatter && s.Queries != VK_NULL_HANDLE;
	uint64_t calls = 0;
	if (total > 0) {
		if (timed) {
			// (reset before the pass began: Scatter_Before_Pass)
			vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s.Queries, 2 * FrameIndex);
		}
		// Without the detail atlas (not uploaded yet) the chips are drawn plain (push w = 0).
		const bool detail = s.Detail.View != VK_NULL_HANDLE;
		const VkDescriptorBufferInfo buffer_info = { Frames[FrameIndex].Ring, frame_offset, frame_size };
		const VkDescriptorImageInfo detail_info = { GrassSampler, detail ? s.Detail.View : DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };
		// Chips on displaced rock move out with it (td-3972f5, scatter.vert): the relief, the height (0 while displacement
		// is not effective or the relief is not up yet), the near share and the far cut-off and segment size of the rock
		// draws (ffp_disp.tese's specialization constants).
		const VkImageView relief = Rock_Map_View();
		const bool displaced = relief != VK_NULL_HANDLE && vkrhi::Displace_Effective(Displace.On, BumpStrength > 0.0f, DispControlShader != VK_NULL_HANDLE);
		const VkDescriptorImageInfo relief_info = { GrassSampler, displaced ? relief : DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };
		const float rock[4] = { displaced ? float(Displace_Height_Now()) * 0.01f : 0.0f, Displace_Near_Share(), Displace.FarMetres, Displace.PixelsPerSegment };
		VkWriteDescriptorSet writes[5] = {};
		writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &buffer_info, nullptr };
		writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shadow_map, nullptr, nullptr };
		writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 4, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &shadow_state, nullptr };
		writes[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &detail_info, nullptr, nullptr };
		writes[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 6, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &relief_info, nullptr, nullptr };
		const VkDeviceSize zero = 0;
		VkDeviceSize at = offset;
		auto draw = [&](const std::vector<VkDrawIndirectCommand> &commands) {
			if (ring != nullptr) {
				memcpy(ring + (at - offset), commands.data(), commands.size() * sizeof(VkDrawIndirectCommand));
				vkCmdDrawIndirect(cmd, Frames[FrameIndex].Ring, at, uint32_t(commands.size()), sizeof(VkDrawIndirectCommand));
				at += commands.size() * sizeof(VkDrawIndirectCommand);
				++calls;
			} else {
				for (const VkDrawIndirectCommand &command : commands) {
					vkCmdDraw(cmd, command.vertexCount, command.instanceCount, command.firstVertex, command.firstInstance);
					++calls;
				}
			}
		};
		if (!s.ShadowCommands.empty()) {
			vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, shadow_pipeline);
			vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, GrassLayout, 0, 5, writes);
			vkCmdBindVertexBuffers(cmd, 0, 1, &s.Buffer, &zero);
			// Rock and rubble alike: the spot's size comes from the kind's shape (scatter.vert), kind per instance is
			// not known here, so both draw as rock-sized spots (rubble is about as large).
			const float push[12] = { 1.0f, 0.0f, 1.0f, 0.0f, 0, 0, 0, 0, rock[0], rock[1], rock[2], rock[3] };
			vkCmdPushConstants(cmd, GrassLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), push);
			draw(s.ShadowCommands);
		}
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
		vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, GrassLayout, 0, 5, writes);
		vkCmdBindVertexBuffers(cmd, 0, 1, &s.Buffer, &zero);
		for (int kind = 0; kind < 2; ++kind) {
			const std::vector<VkDrawIndirectCommand> &commands = s.Commands[kind];
			if (commands.empty()) {
				continue;
			}
			const float push[12] = { 1.0f, float(kind), 0.0f, detail ? 1.0f : 0.0f, 0, 0, 0, 0, rock[0], rock[1], rock[2], rock[3] };
			vkCmdPushConstants(cmd, GrassLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), push);
			draw(commands);
		}
		if (timed) {
			vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, s.Queries, 2 * FrameIndex + 1);
			s.QueryWritten[FrameIndex] = true;
		}
	}
	s.CpuMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	s.Drawn += drawn;
	s.DrawCalls += calls;
	if (timed && ++s.Logged == 60) {
		Log("Scatter: %zu instances in %zu cells, %zu walls; per frame %.0f drawn in %.1f draws, CPU %.3f ms (cull and record), GPU %.3f ms at %ux%u%c",
			s.Used, s.Cells.size(), s.Walls.size(), double(s.Drawn) / 60.0, double(s.DrawCalls) / 60.0, s.CpuMs / 60.0, s.GpuMs / 60.0,
			SceneColor.Width, SceneColor.Height, 10);
		s.Logged = 0;
		s.Drawn = s.DrawCalls = 0;
		s.CpuMs = s.GpuMs = 0.0;
	}
}

// Before the grass pass begins (no query reset inside a render pass): the chip detail atlas goes up when it changed.
void Device::Scatter_Before_Pass(VkCommandBuffer cmd)
{
	static const bool log_scatter = getenv("OPENW3D_GROUND_CLUTTER_LOG") != nullptr;
	if (Scatter == nullptr) {
		return;
	}
	ScatterState &s = *Scatter;
	if (!s.DetailPending.empty()) {
		if (s.Detail.Image == VK_NULL_HANDLE) {
			Create_Image(s.Detail, VK_FORMAT_B8G8R8A8_UNORM, SCATTER_DETAIL_COLUMNS * SCATTER_DETAIL_SIZE, SCATTER_DETAIL_ROWS * SCATTER_DETAIL_SIZE, 1,
				VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
		}
		const VkDeviceSize bytes = VkDeviceSize(SCATTER_DETAIL_SIZE) * SCATTER_DETAIL_SIZE * 4;
		for (const auto &pending : s.DetailPending) {
			VkBuffer buffer = VK_NULL_HANDLE;
			VkDeviceSize offset = 0;
			uint8_t *staging = s.Detail.Image != VK_NULL_HANDLE ? Allocate_Staging(bytes, buffer, offset) : nullptr;
			if (staging == nullptr) {
				break;
			}
			memcpy(staging, pending.second.data(), size_t(bytes));		// A8R8G8B8 in memory is B8G8R8A8
			unsigned x = 0, y = 0;
			Scatter_Detail_Tile_Origin(pending.first, x, y);
			VkBufferImageCopy copy = {};
			copy.bufferOffset = offset;
			copy.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
			copy.imageOffset = { int32_t(x), int32_t(y), 0 };
			copy.imageExtent = { SCATTER_DETAIL_SIZE, SCATTER_DETAIL_SIZE, 1 };
			// Allocate_Staging may have flushed; record into the (possibly reopened) current frame (as Upload_Level).
			Native_Access(&s.Detail, true);
			VkCommandBuffer upload = Frames[FrameIndex].Upload;
			Init_Layout(upload, s.Detail);
			vkCmdCopyBufferToImage(upload, buffer, s.Detail.Image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
			Frames[FrameIndex].HasUploads = true;
		}
		s.DetailPending.clear();
	}
	if (!log_scatter) {
		return;
	}
	if (Scatter->Queries == VK_NULL_HANDLE) {
		VkQueryPoolCreateInfo query_info = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
		query_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
		query_info.queryCount = 2 * FRAME_COUNT;
		vkCreateQueryPool(Dev, &query_info, nullptr, &Scatter->Queries);
	}
	if (Scatter->QueryWritten[FrameIndex]) {
		// Read last use of this frame's pair before it is reset.
		uint64_t ticks[2] = {};
		if (vkGetQueryPoolResults(Dev, Scatter->Queries, 2 * FrameIndex, 2, sizeof(ticks), ticks, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
			Scatter->GpuMs += double(ticks[1] - ticks[0]) * Ctx->Properties.limits.timestampPeriod * 1e-6;
		}
		Scatter->QueryWritten[FrameIndex] = false;
	}
	vkCmdResetQueryPool(cmd, Scatter->Queries, 2 * FrameIndex, 2);
}

} // namespace vkrhi
