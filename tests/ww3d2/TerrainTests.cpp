// Terrain mapping (vk_terrain.h): which pictures are ground, the picture's size on flat ground, where the sides take over
// on steep slopes, and the edge of blended layers.

#include "vk_terrain.h"

#include <cmath>
#include <cstring>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

// A triangle mapped from above at 'per_metre' texture units per metre, its corner b lifted by 'rise' metres.
vkrhi::TerrainTriangle Mapped(float per_metre, float rise)
{
	vkrhi::TerrainTriangle t = {};
	const float p[3][3] = { { 10.0f, 20.0f, 5.0f }, { 14.0f, 20.0f, 5.0f + rise }, { 10.0f, 24.0f, 5.0f } };
	for (int c = 0; c < 3; ++c) {
		for (int k = 0; k < 3; ++k) {
			t.P[c][k] = p[c][k];
		}
		t.Uv[c][0] = p[c][0] * per_metre;
		t.Uv[c][1] = -p[c][1] * per_metre;
	}
	return t;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Ground pictures of the shipped levels.
	for (const char *name : { "cc_grass1.dds", "l05_grass.tga", "l03_bchsnd.tga", "l01-harddirt.tga", "l02_snow.tga", "l05_gravel.tga",
		"lv8_sand3.tga", "l03_mud.tga", "grnd1.tga", "l07_dedgrs.tga", "l01-scree.tga", "cc_road2.tga", "l02_ice.tga", "desergrass1.tga" }) {
		Check(Terrain_Kind(name), name);
	}
	// Not ground: decals, screens, walls, concrete, tiberium, water, backdrops, effects, foliage.
	for (const char *name : { "d_bh_s_sand1.tga", "d_tk_dirt.tga", "mct_screen-fx.tga", "nodscreeb0000.tga", "w_snddisp.tga", "l02_walldrt.tga",
		"l02_drtconc.tga", "l03_tibgrnd.tga", "l01-tibgrnd.tga", "water_sand.tga", "cht_road.tga", "19_drt_kikup1.tga", "pine_snow.tga",
		"havoc_snow.tga", "0202snowmts.tga", "office.tga", "metal_wall.tga" }) {
		Check(!Terrain_Kind(name), name);
	}

	// The picture's size on flat ground: exact for flat and gently sloped faces, steep faces left out.
	{
		TerrainScaleSum sum;
		sum.Add(Mapped(0.25f, 0.0f));
		Check(std::fabs(sum.Scale() - 0.25f) < 1e-4f, "flat ground: 0.25 units per metre");
		sum.Add(Mapped(0.25f, 1.0f));		// 14 degrees: still from above
		Check(std::fabs(sum.Scale() - 0.25f) < 1e-4f, "a gentle slope mapped from above: the same size");
		sum.Add(Mapped(4.0f, 30.0f));		// 82 degrees: a cliff face, left out
		Check(std::fabs(sum.Scale() - 0.25f) < 1e-4f, "steep faces do not count");
	}
	{
		TerrainScaleSum sum;
		sum.Add(Mapped(0.5f, 0.0f));
		sum.Add(Mapped(0.125f, 0.0f));
		Check(std::fabs(sum.Scale() - 0.25f) < 1e-4f, "two sizes: their mean in log space");
	}
	{
		TerrainScaleSum sum;
		sum.Add(Mapped(0.25f, 40.0f));
		Check(std::fabs(sum.Scale() - 0.25f) < 1e-3f, "only a cliff mapped from above: its unstretched direction gives the size");
		sum.Add(Mapped(0.5f, 0.0f));
		Check(std::fabs(sum.Scale() - 0.5f) < 1e-4f, "flat ground seen: it decides alone");
	}
	{
		// A wall mapped around (u along the ground, v up the face, 2 units per 8 m stretched to 1): its less stretched axis.
		vkrhi::TerrainTriangle t = {};
		const float p[3][3] = { { 0.0f, 0.0f, 0.0f }, { 4.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 16.0f } };
		const float uv[3][2] = { { 0.0f, 0.0f }, { 1.0f, 0.0f }, { 0.0f, 1.0f } };
		memcpy(t.P, p, sizeof(p));
		memcpy(t.Uv, uv, sizeof(uv));
		TerrainScaleSum sum;
		sum.Add(t);
		Check(std::fabs(sum.Scale() - 0.25f) < 1e-4f, "a stretched wall: the size along its less stretched axis");
	}
	{
		TerrainScaleSum sum;
		Check(sum.Scale() == 0.0f, "nothing seen: no size");
		vkrhi::TerrainTriangle degenerate = Mapped(0.0f, 0.0f);
		sum.Add(degenerate);
		sum.Add(Mapped(0.0f, 40.0f));
		Check(sum.Scale() == 0.0f, "triangles without picture coordinates add nothing");
	}

	// The sides take over on steep, stretched faces only.
	Check(Terrain_Steep(1.0f, 1.0f) == 0.0f, "flat ground: the level's mapping");
	Check(Terrain_Steep(0.95f, 1.05f) == 0.0f, "18 degrees: the level's mapping");
	Check(Terrain_Steep(0.5f, 2.0f) == 1.0f, "60 degrees mapped from above: the sides");
	Check(Terrain_Steep(-0.5f, 2.0f) == 1.0f, "an overhang: the sides too");
	Check(Terrain_Steep(0.3f, 1.05f) == 0.0f, "a steep face the artist mapped without stretch keeps its mapping");
	Check(Terrain_Steep(0.7f, 1.43f) > 0.3f && Terrain_Steep(0.7f, 1.43f) < 1.0f, "45 degrees: partly");
	for (float nz = 0.0f; nz < 1.0f; nz += 0.05f) {
		Check(Terrain_Steep(nz, 1.0f / std::fmax(nz, 0.05f)) + 1e-6f >= Terrain_Steep(nz + 0.05f, 1.0f / (nz + 0.05f)),
			"steeper (and so more stretched when mapped from above): never less of the sides");
	}

	// The edge of a layer follows the pictures.
	Check(Terrain_Edge(0.0f, 0.5f) == 0.0f && Terrain_Edge(1.0f, -0.5f) == 1.0f, "none and all of the layer stay");
	Check(std::fabs(Terrain_Edge(0.5f, 0.0f) - 0.5f) < 1e-6f, "half and level: half");
	Check(Terrain_Edge(0.5f, 0.2f) > 0.9f, "half, the layer's texel stands out: the layer");
	Check(Terrain_Edge(0.5f, -0.2f) < 0.1f, "half, the layer's texel lies low: the ground under it");
	Check(Terrain_Edge(0.35f, 0.0f) < 0.2f && Terrain_Edge(0.65f, 0.0f) > 0.8f, "a narrower band than the smear");
	for (float a = 0.0f; a < 1.0f; a += 0.02f) {
		Check(Terrain_Edge(a + 0.02f, 0.1f) + 1e-6f >= Terrain_Edge(a, 0.1f), "more of the layer never shows less");
	}
	// Over texels of all heights a layer keeps about the share the artist painted (a 40 % rock layer over grass must not vanish).
	for (float a : { 0.15f, 0.4f, 0.6f, 0.85f }) {
		float sum = 0.0f;
		int count = 0;
		for (float h = -0.2f; h <= 0.2001f; h += 0.01f) {
			sum += Terrain_Edge(a, h);
			++count;
		}
		Check(std::fabs(sum / count - a) < 0.08f, "the layer's share is kept on average");
	}

	if (Failures == 0) {
		std::cout << "TerrainTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
