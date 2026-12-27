// Procedural scatter placement (geometry probe, vk_scatter_place.h): deterministic for one seed, nothing on steep
// triangles, rubble only in the band at a wall's foot, and the density per square metre met.

#include "vk_scatter_place.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

std::vector<float> Scatter_All(const float *t, float density, uint32_t seed)
{
	std::vector<float> points;
	uint32_t random = seed;
	vkrhi::Scatter_Triangle(t, density, random, [&](const float *p, const float *) { points.insert(points.end(), p, p + 3); });
	return points;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// A flat 10 x 10 m quad as two triangles, one wound each way (level meshes come in both).
	const float flat_a[9] = { 0, 0, 0, 10, 0, 0, 10, 10, 0 };
	const float flat_b[9] = { 0, 0, 0, 0, 10, 0, 10, 10, 0 };

	// Deterministic for one seed, different for another.
	const std::vector<float> first = Scatter_All(flat_a, 3.0f, 12345u), again = Scatter_All(flat_a, 3.0f, 12345u);
	Check(!first.empty() && first == again, "same seed: same placement");
	Check(Scatter_All(flat_a, 3.0f, 777u) != first, "other seed: other placement");

	// Points lie on the triangle.
	bool inside = true;
	for (size_t i = 0; i < first.size(); i += 3) {
		inside = inside && first[i] >= -1e-4f && first[i] <= 10.0001f && first[i + 1] >= -1e-4f && first[i + 1] <= first[i] + 1e-4f && first[i + 2] == 0.0f;
	}
	Check(inside, "every point on its triangle");

	// Nothing lands on a triangle steeper than the limit: a 60 degree slope and a vertical wall get none; a gentle
	// 20 degree slope does.
	const float s60 = std::tan(60.0f * 3.14159265f / 180.0f), s20 = std::tan(20.0f * 3.14159265f / 180.0f);
	const float steep[9] = { 0, 0, 0, 10, 0, 0, 10, 10, 10 * s60 };
	const float gentle[9] = { 0, 0, 0, 10, 0, 0, 10, 10, 10 * s20 };
	const float wall[9] = { 0, 5, 0, 10, 5, 0, 10, 5, 4 };
	Check(Scatter_All(steep, 3.0f, 9u).empty(), "60 degree slope: nothing");
	Check(Scatter_All(wall, 3.0f, 9u).empty(), "vertical wall: nothing");
	Check(!Scatter_All(gentle, 3.0f, 9u).empty(), "20 degree slope: scattered");
	float n[3], area;
	Check(Scatter_Normal(wall, n, area) && Scatter_Is_Wall(n), "a vertical triangle is a wall");
	Check(Scatter_Normal(flat_a, n, area) && !Scatter_Is_Wall(n) && Scatter_Is_Ground(n), "flat ground is ground, not a wall");
	Check(!Scatter_Normal(steep, n, area) || !Scatter_Is_Wall(n) || std::fabs(n[2]) < SCATTER_WALL_UP, "wall test consistent");
	const float degenerate[9] = { 0, 0, 0, 1, 1, 1, 2, 2, 2 };
	Check(!Scatter_Normal(degenerate, n, area), "degenerate triangle has no normal");

	// The wall-foot band: a vertical wall from (0,0) to (10,0), 4 m high, standing on the ground at z = 0.
	const float foot_wall[9] = { 0, 0, 0, 10, 0, 0, 5, 0, 4 };
	const float one_metre[3] = { 5, 1, 0 }, three_metres[3] = { 5, 3, 0 }, beyond_end[3] = { 11.2f, 0.5f, 0 };
	Check(Scatter_Near_Wall(one_metre, foot_wall), "ground 1 m from a wall: in the band");
	Check(!Scatter_Near_Wall(three_metres, foot_wall), "ground 3 m from a wall: outside");
	Check(Scatter_Near_Wall(beyond_end, foot_wall), "just past the wall's end: in the band");
	// A wall that hangs 5 m above the ground (a bridge's side) drops nothing under it.
	const float high_wall[9] = { 0, 0, 5, 10, 0, 5, 5, 0, 9 };
	const float under[3] = { 5, 0.5f, 0 };
	Check(!Scatter_Near_Wall(under, high_wall), "overhanging wall: nothing below");
	Check(std::fabs(Scatter_Point_Triangle_Distance(one_metre, foot_wall) - 1.0f) < 1e-4f, "point-triangle distance 1 m");

	// Density per square metre within 10 % on the flat quad (100 m^2), averaged over seeds so the test is not luck.
	for (float density : { 0.5f, 2.0f, 6.0f }) {
		double total = 0.0;
		const int runs = 20;
		for (int s = 0; s < runs; ++s) {
			total += double(Scatter_All(flat_a, density, 1000u + uint32_t(s) * 7919u).size() / 3);
			total += double(Scatter_All(flat_b, density, 5000u + uint32_t(s) * 104729u).size() / 3);
		}
		const double per_m2 = total / runs / 100.0;
		Check(std::fabs(per_m2 - density) <= density * 0.1, "density per square metre within 10 %");
	}
	// A single run on the quad meets it too (the count is exact in expectation, rounding is the only noise).
	const size_t one = Scatter_All(flat_a, 4.0f, 31u).size() / 3 + Scatter_All(flat_b, 4.0f, 37u).size() / 3;
	Check(one >= 360 && one <= 440, "one run: 4 per m^2 on 100 m^2 within 10 %");

	// In steps (a large terrain triangle in the wall band can take milliseconds, so planting pauses inside it): the
	// same points and the same random state after it as at once, for any step size, also when the emitter draws from
	// the same sequence (as the band and Scatter_Emit do). A step does at most its limit, 0 counts as 1.
	{
		const float big[9] = { 0, 0, 0, 60, 0, 0, 60, 60, 3 };		// 1800 m^2
		for (uint32_t step : { 0u, 1u, 7u, 512u, 100000u }) {
			std::vector<float> at_once, stepped;
			uint32_t r1 = 4242u, r2 = 4242u;
			Scatter_Triangle(big, 2.0f, r1, [&](const float *p, const float *b) {
				at_once.insert(at_once.end(), p, p + 3);
				at_once.push_back(b[0]);
				at_once.push_back(float(Scatter_Next(r1) & 0xFFFF));
			});
			ScatterCursor cursor;
			bool limited = true;
			int calls = 0;
			while (!Scatter_Cursor_Done(cursor) && calls < 100000) {
				const uint32_t done = Scatter_Triangle_Step(big, 2.0f, r2, cursor, step, [&](const float *p, const float *b) {
					stepped.insert(stepped.end(), p, p + 3);
					stepped.push_back(b[0]);
					stepped.push_back(float(Scatter_Next(r2) & 0xFFFF));
				});
				limited = limited && done <= std::max(step, 1u);
				++calls;
			}
			Check(!at_once.empty() && stepped == at_once, "in steps: same points as at once");
			Check(r1 == r2, "in steps: same random state after the triangle");
			Check(limited, "in steps: at most the limit per step");
			Check(step == 0 || step >= at_once.size() / 5 || calls > 1, "in steps: a small limit takes several steps");
		}
		// Steep and degenerate triangles: done after one call, nothing emitted, the count's random draw as at once.
		for (const float *t : { steep, degenerate }) {
			uint32_t r1 = 99u, r2 = 99u;
			int emitted = 0;
			Scatter_Triangle(t, 3.0f, r1, [&](const float *, const float *) { ++emitted; });
			ScatterCursor cursor;
			Check(Scatter_Triangle_Step(t, 3.0f, r2, cursor, 5, [&](const float *, const float *) { ++emitted; }) == 0, "steep in steps: nothing");
			Check(Scatter_Cursor_Done(cursor) && emitted == 0 && r1 == r2, "steep in steps: done at once");
		}
		Check(Scatter_Step_Candidates(512, 1) == 512 && Scatter_Step_Candidates(512, 8) == 64 && Scatter_Step_Candidates(512, 4000) == 1 &&
			Scatter_Step_Candidates(512, 0) == 512, "candidates per step by their weight");
	}

	// Ground lit at run time (C&C_Glacier_Flying: no prelit level geometry): the light at a ground point as the fixed
	// function pipeline gives it, material colours times the global ambient, each lamp's ambient and its diffuse by the
	// angle, point lamps faded by distance and cut at their range, the sum clamped to 1.
	{
		auto near = [](const float *a, float r, float g, float b) {
			return std::fabs(a[0] - r) < 1e-3f && std::fabs(a[1] - g) < 1e-3f && std::fabs(a[2] - b) < 1e-3f;
		};
		ScatterLighting lit;
		lit.Ambient[0] = 0.2f; lit.Ambient[1] = 0.2f; lit.Ambient[2] = 0.3f;
		const float up[3] = { 0, 0, 1 }, at[3] = { 0, 0, 0 };
		float light[3];
		Scatter_Lit_Light(lit, at, up, light);
		Check(near(light, 0.2f, 0.2f, 0.3f), "lit ground: no lamps, the global ambient");

		ScatterLamp &sun = lit.Lamp[lit.Lamps++];
		sun.Directional = true;
		sun.Direction[0] = 0; sun.Direction[1] = 0; sun.Direction[2] = -1;		// shining straight down
		sun.Diffuse[0] = 0.5f; sun.Diffuse[1] = 0.4f; sun.Diffuse[2] = 0.3f;
		sun.Ambient[0] = 0.1f; sun.Ambient[1] = 0.1f; sun.Ambient[2] = 0.1f;
		Scatter_Lit_Light(lit, at, up, light);
		Check(near(light, 0.8f, 0.7f, 0.7f), "lit ground: a sun overhead adds its diffuse and ambient");
		const float down[3] = { 0, 0, -1 };
		Scatter_Lit_Light(lit, at, down, light);
		Check(near(light, 0.3f, 0.3f, 0.4f), "lit ground: facing away from the sun, ambient only");
		const float tilted[3] = { 0.70710678f, 0, 0.70710678f };
		Scatter_Lit_Light(lit, at, tilted, light);
		Check(near(light, 0.3f + 0.5f * 0.70710678f, 0.3f + 0.4f * 0.70710678f, 0.4f + 0.3f * 0.70710678f), "lit ground: diffuse by the angle");

		// Material colours: ambient light times the material's ambient, diffuse light times its diffuse.
		ScatterLighting tinted = lit;
		tinted.MaterialAmbient[0] = 0.5f; tinted.MaterialAmbient[1] = 1.0f; tinted.MaterialAmbient[2] = 1.0f;
		tinted.MaterialDiffuse[0] = 1.0f; tinted.MaterialDiffuse[1] = 0.5f; tinted.MaterialDiffuse[2] = 1.0f;
		Scatter_Lit_Light(tinted, at, up, light);
		Check(near(light, 0.15f + 0.5f, 0.3f + 0.2f, 0.4f + 0.3f), "lit ground: material ambient and diffuse colours");

		// A point lamp 2 m above with attenuation 1 / (1 + 0.5 d): half its diffuse at 2 m; nothing beyond its range.
		ScatterLighting lamp_only;
		ScatterLamp &lamp = lamp_only.Lamp[lamp_only.Lamps++];
		lamp.Position[0] = 0; lamp.Position[1] = 0; lamp.Position[2] = 2;
		lamp.Diffuse[0] = 1.0f; lamp.Diffuse[1] = 1.0f; lamp.Diffuse[2] = 1.0f;
		lamp.Attenuation[0] = 1.0f; lamp.Attenuation[1] = 0.5f; lamp.Attenuation[2] = 0.0f;
		lamp.Range = 10.0f;
		Scatter_Lit_Light(lamp_only, at, up, light);
		Check(near(light, 0.5f, 0.5f, 0.5f), "lit ground: point lamp faded by distance");
		lamp.Range = 1.5f;
		Scatter_Lit_Light(lamp_only, at, up, light);
		Check(near(light, 0.0f, 0.0f, 0.0f), "lit ground: point lamp out of range");

		// Several bright lamps: clamped to 1 as the vertex colour is.
		ScatterLighting bright = lit;
		bright.Lamp[bright.Lamps++] = sun;
		bright.Lamp[bright.Lamps++] = sun;
		Scatter_Lit_Light(bright, at, up, light);
		Check(near(light, 1.0f, 1.0f, 1.0f), "lit ground: clamped to 1");
	}

	// Ground classes: rock ground gets the most, snow and ice more than soil (snow-covered maps have little else to
	// carry scatter), grass none of its own.
	Check(Scatter_Ground_Density(true, false, false) == SCATTER_DENSITY_ROCK_GROUND, "rock ground density");
	Check(Scatter_Ground_Density(false, true, false) == SCATTER_DENSITY_SNOW, "snow and ice ground density");
	Check(Scatter_Ground_Density(false, false, false) == SCATTER_DENSITY_SOIL, "soil density");
	Check(Scatter_Ground_Density(true, true, false) == SCATTER_DENSITY_SNOW, "snow-covered rock: snow (it buries the pebbles)");
	Check(Scatter_Ground_Density(false, true, true) == 0.0f && Scatter_Ground_Density(true, false, true) == 0.0f, "grass: none of its own");
	Check(SCATTER_DENSITY_SOIL < SCATTER_DENSITY_SNOW && SCATTER_DENSITY_SNOW < SCATTER_DENSITY_ROCK_GROUND, "snow between soil and rock");

	// Ground with vertex normals (lit at run time): a cave roof is flat too, but its normals point down; nothing on it.
	{
		const float up_n[9] = { 0, 0, 1, 0.1f, 0, 0.99f, 0, 0.1f, 0.99f }, down_n[9] = { 0, 0, -1, 0.1f, 0, -0.99f, 0, 0, -1 };
		const float mixed[9] = { 0, 0, 1, 0, 0, 1, 0, 0, -1 };
		Check(Scatter_Normals_Face_Up(up_n), "vertex normals up: ground");
		Check(!Scatter_Normals_Face_Up(down_n), "vertex normals down: a roof");
		Check(Scatter_Normals_Face_Up(mixed), "mostly up: ground");
	}

	// A picture blended over the ground (C&C_Glacier_Flying: ice over snowy rock): the colour goes to the top picture's
	// by the layer's alpha at the point.
	{
		const float base[3] = { 0.4f, 0.4f, 0.4f }, top[3] = { 0.6f, 0.7f, 0.8f }, alpha[3] = { 1.0f, 0.0f, 0.5f };
		float color[3];
		const float corner0[3] = { 1, 0, 0 }, corner1[3] = { 0, 1, 0 }, middle[3] = { 0, 0.5f, 0.5f };
		memcpy(color, base, sizeof(color));
		Scatter_Blend_Layer(color, top, alpha, corner0);
		Check(std::fabs(color[0] - 0.6f) < 1e-5f && std::fabs(color[2] - 0.8f) < 1e-5f, "layer: opaque corner takes the top picture");
		memcpy(color, base, sizeof(color));
		Scatter_Blend_Layer(color, top, alpha, corner1);
		Check(std::fabs(color[0] - 0.4f) < 1e-5f && std::fabs(color[2] - 0.4f) < 1e-5f, "layer: clear corner keeps the ground");
		memcpy(color, base, sizeof(color));
		Scatter_Blend_Layer(color, top, alpha, middle);
		Check(std::fabs(color[1] - (0.4f + 0.25f * 0.3f)) < 1e-5f, "layer: alpha interpolated over the triangle");
	}
	// Colour. The vertex colour is a D3DCOLOR, stored B, G, R, A in memory: the light comes out in R, G, B order.
	{
		const uint8_t warm[4] = { 51, 153, 255, 7 };		// blue 0.2, green 0.6, red 1.0
		float light[3];
		Scatter_Vertex_Light(warm, light);
		Check(std::fabs(light[0] - 1.0f) < 1e-3f && std::fabs(light[1] - 0.6f) < 1e-3f && std::fabs(light[2] - 0.2f) < 1e-3f,
			"vertex light: red from the third byte, blue from the first");
	}
	{
		const float ground[3] = { 0.20f, 0.18f, 0.16f };		// dark gravel
		const float wall[3] = { 0.70f, 0.70f, 0.80f };			// bright bluish concrete
		const float light[3] = { 0.30f, 0.30f, 0.45f };		// night
		float rock[3], rubble[3];
		Scatter_Instance_Color(ground, nullptr, light, rock);
		for (int c = 0; c < 3; ++c) {
			Check(std::fabs(rock[c] - ground[c] * light[c]) < 1e-4f, "rock: the ground's colour times its light");
		}
		Scatter_Instance_Color(ground, wall, light, rubble);
		// As bright as the ground it lies on (within the small lift the wall may give), not as the wall above.
		const float lit_ground = Scatter_Luma(rock), lit_rubble = Scatter_Luma(rubble);
		Check(lit_rubble <= lit_ground * 1.15f + 1e-4f && lit_rubble >= lit_ground * 0.95f, "rubble: brightness of the ground under it");
		// The wall's hue: bluer than the gravel.
		Check(rubble[2] / rubble[0] > rock[2] / rock[0] * 1.05f, "rubble: the wall's hue");
		// A dark wall on bright sand stays a little darker than the sand, but not black.
		const float sand[3] = { 0.80f, 0.75f, 0.60f }, dark_wall[3] = { 0.15f, 0.15f, 0.15f }, sun[3] = { 0.9f, 0.8f, 0.6f };
		float lit_sand[3], dark_rubble[3];
		Scatter_Instance_Color(sand, nullptr, sun, lit_sand);
		Scatter_Instance_Color(sand, dark_wall, sun, dark_rubble);
		Check(Scatter_Luma(dark_rubble) >= Scatter_Luma(lit_sand) * 0.8f && Scatter_Luma(dark_rubble) <= Scatter_Luma(lit_sand) + 1e-4f,
			"rubble of a dark wall: close to the ground's brightness");
		// Clamped to 0..1, black stays black.
		const float white[3] = { 1.0f, 1.0f, 1.0f }, black[3] = { 0.0f, 0.0f, 0.0f }, strong[3] = { 1.0f, 1.0f, 1.0f };
		float out[3];
		Scatter_Instance_Color(white, black, strong, out);
		Check(out[0] >= 0.0f && out[0] <= 1.0f && out[1] <= 1.0f && out[2] <= 1.0f && std::isfinite(out[0]), "rubble of a black wall: finite, in range");
		Scatter_Instance_Color(black, white, strong, out);
		Check(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f, "rubble on black ground: black");
	}

	// Ground clutter (GroundClutter): no chunk larger than SCATTER_MAX_EXTENT across at any seed, rocks and rubble (mine
	// readability, docs/specs/visual-geometry.md); the extent is the largest distance between two corners of the shape
	// as scatter.vert builds it.
	{
		bool capped = true;
		float largest = 0.0f;
		int big[2] = {};
		for (uint32_t seed = 0; seed < 100000u; ++seed) {
			for (int kind = 0; kind < 2; ++kind) {
				const float extent = Scatter_Instance_Extent(seed, kind);
				largest = std::max(largest, extent);
				capped = capped && extent <= SCATTER_MAX_EXTENT && extent > 0.0f;
				big[kind] += extent >= SCATTER_MAX_EXTENT * 0.5f ? 1 : 0;
			}
		}
		Check(SCATTER_MAX_EXTENT <= 0.25f, "size cap: at most 25 cm");
		Check(capped, "size cap: every instance within SCATTER_MAX_EXTENT");
		Check(largest > SCATTER_MAX_EXTENT * 0.8f, "size cap: the biggest come near the cap (still visible)");
		// Visible by eye (user decision 2026-12-25): most chunks sit near the cap, not at the small end.
		Check(big[0] > 60000 && big[1] > 60000, "size cap: most chunks at least half the cap across");
	}

	// Three rubble shapes (jittered box, wedge, chipped box), each picked from the seed at least 20 % of the time.
	{
		int count[SCATTER_RUBBLE_SHAPES] = {};
		for (uint32_t seed = 0; seed < 1000u; ++seed) {
			const int shape = Scatter_Rubble_Shape(seed);
			Check(shape >= 0 && shape < SCATTER_RUBBLE_SHAPES, "shapes: in range");
			if (shape >= 0 && shape < SCATTER_RUBBLE_SHAPES) {
				++count[shape];
			}
		}
		Check(SCATTER_RUBBLE_SHAPES == 3, "shapes: three");
		for (int shape = 0; shape < SCATTER_RUBBLE_SHAPES; ++shape) {
			Check(count[shape] >= 200, "shapes: each at least 20 %");
		}
	}

	// Density setting (GroundClutterDensity): low plants half of high within 10 % on the flat quad; high is the probe's.
	{
		Check(Scatter_Clutter_Density(2) == 4.0f, "density: high is the probe's 4 per square metre");
		Check(Scatter_Clutter_Density(0) == Scatter_Clutter_Density(1) && Scatter_Clutter_Density(9) == Scatter_Clutter_Density(2),
			"density: out of range clamps");
		double low = 0.0, high = 0.0;
		for (int s = 0; s < 20; ++s) {
			low += double(Scatter_All(flat_a, Scatter_Clutter_Density(1), 300u + uint32_t(s) * 7919u).size() / 3);
			high += double(Scatter_All(flat_a, Scatter_Clutter_Density(2), 900u + uint32_t(s) * 104729u).size() / 3);
		}
		Check(high > 0.0 && std::fabs(low / high - 0.5) <= 0.05, "density: low plants half of high within 10 %");
	}

	// Short grass at the wall foot (td-31b5c8): cut most at the wall, full height from the band's edge on, never growing
	// back on the way to the wall; at the foot the grass is lower than the chunks stand (Islands grass 0.38 to 0.40 m,
	// grass.vert's mean blade length 0.95 of the type's height).
	{
		Check(Scatter_Grass_Shorten(0.0f) == SCATTER_GRASS_SHORTEN, "short grass: most cut at the wall");
		Check(Scatter_Grass_Shorten(SCATTER_GRASS_SHORT_FULL) == SCATTER_GRASS_SHORTEN, "short grass: most cut up to the full distance");
		Check(Scatter_Grass_Shorten(SCATTER_WALL_BAND) == 0.0f && Scatter_Grass_Shorten(5.0f) == 0.0f, "short grass: full height from the band's edge");
		bool falling = true;
		for (int i = 1; i <= 150; ++i) {
			falling &= Scatter_Grass_Shorten(float(i) * 0.01f) <= Scatter_Grass_Shorten(float(i - 1) * 0.01f);
		}
		Check(falling, "short grass: never longer nearer the wall");
		Check(Scatter_Grass_Shorten_Byte(0.0f) == 0 && Scatter_Grass_Shorten_Byte(1.0f) == 127 && Scatter_Grass_Shorten_Byte(-1.0f) == 0,
			"short grass: byte range");
		Check(std::fabs(float(Scatter_Grass_Shorten_Byte(SCATTER_GRASS_SHORTEN)) / 127.0f - SCATTER_GRASS_SHORTEN) <= 0.5f / 127.0f,
			"short grass: byte keeps the share");
		double top[2] = {};
		const uint32_t seeds = 10000u;
		for (uint32_t seed = 0; seed < seeds; ++seed) {
			for (int kind = 0; kind < 2; ++kind) {
				top[kind] += double(Scatter_Instance_Top(seed, kind)) / double(seeds);
			}
		}
		const float grass_at_foot = 0.40f * 0.95f * (1.0f - SCATTER_GRASS_SHORTEN);
		Check(top[0] > 0.02 && top[1] > 0.02, "short grass: chunks stand above the ground");
		Check(grass_at_foot <= float(std::min(top[0], top[1])), "short grass: grass at the foot no higher than the mean chunk");
		std::cout << "short grass: chunk tops rock " << top[0] << " m, rubble " << top[1] << " m, grass at the foot " << grass_at_foot << " m\n";
	}

	if (Failures == 0) {
		std::cout << "scatter place tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
