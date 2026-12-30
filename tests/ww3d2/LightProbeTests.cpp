// Light probes (rhi_light_probes.h, docs/specs/relit-world.md decision 4): L1 SH of the probes, the trilinear lookup with
// validity and normal weights, the brick grid and its cap, half packing, and the cache format with its rejections.

#include "rhi_light_probes.h"
#include "rhi_light_probe_bake.h"
#include "rhi_glow.h"
#include "vk_ceiling_fixture.h"
#include "vk_relit_world.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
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

bool Near(float a, float b, float tolerance)
{
	return std::fabs(a - b) <= tolerance;
}

constexpr float PI = 3.14159265358979f;

// Stratified directions over the sphere (equal area: z uniform, phi uniform), count = n * 2n.
std::vector<std::array<float, 3>> Sphere_Directions(int n)
{
	std::vector<std::array<float, 3>> dirs;
	for (int i = 0; i < n; ++i) {
		for (int j = 0; j < 2 * n; ++j) {
			const float z = 1.0f - 2.0f * (i + 0.5f) / n;
			const float phi = 2.0f * PI * (j + 0.5f) / (2 * n);
			const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
			dirs.push_back({ r * std::cos(phi), r * std::sin(phi), z });
		}
	}
	return dirs;
}

// A probe whose irradiance is 'value' for every normal (a uniform sky of radiance value / pi).
RhiLightProbe Uniform_Probe(float value, float validity)
{
	RhiProbeSh sh;
	const float radiance = value / PI;
	const float dir[3] = { 0.0f, 0.0f, 1.0f };
	const float rgb[3] = { radiance, radiance, radiance };
	// Only the DC term matters for a uniform sky: add it as a full sphere of one direction, then cancel the direction.
	Sh_Add_Radiance(sh, dir, rgb, 4.0f * PI);
	for (int c = 0; c < 3; ++c) {
		sh.C[c * 4 + 3] = 0.0f;
	}
	return Light_Probe_Pack(sh, validity);
}

RhiLightProbes Two_Brick_Grid()
{
	RhiLightProbes probes;
	const float origin[3] = { 0.0f, 0.0f, 0.0f };
	Light_Probes_Init(probes, origin, LIGHT_PROBE_SPACING, 2, 1, 1);
	return probes;
}

// Two triangles of the quad a, b, c, d (counter-clockwise seen from where its front faces).
void Add_Quad(RhiProbeBakeScene &scene, const float a[3], const float b[3], const float c[3], const float d[3], uint32_t material, bool two_sided = false)
{
	RhiProbeBakeTriangle t0 = {}, t1 = {};
	for (int k = 0; k < 3; ++k) {
		t0.V[0][k] = a[k]; t0.V[1][k] = b[k]; t0.V[2][k] = c[k];
		t1.V[0][k] = a[k]; t1.V[1][k] = c[k]; t1.V[2][k] = d[k];
	}
	t0.Material = t1.Material = material;
	t0.TwoSided = t1.TwoSided = two_sided ? 1u : 0u;
	scene.Triangles.push_back(t0);
	scene.Triangles.push_back(t1);
}

// An axis-aligned box from lo to hi; inward = true: its faces front the inside (a room), false: the outside (a solid block).
void Add_Box(RhiProbeBakeScene &scene, const float lo[3], const float hi[3], bool inward, uint32_t material)
{
	float c[8][3];
	for (int i = 0; i < 8; ++i) {
		c[i][0] = (i & 1) ? hi[0] : lo[0];
		c[i][1] = (i & 2) ? hi[1] : lo[1];
		c[i][2] = (i & 4) ? hi[2] : lo[2];
	}
	// Faces wound to front the outside.
	const int faces[6][4] = { { 0, 2, 3, 1 }, { 4, 5, 7, 6 }, { 0, 1, 5, 4 }, { 2, 6, 7, 3 }, { 0, 4, 6, 2 }, { 1, 3, 7, 5 } };
	for (const auto &f : faces) {
		if (inward) Add_Quad(scene, c[f[3]], c[f[2]], c[f[1]], c[f[0]], material);
		else Add_Quad(scene, c[f[0]], c[f[1]], c[f[2]], c[f[3]], material);
	}
}

bool Brute_Trace(const RhiProbeBakeScene &scene, const float o[3], const float dir[3], float tmax, RhiProbeBakeHit &hit)
{
	RhiProbeBakeScene one;
	one.Colors = scene.Colors;
	bool found = false;
	float best = tmax;
	for (const RhiProbeBakeTriangle &t : scene.Triangles) {
		one.Triangles.assign(1, t);
		Light_Probe_Bake_Build(one);
		RhiProbeBakeHit h;
		if (Light_Probe_Bake_Trace(one, o, dir, best, h)) {
			best = h.T;
			hit = h;
			found = true;
		}
	}
	return found;
}

} // namespace

