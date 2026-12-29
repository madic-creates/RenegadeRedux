// Light probes (rhi_light_probes.h, docs/specs/relit-world.md decision 4): L1 SH of the probes, the trilinear lookup with
// validity and normal weights, the brick grid and its cap, half packing, and the cache format with its rejections.

#include "rhi_light_probes.h"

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

} // namespace

int main()
{
	// The spec's numbers.
	Check(LIGHT_PROBE_SPACING == 2.0f, "2 m spacing");
	Check(LIGHT_PROBE_BRICK == 4, "4x4x4 bricks");
	Check(LIGHT_PROBE_MAX == 262144, "cap 262144 probes");
	Check(LIGHT_PROBE_INVALID_BACKFACE_SHARE == 0.3f, "invalid above 30 % back faces");
	Check(sizeof(RhiLightProbe) == 28, "probe packs to 28 bytes (12 SH halves, validity, pad)");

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

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "LightProbeTests passed\n";
	return 0;
}
