#pragma once

// Ground clutter (RhiEnhancement::GROUND_CLUTTER, vk_scatter.cpp): where small rocks and rubble go, and how big they are. Pure
// placement helpers on world-space triangles (9 floats: three corners x, y, z; z is up), deterministic for one seed.
// Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vkrhi {

constexpr float SCATTER_MIN_UP = 0.72f;			// ground: normal.z at least this (about 44 degrees); steeper carries nothing
constexpr float SCATTER_WALL_UP = 0.6f;		// walls: |normal.z| below this (leaning walls of Nod buildings too)
constexpr float SCATTER_WALL_BAND = 1.5f;		// metres from a wall in which rubble lies

inline uint32_t Scatter_Next(uint32_t &state)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;
	return state;
}

inline float Scatter_Unit(uint32_t &state)
{
	return float(Scatter_Next(state) >> 8) / 16777216.0f;
}

// The triangle's unit normal and area; false for a degenerate one.
inline bool Scatter_Normal(const float *t, float n[3], float &area)
{
	const float e[3] = { t[3] - t[0], t[4] - t[1], t[5] - t[2] }, f[3] = { t[6] - t[0], t[7] - t[1], t[8] - t[2] };
	n[0] = e[1] * f[2] - e[2] * f[1];
	n[1] = e[2] * f[0] - e[0] * f[2];
	n[2] = e[0] * f[1] - e[1] * f[0];
	const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (!(length > 1e-6f) || !std::isfinite(length)) {
		return false;
	}
	for (int c = 0; c < 3; ++c) {
		n[c] /= length;
	}
	area = length * 0.5f;
	return true;
}

// Ground that can carry scatter (either winding: level meshes face up or down depending on how they were built).
inline bool Scatter_Is_Ground(const float n[3], float min_up = SCATTER_MIN_UP)
{
	return std::fabs(n[2]) >= min_up;
}

// A wall: steep, rubble lies at its foot.
inline bool Scatter_Is_Wall(const float n[3])
{
	return std::fabs(n[2]) < SCATTER_WALL_UP;
}

// How many instances a triangle of 'area' square metres gets at 'density' per square metre: the whole part, plus one
// more with the chance of the rest, so the expected count is exact.
inline uint32_t Scatter_Count(float area, float density, uint32_t &random)
{
	const float wanted = std::max(area * density, 0.0f);
	return uint32_t(wanted) + (Scatter_Unit(random) < wanted - std::floor(wanted) ? 1u : 0u);
}

// A uniformly random point on the triangle; 'b' gets its barycentric weights (of corners 0, 1, 2).
inline void Scatter_Point(const float *t, uint32_t &random, float out[3], float b[3])
{
	float u = Scatter_Unit(random), v = Scatter_Unit(random);
	if (u + v > 1.0f) {
		u = 1.0f - u;
		v = 1.0f - v;
	}
	b[0] = 1.0f - u - v;
	b[1] = u;
	b[2] = v;
	for (int c = 0; c < 3; ++c) {
		out[c] = b[0] * t[c] + b[1] * t[3 + c] + b[2] * t[6 + c];
	}
}

// The point of a triangle closest to a point in 3D (Ericson, Real-Time Collision Detection 5.1.5), into 'q'.
inline void Scatter_Closest_Point_Triangle(const float *p, const float *t, float q[3])
{
	auto sub = [](const float *a, const float *b, float *o) { o[0] = a[0] - b[0]; o[1] = a[1] - b[1]; o[2] = a[2] - b[2]; };
	auto dot = [](const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
	const float *a = t, *b = t + 3, *c = t + 6;
	float ab[3], ac[3], ap[3], bp[3], cp[3];
	sub(b, a, ab);
	sub(c, a, ac);
	sub(p, a, ap);
	auto at = [&](float v, float w) {
		for (int k = 0; k < 3; ++k) q[k] = a[k] + ab[k] * v + ac[k] * w;
	};
	const float d1 = dot(ab, ap), d2 = dot(ac, ap);
	if (d1 <= 0.0f && d2 <= 0.0f) return at(0.0f, 0.0f);
	sub(p, b, bp);
	const float d3 = dot(ab, bp), d4 = dot(ac, bp);
	if (d3 >= 0.0f && d4 <= d3) return at(1.0f, 0.0f);
	const float vc = d1 * d4 - d3 * d2;
	if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) return at(d1 / (d1 - d3), 0.0f);
	sub(p, c, cp);
	const float d5 = dot(ab, cp), d6 = dot(ac, cp);
	if (d6 >= 0.0f && d5 <= d6) return at(0.0f, 1.0f);
	const float vb = d5 * d2 - d1 * d6;
	if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) return at(0.0f, d2 / (d2 - d6));
	const float va = d3 * d6 - d5 * d4;
	if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
		const float w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
		return at(1.0f - w, w);
	}
	const float denom = 1.0f / (va + vb + vc);
	at(vb * denom, vc * denom);
}

