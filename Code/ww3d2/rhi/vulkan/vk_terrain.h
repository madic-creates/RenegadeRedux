#pragma once

// Terrain mapping (RhiEnhancement::TERRAIN_MAPPING, vk_terrain.cpp, terrain.glsl): the levels' ground pictures (sand, dirt,
// grass, snow, gravel) are laid on from above, so on steep slopes one texel is pulled over metres. There the shader lays
// the same picture on from the sides, by the place in the world and at the size it has on flat ground (triplanar), and
// keeps the level's own mapping on flat ground; layers blended over the ground by the vertices' alpha get an edge that
// follows the picture's light and dark instead of a soft smear. Portable, no Vulkan: the tests use it. The shader
// constants are kept in step with the functions here (terrain.glsl says which).

#include <cmath>
#include <cstring>
#include <initializer_list>
#include <string>

namespace vkrhi {

// Is a picture (file name, lower case) ground that the terrain mapping takes? Rock is the rock shader's (vk_rocks.cpp
// Rock_Kind, checked by the caller); decals, screens, walls, concrete, tiberium fields, water and far backdrops are not
// ground.
inline bool Terrain_Kind(const std::string &name)
{
	auto has = [&name](std::initializer_list<const char *> words) {
		for (const char *word : words) {
			if (name.find(word) != std::string::npos) {
				return true;
			}
		}
		return false;
	};
	auto starts = [&name](const char *word) { return name.compare(0, strlen(word), word) == 0; };
	if (starts("d_") || starts("w_") || starts("cht_") || has({ "screen", "scrn", "nodscr", "disp", "havoc", "pine", "conc", "wall", "kikup", "bck",
		"djam", "mts", "tib", "water", "wtr", "floor", "flr", "tile" })) {
		return false;
	}
	return has({ "sand", "snd", "beach", "drt", "dirt", "gras", "grs", "gravel", "scree", "grnd", "mud", "snow", "snw", "_ice", "soil",
		"earth", "road" });
}

// One triangle of a draw: world places (metres) and the picture's coordinates at its corners.
struct TerrainTriangle { float P[3][3]; float Uv[3][2]; };

// Faces at most this steep count for the picture's size on flat ground (|normal z|).
const float TERRAIN_FLAT_NZ = 0.7f;

// Accumulates the picture's size on the ground (texture units per metre, the same in every direction) over a draw's
// triangles. Flat ones decide: how the coordinates change over the ground seen from above (their 2 x 2 map from world xy),
// weighted by the area seen from above and averaged in log space (a few odd triangles do not decide). A draw without flat
// ground (a cliff, a ramp's side) takes its triangles' less stretched direction instead: there a picture laid on from
// above, or wrapped around, keeps its size.
struct TerrainScaleSum
{
	double Log = 0.0, Weight = 0.0;
	double SteepLog = 0.0, SteepWeight = 0.0;
	void Add(const TerrainTriangle &t)
	{
		const float e1[3] = { t.P[1][0] - t.P[0][0], t.P[1][1] - t.P[0][1], t.P[1][2] - t.P[0][2] };
		const float e2[3] = { t.P[2][0] - t.P[0][0], t.P[2][1] - t.P[0][1], t.P[2][2] - t.P[0][2] };
		const float n[3] = { e1[1] * e2[2] - e1[2] * e2[1], e1[2] * e2[0] - e1[0] * e2[2], e1[0] * e2[1] - e1[1] * e2[0] };
		const float length = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
		const float du1[2] = { t.Uv[1][0] - t.Uv[0][0], t.Uv[1][1] - t.Uv[0][1] };
		const float du2[2] = { t.Uv[2][0] - t.Uv[0][0], t.Uv[2][1] - t.Uv[0][1] };
		const float uv_area = std::fabs(du1[0] * du2[1] - du1[1] * du2[0]);		// twice the area in the picture
		if (!(length > 1e-6f) || !(uv_area > 1e-12f) || !std::isfinite(uv_area)) {
			return;
		}
		if (std::fabs(n[2]) >= TERRAIN_FLAT_NZ * length) {
			const float ground = std::fabs(n[2]);		// twice the area seen from above
			Log += 0.5 * std::log(double(uv_area) / double(ground)) * ground;
			Weight += ground;
			return;
		}
		// In the triangle's own plane: a along e1, b across it. The map from metres to coordinates is D E^-1; its larger
		// singular value is the less stretched direction's texture units per metre.
		const float l1 = std::sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
		if (!(l1 > 1e-6f)) {
			return;
		}
		const double ea = l1, eb = 0.0;									// e1 in (a, b)
		double fa = (e1[0] * e2[0] + e1[1] * e2[1] + e1[2] * e2[2]) / l1;	// e2 in (a, b)
		double fb = length / l1;
		const double det = ea * fb - eb * fa;
		// J = D E^-1 with E = [[ea, fa], [eb, fb]], D = [[du1.x, du2.x], [du1.y, du2.y]].
		const double i00 = fb / det, i01 = -fa / det, i10 = -eb / det, i11 = ea / det;
		const double j00 = du1[0] * i00 + du2[0] * i10, j01 = du1[0] * i01 + du2[0] * i11;
		const double j10 = du1[1] * i00 + du2[1] * i10, j11 = du1[1] * i01 + du2[1] * i11;
		const double sum = j00 * j00 + j01 * j01 + j10 * j10 + j11 * j11, area = j00 * j11 - j01 * j10;
		const double root = std::sqrt(std::fmax(sum * sum * 0.25 - area * area, 0.0));
		const double larger = std::sqrt(sum * 0.5 + root);
		if (!(larger > 1e-9) || !std::isfinite(larger)) {
			return;
		}
		SteepLog += std::log(larger) * length;
		SteepWeight += length;
	}
	// Texture units per metre; 0 when less than a square metre of ground (or of any face, without flat ground) was seen.
	float Scale(void) const
	{
		return Weight >= 2.0 ? float(std::exp(Log / Weight)) : SteepWeight >= 2.0 ? float(std::exp(SteepLog / SteepWeight)) : 0.0f;
	}
};

// How much of a place shows the picture laid on from the sides (terrain.glsl Terrain_Steep, keep in step): by the smooth
// normal (|z|: 1 flat, 0 a wall), and only where the level's mapping really is stretched (the longer axis of a texel
// over the shorter one; a cliff the artist mapped by hand keeps its mapping).
inline float Terrain_Smoothstep(float e0, float e1, float x)
{
	float t = (x - e0) / (e1 - e0);
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	return t * t * (3.0f - 2.0f * t);
}
const float TERRAIN_STEEP_FROM = 0.9f, TERRAIN_STEEP_FULL = 0.6f;		// |normal z|: about 26 and 53 degrees
const float TERRAIN_STRETCH_FROM = 1.15f, TERRAIN_STRETCH_FULL = 1.5f;
inline float Terrain_Steep(float normal_z, float stretch)
{
	return (1.0f - Terrain_Smoothstep(TERRAIN_STEEP_FULL, TERRAIN_STEEP_FROM, std::fabs(normal_z))) *
		Terrain_Smoothstep(TERRAIN_STRETCH_FROM, TERRAIN_STRETCH_FULL, stretch);
}

// Where a share 'alpha' (0..1) of one picture over another changes, the one whose texel stands out further ('height',
// about -0.2..0.2, positive: this one) wins: the picture shows where alpha passes a threshold its height sets, within a
// narrow band, instead of cross-fading (terrain.glsl Terrain_Edge, keep in step). Over texels of all heights the share
// stays about alpha (a thin layer thins out among its low texels, it does not vanish); 0 and 1 stay as they are, and more
// alpha never shows less.
const float TERRAIN_EDGE_BAND = 0.07f;		// half the width of the band in alpha
const float TERRAIN_EDGE_SPREAD = 2.5f;		// height to threshold
inline float Terrain_Edge(float alpha, float height)
{
	float at = 0.5f - height * TERRAIN_EDGE_SPREAD;
	at = at < 0.0f ? 0.0f : at > 1.0f ? 1.0f : at;
	const float threshold = TERRAIN_EDGE_BAND + at * (1.0f - 2.0f * TERRAIN_EDGE_BAND);
	return Terrain_Smoothstep(threshold - TERRAIN_EDGE_BAND, threshold + TERRAIN_EDGE_BAND, alpha);
}

} // namespace vkrhi
