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
** Procedural scatter (geometry probe, experimental; OPENW3D_GEO_SCATTER=1, off by default; needs grass on).
**
** Small rocks and rubble made in scatter.vert from a seed, no map data. Rides on the grass system: the static level
** draws it records (Grass_Record_Draw) are the ground and the walls.
**   - Scatter_Add_Walls: steep triangles of a static draw seen for the first time are walls (pictures of concrete,
**     brick, metal: anything that is not soil, foliage, water, glow or tiberium) or cliffs (Texture::Rock), in a grid of
**     SCATTER_WALL_CELL metres.
**   - Scatter_Plant: ground draws (soil and rock pictures, Texture::Detail > 0, and grass) are scattered once, within
**     a CPU budget per frame (vk_grass_budget.h, as grass; a large triangle pauses inside, ScatterCursor): small rocks
**     on rock ground, a few on soil, more in the band at the foot of a cliff; rubble in the band at the foot of a wall
**     (vk_scatter_place.h), coloured from the wall's picture. Not under floors and roads (the grass cover). The colour
**     is the picture under them (a small CPU copy, Scatter_Picture) times the ground's baked light, so the draw needs
**     no texture.
**   - Scatter_Draw: all instances live in one write-once buffer, in cells of SCATTER_CELL metres per kind; the cells
**     in view go into one indirect draw per kind (two draws a frame), inside the grass pass (same attachments: the
**     height above the ground lets the ray traced lighting light them like the ground below).
** Not in collision, not in the ray tracing scene.
*/

#include "vk_device.h"
#include "vk_grass_budget.h"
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
const size_t SCATTER_MAX_INSTANCES = 600000;	// 32 bytes each
const float SCATTER_DISTANCE = 60.0f;			// metres: none beyond
const float SCATTER_FULL = 18.0f;				// metres: all within, then thinning out
const uint32_t SCATTER_VERTICES[2] = { 60, 36 };	// rock, rubble (scatter.vert)
const double SCATTER_PLANT_BUDGET_MS = 1.0;		// per frame (OPENW3D_GEO_SCATTER_PLANT_MS)
// Most candidates between looks at the clock inside one ground triangle: each also tests the floors and roads in its
// cover cell (work counted after the step), which can be many.
const uint32_t SCATTER_CANDIDATE_STEP = 64;

// Instances per square metre, relative to OPENW3D_GEO_SCATTER_DENSITY.
const float DENSITY_ROCK_GROUND = 1.0f;
const float DENSITY_SOIL = 0.12f;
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


}

struct ScatterItem { Device::GrassTuft Tuft; int Kind; };
struct ScatterPicture { unsigned W = 0, H = 0; std::vector<uint32_t> Argb; float Mean[3] = { 0.5f, 0.5f, 0.5f }; };
struct ScatterGround { float P[9], N[3], Uv[6], Light[9]; const ScatterPicture *Pic; };	// a ground triangle, for bands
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
	float Density = 4.0f;			// OPENW3D_GEO_SCATTER_DENSITY, per square metre on rock ground
	float PlantBudget = float(SCATTER_PLANT_BUDGET_MS);
	bool PlantBudgetFromEnv = false;
	VkBuffer Buffer = VK_NULL_HANDLE;
	VmaAllocation Allocation = nullptr;
	uint8_t *Mapped = nullptr;
	size_t Used = 0;				// instances stored
	struct Cell { float Centre[3]; float Radius; uint32_t First, Count; int Kind; };
	std::vector<Cell> Cells;
	struct Wall { float P[9]; bool Rock; uint8_t Color[3]; };
	std::vector<Wall> Walls;
	std::unordered_map<int64_t, std::vector<uint32_t>> WallCells;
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
};

namespace {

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
	UINT level = 0;
	D3DSURFACE_DESC desc = {};
	while (level + 1 < texture->Levels && SUCCEEDED(texture->GetLevelDesc(level, &desc)) && desc.Width > 64 && desc.Height > 64) {
		++level;
	}
	CpuImage src;
	if (!texture->Get_Level_Image(level, src) || src.Width == 0 || src.Height == 0) {
		return picture;
	}
	std::vector<uint32_t> argb(size_t(src.Width) * src.Height);
	const CpuImage dst = { D3DFMT_A8R8G8B8, src.Width, src.Height, src.Width * 4, reinterpret_cast<uint8_t *>(argb.data()) };
	if (FAILED(Load_Image_From_Image(dst, nullptr, src, nullptr, RHI_FILTER_NONE, 0))) {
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
	picture.W = src.Width;
	picture.H = src.Height;
	picture.Argb.swap(argb);
	return picture;
}

}