// Distance from a point to a triangle in 3D.
inline float Scatter_Point_Triangle_Distance(const float *p, const float *t)
{
	float q[3];
	Scatter_Closest_Point_Triangle(p, t, q);
	const float d[3] = { p[0] - q[0], p[1] - q[1], p[2] - q[2] };
	return std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
}

// Is a ground point in the band at the foot of a wall triangle? A wall that hangs above the point (its lowest corner
// more than the band higher) does not count: nothing falls from an overhang onto ground far below in this probe.
inline bool Scatter_Near_Wall(const float *point, const float *wall, float band = SCATTER_WALL_BAND)
{
	const float low = std::min(wall[2], std::min(wall[5], wall[8]));
	if (low > point[2] + band) {
		return false;
	}
	return Scatter_Point_Triangle_Distance(point, wall) <= band;
}

constexpr float SCATTER_STRIP_REACH = 1.0f;		// metres: walls this near on opposite sides of a point make a narrow strip
constexpr float SCATTER_DROP_HEIGHT = 0.5f;		// a wall that drops away reaches at least this far below the ground
constexpr float SCATTER_DROP_TOP = 0.2f;			// and rises no more than this above it, near the point

// Does a wall drop away below a ground point (the side of a ledge or of a thin fin, not a wall rising from the
// ground)? Its part within SCATTER_STRIP_REACH of the point (seen from above: the triangle clipped to a square around
// it) rises at most SCATTER_DROP_TOP above the ground's plane ('normal': the ground's unit normal, facing up) and
// reaches SCATTER_DROP_HEIGHT below it. Heights along the normal, so a sloped top edge that runs in the ground's plane
// counts as level. A wall rising from the ground has its part near the point above the ground, whatever its lean and
// also when it is sunk into the terrain.
inline bool Scatter_Wall_Drops(const float *point, const float *normal, const float *wall)
{
	float poly[2][9][3];
	int count = 3, cur = 0;
	for (int k = 0; k < 3; ++k) {
		for (int c = 0; c < 3; ++c) {
			poly[0][k][c] = wall[k * 3 + c];
		}
	}
	// Sutherland-Hodgman against x >= px - r, x <= px + r, y >= py - r, y <= py + r.
	for (int plane = 0; plane < 4 && count > 0; ++plane) {
		const int axis = plane / 2;
		const float sign = (plane & 1) ? -1.0f : 1.0f, limit = point[axis] - sign * SCATTER_STRIP_REACH;
		auto inside = [&](const float *v) { return sign * (v[axis] - limit); };
		int out = 0;
		for (int i = 0; i < count; ++i) {
			const float *v = poly[cur][i], *w = poly[cur][(i + 1) % count];
			const float dv = inside(v), dw = inside(w);
			if (dv >= 0.0f) {
				for (int c = 0; c < 3; ++c) poly[1 - cur][out][c] = v[c];
				++out;
			}
			if ((dv >= 0.0f) != (dw >= 0.0f)) {
				const float t = dv / (dv - dw);
				for (int c = 0; c < 3; ++c) poly[1 - cur][out][c] = v[c] + (w[c] - v[c]) * t;
				++out;
			}
		}
		count = out;
		cur = 1 - cur;
	}
	if (count == 0) {
		return false;
	}
	float top = -1e30f, bottom = 1e30f;
	for (int i = 0; i < count; ++i) {
		const float *v = poly[cur][i];
		const float h = (v[0] - point[0]) * normal[0] + (v[1] - point[1]) * normal[1] + (v[2] - point[2]) * normal[2];
		top = std::max(top, h);
		bottom = std::min(bottom, h);
	}
	return top <= SCATTER_DROP_TOP && bottom <= -SCATTER_DROP_HEIGHT;
}

