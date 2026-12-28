#pragma once

// Rock displaced by its relief (RhiEnhancement::ROCK_DISPLACEMENT, visual upgrade phase 3 GEO-03;
// docs/plans/2026-12-27-visual-geometry-improvements.md, Task 3): prelit rock draws (vk_rocks.cpp Rock_Draw) are
// tessellated by on-screen edge length and displaced along their smooth normal by the same relief the rock shader's
// parallax uses (ffp_disp.tesc / ffp_disp.tese). On by default; effective only with Bump maps (the relief) and GPU
// tessellation (vk_tessellation.h), else the draw is today's. RockDisplacementHeight (cm, 35..100, default 70) reaches
// the evaluation shader per draw (ffp_common.glsl fall[2].x), so changing it needs no pipeline; the segment size, the
// maximum level and the far cut-off are specialization constants. The shaders mirror Displace_Edge_Level and
// Displace_Fade. Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace vkrhi {

// RockDisplacementHeight in cm: the range and default the user approved (2026-12-27, docs/specs/visual-geometry.md);
// 35 cm was hardly visible in the probe, 70 cm its tuned height.
constexpr int DISPLACE_HEIGHT_MIN_CM = 35;
constexpr int DISPLACE_HEIGHT_MAX_CM = 100;
constexpr int DISPLACE_HEIGHT_DEFAULT_CM = 70;
// Pixels per tessellated segment: the value tuned with the displacement probe.
constexpr float DISPLACE_PIXELS_PER_SEGMENT = 6.0f;

constexpr int Displace_Height_Cm(int height_cm)
{
	return height_cm < DISPLACE_HEIGHT_MIN_CM ? DISPLACE_HEIGHT_MIN_CM : height_cm > DISPLACE_HEIGHT_MAX_CM ? DISPLACE_HEIGHT_MAX_CM : height_cm;
}

struct DisplaceSettings
{
	bool On = false;				// the option (RockDisplacement); see Displace_Effective for when it acts
	float HeightMetres = DISPLACE_HEIGHT_DEFAULT_CM * 0.01f;	// full relief height (0..1 of the relief map over this)
	float PixelsPerSegment = DISPLACE_PIXELS_PER_SEGMENT;	// target on-screen length of a tessellated segment
	float MaxLevel = 32.0f;			// most segments per edge
	float FarMetres = 40.0f;		// from here on rock stays one triangle and undisplaced
};

// Segments of one patch edge: its length over its distance in pixels (the projection's scale: cot(fov_y / 2) / 2 x
// viewport height), at least 1, at most MaxLevel, and 1 from FarMetres on. Depends only on the edge's two end points
// (length and mean distance), so the patches at both sides of it agree: no cracks.
inline float Displace_Edge_Level(float edge_metres, float distance_metres, float pixels_per_metre_at_1m, const DisplaceSettings &s)
{
	if (distance_metres >= s.FarMetres) {
		return 1.0f;
	}
	const float pixels = edge_metres / std::max(distance_metres, 0.1f) * pixels_per_metre_at_1m;
	return std::min(std::max(pixels / s.PixelsPerSegment, 1.0f), s.MaxLevel);
}