void Device::Create_Scatter(void)
{
	const char *on = getenv("OPENW3D_GEO_SCATTER");
	if (on == nullptr || atoi(on) == 0 || Scatter != nullptr) {
		return;
	}
	Scatter = new ScatterState;
	if (const char *density = getenv("OPENW3D_GEO_SCATTER_DENSITY")) {
		Scatter->Density = std::min(std::max(float(atof(density)), 0.1f), 40.0f);
	}
	if (const char *budget = getenv("OPENW3D_GEO_SCATTER_PLANT_MS")) {
		Scatter->PlantBudget = std::min(std::max(float(atof(budget)), 0.0f), 1000.0f);
		Scatter->PlantBudgetFromEnv = true;
	}
	Log("Scatter (geometry probe): on, %.1f per square metre on rock ground, up to %.0f m, %s%c", Scatter->Density, SCATTER_DISTANCE,
		MultiDrawIndirect ? "one indirect draw per kind" : "no multi-draw indirect: a draw per cell", 10);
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
	Scatter->Ground.clear();
	Scatter->Bands.clear();
	Scatter->GroundCells.clear();
	Scatter->Surfaces.clear();
	Scatter->Pictures.clear();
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
	delete Scatter;
	Scatter = nullptr;
}

// Steep triangles of a static draw seen for the first time: walls (rubble at their foot) and cliffs (rocks).
void Device::Scatter_Add_Walls(const GrassDraw &draw)
{
	if (Scatter == nullptr || draw.Ground == nullptr) {
		return;
	}
	const bool rock = draw.Ground->Rock.Rock;
	static const bool log_scatter = getenv("OPENW3D_GEO_SCATTER_LOG") != nullptr;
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

// One instance at 'point' (barycentric 'b') on a ground triangle, unless it lies under a floor or road. Returns the
// floors and roads tested (work).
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
	float color[3] = { picture.Mean[0], picture.Mean[1], picture.Mean[2] };
	if (!picture.Argb.empty()) {
		const float fu = uv[0] - std::floor(uv[0]), fv = uv[1] - std::floor(uv[1]);
		const uint32_t c = picture.Argb[size_t(std::min(unsigned(fv * float(picture.H)), picture.H - 1)) * picture.W + std::min(unsigned(fu * float(picture.W)), picture.W - 1)];
		// Half the texel, half the picture's mean: a single texel is noisy at this size.
		color[0] = 0.5f * color[0] + 0.5f * float((c >> 16) & 0xFF) / 255.0f;
		color[1] = 0.5f * color[1] + 0.5f * float((c >> 8) & 0xFF) / 255.0f;
		color[2] = 0.5f * color[2] + 0.5f * float(c & 0xFF) / 255.0f;
	}
	if (wall_color != nullptr) {		// rubble: what fell from the wall, lying on this ground
		for (int c = 0; c < 3; ++c) {
			color[c] = 0.7f * float(wall_color[c]) / 255.0f + 0.3f * color[c];
		}
	}
	memcpy(tuft.position, point, 12);
	tuft.uv[0] = uv[0];
	tuft.uv[1] = uv[1];
	for (int c = 0; c < 3; ++c) {
		tuft.normal[c] = int8_t(std::lround(g.N[c] * 127.0f));
	}
	uint32_t packed = 0xFF000000u;
	for (int c = 0; c < 3; ++c) {
		// D3DCOLOR order (B8G8R8A8 in the vertex format): red in bits 16..23.
		const uint32_t v = uint32_t(std::lround(std::min(std::max(color[c] * light[c], 0.0f), 1.0f) * 255.0f));
		packed |= v << (16 - 8 * c);
	}
	tuft.color = packed;
	tuft.seed = uint16_t(Scatter_Next(random) >> 8);
	item.Kind = kind;
	out.push_back(item);
	return tests;
}