// Is a ground point on a narrow strip, where clutter reads as floating rather than lying on the ground (C&C_Glacier_Flying:
// the sloped top of a thin rock fin, 0.85 m wide and up to 8 m high, seen from the cave floor)? Within
// SCATTER_STRIP_REACH there is a wall that drops away on one side and another wall, dropping or rising, on the opposite
// side (more than 120 degrees apart seen from above), and no wall rising on the drop's side. A cliff's top edge, a wall's foot, a corridor between two walls
// and a cliff top's corner are not strips. 'for_each_wall(visit)' calls visit(const float *wall) for each wall near
// the point; at most 16 walls in reach are looked at. 'normal': the ground's unit normal at the point, facing up.
template <typename ForEachWall>
inline bool Scatter_On_Strip(const float *point, const float *normal, ForEachWall for_each_wall)
{
	float dir[16][2];
	bool drops[16];
	int count = 0;
	for_each_wall([&](const float *wall) {
		if (count >= 16 || !Scatter_Near_Wall(point, wall, SCATTER_STRIP_REACH)) {
			return;
		}
		float q[3];
		Scatter_Closest_Point_Triangle(point, wall, q);
		const float dx = q[0] - point[0], dy = q[1] - point[1], length = std::sqrt(dx * dx + dy * dy);
		if (!(length > 1e-3f)) {
			return;		// right at the wall: no side to tell
		}
		dir[count][0] = dx / length;
		dir[count][1] = dy / length;
		drops[count] = Scatter_Wall_Drops(point, normal, wall);
		++count;
	});
	// A drop counts unless a wall on the same side rises (a wall split into a strip below the ground and the part above).
	bool side_drops[16];
	for (int i = 0; i < count; ++i) {
		side_drops[i] = drops[i];
		for (int j = 0; side_drops[i] && j < count; ++j) {
			if (!drops[j] && dir[i][0] * dir[j][0] + dir[i][1] * dir[j][1] > 0.7f) {
				side_drops[i] = false;
			}
		}
	}
	for (int i = 0; i < count; ++i) {
		for (int j = 0; side_drops[i] && j < count; ++j) {
			if (dir[i][0] * dir[j][0] + dir[i][1] * dir[j][1] < -0.5f) {
				return true;
			}
		}
	}
	return false;
}

// Where one triangle's scatter stands when it is done in steps: how many candidates it gets (drawn first, as at once)
// and how many are done. A large terrain triangle in the band at a wall's foot can take milliseconds (candidates times
// walls tested), so planting pauses inside it and carries on in the next frame.
struct ScatterCursor
{
	bool Started = false;
	uint32_t Count = 0;
	uint32_t Next = 0;
};

inline bool Scatter_Cursor_Done(const ScatterCursor &cursor)
{
	return cursor.Started && cursor.Next >= cursor.Count;
}

// Candidates per step when each costs 'weight' work units (1 plus the walls tested), so a step stays near 'step' units;
// at least one.
inline uint32_t Scatter_Step_Candidates(uint32_t step, uint32_t weight)
{
	return std::max(step / std::max(weight, 1u), 1u);
}

// Scatter_Triangle in steps: calls emit(point, barycentric) for at most 'max_candidates' (0 counts as 1) more instances
// and returns how many it did. The same points and random sequence as at once, as long as 'random' carries over between
// the calls. Nothing on steep triangles (done after the first call).
template <typename Emit>
inline uint32_t Scatter_Triangle_Step(const float *t, float density, uint32_t &random, ScatterCursor &cursor, uint32_t max_candidates, Emit emit,
	float min_up = SCATTER_MIN_UP)
{
	if (!cursor.Started) {
		cursor.Started = true;
		cursor.Next = 0;
		float n[3], area;
		cursor.Count = Scatter_Normal(t, n, area) && Scatter_Is_Ground(n, min_up) ? Scatter_Count(area, density, random) : 0;
	}
	const uint32_t todo = std::min(std::max(max_candidates, 1u), cursor.Count - cursor.Next);
	for (uint32_t i = 0; i < todo; ++i) {
		float p[3], b[3];
		Scatter_Point(t, random, p, b);
		emit(p, b);
	}
	cursor.Next += todo;
	return todo;
}

// Scatters one triangle at once: calls emit(point, barycentric) for each instance. Nothing on steep triangles.
template <typename Emit>
inline uint32_t Scatter_Triangle(const float *t, float density, uint32_t &random, Emit emit, float min_up = SCATTER_MIN_UP)
{
	ScatterCursor cursor;
	return Scatter_Triangle_Step(t, density, random, cursor, UINT32_MAX, emit, min_up);
}

// Instances per square metre by ground class, relative to the density setting (Scatter_Clutter_Density): rock ground the most; snow and
// ice more than soil, because snow maps (C&C_Glacier_Flying) have little rock ground that is flat enough and the
// colour of the picture under them makes the instances read as ice chunks and snow clods; grass grows its own.
constexpr float SCATTER_DENSITY_ROCK_GROUND = 1.0f;
constexpr float SCATTER_DENSITY_SNOW = 0.25f;
constexpr float SCATTER_DENSITY_SOIL = 0.12f;