// Share of the displacement at a distance: all of it up to 55 % of FarMetres, none from 90 % on (smoothstep between), so
// it is gone before the tessellation stops and nothing pops there.
inline float Displace_Fade(float distance_metres, const DisplaceSettings &s)
{
	const float start = s.FarMetres * 0.55f, end = s.FarMetres * 0.9f;
	float t = (distance_metres - start) / (end - start);
	t = std::min(std::max(t, 0.0f), 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// The settings from the option and its height (cm, clamped to 35..100).
inline DisplaceSettings Displace_From_Options(bool on, int height_cm)
{
	DisplaceSettings s;
	s.On = on;
	s.HeightMetres = float(Displace_Height_Cm(height_cm)) * 0.01f;
	return s;
}

// Is rock displaced? Only with the option, Bump maps (rock gets its relief only with them, vk_rocks.cpp) and
// tessellation. Bump maps off: inactive, not failed (the options screen greys the controls, "Needs Bump maps").
constexpr bool Displace_Effective(bool on, bool bump_maps_on, bool tessellation_usable)
{
	return on && bump_maps_on && tessellation_usable;
}

// Wanted without tessellation: a failed enhancement ("Could not turn on"), like Smooth silhouettes.
constexpr bool Displace_Failed(bool wanted, bool tessellation_usable)
{
	return wanted && !tessellation_usable;
}

// Walkable rock stays where its collision is (td-d406e0): the share of the displacement by the world normal's up part
// (z). Walls and steep overhangs get all of it, rock facing up flatter than about 37 degrees (z 0.8, floors and gentle
// slopes players walk on) none, smoothstep from z 0.55 (about 57 degrees) on. Rock facing down alike (td-175228): ceilings
// and the undersides of ledges stay where their collision is over the space below; moved down, a C&C_Canyon overhang over
// a brick wall grew thicker and its lip, where the face turns into the underside, stretched into a band of streaks.
// ffp_disp.tese mirrors it.
inline float Displace_Slope_Share(float up)
{
	float t = (std::fabs(up) - 0.55f) / (0.8f - 0.55f);
	t = std::min(std::max(t, 0.0f), 1.0f);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// How far a place may move out, in metres (td-0998e0). Displaced along normals that turn, a surface folds once it moves
// further than its rounding radius, and long before that it stretches: small hard-edged boulders (80 cm faces, 90 degree
// edges) grew flaps, puffed up and smeared their texture under 70 cm (user report M01, 2026-12-28), concave corners folded
// over and showed the sky through culled back faces. The radius at a place: its faces' edges over the spread of their
// normals around the smooth one (a polygon round a circle of radius R has edges L = 2 R sin(a), a its faces' angle to the
// vertex normal); coherence is the weighted mean cosine of that angle (|sum of unit normals| / sum of weights). A share of
// it is the reach: gently curved cliffs keep the full height, boulders get a few centimetres. Subdividing a smooth mesh
// halves both edges and angles, so the reach stays.
// Hard edges keep a smaller share (td-2c8beb): faces at 45 degrees or more to the normal do not round a smooth surface but
// make an edge, which stays one however finely the mesh is cut. By size alone the big M02 boulders (3.6-4.5 m faces, edges
// of about 45 degrees, closed meshes without open edges) got half a metre: every corner pushed out along its bisector by a
// different relief, so they swelled round and their faces tilted into smeared flaps. The share falls from 0.2 at 30
// degrees (sin 0.5) to 0.04 from 45 degrees (sin 0.707) on, smoothstep: such boulders keep about 12 cm, mountain ridges
// with 8-10 m faces at 40 degrees still half a metre and more.
constexpr float DISPLACE_REACH_SHARE = 0.2f;
constexpr float DISPLACE_REACH_SHARE_HARD = 0.04f;
constexpr float DISPLACE_HARD_SPREAD_START = 0.5f;		// sin 30 degrees
constexpr float DISPLACE_HARD_SPREAD_END = 0.7071f;		// sin 45 degrees
constexpr float DISPLACE_REACH_MAX_METRES = 10.0f;

inline float Displace_Reach_Share(float spread)
{
	float t = (spread - DISPLACE_HARD_SPREAD_START) / (DISPLACE_HARD_SPREAD_END - DISPLACE_HARD_SPREAD_START);
	t = std::min(std::max(t, 0.0f), 1.0f);
	return DISPLACE_REACH_SHARE + (DISPLACE_REACH_SHARE_HARD - DISPLACE_REACH_SHARE) * t * t * (3.0f - 2.0f * t);
}

inline float Displace_Place_Reach(float mean_edge_metres, float coherence)
{
	const float c = std::min(std::max(coherence, 0.0f), 1.0f);
	const float spread = std::sqrt(1.0f - c * c);
	const float radius = std::max(mean_edge_metres, 0.0f) / std::max(2.0f * spread, 1e-3f);
	return std::min(Displace_Reach_Share(spread) * radius, DISPLACE_REACH_MAX_METRES);
}

// How far a place may move out by its distance from the camera, in metres (td-635f25). Displacement moves rock toward
// whoever looks at it, so close to the camera the same 70 cm cover a large part of the view: in the M01 intro the camera
// passes right over a low rock wall, which rose over the tank and the soldiers behind it and stretched its face into
// streaks (user report, 2026-12-28). A place moves at most a share of its distance, so the bulge covers at most a fixed
// angle (about 8.5 degrees): the full default height from 4.7 m on, a third of it 1.5 m away. ffp_disp.tese gets the share
// per draw (fall[2].y, vk_draw.cpp) and mirrors this.
constexpr float DISPLACE_NEAR_SHARE = 0.15f;

inline float Displace_View_Reach(float distance_metres, float share = DISPLACE_NEAR_SHARE)
{
	return std::max(distance_metres, 0.0f) * share;
}

// How far a place may move out by its distance to the nearest place on an open edge (DisplaceEdges::Open_Distance), in
// metres (td-ff62b8). The open edge stays put, so a neighbour that moves shears the face between them: on M08 a rock strip
// 0.6 m tall and 10 m long (a sliver triangle, so its long edges gave Displace_Place_Reach metres), pinned at its foot on
// the sand, moved 70 cm at its top, swelled sideways over a door and stretched its texture into a curb. A share of the
// distance bounds the shear (about 14 degrees): the full default height from 2.8 m on, so big cliffs pinned at their foot
// keep it a few metres up.
constexpr float DISPLACE_OPEN_SHARE = 0.25f;

inline float Displace_Open_Reach(float open_distance_metres, float share = DISPLACE_OPEN_SHARE)
{
	return std::max(open_distance_metres, 0.0f) * share;
}

// How far a place may move out (metres; vk_rocks.cpp writes it into the rock normal's w): its reach (Displace_Place_Reach,
// Displace_Open_Reach) times the slope share at its smooth normal (td-2eadeb). The shader also applies the slope share by
// the interpolated normal, but the reach is interpolated linearly across a triangle: at a ceiling's or floor's place it
// must be 0 already, or the row of triangles between it and a wall swings out by the big reach of the flat place while
// its normal there is still steep. On M08 a slab over the path to the prison door has a ceiling underside with 1.4 to 3.2 m
// of reach at its places; its lip row (side 6 cm, underside 2 m) moved half a metre out and down over the door frame
// behind it. Held there, a flat place holds its neighbours like an open edge.
inline float Displace_Place_Move(float place_reach, float open_reach, float up)
{
	return std::max(std::min(place_reach, open_reach), 0.0f) * Displace_Slope_Share(up);
}

// A welded place of rock (vk_rocks.cpp RockState::Cell): its smooth normal (world, unit; zero without rock there) and how
// far it may move out (metres). From the sums of the rock triangles at the place: 'sum' their weighted normals (all rock,
// the relief is laid by it), 'solid', 'weight', 'edges' and 'corners' those of opaque rock only (Displace_Feeds); on an
// open edge (open_distance_metres 0, DisplaceEdges::Open_Distance) or without opaque rock it does not move, and near one
// by a share of the distance at most (Displace_Open_Reach), on ceilings and floors not at all (Displace_Place_Move). Rock_Normals feeds the evaluation shader with it, and the
// ground clutter lifts its chips by it (td-3972f5), so both agree.
struct DisplacePlace
{
	float Normal[3] = {};
	float Reach = 0.0f;
};

inline DisplacePlace Displace_Place(const float sum[3], const float solid[3], float weight, float edges, uint32_t corners,
	float open_distance_metres, float open_share = DISPLACE_OPEN_SHARE)
{
	DisplacePlace place;
	const float length = std::sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
	const float scale = length > 1e-6f ? 1.0f / length : 0.0f;
	for (int k = 0; k < 3; ++k) {
		place.Normal[k] = sum[k] * scale;
	}
	if (!(open_distance_metres > 0.0f) || corners == 0) {
		return place;
	}
	const float solid_length = std::sqrt(solid[0] * solid[0] + solid[1] * solid[1] + solid[2] * solid[2]);
	place.Reach = Displace_Place_Move(Displace_Place_Reach(edges / float(corners), weight > 1e-12f ? solid_length / weight : 0.0f),
		Displace_Open_Reach(open_distance_metres, open_share), place.Normal[2]);
	return place;
}

// Ground clutter on displaced rock (td-3972f5). Chips are planted on the undisplaced triangles (vk_scatter.cpp): on rock
// faces up to SCATTER_MIN_UP (z 0.72, steeper than the 0.8 from which displacement stops) and on flat faces beside steep
// ones (whose smooth normal leans) the rock moved out over them and buried them. So each chip on opaque rock carries the
// smooth normal and reach at its place, interpolated over its triangle's three places as the evaluation shader does
// (normals linear then normalized, reach linear), and scatter.vert moves it out as ffp_disp.tese moves the rock there:
// Displace_Lift times the relief at the place, along that normal. The relief itself is sampled on the GPU (the same map
// and function, rock_relief.glsl).
inline DisplacePlace Displace_Place_At(const DisplacePlace corners[3], const float b[3])
{
	DisplacePlace place;
	float n[3] = {};
	for (int c = 0; c < 3; ++c) {
		for (int k = 0; k < 3; ++k) {
			n[k] += corners[c].Normal[k] * b[c];
		}
		place.Reach += corners[c].Reach * b[c];
	}
	const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
	if (length > 1e-6f) {
		for (int k = 0; k < 3; ++k) {
			place.Normal[k] = n[k] / length;
		}
	}
	return place;
}

// Packed for the instance (R8G8B8A8_SNORM): the normal, and the reach over the highest height setting in w (the shader
// takes the smaller of it and the height, so a larger reach loses nothing).
inline void Displace_Pack_Place(const float normal[3], float reach, int8_t out[4])
{
	for (int k = 0; k < 3; ++k) {
		out[k] = int8_t(std::lround(std::min(std::max(normal[k], -1.0f), 1.0f) * 127.0f));
	}
	const float most = DISPLACE_HEIGHT_MAX_CM * 0.01f;
	out[3] = int8_t(std::lround(std::min(std::max(reach, 0.0f), most) / most * 127.0f));
}

inline float Displace_Unpack_Reach(int8_t packed)
{
	return float(std::max(int(packed), 0)) / 127.0f * (DISPLACE_HEIGHT_MAX_CM * 0.01f);
}

// How far rock moves out at a place (ffp_disp.tese): its relief height (0..1) times how far it may move (its reach, the
// height setting, a share of its distance from the camera), faded out with distance and on walkable rock. 'height' is 0
// while displacement is not effective. scatter.vert mirrors it.
inline float Displace_Lift(float relief, float reach, float height, float distance, float near_share, const DisplaceSettings &s, float up)
{
	const float most = std::min(std::min(reach, height), std::max(distance, 0.0f) * near_share);
	return std::max(relief, 0.0f) * std::max(most, 0.0f) * Displace_Fade(distance, s) * Displace_Slope_Share(up);
}

// Where the ray traced passes find a displaced rock pixel's surface (td-e54357). The scene has the rock undisplaced, and
// rt_surface.comp takes a hit along the view ray only within a tolerance of the drawn depth (2 % of the distance + 5 cm):
// displaced rock further out than that found nothing, level relighting skipped those pixels and they kept the baked
// light: dark hard-edged patches over the M08 rock bank where the relief is high, a step line where the bank meets the
// sand, and soft cracks (the relief's light is applied by the relighting). Tried first: looking further behind along the
// view ray (up to the height over the cosine to the normal); at creases it went past the rock's edge and took the light
// of rock further behind (a dark band along the top of the bank). So a pixel not found along the view ray is looked for
// from its drawn place back along the rock's normal (the relief normal in the motion target, vk_rocks.cpp): displacement
// moves only outward along the smooth normal, at most as far as the rock may move there (its height, a share of the
// distance close to the camera, Displace_View_Reach). The ray starts a tolerance out and runs twice the reach plus the
// tolerance on both sides, as the relief normal leans up to 60 degrees from the smooth one. The surface found is taken
// as seen at the drawn depth, so the passes light the displaced place. rt_surface.comp mirrors it (the height comes in
// its push constants, 0 when no rock is displaced).
inline float Displace_Normal_Search(float height_metres, float distance_metres, float tolerance_metres)
{
	const float reach = std::min(std::max(height_metres, 0.0f), Displace_View_Reach(distance_metres));
	return 2.0f * (reach + std::max(tolerance_metres, 0.0f));
}

// Which sums a rock draw feeds (vk_rocks.cpp Rock_Normals; td-098764). A rock picture blended by alpha over another base
// (sand under rock in the M01 intro canyon) lies on triangles that are not displaced: fed into the open edges and the reach,
// it closed the real rock's edge to the sand and was itself lifted up to 70 cm off its base, a translucent, swirled layer
// floating over boulders and vehicles (user report M01, 2026-12-28). So only opaque rock feeds the edges and the reach;
// blended rock feeds the smooth normals alone (its shading lays the relief by them) and moves by the opaque rock under it:
// as that over rock, not at all over anything else (no rock triangle there, or an open edge).
struct DisplaceFeeds
{
	bool Normals = false;		// the smooth normal at its places
	bool Reach = false;			// open edges and how far its places may move
};

constexpr DisplaceFeeds Displace_Feeds(bool rock_picture, bool blended)
{
	return DisplaceFeeds{ rock_picture, rock_picture && !blended };
}

// Is a rock draw displaced (tessellated)? Not a layer blended over a surface that has another base (Rock_Draw's other_base):
// that base is drawn flat, and the layer, even left in place (w 0), would z-fight with it on its tessellated triangles. A
// layer over rock alone moves with the rock, or the rock would cover it.
constexpr bool Displace_Layer(bool blended, bool other_base)
{
	return !blended || !other_base;
}

// Open edges of the rock (td-d406e0): places (welded vertex cells, vk_rocks.cpp) on an edge that only one rock triangle
// uses. There rock meets something that is not displaced (water, ground, the open base of a boulder, a neighbour mesh
// whose vertices do not meet it), so such places must not move: pushed out, the edge lifted off and opened gaps to the
// sky and floating rock bases (user report M01, 2026-12-28). Each triangle counts once, whatever its corner order or how
// many passes and index ranges draw it; triangles with two corners in one place are ignored. Version() changes whenever
// a place's state may have changed. The edges' lengths (a-b, b-c, c-a; optional, the first sighting counts) give
// Open_Distance (td-ff62b8).
class DisplaceEdges
{
public:
	void Add_Triangle(uint32_t a, uint32_t b, uint32_t c, float ab = 0.0f, float bc = 0.0f, float ca = 0.0f)
	{
		if (a == b || b == c || a == c) {
			return;
		}
		uint32_t s[3] = { a, b, c };
		std::sort(s, s + 3);
		if (!Triangles.insert(Triangle{ s[0], s[1], s[2] }).second) {
			return;
		}
		auto length = [&](uint32_t x, uint32_t y) {
			return (x == a && y == b) || (x == b && y == a) ? ab : (x == b && y == c) || (x == c && y == b) ? bc : ca;
		};
		Add_Edge(s[0], s[1], length(s[0], s[1]));
		Add_Edge(s[1], s[2], length(s[1], s[2]));
		Add_Edge(s[0], s[2], length(s[0], s[2]));
		++Changes;
	}
	bool Open(uint32_t place) const
	{
		return place < OpenEdges.size() && OpenEdges[place] != 0;
	}
	// The length of the shortest edge from the place to a place on an open edge: 0 on an open edge itself, very large with
	// no open neighbour. Asked now, so it follows the edges as they close.
	float Open_Distance(uint32_t place) const
	{
		if (Open(place)) {
			return 0.0f;
		}
		float nearest = 1e30f;
		if (place < Neighbours.size()) {
			for (const auto &n : Neighbours[place]) {
				if (Open(n.first)) {
					nearest = std::min(nearest, n.second);
				}
			}
		}
		return nearest;
	}
	uint32_t Version() const { return Changes; }
	void Clear()
	{
		Triangles.clear();
		Edges.clear();
		OpenEdges.clear();
		Neighbours.clear();
		++Changes;
	}

private:
	struct Triangle
	{
		uint32_t A, B, C;
		bool operator==(const Triangle &o) const { return A == o.A && B == o.B && C == o.C; }
	};
	struct Triangle_Hash
	{
		size_t operator()(const Triangle &t) const
		{
			uint64_t h = (uint64_t(t.A) * 0x9E3779B97F4A7C15ull) ^ (uint64_t(t.B) * 0xC2B2AE3D27D4EB4Full) ^ (uint64_t(t.C) * 0x165667B19E3779F9ull);
			return size_t(h ^ (h >> 29));
		}
	};
	void Add_Edge(uint32_t low, uint32_t high, float length)		// low < high
	{
		const uint32_t uses = ++Edges[(uint64_t(low) << 32) | high];
		if (uses > 2) {
			return;
		}
		if (OpenEdges.size() <= high) {
			OpenEdges.resize(size_t(high) + 1, 0);
			Neighbours.resize(size_t(high) + 1);
		}
		if (uses == 1) {
			++OpenEdges[low];
			++OpenEdges[high];
			Neighbours[low].emplace_back(high, length);
			Neighbours[high].emplace_back(low, length);
		} else {
			--OpenEdges[low];
			--OpenEdges[high];
		}
	}
	std::unordered_set<Triangle, Triangle_Hash> Triangles;
	std::unordered_map<uint64_t, uint32_t> Edges;		// (low place, high place) -> rock triangles using it
	std::vector<uint32_t> OpenEdges;					// per place: its edges with one triangle
	std::vector<std::vector<std::pair<uint32_t, float>>> Neighbours;	// per place: the places it shares an edge with, and its length
	uint32_t Changes = 0;
};

} // namespace vkrhi