// Scatters one ground draw, in steps within the frame's planting budget; true once complete.
bool Device::Scatter_Plant_Surface(ScatterSurface &surface, const GrassDraw &draw)
{
	ScatterState &s = *Scatter;
	const auto start = std::chrono::steady_clock::now();
	auto step_ms = [&start]() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(); };
	const double budget = Grass_Plant_Budget(s.PlantBudget, s.PlantBudgetFromEnv, GrassPlantAtOnce);
	if (surface.Random == 0) {
		surface.Random = uint32_t(draw.Key ^ (draw.Key >> 32)) | 1u;
	}
	const bool rock_ground = draw.Ground->Rock.Rock;
	const bool grass = draw.Type >= 0;
	const float base_density = s.Density * (grass ? 0.0f : rock_ground ? DENSITY_ROCK_GROUND : DENSITY_SOIL);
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
				for (int c = 0; c < 3; ++c) {
					g.Light[k * 3 + c] = draw.ColorOffset != 0 ? float(vertex_of[k][draw.ColorOffset + c]) / 255.0f : 1.0f;
				}
			}
			g.Pic = &picture;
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
	static const bool log_scatter = getenv("OPENW3D_GEO_SCATTER_LOG") != nullptr;
	if (log_scatter) {
		size_t kinds[2] = {};
		for (const ScatterItem &item : surface.Items) {
			++kinds[item.Kind];
		}
		Log("Scatter: %s planted in %.2f ms: %zu rocks, %zu rubble (%zu instances in all, %zu walls)%c", draw.Ground->Name.c_str(), surface.Ms,
			kinds[0], kinds[1], s.Used, s.Walls.size(), 10);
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
		if (!Create_Static_Buffer(SCATTER_MAX_INSTANCES * sizeof(GrassTuft), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT, 0, STATIC_GRASS, s.Buffer, s.Allocation, s.Mapped)) {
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
	GrassTuft *out = reinterpret_cast<GrassTuft *>(s.Mapped);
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
				GrassTuft tuft = items[entry.second[i]].Tuft;
				tuft.rank = uint16_t(uint64_t(i) * 65535u / count);
				out[s.Used++] = tuft;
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
	vmaFlushAllocation(Allocator, s.Allocation, VkDeviceSize(begin * sizeof(GrassTuft)), VkDeviceSize((s.Used - begin) * sizeof(GrassTuft)));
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
		static const bool log_scatter = getenv("OPENW3D_GEO_SCATTER_LOG") != nullptr;
		if (log_scatter && s.Spent > 0.0) {
			Log("Scatter: planting took %.2f ms in frame %llu%c", s.Spent, (unsigned long long)s.SpentFrame, 10);
		}
		s.SpentFrame = FrameNumber;
		s.Spent = 0.0;
	}
	const double budget = Grass_Plant_Budget(s.PlantBudget, s.PlantBudgetFromEnv, GrassPlantAtOnce);
	static const bool log_bands = getenv("OPENW3D_GEO_SCATTER_LOG") != nullptr;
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
	for (const GrassDraw &draw : GrassDraws) {
		if (draw.Blend || draw.UvOffset == 0 || draw.Ground == nullptr || draw.Ground->Tiberium ||
			!(draw.Ground->Detail > 0.0f || draw.Type >= 0) || s.Used >= SCATTER_MAX_INSTANCES) {
			continue;
		}
		ScatterSurface &surface = s.Surfaces[draw.Key];
		if (surface.Done) {
			continue;
		}
		if (!Grass_Plant_May_Start(s.Spent, budget)) {
			break;		// on in the next frame
		}
		Scatter_Plant_Surface(surface, draw);
	}
	return !s.Cells.empty();
}

// Inside the grass pass: the cells in view, one indirect draw per kind.
void Device::Scatter_Draw(VkCommandBuffer cmd, VkPipeline pipeline, VkDeviceSize frame_offset, VkDeviceSize frame_size, const float eye[3], const D3DMATRIX &v, const D3DMATRIX &proj)
{
	ScatterState &s = *Scatter;
	if (s.Buffer == VK_NULL_HANDLE || pipeline == VK_NULL_HANDLE) {
		return;
	}
	static const bool log_scatter = getenv("OPENW3D_GEO_SCATTER_LOG") != nullptr;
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
	const size_t total = s.Commands[0].size() + s.Commands[1].size();
	VkDeviceSize offset = 0;
	uint8_t *ring = total > 0 && MultiDrawIndirect ? Allocate_Ring(total * sizeof(VkDrawIndirectCommand), 16, offset) : nullptr;
	const bool timed = log_scatter && s.Queries != VK_NULL_HANDLE;
	uint64_t calls = 0;
	if (total > 0) {
		if (timed) {
			// (reset before the pass began: Scatter_Before_Pass)
			vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, s.Queries, 2 * FrameIndex);
		}
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
		const VkDescriptorBufferInfo buffer_info = { Frames[FrameIndex].Ring, frame_offset, frame_size };
		VkWriteDescriptorSet write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &buffer_info, nullptr };
		vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, GrassLayout, 0, 1, &write);
		const VkDeviceSize zero = 0;
		vkCmdBindVertexBuffers(cmd, 0, 1, &s.Buffer, &zero);
		VkDeviceSize at = offset;
		for (int kind = 0; kind < 2; ++kind) {
			const std::vector<VkDrawIndirectCommand> &commands = s.Commands[kind];
			if (commands.empty()) {
				continue;
			}
			const float push[8] = { 1.0f, float(kind), 0, 0, 0, 0, 0, 0 };
			vkCmdPushConstants(cmd, GrassLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(push), push);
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

// Before the grass pass begins (no query reset inside a render pass).
void Device::Scatter_Before_Pass(VkCommandBuffer cmd)
{
	static const bool log_scatter = getenv("OPENW3D_GEO_SCATTER_LOG") != nullptr;
	if (Scatter == nullptr || !log_scatter) {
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