// 'snow_or_ice': snow or ice pictures, and rock with snow on it (RockKind::Snow), whose snow buries the pebbles.
inline float Scatter_Ground_Density(bool rock, bool snow_or_ice, bool grass)
{
	return grass ? 0.0f : snow_or_ice ? SCATTER_DENSITY_SNOW : rock ? SCATTER_DENSITY_ROCK_GROUND : SCATTER_DENSITY_SOIL;
}

// The visible side of a flat triangle from its corners' unit normals (three after another): up for ground, down for a
// cave roof or the underside of an overhang, which is flat too.
inline bool Scatter_Normals_Face_Up(const float normals[9])
{
	return normals[2] + normals[5] + normals[8] > 0.0f;
}

// A picture blended over the ground (C&C_Glacier_Flying: ice over snowy rock): 'color' goes to the top picture's colour
// by the layer's alpha at the point (corner alphas weighted by the barycentric 'b').
inline void Scatter_Blend_Layer(float color[3], const float top[3], const float alpha[3], const float b[3])
{
	const float a = std::min(std::max(b[0] * alpha[0] + b[1] * alpha[1] + b[2] * alpha[2], 0.0f), 1.0f);
	for (int c = 0; c < 3; ++c) {
		color[c] += (top[c] - color[c]) * a;
	}
}

// Pictures blended over the ground, prelit (Islands, Field: sand, rock or gravel painted over soil) or lit at run time:
// at most the topmost SCATTER_MAX_LAYERS passes over the same triangles colour the instances, each over the one below.
const int SCATTER_MAX_LAYERS = 2;

inline void Scatter_Blend_Layers(float color[3], const float *const tops[], const float alphas[][3], int count, const float b[3])
{
	for (int i = 0; i < count; ++i) {
		Scatter_Blend_Layer(color, tops[i], alphas[i], b);
	}
}

// Grass and tiberium layers have their own look on top (tufts, crystals); rocks between them keep the ground's colour.
inline bool Scatter_Layer_Colours(int grass_type, bool tiberium)
{
	return grass_type < 0 && !tiberium;
}

// Adds 'layer' (in drawing order) to 'picked', keeping the topmost SCATTER_MAX_LAYERS in drawing order.
inline void Scatter_Keep_Layer(size_t picked[SCATTER_MAX_LAYERS], int &count, size_t layer)
{
	if (count == SCATTER_MAX_LAYERS) {
		for (int i = 1; i < SCATTER_MAX_LAYERS; ++i) {
			picked[i - 1] = picked[i];
		}
		--count;
	}
	picked[count++] = layer;
}

// Where a layer's blend weight (vertex alpha) lies in its vertex: a prelit draw's baked colour, a lit draw's own vertex
// colour (GrassDraw::ColorOffset is 0 for those). 0: none.
inline uint32_t Scatter_Layer_Alpha_Offset(bool lit, uint32_t vertex_color_offset, uint32_t color_offset)
{
	return lit ? vertex_color_offset : color_offset;
}

// Ground lit at run time instead of prelit (all of C&C_Glacier_Flying's level geometry): the lamps and material of its
// draw, as the fixed function pipeline lights it, so an instance gets the light of the ground under it.
struct ScatterLamp
{
	bool Directional = false;
	float Diffuse[3] = {}, Ambient[3] = {};
	float Direction[3] = { 0.0f, 0.0f, -1.0f };		// directional: where it shines to
	float Position[3] = {};							// point and spot (spots without their cone)
	float Range = 0.0f;
	float Attenuation[3] = { 1.0f, 0.0f, 0.0f };	// 1 / (a0 + a1 d + a2 d^2)
};

struct ScatterLighting
{
	float Ambient[3] = {};		// D3DRS_AMBIENT
	float MaterialAmbient[3] = { 1.0f, 1.0f, 1.0f }, MaterialDiffuse[3] = { 1.0f, 1.0f, 1.0f }, MaterialEmissive[3] = {};
	int Lamps = 0;
	ScatterLamp Lamp[8];
	// The material's ambient or diffuse colour comes from the vertex colour (D3DRS_*MATERIALSOURCE): the caller puts it
	// into MaterialAmbient / MaterialDiffuse per vertex.
	bool AmbientFromVertex = false, DiffuseFromVertex = false;
};