int main()
{
	// The spec's numbers.
	Check(LIGHT_PROBE_SPACING == 2.0f, "2 m spacing");
	Check(LIGHT_PROBE_BRICK == 4, "4x4x4 bricks");
	Check(LIGHT_PROBE_MAX == 262144, "cap 262144 probes");
	Check(LIGHT_PROBE_INVALID_BACKFACE_SHARE == 0.3f, "invalid above 30 % back faces");
	Check(sizeof(RhiLightProbe) == 32, "probe packs to 32 bytes (12 SH halves, validity, lift, open share, pad)");

	// Half packing round trip.
	{
		const float values[] = { 0.0f, 1.0f, -1.0f, 0.333f, 12.5f, -0.002f, 1000.0f };
		for (float v : values) {
			Check(Near(Light_Probe_Half_To_Float(Light_Probe_Float_To_Half(v)), v, std::fabs(v) * 1e-3f + 1e-4f), "half round trip");
		}
		Check(Light_Probe_Half_To_Float(Light_Probe_Float_To_Half(1e9f)) <= 65504.0f, "half clamps to its max");
		Check(Light_Probe_Half_To_Float(Light_Probe_Float_To_Half(NAN)) == 0.0f, "NaN packs to 0");
	}

	const auto dirs = Sphere_Directions(32);
	const float solid = 4.0f * PI / dirs.size();
	const float normals[][3] = { { 0, 0, 1 }, { 0, 0, -1 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0.577f, 0.577f, 0.577f } };

	// A uniform sky gives the same irradiance (pi x radiance) for every normal.
	{
		RhiProbeSh sh;
		const float rgb[3] = { 0.5f, 0.25f, 1.0f };
		for (const auto &d : dirs) {
			Sh_Add_Radiance(sh, d.data(), rgb, solid);
		}
		for (const auto &n : normals) {
			float e[3];
			Sh_Irradiance(sh, n, e);
			Check(Near(e[0], PI * 0.5f, 0.01f), "uniform sky red");
			Check(Near(e[1], PI * 0.25f, 0.01f), "uniform sky green");
			Check(Near(e[2], PI * 1.0f, 0.01f), "uniform sky blue");
		}
	}

	// A single directional light gives the cosine lobe within 10 % of its peak on the lit side (away from the horizon, where
	// L1 cannot follow the clamp: at most 12.5 % there) and almost nothing on the far side; the mean is exact.
	{
		RhiProbeSh sh;
		const float light[3] = { 0.0f, 0.6f, 0.8f };
		const float rgb[3] = { 2.0f, 2.0f, 2.0f };
		Sh_Add_Radiance(sh, light, rgb, 1.0f);
		double mean = 0.0;
		bool lit_ok = true;
		bool far_ok = true;
		bool horizon_ok = true;
		for (const auto &n : dirs) {
			float e[3];
			Sh_Irradiance(sh, n.data(), e);
			const float c = n[0] * light[0] + n[1] * light[1] + n[2] * light[2];
			const float exact = 2.0f * std::max(0.0f, c);
			if (c >= 0.1f && std::fabs(e[0] - exact) > 0.1f * 2.0f) lit_ok = false;
			if (c <= -0.3f && e[0] > 0.05f * 2.0f) far_ok = false;
			if (std::fabs(e[0] - exact) > 0.13f * 2.0f) horizon_ok = false;
			mean += e[0];
		}
		mean /= dirs.size();
		Check(lit_ok, "directional light: cosine lobe within 10 % on the lit side");
		Check(far_ok, "directional light: dark on the far side");
		Check(horizon_ok, "directional light: within 13 % at the horizon");
		Check(Near(float(mean), 2.0f / 4.0f, 0.01f), "directional light: mean irradiance exact (I / 4)");
		float e[3];
		Sh_Irradiance(sh, light, e);
		Check(Near(e[0], 2.0f, 0.02f), "directional light: peak = intensity");
	}

	// No light: zero, never NaN.
	{
		RhiProbeSh sh;
		float e[3];
		Sh_Irradiance(sh, normals[0], e);
		Check(e[0] == 0.0f && e[1] == 0.0f && e[2] == 0.0f, "empty probe gives 0");
	}

	// Grid and bricks.
	{
		RhiLightProbes probes = Two_Brick_Grid();
		Check(probes.Bricks.size() == 2 && probes.Bricks[0] == -1 && probes.Bricks[1] == -1, "bricks start empty");
		Check(Light_Probes_Add_Brick(probes, 0, 0, 0) == 0, "first brick");
		Check(Light_Probes_Add_Brick(probes, 1, 0, 0) == 1, "second brick");
		Check(Light_Probes_Add_Brick(probes, 1, 0, 0) == 1, "adding a brick again returns it");
		Check(Light_Probes_Add_Brick(probes, 2, 0, 0) == -1, "brick outside the grid refused");
		Check(probes.Probes.size() == 2 * 64, "64 probes per brick");
		RhiLightProbe *p = Light_Probes_At(probes, 5, 3, 2);
		Check(p == &probes.Probes[64 + 1 + 3 * 4 + 2 * 16], "probe 5,3,2 is in brick 1 at local 1,3,2");
		Check(Light_Probes_At(probes, 8, 0, 0) == nullptr, "probe outside the grid");
		float pos[3];
		Light_Probe_Position(probes, 5, 3, 2, pos);
		Check(pos[0] == 10.0f && pos[1] == 6.0f && pos[2] == 4.0f, "probe position = origin + index x spacing");
		Check(probes.SpacingZ == LIGHT_PROBE_SPACING, "without a vertical spacing it is the horizontal one");

		// A grid finer vertically than horizontally (interiors keep 2 m between layers when the cap makes x and y coarser).
		RhiLightProbes tall;
		const float origin[3] = { 0.0f, 0.0f, -8.0f };
		Light_Probes_Init(tall, origin, 4.0f, 2, 1, 1, 2.0f);
		Check(tall.Spacing == 4.0f && tall.SpacingZ == 2.0f, "grid keeps both spacings");
		Light_Probe_Position(tall, 5, 3, 2, pos);
		Check(pos[0] == 20.0f && pos[1] == 12.0f && pos[2] == -4.0f, "probe position: x, y by the spacing, z by the vertical spacing");
		Light_Probes_Add_Brick(tall, 0, 0, 0);
		*Light_Probes_At(tall, 0, 0, 1) = Uniform_Probe(1.0f, 1.0f);	// z = -6
		*Light_Probes_At(tall, 0, 0, 2) = Uniform_Probe(3.0f, 1.0f);	// z = -4
		const float side[3] = { 1.0f, 0.0f, 0.0f };
		const float at[3] = { 0.0f, 0.0f, -5.5f };	// a quarter of the way from -6 to -4
		float e[3];
		Check(Light_Probes_Irradiance(tall, at, side, e) && Near(e[0], 1.5f, 1e-3f), "lookup interpolates z over the vertical spacing");
	}

	// The cap is enforced: 4096 bricks of 64 probes, no more.
	{
		RhiLightProbes probes;
		const float origin[3] = { 0.0f, 0.0f, 0.0f };
		Light_Probes_Init(probes, origin, LIGHT_PROBE_SPACING, 64, 64, 2);
		int added = 0;
		for (int i = 0; i < 64 * 64 * 2; ++i) {
			if (Light_Probes_Add_Brick(probes, i % 64, (i / 64) % 64, i / 4096) >= 0) ++added;
		}
		Check(added == LIGHT_PROBE_MAX / 64, "cap: 4096 bricks");
		Check(probes.Probes.size() == size_t(LIGHT_PROBE_MAX), "cap: 262144 probes");
	}

	// Lookup.
	{
		RhiLightProbes probes = Two_Brick_Grid();
		Light_Probes_Add_Brick(probes, 0, 0, 0);
		Light_Probes_Add_Brick(probes, 1, 0, 0);
		*Light_Probes_At(probes, 0, 0, 0) = Uniform_Probe(1.0f, 1.0f);
		*Light_Probes_At(probes, 1, 0, 0) = Uniform_Probe(3.0f, 1.0f);
		const float up[3] = { 0.0f, 0.0f, 1.0f };
		float e[3];

		// On the line between two valid probes (the other corners have zero trilinear weight), a quarter of the way.
		const float quarter[3] = { 0.5f, 0.0f, 0.0f };
		Check(Light_Probes_Irradiance(probes, quarter, up, e), "lookup finds probes");
		Check(Near(e[0], 1.5f, 1e-3f), "interpolates between two valid probes");

		// An invalid probe is skipped: half way to an invalid probe gives the valid one's light.
		*Light_Probes_At(probes, 1, 0, 0) = Uniform_Probe(100.0f, 0.0f);
		const float half_way[3] = { 1.0f, 0.0f, 0.0f };
		Check(Light_Probes_Irradiance(probes, half_way, up, e), "lookup with one invalid probe");
		Check(Near(e[0], 1.0f, 1e-3f), "invalid probe skipped");

		// A probe behind the surface is down-weighted.
		*Light_Probes_At(probes, 1, 0, 0) = Uniform_Probe(3.0f, 1.0f);
		const float facing_x[3] = { 1.0f, 0.0f, 0.0f };
		const float facing_minus_x[3] = { -1.0f, 0.0f, 0.0f };
		Light_Probes_Irradiance(probes, half_way, facing_x, e);
		Check(e[0] > 2.5f, "probe behind the surface (x = 0, normal +x) down-weighted");
		Light_Probes_Irradiance(probes, half_way, facing_minus_x, e);
		Check(e[0] < 1.5f, "probe behind the surface (x = 2 m, normal -x) down-weighted");
		Light_Probes_Irradiance(probes, half_way, up, e);
		Check(Near(e[0], 2.0f, 1e-3f), "side-on normal weighs both alike");

		// Empty bricks and outside the grid: nothing.
		const float outside[3] = { -10.0f, 0.0f, 0.0f };
		Check(!Light_Probes_Irradiance(probes, outside, up, e), "outside the grid: no light");
		RhiLightProbes empty = Two_Brick_Grid();
		Check(!Light_Probes_Irradiance(empty, quarter, up, e), "no bricks: no light");
	}

	// Cache: round trip, and every mismatch rejected.
	{
		RhiLightProbes probes = Two_Brick_Grid();
		Light_Probes_Add_Brick(probes, 1, 0, 0);
		*Light_Probes_At(probes, 4, 1, 2) = Uniform_Probe(2.5f, 0.75f);
		const uint64_t hash = Light_Probe_Hash("level bytes", 11);
		Check(hash != Light_Probe_Hash("level bytez", 11), "hash sees the level file");

		const std::vector<uint8_t> data = Light_Probes_Serialize(probes, LIGHT_PROBE_BAKE_VERSION, hash);
		RhiLightProbes back;
		Check(Light_Probes_Deserialize(data.data(), data.size(), LIGHT_PROBE_BAKE_VERSION, hash, back), "round trip reads");
		Check(back.Bricks == probes.Bricks, "round trip bricks");
		Check(back.Probes.size() == probes.Probes.size()
			&& std::memcmp(back.Probes.data(), probes.Probes.data(), probes.Probes.size() * sizeof(RhiLightProbe)) == 0, "round trip probes");
		Check(back.Origin[0] == probes.Origin[0] && back.Spacing == probes.Spacing && back.Dims[0] == 2, "round trip grid");
		Check(back.SpacingZ == probes.SpacingZ, "round trip vertical spacing");
		{
			RhiLightProbes tall = probes;
			tall.Spacing = 4.0f;
			tall.SpacingZ = 2.0f;
			const std::vector<uint8_t> tall_data = Light_Probes_Serialize(tall, LIGHT_PROBE_BAKE_VERSION, hash);
			RhiLightProbes tall_back;
			Check(Light_Probes_Deserialize(tall_data.data(), tall_data.size(), LIGHT_PROBE_BAKE_VERSION, hash, tall_back) &&
				tall_back.Spacing == 4.0f && tall_back.SpacingZ == 2.0f, "round trip of a grid finer vertically");
			tall.SpacingZ = 0.0f;
			const std::vector<uint8_t> flat_data = Light_Probes_Serialize(tall, LIGHT_PROBE_BAKE_VERSION, hash);
			Check(!Light_Probes_Deserialize(flat_data.data(), flat_data.size(), LIGHT_PROBE_BAKE_VERSION, hash, tall_back), "zero vertical spacing rejected");
		}

		RhiLightProbes reject;
		Check(!Light_Probes_Deserialize(data.data(), data.size(), LIGHT_PROBE_BAKE_VERSION, hash + 1, reject), "other level hash rejected");
		Check(!Light_Probes_Deserialize(data.data(), data.size(), LIGHT_PROBE_BAKE_VERSION + 1, hash, reject), "other bake version rejected");
		Check(!Light_Probes_Deserialize(data.data(), data.size() - 1, LIGHT_PROBE_BAKE_VERSION, hash, reject), "truncated by a byte rejected");
		Check(!Light_Probes_Deserialize(data.data(), 20, LIGHT_PROBE_BAKE_VERSION, hash, reject), "truncated header rejected");
		std::vector<uint8_t> longer = data;
		longer.push_back(0);
		Check(!Light_Probes_Deserialize(longer.data(), longer.size(), LIGHT_PROBE_BAKE_VERSION, hash, reject), "trailing bytes rejected");
		std::vector<uint8_t> corrupt = data;
		corrupt[corrupt.size() - 10] ^= 0x40;
		Check(!Light_Probes_Deserialize(corrupt.data(), corrupt.size(), LIGHT_PROBE_BAKE_VERSION, hash, reject), "corrupt payload rejected");
		std::vector<uint8_t> magic = data;
		magic[0] ^= 1;
		Check(!Light_Probes_Deserialize(magic.data(), magic.size(), LIGHT_PROBE_BAKE_VERSION, hash, reject), "bad magic rejected");
		Check(reject.Probes.empty() && reject.Bricks.empty(), "a rejected read leaves no probes");

		// A header claiming more than the cap is rejected even when the bytes are all there (checksum recomputed).
		RhiLightProbes big;
		const float origin[3] = { 0.0f, 0.0f, 0.0f };
		Light_Probes_Init(big, origin, LIGHT_PROBE_SPACING, 64, 64, 2);
		for (int i = 0; i < 4096; ++i) Light_Probes_Add_Brick(big, i % 64, (i / 64) % 64, i / 4096);
		big.Bricks[8191] = 4096;
		big.Probes.resize(big.Probes.size() + 64);
		const std::vector<uint8_t> over = Light_Probes_Serialize(big, LIGHT_PROBE_BAKE_VERSION, hash);
		Check(!Light_Probes_Deserialize(over.data(), over.size(), LIGHT_PROBE_BAKE_VERSION, hash, reject), "over the cap rejected");

		// A brick index out of range is rejected.
		RhiLightProbes bad = probes;
		bad.Bricks[0] = 5;
		const std::vector<uint8_t> bad_data = Light_Probes_Serialize(bad, LIGHT_PROBE_BAKE_VERSION, hash);
		Check(!Light_Probes_Deserialize(bad_data.data(), bad_data.size(), LIGHT_PROBE_BAKE_VERSION, hash, reject), "brick index out of range rejected");

		// Files: written via a temp file, then renamed; the temp file never stays; a stale file is rejected; overwrite works.
		const std::string path = "light_probe_test.probes";
		std::remove(path.c_str());
		Check(Light_Probes_Write_File(path.c_str(), probes, LIGHT_PROBE_BAKE_VERSION, hash), "write file");
		Check(std::fopen((path + ".tmp").c_str(), "rb") == nullptr, "no temp file left");
		RhiLightProbes file_back;
		Check(Light_Probes_Read_File(path.c_str(), LIGHT_PROBE_BAKE_VERSION, hash, file_back), "read file");
		Check(file_back.Probes.size() == probes.Probes.size(), "read file probes");
		Check(!Light_Probes_Read_File(path.c_str(), LIGHT_PROBE_BAKE_VERSION, hash ^ 0xff, file_back), "file of another level rejected");
		Check(file_back.Probes.empty(), "rejected file read leaves no probes");
		Check(Light_Probes_Write_File(path.c_str(), probes, LIGHT_PROBE_BAKE_VERSION + 1, hash), "overwrite file");
		Check(!Light_Probes_Read_File(path.c_str(), LIGHT_PROBE_BAKE_VERSION, hash, file_back), "file of an older bake version rejected");
		Check(!Light_Probes_Read_File("no_such_light_probe_file.probes", LIGHT_PROBE_BAKE_VERSION, hash, file_back), "missing file rejected");
		// An interrupted bake leaves at most the temp file, which is never read.
		std::remove(path.c_str());
		FILE *tmp = std::fopen((path + ".tmp").c_str(), "wb");
		std::fwrite(data.data(), 1, data.size() / 2, tmp);
		std::fclose(tmp);
		Check(!Light_Probes_Read_File(path.c_str(), LIGHT_PROBE_BAKE_VERSION, hash, file_back), "only a temp file: nothing read");
		std::remove((path + ".tmp").c_str());

		Check(Light_Probe_Cache_Name("C&C_Islands.mix", 0x0123456789abcdefull) == "C&C_Islands_0123456789abcdef.probes", "cache file name");
	}

	// ---- bake (rhi_light_probe_bake.h)
	{
		// The ray set covers the sphere evenly: the directions sum to about zero, all unit.
		float sum[3] = {};
		bool unit = true;
		for (int r = 0; r < LIGHT_PROBE_BAKE_RAYS; ++r) {
			float d[3];
			Light_Probe_Bake_Ray(r, d);
			unit = unit && Near(d[0] * d[0] + d[1] * d[1] + d[2] * d[2], 1.0f, 1e-4f);
			for (int a = 0; a < 3; ++a) sum[a] += d[a];
		}
		Check(unit, "bake rays are unit");
		Check(Near(sum[0], 0.0f, 0.5f) && Near(sum[1], 0.0f, 0.5f) && Near(sum[2], 0.0f, 0.5f), "bake rays spread evenly");

		// The W3D far fall-off.
		Check(Light_Probe_Bake_Falloff(2.0f, 3.0f, 5.0f) == 1.0f, "fall-off full inside start");
		Check(Near(Light_Probe_Bake_Falloff(4.0f, 3.0f, 5.0f), 0.5f, 1e-5f), "fall-off linear");
		Check(Light_Probe_Bake_Falloff(6.0f, 3.0f, 5.0f) == 0.0f, "fall-off none past end");

		// BVH trace = brute force over random rays through a cluttered scene.
		RhiProbeBakeScene clutter;
		clutter.Colors = { 0.5f, 0.5f, 0.5f };
		uint32_t seed = 12345;
		auto rnd = [&]() { seed = seed * 1664525u + 1013904223u; return float(seed >> 8) / float(1u << 24); };
		for (int i = 0; i < 300; ++i) {
			RhiProbeBakeTriangle t = {};
			const float c[3] = { rnd() * 40.0f, rnd() * 40.0f, rnd() * 10.0f };
			for (int v = 0; v < 3; ++v) for (int a = 0; a < 3; ++a) t.V[v][a] = c[a] + (rnd() - 0.5f) * 4.0f;
			clutter.Triangles.push_back(t);
		}
		RhiProbeBakeScene reference = clutter;
		Light_Probe_Bake_Build(clutter);
		bool same = true;
		for (int i = 0; i < 400; ++i) {
			const float o[3] = { rnd() * 40.0f, rnd() * 40.0f, rnd() * 10.0f };
			float d[3];
			Light_Probe_Bake_Ray(int(rnd() * LIGHT_PROBE_BAKE_RAYS) % LIGHT_PROBE_BAKE_RAYS, d);
			RhiProbeBakeHit a, b;
			const bool ha = Light_Probe_Bake_Trace(clutter, o, d, 100.0f, a);
			const bool hb = Brute_Trace(reference, o, d, 100.0f, b);
			same = same && ha == hb && (!ha || (Near(a.T, b.T, 1e-4f) && a.Front == b.Front));
		}
		Check(same, "BVH trace matches brute force");

		// Open sky only (a far small triangle so there is a scene): the probe gives the ambient for every normal.
		RhiProbeBakeScene open;
		open.Colors = { 1.0f, 1.0f, 1.0f };
		open.Sky[0] = 0.3f; open.Sky[1] = 0.4f; open.Sky[2] = 0.5f;
		const float f0[3] = { 500, 500, 500 }, f1[3] = { 501, 500, 500 }, f2[3] = { 501, 501, 500 }, f3[3] = { 500, 501, 500 };
		Add_Quad(open, f0, f1, f2, f3, 0);
		Light_Probe_Bake_Build(open);
		RhiProbeSh sky_sh;
		const float origin_pos[3] = { 0, 0, 0 };
		Check(Light_Probe_Bake_Probe(open, origin_pos, sky_sh) == 1.0f, "open-sky probe is valid");
		bool sky_ok = true;
		for (int r = 0; r < LIGHT_PROBE_BAKE_RAYS; r += 7) {
			float n[3], rgb[3];
			Light_Probe_Bake_Ray(r, n);
			Sh_Irradiance(sky_sh, n, rgb);
			sky_ok = sky_ok && Near(rgb[0], 0.3f, 0.03f) && Near(rgb[1], 0.4f, 0.04f) && Near(rgb[2], 0.5f, 0.05f);
		}
		Check(sky_ok, "open sky gives the ambient for every normal");

		// A closed room (faces front the inside): probes inside are valid and see no sky, only the walls' colour.
		RhiProbeBakeScene room;
		room.Colors = { 0.2f, 0.6f, 0.2f, 0.9f, 0.9f, 0.9f };
		room.Sky[0] = room.Sky[1] = room.Sky[2] = 5.0f;		// would dominate if it leaked in
		const float rlo[3] = { 0, 0, 0 }, rhi[3] = { 10, 10, 6 };
		Add_Box(room, rlo, rhi, true, 0);
		// A solid block (faces front the outside) standing beside the room.
		const float blo[3] = { 20, 0, 0 }, bhi[3] = { 26, 6, 6 };
		Add_Box(room, blo, bhi, false, 1);
		Light_Probe_Bake_Build(room);
		RhiProbeSh in_sh;
		const float inside[3] = { 5, 5, 3 };
		Check(Light_Probe_Bake_Probe(room, inside, in_sh) == 1.0f, "probe inside a closed room is valid");
		float up_rgb[3];
		const float up[3] = { 0, 0, 1 };
		Sh_Irradiance(in_sh, up, up_rgb);
		Check(Near(up_rgb[0], 0.2f, 0.03f) && Near(up_rgb[1], 0.6f, 0.06f) && Near(up_rgb[2], 0.2f, 0.03f), "closed room: no sky inside, the walls' bounce");
		RhiProbeSh wall_sh;
		const float in_block[3] = { 23, 3, 3 };
		Check(Light_Probe_Bake_Probe(room, in_block, wall_sh) == 0.0f, "probe inside a wall is invalid");
		float wall_rgb[3];
		Sh_Irradiance(wall_sh, up, wall_rgb);
		Check(wall_rgb[0] == 0.0f && wall_rgb[1] == 0.0f, "invalid probe holds no light");

		// The same block made two-sided (a fence, foliage): never invalid.
		for (RhiProbeBakeTriangle &t : room.Triangles) t.TwoSided = t.Material == 1 ? 1u : 0u;
		Check(Light_Probe_Bake_Probe(room, in_block, wall_sh) == 1.0f, "two-sided geometry does not invalidate");

		// A level light inside the room: lights a probe that sees it, with its fall-off; a wall in between blocks it.
		RhiProbeBakeScene lit = room;
		lit.Sky[0] = lit.Sky[1] = lit.Sky[2] = 0.0f;
		lit.Colors = { 0, 0, 0, 0, 0, 0 };	// no bounce: only the light
		RhiProbeBakeLight light = {};
		light.Position[0] = 5; light.Position[1] = 5; light.Position[2] = 5;
		light.Rgb[0] = light.Rgb[1] = light.Rgb[2] = 1.0f;
		light.FarStart = 1.0f;
		light.FarEnd = 5.0f;
		lit.Lights.push_back(light);
		RhiProbeSh lit_sh;
		Light_Probe_Bake_Probe(lit, inside, lit_sh);		// 2 m below the light: fall-off (5 - 2) / 4
		float lit_rgb[3];
		Sh_Irradiance(lit_sh, up, lit_rgb);
		Check(Near(lit_rgb[0], 0.75f, 0.02f), "visible light adds its irradiance with the W3D fall-off");
		const float down[3] = { 0, 0, -1 };
		Sh_Irradiance(lit_sh, down, lit_rgb);
		Check(lit_rgb[0] < 0.05f, "light only on the side facing it");
		RhiProbeBakeScene blocked = lit;
		blocked.Lights[0].Position[0] = 5; blocked.Lights[0].Position[1] = 5; blocked.Lights[0].Position[2] = 8;	// above the ceiling
		blocked.Lights[0].FarEnd = 20.0f;
		Light_Probe_Bake_Probe(blocked, inside, lit_sh);
		Sh_Irradiance(lit_sh, up, lit_rgb);
		Check(lit_rgb[0] < 1e-4f, "a wall between probe and light blocks it");
		RhiProbeBakeScene spot = lit;
		spot.Lights[0].Spot = true;
		spot.Lights[0].SpotDir[0] = 1; spot.Lights[0].SpotDir[1] = 0; spot.Lights[0].SpotDir[2] = 0;	// points away from the probe
		spot.Lights[0].SpotCos = 0.7f;
		Light_Probe_Bake_Probe(spot, inside, lit_sh);
		Sh_Irradiance(lit_sh, up, lit_rgb);
		Check(lit_rgb[0] < 1e-4f, "a spot light pointing away adds nothing");

		// Placement: bricks only near geometry; the room's interior probes exist, a far point has none.
		RhiLightProbes placed;
		Check(Light_Probe_Bake_Place(room, placed), "placement over the room and block");
		Check(placed.Spacing == LIGHT_PROBE_SPACING, "small level keeps the 2 m spacing");
		Check(!placed.Probes.empty() && placed.Probes.size() % LIGHT_PROBE_BRICK_PROBES == 0, "placement adds whole bricks");
		auto probe_near = [&](const RhiLightProbes &p, const float at[3]) {
			int idx[3];
			for (int a = 0; a < 3; ++a) idx[a] = int(std::floor((at[a] - p.Origin[a]) / p.Spacing));
			return Light_Probes_At(p, idx[0], idx[1], idx[2]) != nullptr;
		};
		Check(probe_near(placed, inside), "a probe brick inside the room");
		// Origin and size: the grid reaches 4 m past the geometry on every side.
		Check(placed.Origin[0] <= -LIGHT_PROBE_NEAR_GEOMETRY && placed.Origin[2] <= -LIGHT_PROBE_NEAR_GEOMETRY, "grid starts 4 m before the geometry");
		RhiProbeBakeScene apart;
		Add_Box(apart, rlo, rhi, true, 0);
		const float flo[3] = { 200, 0, 0 }, fhi[3] = { 210, 10, 6 };
		Add_Box(apart, flo, fhi, true, 0);
		RhiLightProbes apart_probes;
		Light_Probe_Bake_Place(apart, apart_probes);
		const float between[3] = { 100, 5, 3 };
		Check(!probe_near(apart_probes, between), "no probes far from geometry");

		// A huge flat map: the spacing doubles until the bricks fit the cap.
		RhiProbeBakeScene huge;
		for (int x = 0; x < 64; ++x) {
			for (int y = 0; y < 64; ++y) {
				const float a[3] = { x * 30.0f, y * 30.0f, 0 }, b[3] = { x * 30.0f + 30, y * 30.0f, 0 };
				const float c[3] = { x * 30.0f + 30, y * 30.0f + 30, 0 }, d[3] = { x * 30.0f, y * 30.0f + 30, 0 };
				Add_Quad(huge, a, b, c, d, 0);
			}
		}
		RhiLightProbes huge_probes;
		Check(Light_Probe_Bake_Place(huge, huge_probes), "placement over a huge map");
		Check(huge_probes.Spacing > LIGHT_PROBE_SPACING, "huge map: coarser spacing");
		Check(huge_probes.Probes.size() <= size_t(LIGHT_PROBE_MAX), "huge map: within the cap");
		Check(huge_probes.SpacingZ <= huge_probes.Spacing, "huge map: never coarser vertically than horizontally");
		RhiProbeBakeScene empty;
		Check(!Light_Probe_Bake_Place(empty, huge_probes), "no geometry: no grid");

		// A 4 m tall interior like the Hourglass power plants (floor z -3.5): at 4 m spacing the layers sit inside the floor
		// (-4) and just under the ceiling (0), so the floor reads a probe that sees the ceiling lamp from the side; with the
		// vertical spacing kept at 2 m a layer (-2) stands in the room under the lamp.
		RhiProbeBakeScene plant;
		plant.Colors = { 0.0f, 0.0f, 0.0f };	// no bounce, no sky: only the lamp
		const float plo[3] = { -6.0f, -6.0f, -3.5f }, phi[3] = { 6.0f, 6.0f, 0.5f };
		Add_Box(plant, plo, phi, true, 0);
		RhiProbeBakeLight lamp = {};
		lamp.Position[0] = 1.0f; lamp.Position[1] = 1.0f; lamp.Position[2] = 0.0f;
		lamp.Rgb[0] = lamp.Rgb[1] = lamp.Rgb[2] = 1.0f;
		lamp.FarStart = 0.0f;
		lamp.FarEnd = 9.0f;
		lamp.DownLobe = true;
		plant.Lights.push_back(lamp);
		Light_Probe_Bake_Build(plant);
		const float n_up_plant[3] = { 0.0f, 0.0f, 1.0f };
		const float floor_pt[3] = { 1.5f, 1.5f, -3.45f };
		float floor_coarse[3] = {}, floor_tall[3] = {};
		RhiLightProbes coarse, tall;
		Check(Light_Probe_Bake_Place_At(plant, coarse, 4.0f, 4.0f), "plant: 4 m grid placed");
		Check(Light_Probe_Bake_Place_At(plant, tall, 4.0f, 2.0f), "plant: 4 m x 2 m grid placed");
		Check(tall.Spacing == 4.0f && tall.SpacingZ == 2.0f, "plant: grid spacings as asked");
		Light_Probe_Bake_Range(plant, coarse, 0, coarse.Probes.size());
		Light_Probe_Bake_Range(plant, tall, 0, tall.Probes.size());
		// The 4 m grid as it was before probes inside a floor were lifted (checked below): its floor layer invalid.
		for (RhiLightProbe &p : coarse.Probes) {
			if (Light_Probe_Lift(p) > 0.0f) p.Validity = 0;
		}
		Check(Light_Probes_Irradiance(coarse, floor_pt, n_up_plant, floor_coarse) && floor_coarse[0] > 0.0f,
			"plant: 4 m grid: the floor reads the layer under the ceiling");
		Check(Light_Probes_Irradiance(tall, floor_pt, n_up_plant, floor_tall), "plant: floor finds probes");
		Check(floor_tall[0] > 2.0f * floor_coarse[0], "plant: the floor under the lamp is lit with 2 m between layers");
		// The layer at -4 lies 0.5 m inside the floor: its probes are lifted to just above the floor (LIGHT_PROBE_LIFT_CLEARANCE)
		// and baked there, so the floor reads light from floor height, not only from the layer 1.5 m up that sees the ceiling
		// lamp at a slant (the Hourglass power plants' far floors and Nod door view, 0.4..0.6 of Relit world off).
		{
			int lifted = 0;
			bool lift_ok = true;
			for (int k = 0; k < tall.Dims[2] * LIGHT_PROBE_BRICK; ++k) {
				float at[3];
				const RhiLightProbe *p = Light_Probes_At(tall, 3, 3, k);
				if (!p) continue;
				Light_Probe_Position(tall, 3, 3, k, at);
				const float lift = Light_Probe_Lift(*p);
				if (Near(at[2], -4.0f, 1e-4f)) {
					lifted += Light_Probe_Half_To_Float(p->Validity) > 0.0f ? 1 : 0;
					lift_ok = lift_ok && Near(lift, 0.5f + LIGHT_PROBE_LIFT_CLEARANCE, 0.01f);
				} else if (at[2] > -3.5f) {
					lift_ok = lift_ok && lift == 0.0f;		// probes in the room stay where they are
				}
			}
			Check(lifted == 1 && lift_ok, "plant: the probe inside the floor is lifted to just above it and valid");
			// Without the lift (the lifted probes invalid again, as before) the floor reads only the layer at -2.
			RhiLightProbes unlifted = tall;
			for (RhiLightProbe &p : unlifted.Probes) {
				if (Light_Probe_Lift(p) > 0.0f) p.Validity = 0;
			}
			// A floor point 4 m across from the lamp: the layer at -2 sees the lamp at a slant, the floor sees it more steeply.
			const float far_pt[3] = { 3.5f, 3.5f, -3.45f };
			float far_lifted[3] = {}, far_unlifted[3] = {};
			Check(Light_Probes_Irradiance(tall, far_pt, n_up_plant, far_lifted) && Light_Probes_Irradiance(unlifted, far_pt, n_up_plant, far_unlifted),
				"plant: far floor finds probes");
			Check(far_lifted[0] > 1.1f * far_unlifted[0], "plant: the far floor is brighter with the lifted probes");
			// Lift off (OPENW3D_RELIT_PROBE_LIFT=0): the probe inside the floor stays invalid, as before.
			RhiProbeBakeScene no_lift = plant;
			no_lift.Lift = false;
			RhiLightProbes tall_no_lift;
			Light_Probe_Bake_Place_At(no_lift, tall_no_lift, 4.0f, 2.0f);
			Light_Probe_Bake_Range(no_lift, tall_no_lift, 0, tall_no_lift.Probes.size());
			bool none_lifted = tall_no_lift.Probes.size() == unlifted.Probes.size();
			for (size_t i = 0; none_lifted && i < unlifted.Probes.size(); ++i) {
				none_lifted = tall_no_lift.Probes[i].Lift == 0 && tall_no_lift.Probes[i].Validity == unlifted.Probes[i].Validity;
			}
			Check(none_lifted, "plant: lift off bakes as before (probes inside the floor invalid)");
			// The CPU lookup and the shader mirror agree with lifted probes.
			const std::vector<uint32_t> gpu = Light_Probes_Gpu_Pack(tall);
			float gpu_rgb[3] = {};
			Check(Light_Probes_Gpu_Irradiance(gpu.data(), gpu.size(), floor_pt, n_up_plant, gpu_rgb) &&
				Near(gpu_rgb[0], floor_tall[0], 1e-5f + 1e-5f * floor_tall[0]), "plant: gpu lookup with lifted probes equals the CPU");
			// A lifted probe round-trips through the cache.
			const std::vector<uint8_t> data = Light_Probes_Serialize(tall, LIGHT_PROBE_BAKE_VERSION, 7u);
			RhiLightProbes back;
			bool same = Light_Probes_Deserialize(data.data(), data.size(), LIGHT_PROBE_BAKE_VERSION, 7u, back) && back.Probes.size() == tall.Probes.size();
			for (size_t i = 0; same && i < tall.Probes.size(); ++i) same = back.Probes[i].Lift == tall.Probes[i].Lift;
			Check(same, "plant: lifts survive the cache");
		}
		// A floor that lies exactly on a probe layer (the C&C_Field and C&C_Mesa buildings, z 0): a ray that starts on it does not
		// hit it, so the probes there saw the foundation from inside, came out invalid and found no floor to be lifted over; the
		// floor pixels had no probe at all (hard-edged patches of today's bake). They stand just above the floor instead.
		for (const float off : { 0.0f, 1e-6f, -1e-6f, 0.03f, -0.03f }) {
			RhiProbeBakeScene flush;
			flush.Colors = { 0.5f, 0.5f, 0.5f };
			const float room_lo[3] = { -6.0f, -6.0f, off }, room_hi[3] = { 6.0f, 6.0f, 3.5f };
			const float base_lo[3] = { -8.0f, -8.0f, -3.0f }, base_hi[3] = { 8.0f, 8.0f, 5.0f };
			Add_Box(flush, room_lo, room_hi, true, 0);		// the room, fronts inside
			Add_Box(flush, base_lo, base_hi, false, 0);		// the building around it, fronts outside
			RhiProbeBakeLight bulb = {};
			bulb.Position[2] = 2.5f;
			bulb.Rgb[0] = bulb.Rgb[1] = bulb.Rgb[2] = 1.0f;
			bulb.FarEnd = 12.0f;
			flush.Lights.push_back(bulb);
			Light_Probe_Bake_Build(flush);
			RhiLightProbes grid;
			Check(Light_Probe_Bake_Place_At(flush, grid, 4.0f, 2.0f), "flush floor: grid placed");
			Light_Probe_Bake_Range(flush, grid, 0, grid.Probes.size());
			const int i = int(std::lround(-grid.Origin[0] / grid.Spacing)), j = int(std::lround(-grid.Origin[1] / grid.Spacing));
			const int k = int(std::lround(-grid.Origin[2] / grid.SpacingZ));
			const RhiLightProbe *on_floor = Light_Probes_At(grid, i, j, k);
			Check(on_floor && Light_Probe_Half_To_Float(on_floor->Validity) > 0.0f, "flush floor: the probe on the floor is valid");
			Check(on_floor && Near(Light_Probe_Lift(*on_floor), off + LIGHT_PROBE_LIFT_CLEARANCE, 1e-3f), "flush floor: and stands just above it");
			// Every floor point has light, and neighbours have nearly the same on both sides of the layer and of a cell border.
			bool all = true, smooth = true;
			for (float x = -5.75f; x < 5.8f; x += 0.5f) {
				float under[3] = {}, over[3] = {}, next[3] = {};
				const float a[3] = { x, 1.3f, off - 1e-4f }, b[3] = { x, 1.3f, off + 1e-4f }, c[3] = { x + 0.01f, 1.3f, off + 1e-4f };
				all = Light_Probes_Irradiance(grid, a, n_up_plant, under) && Light_Probes_Irradiance(grid, b, n_up_plant, over) &&
					Light_Probes_Irradiance(grid, c, n_up_plant, next) && all;
				smooth = smooth && Near(under[0], over[0], 0.02f * over[0]) && Near(next[0], over[0], 0.05f * over[0]);
			}
			Check(all, "flush floor: every floor point finds a probe");
			Check(smooth, "flush floor: no jump across the layer or a cell border");
		}
		// The same for a ceiling exactly on a layer (the C&C_Field weapons factory, z 4): the probes there stand just below it.
		{
			RhiProbeBakeScene flush;
			flush.Colors = { 0.5f, 0.5f, 0.5f };
			const float room_lo[3] = { -6.0f, -6.0f, 0.5f }, room_hi[3] = { 6.0f, 6.0f, 4.0f };
			const float base_lo[3] = { -8.0f, -8.0f, -1.0f }, base_hi[3] = { 8.0f, 8.0f, 7.0f };
			Add_Box(flush, room_lo, room_hi, true, 0);
			Add_Box(flush, base_lo, base_hi, false, 0);
			Light_Probe_Bake_Build(flush);
			RhiLightProbes grid;
			Check(Light_Probe_Bake_Place_At(flush, grid, 4.0f, 2.0f), "flush ceiling: grid placed");
			Light_Probe_Bake_Range(flush, grid, 0, grid.Probes.size());
			const int i = int(std::lround(-grid.Origin[0] / grid.Spacing)), j = int(std::lround(-grid.Origin[1] / grid.Spacing));
			const int k = int(std::lround((4.0f - grid.Origin[2]) / grid.SpacingZ));
			const RhiLightProbe *on_ceiling = Light_Probes_At(grid, i, j, k), *over = Light_Probes_At(grid, i, j, k + 1);
			Check(on_ceiling && Light_Probe_Half_To_Float(on_ceiling->Validity) > 0.0f, "flush ceiling: the probe on the ceiling is valid");
			Check(on_ceiling && Near(Light_Probe_Lift(*on_ceiling), -LIGHT_PROBE_LIFT_CLEARANCE, 1e-3f), "flush ceiling: and stands just below it");
			Check(over && Light_Probe_Half_To_Float(over->Validity) == 0.0f, "flush ceiling: a probe well above it stays invalid");
			const float n_down[3] = { 0.0f, 0.0f, -1.0f };
			bool all = true;
			for (float x = -5.75f; x < 5.8f; x += 0.5f) {
				const float a[3] = { x, 1.3f, 4.0f }, b[3] = { x, 1.3f, 4.0f + 1e-4f };
				float rgb[3];
				all = Light_Probes_Irradiance(grid, a, n_down, rgb) && Light_Probes_Irradiance(grid, b, n_down, rgb) && all;
			}
			Check(all, "flush ceiling: every ceiling point finds a probe");
			const std::vector<uint32_t> gpu = Light_Probes_Gpu_Pack(grid);
			const float at[3] = { 1.0f, 1.3f, 3.9f };
			float cpu[3], gpu_rgb[3];
			Check(Light_Probes_Irradiance(grid, at, n_down, cpu) && Light_Probes_Gpu_Irradiance(gpu.data(), gpu.size(), at, n_down, gpu_rgb) &&
				Near(cpu[0], gpu_rgb[0], 1e-5f), "flush ceiling: gpu lookup equals the CPU");
		}
		// A probe inside a solid block whose top is more than half a layer above it stays invalid (walls, thick slabs): only a
		// floor just above the probe lifts it.
		{
			RhiProbeBakeScene block;
			block.Colors = { 0.5f, 0.5f, 0.5f };
			const float blo[3] = { -3.0f, -3.0f, -3.0f }, bhi[3] = { 3.0f, 3.0f, 3.0f };
			Add_Box(block, blo, bhi, false, 0);
			Light_Probe_Bake_Build(block);
			const float deep[3] = { 0.0f, 0.0f, 0.0f }, shallow[3] = { 0.0f, 0.0f, 2.5f };
			Check(Light_Probe_Bake_Lift(block, deep, 2.0f) == 0.0f, "lift: 3 m under the top of a block, none");
			Check(Near(Light_Probe_Bake_Lift(block, shallow, 2.0f), 0.5f + LIGHT_PROBE_LIFT_CLEARANCE, 1e-3f), "lift: 0.5 m under a floor, above it");
			const float open[3] = { 0.0f, 0.0f, 3.5f };
			Check(Light_Probe_Bake_Lift(block, open, 2.0f) == 0.0f, "lift: nothing above, none");
		}
		// Placement picks the finer vertical spacing before it makes the vertical coarser: with a cap that 2 m x 2 m misses
		// and 4 m x 2 m fits, it takes 4 m x 2 m.
		const size_t tall_bricks = tall.Probes.size() / LIGHT_PROBE_BRICK_PROBES;
		RhiLightProbes capped;
		Check(Light_Probe_Bake_Place(plant, capped, tall_bricks), "plant: capped placement");
		Check(capped.Spacing == 4.0f && capped.SpacingZ == 2.0f, "cap: coarser horizontally, 2 m vertically kept");
		RhiLightProbes free_grid;
		Check(Light_Probe_Bake_Place(plant, free_grid) && free_grid.Spacing == LIGHT_PROBE_SPACING && free_grid.SpacingZ == LIGHT_PROBE_SPACING,
			"no cap pressure: 2 m every way");

		// A whole bake of the room: interior probes valid and lit by the walls, probes in the solid block invalid;
		// a cancelled bake reports it.
		RhiProbeBakeScene baked = room;
		for (RhiProbeBakeTriangle &t : baked.Triangles) t.TwoSided = 0;
		RhiLightProbes grid;
		Light_Probe_Bake_Place(baked, grid);
		Light_Probe_Bake_Build(baked);
		Check(Light_Probe_Bake_Range(baked, grid, 0, grid.Probes.size()), "bake range runs");
		float lookup[3];
		const float n_up[3] = { 0, 0, 1 };
		Check(Light_Probes_Irradiance(grid, inside, n_up, lookup) && Near(lookup[1], 0.6f, 0.1f), "baked grid: room interior lit by its walls");
		int ii[3];
		for (int a = 0; a < 3; ++a) ii[a] = int(std::lround((in_block[a] - grid.Origin[a]) / grid.Spacing));
		const RhiLightProbe *block_probe = Light_Probes_At(grid, ii[0], ii[1], ii[2]);
		Check(block_probe && Light_Probe_Half_To_Float(block_probe->Validity) == 0.0f, "baked grid: probe in the solid block invalid");
		std::atomic<bool> cancel(true);
		Check(!Light_Probe_Bake_Range(baked, grid, 0, grid.Probes.size(), &cancel), "cancelled bake reports it");
	}

	// How open the sky above a probe is (Relit world by day ties a room's probe light to the bake, vk_relit_world.h
	// Relit_Room_Share), and probes under the level.
	{
		const float lo[3] = { 0, 0, 0 }, hi[3] = { 12, 12, 4 }, up[3] = { 0, 0, 1 };
		RhiProbeBakeScene room;
		room.Colors = { 0.5f, 0.5f, 0.5f };
		room.Sky[0] = room.Sky[1] = room.Sky[2] = 1.0f;
		Add_Box(room, lo, hi, true, 0);
		Light_Probe_Bake_Build(room);
		RhiProbeSh sh;
		float open = -1.0f;
		const float inside[3] = { 6, 6, 2 };
		Check(Light_Probe_Bake_Probe(room, inside, sh, &open) == 1.0f && open == 0.0f, "open share: none in a closed room");

		RhiProbeBakeScene ground;
		ground.Colors = { 0.5f, 0.5f, 0.5f };
		const float g0[3] = { -900, -900, 0 }, g1[3] = { 900, -900, 0 }, g2[3] = { 900, 900, 0 }, g3[3] = { -900, 900, 0 };
		Add_Quad(ground, g0, g1, g2, g3, 0);
		Light_Probe_Bake_Build(ground);
		const float above[3] = { 0, 0, 1 };
		Check(Light_Probe_Bake_Probe(ground, above, sh, &open) == 1.0f && Near(open, 0.5f, 1e-4f), "open share: half the sphere over open ground");

		// Under a building's foundation (its underside fronts down) with nothing below: the level's outside, not a lit place.
		RhiProbeBakeScene block;
		block.Colors = { 0.5f, 0.5f, 0.5f };
		block.Sky[0] = block.Sky[1] = block.Sky[2] = 1.0f;
		const float blo[3] = { -200, -200, 0 }, bhi[3] = { 200, 200, 1 };
		Add_Box(block, blo, bhi, false, 0);
		Light_Probe_Bake_Build(block);
		const float below[3] = { 0, 0, -1 }, on_top[3] = { 0, 0, 2 };
		Check(Light_Probe_Bake_Probe(block, below, sh, &open) == 0.0f, "a probe under the level, void below it, is invalid");
		Check(Light_Probe_Bake_Probe(block, on_top, sh, &open) == 1.0f, "a probe on top of the same block is valid");

		// Pack, both lookups and the default (open: outdoors).
		RhiLightProbes grid = Two_Brick_Grid();
		Light_Probes_Add_Brick(grid, 0, 0, 0);
		RhiLightProbe closed = Uniform_Probe(1.0f, 1.0f);
		Check(Light_Probe_Open(closed) == 1.0f, "open share: 1 unless given");
		closed = Light_Probe_Pack(Light_Probe_Unpack(closed), 1.0f, 0.0f, 0.0f);
		*Light_Probes_At(grid, 0, 0, 0) = closed;
		*Light_Probes_At(grid, 1, 0, 0) = Light_Probe_Pack(Light_Probe_Unpack(closed), 1.0f, 0.0f, 0.4f);
		const float quarter[3] = { 0.5f, 0.0f, 0.0f };
		float rgb[3], share = -1.0f, gpu_share = -2.0f;
		Check(Light_Probes_Irradiance(grid, quarter, up, rgb, &share) && Near(share, 0.1f, 1e-3f), "open share interpolates like the light");
		const std::vector<uint32_t> gpu = Light_Probes_Gpu_Pack(grid);
		Check(Light_Probes_Gpu_Irradiance(gpu.data(), gpu.size(), quarter, up, rgb, &gpu_share) && Near(share, gpu_share, 1e-5f), "gpu: the same open share");
		const std::vector<uint8_t> data = Light_Probes_Serialize(grid, LIGHT_PROBE_BAKE_VERSION, 3u);
		RhiLightProbes back;
		Check(Light_Probes_Deserialize(data.data(), data.size(), LIGHT_PROBE_BAKE_VERSION, 3u, back) && back.Probes[1].Open == grid.Probes[1].Open &&
			back.Probes[1].Open != 0, "open share survives the cache");
		RhiLightProbes baked;
		Check(Light_Probe_Bake_Place(room, baked) && Light_Probe_Bake_Range(room, baked, 0, baked.Probes.size()) &&
			Light_Probes_Irradiance(baked, inside, up, rgb, &share) && share == 0.0f, "a baked room reads closed");
	}

	// Glowing surfaces and ceiling fixtures as bake lights (the mirror of the RT path's glowing-surface lights, vk_raytrace.cpp
	// Rt_Add_Emissive and vk_ceiling_fixture.h): which textures glow, the light a surface gives, the ceiling-panel variant.
	{
		Check(Rhi_Is_Glow_Name("MCT_fluor_panel.tga") && Rhi_Is_Glow_Name("Neon_Sign") && Rhi_Is_Glow_Name("cmp_screen01"),
			"glow names: lamps, neon, screens");
		Check(!Rhi_Is_Glow_Name("wall_concrete.tga") && !Rhi_Is_Glow_Name("highlight") && !Rhi_Is_Glow_Name("lamp_off") &&
			!Rhi_Is_Glow_Name(nullptr), "glow names: not walls, highlights or switched-off lamps");
		// Which surfaces glow, the same in every PrelitMode (the lightmap modes draw ordinary walls lit with emissive 1).
		{
			const auto glows = [](bool prelit, bool lighting, bool from_vertex, float r, float g, float b, bool named, float tint[3]) {
				const RhiGlowSurface surface = { prelit, lighting, from_vertex, { r, g, b }, named };
				return Rhi_Surface_Glows(surface, tint);
			};
			float tint[3];
			Check(!glows(true, true, false, 1.0f, 1.0f, 1.0f, false, tint), "glow rule: a lightmapped wall (prelit, lit, emissive 1) is no lamp");
			Check(!glows(true, true, true, 1.0f, 1.0f, 1.0f, false, tint), "glow rule: a prelit wall with emissive vertex colours is no lamp");
			Check(!glows(true, false, false, 1.0f, 1.0f, 1.0f, false, tint), "glow rule: a vertex-lit wall (prelit, unlit) is no lamp");
			Check(glows(true, true, false, 0.5f, 0.5f, 0.5f, true, tint) && tint[0] == 1.0f && tint[1] == 1.0f && tint[2] == 1.0f,
				"glow rule: a prelit lamp glows by its picture's name in the lightmap modes, untinted");
			Check(glows(true, false, false, 0.0f, 0.0f, 0.0f, true, tint) && tint[0] == 1.0f && tint[2] == 1.0f,
				"glow rule: and in the vertex mode");
			Check(glows(false, true, false, 0.9f, 0.5f, 0.1f, false, tint) && tint[0] == 0.9f && tint[1] == 0.5f && tint[2] == 0.1f,
				"glow rule: a self-lit terminal that is not prelit glows in its emissive colour");
			Check(glows(false, true, true, 0.0f, 0.0f, 0.0f, false, tint) && tint[1] == 1.0f, "glow rule: emissive vertex colours glow");
			Check(!glows(false, true, false, 0.2f, 0.2f, 0.2f, true, tint), "glow rule: a lit surface at emissive 0.2 does not");
			Check(glows(false, false, false, 0.0f, 0.0f, 0.0f, true, tint) && !glows(false, false, false, 1.0f, 1.0f, 1.0f, false, tint),
				"glow rule: an unlit surface goes by its name");
			const RhiGlowSurface bars = { false, true, false, { 1.0f, 1.0f, 0.0f }, false, true };
			Check(!Rhi_Surface_Glows(bars, tint), "glow rule: a self-lit strip a later pass multiplies down is no lamp (a purchase terminal's bars)");
			const RhiGlowSurface unlit_bars = { false, false, false, { 0.0f, 0.0f, 0.0f }, true, true };
			Check(!Rhi_Surface_Glows(unlit_bars, tint), "glow rule: nor an unlit one with a lamp's name");
			const RhiGlowSurface lightmapped_lamp = { true, true, false, { 0.0f, 0.0f, 0.0f }, true, true };
			Check(Rhi_Surface_Glows(lightmapped_lamp, tint), "glow rule: a prelit lamp under its lightmap pass (PrelitMode 1) stays a lamp");
		}
		Check(LIGHT_PROBE_GLOW_STRENGTH == 0.4f && LIGHT_PROBE_GLOW_GAIN > 0.0f && LIGHT_PROBE_GLOW_GAIN <= vkrhi::RELIT_EMISSIVE_GAIN &&
			LIGHT_PROBE_CEILING_GAIN == vkrhi::RT_CEILING_FIXTURE_GAIN && LIGHT_PROBE_CEILING_DROP == vkrhi::RT_CEILING_FIXTURE_DROP &&
			LIGHT_PROBE_CEILING_RANGE == vkrhi::RT_CEILING_FIXTURE_RANGE, "glow constants mirror the RT path's");

		// Level lights as the RT relight takes them (SetSceneLights): diffuse alone, the far range, no unranged or dim lights.
		{
			const float pos[3] = { 1.0f, 2.0f, 3.0f }, diffuse[3] = { 0.8f, 0.6f, 0.4f }, down[3] = { 0.0f, 0.0f, -1.0f };
			RhiProbeBakeLight level;
			Check(Light_Probe_Bake_Level_Light(pos, diffuse, 2.0f, 12.0f, false, down, 0.0f, level) && level.Rgb[0] == 0.8f &&
				level.Rgb[1] == 0.6f && level.Rgb[2] == 0.4f && level.FarStart == 2.0f && level.FarEnd == 12.0f && level.Position[2] == 3.0f &&
				!level.Spot && !level.DownLobe && level.Ignore == LIGHT_PROBE_BAKE_NO_MATERIAL, "level light: diffuse and far range as the RT path");
			Check(Light_Probe_Bake_Level_Light(pos, diffuse, 2.0f, 12.0f, true, down, 0.7f, level) && level.Spot && level.SpotCos == 0.7f &&
				level.SpotDir[2] == -1.0f, "level spot keeps its cone");
			Check(!Light_Probe_Bake_Level_Light(pos, diffuse, 0.0f, 0.0f, false, down, 0.0f, level), "a light without a far range lights nothing");
			Check(!Light_Probe_Bake_Level_Light(pos, diffuse, 10.0f, 5.0f, false, down, 0.0f, level), "inverted range lights nothing");
			Check(!Light_Probe_Bake_Level_Light(pos, diffuse, 0.0f, 600.0f, false, down, 0.0f, level), "range over 500 m is not a room light");
			const float dim[3] = { 0.01f, 0.015f, 0.0f };
			Check(!Light_Probe_Bake_Level_Light(pos, dim, 0.0f, 10.0f, false, down, 0.0f, level), "dimmer than 0.02 is skipped");

			// In the bake a level light adds its diffuse at normal incidence, as the RT path's N.L light does (not x intensity).
			RhiProbeBakeScene lit_room;
			lit_room.Colors = { 0, 0, 0 };
			const float rlo[3] = { 0, 0, 0 }, rhi[3] = { 10, 10, 6 };
			Add_Box(lit_room, rlo, rhi, true, 0);
			Light_Probe_Bake_Build(lit_room);
			const float lamp_pos[3] = { 5.0f, 5.0f, 5.0f }, white[3] = { 0.5f, 0.5f, 0.5f };
			Check(Light_Probe_Bake_Level_Light(lamp_pos, white, 20.0f, 30.0f, false, down, 0.0f, level), "room lamp taken");
			lit_room.Lights.push_back(level);
			RhiProbeSh sh;
			const float probe_pos[3] = { 5.0f, 5.0f, 1.0f }, up[3] = { 0.0f, 0.0f, 1.0f };
			Check(Light_Probe_Bake_Probe(lit_room, probe_pos, sh) == 1.0f, "probe in the lit room valid");
			float rgb[3];
			Sh_Irradiance(sh, up, rgb);
			Check(Near(rgb[0], 0.5f, 1e-3f), "level light: irradiance facing it = its diffuse");
		}

		// A 1 x 1 m screen on a wall (thin along x, upright).
		RhiProbeBakeGlow screen = {};
		screen.Center[0] = 2.0f; screen.Center[1] = 3.0f; screen.Center[2] = 1.5f;
		screen.Half[0] = 0.01f; screen.Half[1] = 0.5f; screen.Half[2] = 0.5f;
		screen.Normal[0] = 1.0f;
		screen.Glow[0] = 1.0f; screen.Glow[1] = 0.5f; screen.Glow[2] = 0.25f;
		screen.Material = 7;
		RhiProbeBakeLight out;
		Check(Light_Probe_Bake_Glow_Light(screen, out), "a bright screen gives a light");
		const float size = 2.0f * std::sqrt(0.01f * 0.01f + 0.25f + 0.25f);
		const float strength = LIGHT_PROBE_GLOW_STRENGTH * std::min(std::max(size, 0.4f), 1.5f) * 0.2f * LIGHT_PROBE_GLOW_GAIN;
		Check(Near(out.Rgb[0], strength, 1e-5f) && Near(out.Rgb[1], 0.5f * strength, 1e-5f) && Near(out.Rgb[2], 0.25f * strength, 1e-5f),
			"glow light: colour x the RT intensity x the Relit world gain");
		Check(out.FarStart == 0.0f && Near(out.FarEnd, std::min(std::max(2.5f + 1.5f * size, 2.5f), 8.0f), 1e-5f), "glow light: the RT radius, linear fall-off");
		Check(out.Position[0] == 2.0f && out.Position[2] == 1.5f && !out.Spot && !out.DownLobe && out.Ignore == 7u, "glow light: at the centre, omni, ignores its own surface");
		RhiProbeBakeGlow dark = screen;
		dark.Glow[0] = dark.Glow[1] = dark.Glow[2] = 0.15f;
		Check(!Light_Probe_Bake_Glow_Light(dark, out), "too dark to light anything");
		RhiProbeBakeGlow huge = screen;
		huge.Half[1] = huge.Half[2] = 20.0f;
		Check(!Light_Probe_Bake_Glow_Light(huge, out), "a whole level chunk is no lamp");
		RhiProbeBakeGlow speck = screen;
		speck.Half[0] = speck.Half[1] = speck.Half[2] = 0.01f;
		Check(!Light_Probe_Bake_Glow_Light(speck, out), "degenerate surface");

		// A lamp panel in a ceiling (flat, horizontal, lit face down): dropped under the panel, brighter, reaching the floor.
		RhiProbeBakeGlow panel = {};
		panel.Center[2] = 6.0f;
		panel.Half[0] = 0.6f; panel.Half[1] = 0.3f; panel.Half[2] = 0.02f;
		panel.Normal[2] = -1.0f;
		panel.Glow[0] = panel.Glow[1] = panel.Glow[2] = 0.9f;
		panel.FacesDown = true;
		RhiProbeBakeLight lamp, plain;
		Check(Light_Probe_Bake_Glow_Light(panel, lamp), "ceiling panel gives a light");
		RhiProbeBakeGlow floor_marker = panel;
		floor_marker.FacesDown = false;
		Check(Light_Probe_Bake_Glow_Light(floor_marker, plain), "floor marker gives a light");
		Check(Near(lamp.Position[2], 6.0f - LIGHT_PROBE_CEILING_DROP, 1e-5f) && lamp.DownLobe && lamp.FarEnd >= LIGHT_PROBE_CEILING_RANGE &&
			Near(lamp.Rgb[0], plain.Rgb[0] * LIGHT_PROBE_CEILING_GAIN, 1e-5f), "ceiling panel: dropped, shining down, gain and range");
		// A screen beside a level light takes its colour and keeps its own brightness. Farther away, or a ceiling lamp: its own colour.
		{
			auto luma = [](const float c[3]) { return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2]; };
			RhiProbeBakeScene room;
			RhiProbeBakeLight level = {}, far_level = {}, own, ceiling;
			level.Position[0] = 2.6f; level.Position[1] = 3.6f; level.Position[2] = 0.8f;
			level.Rgb[0] = level.Rgb[1] = level.Rgb[2] = 0.92f;
			far_level.Position[0] = 2.0f; far_level.Position[1] = 3.0f; far_level.Position[2] = 3.4f;
			far_level.Rgb[0] = 1.0f;
			room.Lights = { far_level, level };
			Check(Light_Probe_Bake_Glow_Light(screen, out) && Light_Probe_Bake_Glow_Light(screen, own), "own light: a screen");
			Check(Light_Probe_Bake_Take_Own_Colour(room, 2, own) && Near(own.Rgb[0], own.Rgb[2], 1e-5f) && Near(luma(own.Rgb), luma(out.Rgb), 1e-5f),
				"own light: the colour of the nearest level light, the screen's brightness");
			own = out;
			Check(!Light_Probe_Bake_Take_Own_Colour(room, 0, own) && own.Rgb[2] == out.Rgb[2], "own light: another glowing surface's light does not count");
			room.Lights = { level };
			room.Lights[0].Position[0] = 2.0f + RHI_GLOW_OWN_LIGHT_DISTANCE + 0.1f;
			Check(!Light_Probe_Bake_Take_Own_Colour(room, 1, own) && own.Rgb[2] == out.Rgb[2], "own light: too far away");
			for (int a = 0; a < 3; ++a) room.Lights[0].Position[a] = panel.Center[a];
			Check(Light_Probe_Bake_Glow_Light(panel, ceiling) && !Light_Probe_Bake_Take_Own_Colour(room, 1, ceiling), "own light: a ceiling lamp keeps its colour");
			float green[3] = { 0.0f, 0.4f, 0.0f };
			const float blue[3] = { 0.0f, 0.0f, 1.0f }, black[3] = { 0.0f, 0.0f, 0.0f };
			Rhi_Glow_Take_Colour(green, black);
			Check(green[1] == 0.4f, "own light: a black level light changes nothing");
			Rhi_Glow_Take_Colour(green, blue);
			Check(green[1] == 0.0f && Near(green[2], 0.4f, 1e-5f), "own light: no channel above the old brightest");
		}
		Check(plain.Position[2] == 6.0f && !plain.DownLobe && plain.FarEnd < LIGHT_PROBE_CEILING_RANGE, "a panel facing up is no ceiling lamp");
		RhiProbeBakeGlow box_lamp = panel;
		box_lamp.Half[2] = 0.3f;
		Check(Light_Probe_Bake_Glow_Light(box_lamp, out) && !out.DownLobe, "a lamp that is not flat keeps the omni light");

		// In the bake: a glowing box lights the room round it (its own faces do not block its light), and the down lobe
		// gives full light below and half above.
		RhiProbeBakeScene glow_room;
		glow_room.Colors = { 0, 0, 0, 0, 0, 0 };
		const float glo[3] = { 0, 0, 0 }, ghi[3] = { 10, 10, 6 };
		Add_Box(glow_room, glo, ghi, true, 0);
		const float llo[3] = { 4.8f, 4.8f, 4.8f }, lhi[3] = { 5.2f, 5.2f, 5.2f };
		Add_Box(glow_room, llo, lhi, false, 1);
		Light_Probe_Bake_Build(glow_room);
		RhiProbeBakeLight emitter = {};
		emitter.Position[0] = emitter.Position[1] = emitter.Position[2] = 5.0f;
		emitter.Rgb[0] = emitter.Rgb[1] = emitter.Rgb[2] = 1.0f;
		emitter.FarStart = 10.0f;
		emitter.FarEnd = 20.0f;
		glow_room.Lights.push_back(emitter);
		const float below[3] = { 5, 5, 2 }, above[3] = { 5, 5, 5.7f };
		const float n_up[3] = { 0, 0, 1 }, n_down[3] = { 0, 0, -1 };
		RhiProbeSh sh;
		float rgb[3];
		Light_Probe_Bake_Probe(glow_room, below, sh);
		Sh_Irradiance(sh, n_up, rgb);
		Check(rgb[0] < 1e-4f, "without Ignore the emitter's own box blocks its light");
		glow_room.Lights[0].Ignore = 1;
		Light_Probe_Bake_Probe(glow_room, below, sh);
		Sh_Irradiance(sh, n_up, rgb);
		Check(Near(rgb[0], 1.0f, 0.02f), "glowing box lights the probe below it");
		glow_room.Lights[0].DownLobe = true;
		Light_Probe_Bake_Probe(glow_room, below, sh);
		Sh_Irradiance(sh, n_up, rgb);
		Check(Near(rgb[0], 1.0f, 0.02f), "down lobe: full light straight below");
		Light_Probe_Bake_Probe(glow_room, above, sh);
		Sh_Irradiance(sh, n_down, rgb);
		Check(Near(rgb[0], 0.5f, 0.02f), "down lobe: half light above");
	}

	// The probe's summed glowing-surface light rolls off like the RT path's per pixel (vk_ceiling_fixture.h
	// Relit_Glow_Roll_Off): the C&C_Islands Hand of Nod's two purchase terminals are ten saturated status-strip lights a few
	// metres from the walls, which without it turned the grey-blue panels greenish cream (td-e33887). Level lights keep theirs.
	{
		Check(LIGHT_PROBE_GLOW_CAP == vkrhi::RELIT_EMISSIVE_CAP, "glow cap mirrors the RT path's");
		const float samples[] = { 0.0f, 0.05f, 0.125f, 0.2f, 0.4f, 1.0f, 3.0f, 10.0f };
		bool same = true;
		for (float g : samples) {
			for (float gain : { 1.0f, 2.0f, 4.0f }) {
				same = same && Near(Light_Probe_Bake_Glow_Roll_Off(g, gain, LIGHT_PROBE_GLOW_CAP), vkrhi::Relit_Glow_Roll_Off(g, gain, LIGHT_PROBE_GLOW_CAP), 1e-6f);
			}
		}
		Check(same, "glow roll-off equals Relit_Glow_Roll_Off");
		Check(Light_Probe_Bake_Glow_Roll_Off(0.1f, 2.0f, 0.0f) == 0.1f, "glow roll-off: cap 0 keeps the light");

		RhiProbeBakeScene room;
		room.Colors = { 0, 0, 0 };
		const float lo[3] = { 0, 0, 0 }, hi[3] = { 10, 10, 6 };
		Add_Box(room, lo, hi, true, 0);
		Light_Probe_Bake_Build(room);
		const float probe_pos[3] = { 5.0f, 5.0f, 2.0f }, n_x[3] = { 1, 0, 0 };
		RhiProbeBakeLight strip = {};
		strip.Position[0] = 6.0f; strip.Position[1] = 5.0f; strip.Position[2] = 2.0f;
		strip.Rgb[0] = 0.24f; strip.Rgb[1] = 0.24f; strip.Rgb[2] = 0.0f;
		strip.FarStart = 10.0f;
		strip.FarEnd = 20.0f;
		strip.Glow = true;
		for (int i = 0; i < 10; ++i) room.Lights.push_back(strip);
		RhiProbeSh sh;
		float rgb[3];
		Light_Probe_Bake_Probe(room, probe_pos, sh);
		Sh_Irradiance(sh, n_x, rgb);
		const float sum_luma = 10.0f * (0.299f + 0.587f) * 0.24f;
		const float expect = Light_Probe_Bake_Glow_Roll_Off(sum_luma, LIGHT_PROBE_GLOW_GAIN, LIGHT_PROBE_GLOW_CAP) / sum_luma;
		Check(Near(rgb[0], 2.4f * expect, 0.02f) && Near(rgb[1], 2.4f * expect, 0.02f) && rgb[2] < 1e-4f,
			"ten glow lights: their sum rolled off, hue kept");
		Check(rgb[0] < 0.5f * 2.4f, "ten glow lights: well under their plain sum");

		for (RhiProbeBakeLight &l : room.Lights) l.Glow = false;
		Light_Probe_Bake_Probe(room, probe_pos, sh);
		Sh_Irradiance(sh, n_x, rgb);
		Check(Near(rgb[0], 2.4f, 0.03f), "level lights are not rolled off");

		room.Lights.resize(1);
		room.Lights[0].Glow = true;
		room.Lights[0].Rgb[0] = room.Lights[0].Rgb[1] = 0.05f;
		Light_Probe_Bake_Probe(room, probe_pos, sh);
		Sh_Irradiance(sh, n_x, rgb);
		Check(Near(rgb[0], 0.05f, 0.002f), "one dim glow light under half the cap is kept");

		// A ceiling lamp stays out of the roll-off (the Hourglass Nod power plant's only light, held to half of Relit world off):
		// alone it keeps its light, and next to the strips only their sum is rolled off.
		RhiProbeBakeGlow panel = {};
		panel.Center[0] = 5.0f; panel.Center[1] = 5.0f; panel.Center[2] = 5.0f;
		panel.Half[0] = 0.5f; panel.Half[1] = 0.5f; panel.Half[2] = 0.01f;
		panel.Normal[2] = -1.0f;
		panel.Glow[0] = panel.Glow[1] = panel.Glow[2] = 1.0f;
		panel.FacesDown = true;
		panel.Material = LIGHT_PROBE_BAKE_NO_MATERIAL;
		RhiProbeBakeLight ceiling;
		Check(Light_Probe_Bake_Glow_Light(panel, ceiling) && ceiling.DownLobe, "ceiling panel is a ceiling lamp");
		const float n_z[3] = { 0, 0, 1 };
		const float lamp_light = ceiling.Rgb[0] * Light_Probe_Bake_Falloff(ceiling.Position[2] - probe_pos[2], ceiling.FarStart, ceiling.FarEnd);
		Check(lamp_light > 2.0f * LIGHT_PROBE_GLOW_CAP, "ceiling lamp is well over the cap");
		room.Lights.assign(1, ceiling);
		Light_Probe_Bake_Probe(room, probe_pos, sh);
		Sh_Irradiance(sh, n_z, rgb);
		Check(Near(rgb[0], lamp_light, 0.02f), "ceiling lamp is not rolled off");
		room.Lights.assign(10, strip);
		RhiProbeSh strips_sh, both_sh;
		Light_Probe_Bake_Probe(room, probe_pos, strips_sh);
		room.Lights.push_back(ceiling);
		Light_Probe_Bake_Probe(room, probe_pos, both_sh);
		bool adds = true;
		for (int i = 0; i < 12; ++i) adds = adds && Near(both_sh.C[i], sh.C[i] + strips_sh.C[i], 1e-4f);
		Check(adds, "ceiling lamp next to glow strips: added to their rolled-off sum");

		// One dim strip next to the lamp: the lamp's light uses up the headroom, the strip keeps only its light without the gain.
		RhiProbeBakeLight dim = strip;
		dim.Rgb[0] = dim.Rgb[1] = 0.1f;
		room.Lights.assign(1, dim);
		Light_Probe_Bake_Probe(room, probe_pos, strips_sh);
		room.Lights.push_back(ceiling);
		Light_Probe_Bake_Probe(room, probe_pos, both_sh);
		adds = true;
		for (int i = 0; i < 12; ++i) adds = adds && Near(both_sh.C[i], sh.C[i] + strips_sh.C[i] / LIGHT_PROBE_GLOW_GAIN, 1e-4f);
		Check(adds, "dim glow strip next to a ceiling lamp: without the gain");

		// Where W3D level lights reach the probe, the fixtures stand for light the room already has (the Islands Hand of Nod: six
		// lamps and six level lights): the lamp eases back to its light without the gain.
		Check(Light_Probe_Bake_Lamp_Scale(0.0f, 2.5f, LIGHT_PROBE_GLOW_CAP) == 1.0f, "lamp scale: full gain without level light");
		Check(Near(Light_Probe_Bake_Lamp_Scale(10.0f, 2.5f, LIGHT_PROBE_GLOW_CAP), 1.0f / 2.5f, 1e-5f), "lamp scale: no gain in level light");
		Check(Light_Probe_Bake_Lamp_Scale(0.1f, 2.5f, LIGHT_PROBE_GLOW_CAP) > Light_Probe_Bake_Lamp_Scale(0.2f, 2.5f, LIGHT_PROBE_GLOW_CAP),
			"lamp scale: falls with the level light");
		Check(Light_Probe_Bake_Lamp_Scale(10.0f, 1.0f, LIGHT_PROBE_GLOW_CAP) == 1.0f && Light_Probe_Bake_Lamp_Scale(10.0f, 0.5f, LIGHT_PROBE_GLOW_CAP) == 1.0f &&
			Light_Probe_Bake_Lamp_Scale(10.0f, 2.5f, 0.0f) == 1.0f, "lamp scale: nothing to take back at gain 1 or less, off with cap 0");
		RhiProbeBakeLight level = strip;
		level.Glow = false;
		level.Rgb[0] = level.Rgb[1] = level.Rgb[2] = 5.0f;
		room.Lights.assign(1, level);
		RhiProbeSh level_sh;
		Light_Probe_Bake_Probe(room, probe_pos, level_sh);
		room.Lights.push_back(ceiling);
		Light_Probe_Bake_Probe(room, probe_pos, both_sh);
		adds = true;
		for (int i = 0; i < 12; ++i) adds = adds && Near(both_sh.C[i], level_sh.C[i] + sh.C[i] / LIGHT_PROBE_GLOW_GAIN, 1e-3f);
		Check(adds, "ceiling lamp in level light: without the gain");

		room.GlowCap = 0.0f;
		room.Lights.assign(10, strip);
		Light_Probe_Bake_Probe(room, probe_pos, sh);
		Sh_Irradiance(sh, n_x, rgb);
		Check(Near(rgb[0], 2.4f, 0.03f), "scene glow cap 0: no roll-off");

		RhiProbeBakeGlow screen = {};
		screen.Half[0] = 0.01f; screen.Half[1] = 0.5f; screen.Half[2] = 0.5f;
		screen.Normal[0] = 1.0f;
		screen.Glow[0] = screen.Glow[1] = screen.Glow[2] = 1.0f;
		RhiProbeBakeLight out;
		Check(Light_Probe_Bake_Glow_Light(screen, out) && out.Glow, "a glowing surface's light is marked as glow");
		const float pos[3] = { 1, 2, 3 }, diffuse[3] = { 0.5f, 0.5f, 0.5f }, down[3] = { 0, 0, -1 };
		Check(Light_Probe_Bake_Level_Light(pos, diffuse, 2.0f, 12.0f, false, down, 0.0f, out) && !out.Glow, "a level light is not");
	}

	// GPU layout (plan Task 9, ffp.frag / light_probes.glsl): the packed buffer's header, brick map and probes, and the
	// shader-mirror lookup on it agrees with the CPU lookup.
	{
		RhiLightProbes probes = Two_Brick_Grid();
		probes.Origin[0] = -3.0f;
		probes.Origin[1] = 1.5f;
		probes.Origin[2] = -0.25f;
		probes.SpacingZ = 1.5f;
		Light_Probes_Add_Brick(probes, 1, 0, 0);
		Light_Probes_Add_Brick(probes, 0, 0, 0);
		const float tint[3] = { 0.9f, 0.4f, 0.2f };
		for (int k = 0; k < 4; ++k) {
			for (int j = 0; j < 4; ++j) {
				for (int i = 0; i < 8; ++i) {
					RhiProbeSh sh;
					const float dir[3] = { 0.6f, 0.0f, 0.8f };
					const float rgb[3] = { tint[0] * (1.0f + 0.1f * i), tint[1] * (1.0f + 0.2f * j), tint[2] * (1.0f + 0.3f * k) };
					Sh_Add_Radiance(sh, dir, rgb, 1.0f);
					const float sky[3] = { 0.05f, 0.06f, 0.08f };
					Sh_Add_Radiance(sh, dir, sky, 4.0f * PI);
					*Light_Probes_At(probes, i, j, k) = Light_Probe_Pack(sh, (i + j + k) % 5 == 0 ? 0.0f : 1.0f);
				}
			}
		}
		const std::vector<uint32_t> gpu = Light_Probes_Gpu_Pack(probes);
		Check(gpu.size() == size_t(LIGHT_PROBE_GPU_HEADER) + 2 + 2 * 64 * LIGHT_PROBE_GPU_WORDS, "gpu: header + bricks + 8 words per probe");
		float origin_x;
		std::memcpy(&origin_x, &gpu[0], 4);
		Check(origin_x == -3.0f && gpu[4] == 2u && gpu[5] == 1u && gpu[6] == 1u, "gpu: header origin and dims");
		float spacing_z;
		std::memcpy(&spacing_z, &gpu[10], 4);
		Check(spacing_z == 1.5f, "gpu: vertical spacing in word 10");
		Check(gpu[8] == uint32_t(LIGHT_PROBE_GPU_HEADER) && gpu[9] == uint32_t(LIGHT_PROBE_GPU_HEADER) + 2, "gpu: offsets of bricks and probes");
		Check(int32_t(gpu[LIGHT_PROBE_GPU_HEADER]) == 1 && int32_t(gpu[LIGHT_PROBE_GPU_HEADER + 1]) == 0, "gpu: brick map as is");
		const float points[][3] = { { -2.0f, 2.5f, 0.75f }, { 3.3f, 4.1f, 3.9f }, { 9.0f, 7.0f, 5.5f }, { 4.0f, 1.5f, -0.25f }, { 30.0f, 2.0f, 2.0f } };
		const float normals[][3] = { { 0.0f, 0.0f, 1.0f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, -0.6f, 0.8f } };
		bool same = true;
		for (const auto &pt : points) {
			for (const auto &n : normals) {
				float cpu[3], gpu_rgb[3];
				const bool a = Light_Probes_Irradiance(probes, pt, n, cpu);
				const bool b = Light_Probes_Gpu_Irradiance(gpu.data(), gpu.size(), pt, n, gpu_rgb);
				same = same && a == b;
				for (int c = 0; c < 3; ++c) same = same && Near(cpu[c], gpu_rgb[c], 1e-5f + 1e-5f * std::fabs(cpu[c]));
			}
		}
		Check(same, "gpu: shader-mirror lookup equals the CPU lookup");
		RhiLightProbes none;
		const std::vector<uint32_t> empty = Light_Probes_Gpu_Pack(none);
		float e[3];
		Check(empty.size() == size_t(LIGHT_PROBE_GPU_HEADER) && !Light_Probes_Gpu_Irradiance(empty.data(), empty.size(), points[0], normals[0], e) &&
			e[0] == 0.0f, "gpu: no probes packs a header the lookup finds empty");
		Check(!Light_Probes_Gpu_Irradiance(gpu.data(), 3, points[0], normals[0], e), "gpu: truncated buffer refused");
	}

	// The bake runs only where the probes are read: Relit world on and the RT relight not shading the world (an RT GPU traces
	// instead); OPENW3D_PROBE_BAKE forces it either way.
	{
		Check(Light_Probe_Bake_Wanted(nullptr, true, false), "bake wanted: Relit world on, no RT relight");
		Check(!Light_Probe_Bake_Wanted(nullptr, true, true), "bake skipped: the RT relight shades the world");
		Check(!Light_Probe_Bake_Wanted(nullptr, false, false), "bake skipped: Relit world off");
		Check(!Light_Probe_Bake_Wanted("", false, false), "bake: an empty force switch counts as unset");
		Check(Light_Probe_Bake_Wanted("", true, false), "bake: an empty force switch keeps the option");
		Check(Light_Probe_Bake_Wanted("1", false, true), "bake forced on: OPENW3D_PROBE_BAKE=1 bakes with RT relight and Relit world off");
		Check(!Light_Probe_Bake_Wanted("0", true, false), "bake forced off: OPENW3D_PROBE_BAKE=0 never bakes");
	}

	// Who lights the world with Relit world on: the RT relight only while its strength is above 0. Its surface detail (Bump
	// maps) runs without it too and must not keep the probes away (td-b80075).
	{
		using vkrhi::Rt_Relight_Lights_World;
		Check(Rt_Relight_Lights_World(true, 0.8f), "RT relight lights the world: ray queries and relighting on");
		Check(!Rt_Relight_Lights_World(true, 0.0f), "RT relight at strength 0 (surface detail alone): the probes light the world");
		Check(!Rt_Relight_Lights_World(false, 0.8f), "no ray queries: the probes light the world");
		Check(!Rt_Relight_Lights_World(true, std::nanf("")), "NaN strength counts as off");
		Check(Light_Probe_Bake_Wanted(nullptr, true, Rt_Relight_Lights_World(true, 0.0f)), "bake wanted: RT GPU with relighting off");
	}

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "LightProbeTests passed\n";
	return 0;
}