// The light at 'point' with unit normal 'n': emissive, plus the material's ambient times the global and the lamps'
// ambient, plus its diffuse times each lamp's diffuse by the angle (point lamps faded by distance, none beyond their
// range), each channel clamped to 1 as a vertex colour is.
inline void Scatter_Lit_Light(const ScatterLighting &l, const float point[3], const float n[3], float out[3])
{
	float ambient[3] = { l.Ambient[0], l.Ambient[1], l.Ambient[2] }, diffuse[3] = {};
	for (int i = 0; i < l.Lamps && i < 8; ++i) {
		const ScatterLamp &lamp = l.Lamp[i];
		float to[3], fade = 1.0f;
		if (lamp.Directional) {
			for (int c = 0; c < 3; ++c) to[c] = -lamp.Direction[c];
		} else {
			for (int c = 0; c < 3; ++c) to[c] = lamp.Position[c] - point[c];
			const float d = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
			if (d > lamp.Range) {
				continue;
			}
			const float a = lamp.Attenuation[0] + lamp.Attenuation[1] * d + lamp.Attenuation[2] * d * d;
			fade = a > 1e-6f ? 1.0f / a : 0.0f;
		}
		const float length = std::sqrt(to[0] * to[0] + to[1] * to[1] + to[2] * to[2]);
		const float facing = length > 1e-6f ? std::max((to[0] * n[0] + to[1] * n[1] + to[2] * n[2]) / length, 0.0f) : 1.0f;
		for (int c = 0; c < 3; ++c) {
			ambient[c] += lamp.Ambient[c] * fade;
			diffuse[c] += lamp.Diffuse[c] * facing * fade;
		}
	}
	for (int c = 0; c < 3; ++c) {
		out[c] = std::min(std::max(l.MaterialEmissive[c] + l.MaterialAmbient[c] * ambient[c] + l.MaterialDiffuse[c] * diffuse[c], 0.0f), 1.0f);
	}
}

// Colour of an instance. The draw has no texture: the colour is made once at planting and drawn as is, so it carries
// the ground's baked light, and the RT passes relight it as the ground under it (its height goes to GrassHeight).

inline float Scatter_Luma(const float c[3])
{
	return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

// The baked light of a vertex from its D3DCOLOR (stored B, G, R, A in memory), in R, G, B order.
inline void Scatter_Vertex_Light(const uint8_t *bgra, float rgb[3])
{
	rgb[0] = float(bgra[2]) / 255.0f;
	rgb[1] = float(bgra[1]) / 255.0f;
	rgb[2] = float(bgra[0]) / 255.0f;
}

constexpr float SCATTER_RUBBLE_FROM_WALL = 0.7f;	// rubble's hue: this much the wall's picture, the rest the ground's
constexpr float SCATTER_RUBBLE_LIFT_MIN = 0.90f;	// rubble's brightness against the ground's: a dark wall makes it a little darker,
constexpr float SCATTER_RUBBLE_LIFT_MAX = 1.10f;	// a bright one a little brighter, never much (it lies in the ground's light)

// 'ground': the ground picture's colour under the instance; 'wall': the picture of the wall it fell from (rubble), or
// nullptr (a rock: the ground's own colour); 'light': the ground's baked light there. Rubble keeps the wall's hue but
// takes the ground's brightness: a bright concrete wall over dark gravel at night gave chunks that glowed.
inline void Scatter_Instance_Color(const float ground[3], const float *wall, const float light[3], float out[3])
{
	float albedo[3] = { ground[0], ground[1], ground[2] };
	if (wall != nullptr) {
		float mixed[3];
		for (int c = 0; c < 3; ++c) {
			mixed[c] = SCATTER_RUBBLE_FROM_WALL * wall[c] + (1.0f - SCATTER_RUBBLE_FROM_WALL) * ground[c];
		}
		const float ground_luma = Scatter_Luma(ground), mixed_luma = Scatter_Luma(mixed);
		if (ground_luma <= 1e-4f) {
			albedo[0] = albedo[1] = albedo[2] = 0.0f;
		} else if (mixed_luma > 1e-4f) {
			const float lift = std::min(std::max(std::sqrt(mixed_luma / ground_luma), SCATTER_RUBBLE_LIFT_MIN), SCATTER_RUBBLE_LIFT_MAX);
			const float scale = ground_luma * lift / mixed_luma;
			for (int c = 0; c < 3; ++c) {
				albedo[c] = mixed[c] * scale;
			}
		}
	}
	for (int c = 0; c < 3; ++c) {
		const float v = albedo[c] * light[c];
		out[c] = std::isfinite(v) ? std::min(std::max(v, 0.0f), 1.0f) : 0.0f;
	}
}

// Chip detail (td-d21756): a flat colour made chips on strongly patterned rock (the M01 intro rim) read as lighter
// flakes hovering over it. Each ground picture gets a tile of SCATTER_DETAIL_SIZE texels in a detail atlas, its texels
// over its mean colour (stored as half: 0.5 is the mean, 1.0 twice it), and scatter.frag multiplies the instance's
// colour by it. The instance's colour stays the average it had, so a chip keeps the ground's brightness on average
// (td-555503) and takes the grain and the dark streaks of the rock it lies on. The tile number rides in the normal's
// w byte (snorm, so at most 127 tiles; scatter.vert), the ground's uv per metre in the high byte of the seed.
constexpr unsigned SCATTER_DETAIL_SIZE = 256;
constexpr unsigned SCATTER_DETAIL_COLUMNS = 8;
constexpr unsigned SCATTER_DETAIL_ROWS = 8;
constexpr int SCATTER_DETAIL_TILES = 64;

// The uv spread of a ground triangle per metre: the square root of its uv area over its area (0: none or degenerate).
inline float Scatter_Uv_Per_Metre(const float p[9], const float uv[6])
{
	const float a[3] = { p[3] - p[0], p[4] - p[1], p[5] - p[2] }, b[3] = { p[6] - p[0], p[7] - p[1], p[8] - p[2] };
	const float c[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
	const float area = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
	const float uv_area = std::fabs((uv[2] - uv[0]) * (uv[5] - uv[1]) - (uv[4] - uv[0]) * (uv[3] - uv[1]));
	if (!(area > 1e-8f) || !(uv_area > 1e-12f) || !std::isfinite(area) || !std::isfinite(uv_area)) {
		return 0.0f;
	}
	return std::sqrt(uv_area / area);
}

// The uv scale in a byte: 16 steps per doubling around 1 (2^-8 .. 2^8), 0 = none.
inline uint8_t Scatter_Pack_Uv_Scale(float s)
{
	if (!(s > 0.0f) || !std::isfinite(s)) {
		return s > 0.0f ? 255 : 0;
	}
	const float q = std::round(std::log2(s) * 16.0f) + 128.0f;
	return uint8_t(std::min(std::max(q, 1.0f), 255.0f));
}

inline float Scatter_Unpack_Uv_Scale(uint8_t q)		// scatter.vert
{
	return q == 0 ? 0.0f : std::exp2((float(q) - 128.0f) / 16.0f);
}

inline uint16_t Scatter_Pack_Seed(uint8_t seed, uint8_t uv_scale)
{
	return uint16_t(seed | (uint16_t(uv_scale) << 8));
}

// A picture's texel (A8R8G8B8) over its mean colour, halved, as A8R8G8B8; a channel without a mean has no detail.
inline uint32_t Scatter_Detail_Texel(uint32_t argb, const float mean[3])
{
	uint32_t out = 0xFF000000u;
	for (int c = 0; c < 3; ++c) {
		const int shift = 16 - 8 * c;
		const float v = float((argb >> shift) & 0xFF) / 255.0f;
		const float ratio = mean[c] > 1.0f / 255.0f ? v / mean[c] : 1.0f;
		const float stored = std::min(std::max(ratio * 0.5f, 0.0f), 1.0f);
		out |= uint32_t(std::lround(stored * 255.0f)) << shift;
	}
	return out;
}

inline void Scatter_Detail_Tile_Origin(int tile, unsigned &x, unsigned &y)
{
	x = unsigned(tile) % SCATTER_DETAIL_COLUMNS * SCATTER_DETAIL_SIZE;
	y = unsigned(tile) / SCATTER_DETAIL_COLUMNS * SCATTER_DETAIL_SIZE;
}

// The normal's w byte: the tile, or -127 (-1 in the shader) for none.
inline int8_t Scatter_Tile_Byte(int tile)
{
	return tile >= 0 && tile < SCATTER_DETAIL_TILES ? int8_t(tile) : int8_t(-127);
}

// Contact shadow (td-d21756, scatter.vert with shape.z = 1): a dark spot on the ground under each chip so it sits on the
// surface, shifted away from the sun by the chip's height above the ground (as its own shadow would fall), at most
// SCATTER_CONTACT_MAX_SHIFT of its radius. 'sun' towards the sun; no shift with the sun overhead or under the horizon.
constexpr float SCATTER_CONTACT_MAX_SHIFT = 0.6f;
constexpr float SCATTER_CONTACT_STRENGTH = 0.55f;		// darkening at its middle (scatter_shadow.frag)

inline void Scatter_Contact_Shift(const float sun[3], float height, float radius, float out[2])
{
	out[0] = out[1] = 0.0f;
	if (sun[2] <= 0.05f) {
		return;
	}
	float x = -sun[0] / sun[2] * height, y = -sun[1] / sun[2] * height;
	const float length = std::sqrt(x * x + y * y), limit = radius * SCATTER_CONTACT_MAX_SHIFT;
	if (length > limit && length > 0.0f) {
		x *= limit / length;
		y *= limit / length;
	}
	out[0] = x;
	out[1] = y;
}

// The density setting (GroundClutterDensity, 1 low, 2 high): instances per square metre on rock ground. High is the
// probe's density, the one the geometry audit judged visible; low is half of it.
constexpr float SCATTER_DENSITY_HIGH = 4.0f;

inline float Scatter_Clutter_Density(int level)
{
	return level <= 1 ? SCATTER_DENSITY_HIGH * 0.5f : SCATTER_DENSITY_HIGH;
}

// The shapes scatter.vert builds from an instance's seed, mirrored here so the tests can measure them. Kind 0 is a small
// rock (a jittered icosahedron), kind 1 rubble: one of SCATTER_RUBBLE_SHAPES shapes made from the 8 corners of a box
// (0 jittered box, 1 wedge: the top corners pulled to a ridge, 2 chipped box: one corner pushed in).
constexpr float SCATTER_MAX_EXTENT = 0.25f;			// metres across, largest chunk (mine readability)
constexpr float SCATTER_ROCK_MIN_EXTENT = 0.08f;	// smallest rock across
constexpr float SCATTER_RUBBLE_MIN_EXTENT = 0.10f;	// smallest piece of rubble across
constexpr int SCATTER_RUBBLE_SHAPES = 3;
constexpr float SCATTER_BOX_CORNER = 1.35f;			// box corners: +-1 jittered by +-0.35 per axis
constexpr float SCATTER_ROCK_RADIUS = 1.25f;		// icosahedron corners: radius 0.70..1.25

// scatter.vert hash() and h01().
inline uint32_t Scatter_Hash(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

inline float Scatter_H01(uint32_t x)
{
	return float(Scatter_Hash(x) >> 8) * (1.0f / 16777216.0f);
}

inline int Scatter_Rubble_Shape(uint32_t seed)
{
	return int(Scatter_Hash(seed + 41u) % uint32_t(SCATTER_RUBBLE_SHAPES));
}

// The instance's scale per axis (its own x, y, up) at full size: the aspect from the seed, sized so that the bound of
// its extent (any two corners: box 2 * 1.35 * |scale|, rock 2 * 1.25 * largest axis) is a size between the kind's
// smallest and SCATTER_MAX_EXTENT, mostly near the cap and now and then a smaller one (visible by eye, user decision
// 2026-12-25: readability is the toggle's and the density's job, not a smaller size).
inline void Scatter_Instance_Scale(uint32_t seed, int kind, float scale[3])
{
	const bool box = kind != 0;
	scale[0] = 0.8f + 0.4f * Scatter_H01(seed + 11u);
	scale[1] = 0.6f + 0.4f * Scatter_H01(seed + 12u);
	scale[2] = box ? 0.60f + 0.50f * Scatter_H01(seed + 13u) : 0.45f + 0.35f * Scatter_H01(seed + 13u);
	const float bound = box ? 2.0f * SCATTER_BOX_CORNER * std::sqrt(scale[0] * scale[0] + scale[1] * scale[1] + scale[2] * scale[2])
		: 2.0f * SCATTER_ROCK_RADIUS * std::max(scale[0], std::max(scale[1], scale[2]));
	const float r = Scatter_H01(seed);
	const float low = box ? SCATTER_RUBBLE_MIN_EXTENT : SCATTER_ROCK_MIN_EXTENT;
	const float extent = SCATTER_MAX_EXTENT - (SCATTER_MAX_EXTENT - low) * r * r;
	for (int c = 0; c < 3; ++c) {
		scale[c] *= extent / bound;
	}
}

// Corner v of the instance's shape in its own space (about -1..1, before the scale), as scatter.vert corner().
inline void Scatter_Corner(uint32_t v, uint32_t seed, int kind, float out[3])
{
	const uint32_t key = seed * 92821u + v * 131u;
	if (kind != 0) {
		float p[3] = { (v & 1u) != 0u ? 1.0f : -1.0f, (v & 2u) != 0u ? 1.0f : -1.0f, (v & 4u) != 0u ? 1.0f : -1.0f };
		const int shape = Scatter_Rubble_Shape(seed);
		if (shape == 1 && (v & 4u) != 0u) {
			p[0] = 0.0f;		// wedge: the top edge is a ridge
		}
		for (int c = 0; c < 3; ++c) {
			p[c] += (Scatter_H01(key + 1u + uint32_t(c)) - 0.5f) * 0.7f;
		}
		if (shape == 2 && v == (Scatter_Hash(seed + 43u) & 7u)) {
			for (int c = 0; c < 3; ++c) {
				p[c] *= 0.3f;	// chipped: one corner pushed in towards the middle
			}
		}
		for (int c = 0; c < 3; ++c) {
			out[c] = p[c];
		}
		return;
	}
	const float G = 1.618034f;
	static const float ICO[12][3] = {
		{ -1.0f, G, 0.0f }, { 1.0f, G, 0.0f }, { -1.0f, -G, 0.0f }, { 1.0f, -G, 0.0f },
		{ 0.0f, -1.0f, G }, { 0.0f, 1.0f, G }, { 0.0f, -1.0f, -G }, { 0.0f, 1.0f, -G },
		{ G, 0.0f, -1.0f }, { G, 0.0f, 1.0f }, { -G, 0.0f, -1.0f }, { -G, 0.0f, 1.0f } };
	const float *c = ICO[v % 12u];
	const float length = std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
	const float radius = 0.70f + 0.55f * Scatter_H01(key + 1u);
	for (int k = 0; k < 3; ++k) {
		out[k] = c[k] / length * radius;
	}
}

// The largest extent across in metres of one instance at full size: the largest distance between two of its corners.
inline float Scatter_Instance_Extent(uint32_t seed, int kind)
{
	float scale[3];
	Scatter_Instance_Scale(seed, kind, scale);
	const uint32_t corners = kind != 0 ? 8u : 12u;
	float p[12][3];
	for (uint32_t v = 0; v < corners; ++v) {
		Scatter_Corner(v, seed, kind, p[v]);
		for (int c = 0; c < 3; ++c) {
			p[v][c] *= scale[c];
		}
	}
	float largest = 0.0f;
	for (uint32_t a = 0; a < corners; ++a) {
		for (uint32_t b = a + 1; b < corners; ++b) {
			const float d[3] = { p[a][0] - p[b][0], p[a][1] - p[b][1], p[a][2] - p[b][2] };
			largest = std::max(largest, d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		}
	}
	return std::sqrt(largest);
}

// How high the top of an instance stands above the ground at full size, upright (scatter.vert beds rubble a quarter and
// rocks 0.35 of their up scale into the ground): the highest corner minus the bedding.
inline float Scatter_Instance_Top(uint32_t seed, int kind)
{
	float scale[3];
	Scatter_Instance_Scale(seed, kind, scale);
	const uint32_t corners = kind != 0 ? 8u : 12u;
	float top = -1e30f;
	for (uint32_t v = 0; v < corners; ++v) {
		float p[3];
		Scatter_Corner(v, seed, kind, p);
		top = std::max(top, p[2] * scale[2]);
	}
	return top - scale[2] * (kind != 0 ? 0.25f : 0.35f);
}

// Grass in the band at the foot of walls and cliffs is cut short while the clutter is on, so the chunks that lie there
// show (td-31b5c8, user decision 2026-12-27: shorter grass at the wall foot rather than larger chunks; grass is 0.38 to
// 0.40 m tall on Islands, the chunks stand 3 to 4 cm above the ground on average: Scatter_Instance_Top). Up to SCATTER_GRASS_SHORT_FULL metres from the
// wall the grass keeps 1 - SCATTER_GRASS_SHORTEN of its height, then it grows back to full height at the band's edge.
constexpr float SCATTER_GRASS_SHORTEN = 0.94f;
constexpr float SCATTER_GRASS_SHORT_FULL = 0.6f;

// Share of the grass's height taken away at 'distance' metres from the nearest wall (0 = full height).
inline float Scatter_Grass_Shorten(float distance)
{
	if (!(distance < SCATTER_WALL_BAND)) {
		return 0.0f;
	}
	const float t = std::min(std::max((SCATTER_WALL_BAND - distance) / (SCATTER_WALL_BAND - SCATTER_GRASS_SHORT_FULL), 0.0f), 1.0f);
	return SCATTER_GRASS_SHORTEN * t * t * (3.0f - 2.0f * t);
}

// As stored in a grass tuft's normal.w (SNORM byte; grass.vert: height *= 1 - max(in_normal.w, 0)).
inline int8_t Scatter_Grass_Shorten_Byte(float shorten)
{
	return int8_t(std::lround(std::min(std::max(shorten, 0.0f), 1.0f) * 127.0f));
}

// Does a recorded ground draw set the camera state grass and clutter are drawn with (projection, viewport, fog;
// Device::Grass_Record_Draw)? A grass draw always does; any other ground draw, prelit or lit, while no grass draw has set
// it in this frame yet ('grass_set_this_frame'). Only lit ones did before (td-d21756): levels with prelit ground and no
// grass in view (the M01 intro canyon) drew their clutter with an earlier level's projection (the menu's), at wrong
// places on screen so the chunks seemed to float over the rock, or with none (nothing drawn).
constexpr bool Scatter_Takes_Draw_State(bool grass_draw, bool grass_set_this_frame)
{
	return grass_draw || !grass_set_this_frame;
}

} // namespace vkrhi
