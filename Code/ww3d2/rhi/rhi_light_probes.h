#pragma once

// Light probes for Relit world on non-RT GPUs (docs/specs/relit-world.md decision 4, 2026-12-29): a sparse grid of L1
// spherical-harmonic irradiance probes per level, 2 m apart, in bricks of 4x4x4 probes that exist only near static geometry,
// at most LIGHT_PROBE_MAX probes. A probe holds sky, level lights and one bounce (not the sun: that comes from the shadow maps
// per pixel) as L1 SH per colour channel, stored as halves, plus a validity (0 = inside geometry, skipped by the lookup).
// The game bakes them on the CPU at level load and caches them in the game folder (Data/Cache/relit/<level>_<hash>.probes);
// the device gets them through RhiDevice::SetLightProbes. Portable, no Vulkan: the game, the device and the tests use it.
//
// SH convention: the basis is (1, x, y, z), i.e. L1 SH without its normalisation constants. C[ch * 4 + 0] is the integral of
// the radiance over the sphere, C[ch * 4 + 1..3] the integral of radiance x direction. Irradiance is reconstructed with
// Graham Hazel's non-linear L1 fit (Geomerics, "Reconstructing Diffuse Lighting from Spherical Harmonic Data"): exact for a
// uniform sky, a cos^3 lobe for a single light (within 10 % of the clamped cosine on the lit side, 12.5 % at the horizon),
// mean irradiance always exact, never negative. ffp.frag (Task 9) mirrors Sh_Irradiance and Light_Probes_Irradiance.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

constexpr float LIGHT_PROBE_SPACING = 2.0f;					// metres between probes
constexpr int LIGHT_PROBE_BRICK = 4;						// probes per brick edge
constexpr int LIGHT_PROBE_BRICK_PROBES = LIGHT_PROBE_BRICK * LIGHT_PROBE_BRICK * LIGHT_PROBE_BRICK;
constexpr int LIGHT_PROBE_MAX = 262144;						// probes per level
constexpr int LIGHT_PROBE_MAX_BRICKS = LIGHT_PROBE_MAX / LIGHT_PROBE_BRICK_PROBES;
constexpr float LIGHT_PROBE_NEAR_GEOMETRY = 4.0f;			// metres: bricks only where cells are this close to static geometry
constexpr float LIGHT_PROBE_INVALID_BACKFACE_SHARE = 0.3f;	// a probe whose rays hit more back faces than this is inside geometry
constexpr float LIGHT_PROBE_NORMAL_WEIGHT_FLOOR = 0.05f;	// weight left to a probe straight behind the surface
constexpr int LIGHT_PROBE_MAX_DIM = 4096;					// bricks per grid axis (8 km at 2 m spacing): sanity bound for caches
constexpr uint32_t LIGHT_PROBE_BAKE_VERSION = 15;			// bump when the bake changes: old caches are then rebaked (2: mesh colours wait for their textures, 3: glowing surfaces are lights, 4: 2 m between layers when x and y get coarser, 5: level lights as the RT relight takes them, 6: glowing-surface light rolled off per probe, 7: the sky takes the night tint at night, 8: probes inside a floor lifted above it, 9 to 11: ceiling lamps not rolled off, held only where level lights are, 12: open share, probes under the level invalid, 13: lightmapped walls are no lamps, 14: probes on a floor or ceiling that lies on a layer moved into the room, 15: a surface a later pass multiplies down is no lamp, a screen beside a level light takes its colour)
constexpr uint32_t LIGHT_PROBE_MAGIC = 0x42505252u;			// "RRPB" little endian
constexpr uint32_t LIGHT_PROBE_FORMAT = 3;					// layout of the file itself (2: vertical spacing in the header, 3: 32-byte probes with the open share)

// L1 SH accumulator of one probe (float, while baking).
struct RhiProbeSh
{
	float C[12] = {};	// R(1, x, y, z), G(...), B(...)
};

// One stored probe: the 12 SH coefficients, the validity, the lift and the open share as halves (what the cache holds and the
// device uploads).
// Lift: metres above its grid point where the probe was baked (Light_Probe_Bake_Lift: a probe just inside a floor is baked
// just above it; negative: a probe on a ceiling, baked just below it, Light_Probe_Bake_Drop); the lookup weighs it by that
// place. 0 for nearly all probes.
// Open: the share of the probe's rays that go up and reach the sky: 0 in a closed room, 0.5 over open ground (vk_relit_world.h
// Relit_Room_Share).
struct RhiLightProbe
{
	uint16_t Sh[12];
	uint16_t Validity;
	uint16_t Lift;
	uint16_t Open;
	uint16_t Pad;
};
static_assert(sizeof(RhiLightProbe) == 32, "RhiLightProbe layout");

// The probes of a level. Probe (i, j, k) sits at Origin + (i x Spacing, j x Spacing, k x SpacingZ), in brick (i, j, k) / 4;
// Bricks maps a brick (x fastest, then y, then z) to its index in the brick list (-1: no probes there), Probes holds 64 probes
// per brick (local x fastest, then y, then z). SpacingZ may be finer than Spacing: when the cap makes a large level coarser,
// the layers stay 2 m apart so a 3.5 m room still has one standing in it (Light_Probe_Bake_Place).
struct RhiLightProbes
{
	float Origin[3] = {};
	float Spacing = LIGHT_PROBE_SPACING;	// x and y
	float SpacingZ = LIGHT_PROBE_SPACING;
	int Dims[3] = {};				// bricks per axis
	std::vector<int32_t> Bricks;
	std::vector<RhiLightProbe> Probes;
};

// ---- halves

inline uint16_t Light_Probe_Float_To_Half(float value)
{
	if (!(value == value)) return 0;	// NaN
	value = std::max(-65504.0f, std::min(65504.0f, value));
	uint32_t bits;
	std::memcpy(&bits, &value, 4);
	const uint32_t sign = (bits >> 16) & 0x8000u;
	const int exponent = int((bits >> 23) & 0xff) - 127 + 15;
	uint32_t mantissa = bits & 0x7fffffu;
	if (exponent <= 0) {
		if (exponent < -10) return uint16_t(sign);
		mantissa |= 0x800000u;
		const int shift = 14 - exponent;
		uint32_t half = mantissa >> shift;
		if ((mantissa >> (shift - 1)) & 1u) ++half;	// round half up
		return uint16_t(sign | half);
	}
	uint32_t half = sign | (uint32_t(exponent) << 10) | (mantissa >> 13);
	if (mantissa & 0x1000u) ++half;	// round half up (may carry into the exponent, still <= 65504 after the clamp)
	return uint16_t(half);
}

inline float Light_Probe_Half_To_Float(uint16_t half)
{
	const uint32_t sign = uint32_t(half & 0x8000u) << 16;
	const uint32_t exponent = (half >> 10) & 0x1fu;
	const uint32_t mantissa = half & 0x3ffu;
	float value;
	if (exponent == 0) {
		value = std::ldexp(float(mantissa), -24);
	} else if (exponent == 31) {
		value = 65504.0f;	// never written (the packer clamps)
	} else {
		value = std::ldexp(float(mantissa | 0x400u), int(exponent) - 25);
	}
	return sign ? -value : value;
}

// ---- SH

// Adds radiance rgb arriving from unit direction dir over solid angle (sr; 4 pi / ray count for evenly spread rays, or 1 for
// a light whose rgb is already its irradiance at normal incidence).
inline void Sh_Add_Radiance(RhiProbeSh &sh, const float dir[3], const float rgb[3], float solid_angle)
{
	for (int c = 0; c < 3; ++c) {
		const float l = rgb[c] * solid_angle;
		sh.C[c * 4 + 0] += l;
		sh.C[c * 4 + 1] += l * dir[0];
		sh.C[c * 4 + 2] += l * dir[1];
		sh.C[c * 4 + 3] += l * dir[2];
	}
}

// Irradiance of one channel (coefficients c[0..3]) on a surface with unit normal n.
inline float Sh_Irradiance_Channel(const float c[4], const float n[3])
{
	const float l0 = c[0];
	if (!(l0 > 0.0f)) return 0.0f;
	const float len = std::sqrt(c[1] * c[1] + c[2] * c[2] + c[3] * c[3]);
	const float r = std::min(1.0f, len / l0);
	if (r <= 1e-6f) return 0.25f * l0;
	const float q = 0.5f * (1.0f + (c[1] * n[0] + c[2] * n[1] + c[3] * n[2]) / len);
	const float p = 1.0f + 2.0f * r;
	const float a = (1.0f - r) / (1.0f + r);
	return 0.25f * l0 * (a + (1.0f - a) * (p + 1.0f) * std::pow(std::max(0.0f, q), p));
}

inline void Sh_Irradiance(const RhiProbeSh &sh, const float n[3], float rgb[3])
{
	for (int c = 0; c < 3; ++c) {
		rgb[c] = Sh_Irradiance_Channel(&sh.C[c * 4], n);
	}
}

inline RhiLightProbe Light_Probe_Pack(const RhiProbeSh &sh, float validity, float lift = 0.0f, float open = 1.0f)
{
	RhiLightProbe probe = {};
	for (int i = 0; i < 12; ++i) {
		probe.Sh[i] = Light_Probe_Float_To_Half(sh.C[i]);
	}
	probe.Validity = Light_Probe_Float_To_Half(std::max(0.0f, std::min(1.0f, validity)));
	probe.Lift = Light_Probe_Float_To_Half(lift);
	probe.Open = Light_Probe_Float_To_Half(std::max(0.0f, std::min(1.0f, open)));
	return probe;
}

inline float Light_Probe_Lift(const RhiLightProbe &probe)
{
	return Light_Probe_Half_To_Float(probe.Lift);
}

inline float Light_Probe_Open(const RhiLightProbe &probe)
{
	return Light_Probe_Half_To_Float(probe.Open);
}

inline RhiProbeSh Light_Probe_Unpack(const RhiLightProbe &probe)
{
	RhiProbeSh sh;
	for (int i = 0; i < 12; ++i) {
		sh.C[i] = Light_Probe_Half_To_Float(probe.Sh[i]);
	}
	return sh;
}

// ---- grid

// spacing_z <= 0: the same as spacing.
inline void Light_Probes_Init(RhiLightProbes &probes, const float origin[3], float spacing, int bricks_x, int bricks_y, int bricks_z,
	float spacing_z = 0.0f)
{
	for (int a = 0; a < 3; ++a) probes.Origin[a] = origin[a];
	probes.Spacing = spacing;
	probes.SpacingZ = spacing_z > 0.0f ? spacing_z : spacing;
	probes.Dims[0] = bricks_x;
	probes.Dims[1] = bricks_y;
	probes.Dims[2] = bricks_z;
	probes.Bricks.assign(size_t(bricks_x) * bricks_y * bricks_z, -1);
	probes.Probes.clear();
}

inline bool Light_Probes_Brick_Inside(const RhiLightProbes &probes, int bx, int by, int bz)
{
	return bx >= 0 && by >= 0 && bz >= 0 && bx < probes.Dims[0] && by < probes.Dims[1] && bz < probes.Dims[2];
}

inline size_t Light_Probes_Brick_Slot(const RhiLightProbes &probes, int bx, int by, int bz)
{
	return (size_t(bz) * probes.Dims[1] + by) * probes.Dims[0] + bx;
}

// Gives brick (bx, by, bz) its 64 probes (all invalid until written); returns its index, -1 outside the grid or at the cap.
inline int Light_Probes_Add_Brick(RhiLightProbes &probes, int bx, int by, int bz)
{
	if (!Light_Probes_Brick_Inside(probes, bx, by, bz)) return -1;
	int32_t &slot = probes.Bricks[Light_Probes_Brick_Slot(probes, bx, by, bz)];
	if (slot >= 0) return slot;
	const size_t count = probes.Probes.size() / LIGHT_PROBE_BRICK_PROBES;
	if (count >= size_t(LIGHT_PROBE_MAX_BRICKS)) return -1;
	slot = int32_t(count);
	probes.Probes.resize(probes.Probes.size() + LIGHT_PROBE_BRICK_PROBES, RhiLightProbe{});
	return slot;
}

// Probe (i, j, k) of the grid, nullptr where no brick holds it.
inline const RhiLightProbe *Light_Probes_At(const RhiLightProbes &probes, int i, int j, int k)
{
	if (i < 0 || j < 0 || k < 0) return nullptr;
	const int bx = i / LIGHT_PROBE_BRICK, by = j / LIGHT_PROBE_BRICK, bz = k / LIGHT_PROBE_BRICK;
	if (!Light_Probes_Brick_Inside(probes, bx, by, bz)) return nullptr;
	const int32_t brick = probes.Bricks[Light_Probes_Brick_Slot(probes, bx, by, bz)];
	if (brick < 0) return nullptr;
	const int local = (i % LIGHT_PROBE_BRICK) + (j % LIGHT_PROBE_BRICK) * LIGHT_PROBE_BRICK
		+ (k % LIGHT_PROBE_BRICK) * LIGHT_PROBE_BRICK * LIGHT_PROBE_BRICK;
	return &probes.Probes[size_t(brick) * LIGHT_PROBE_BRICK_PROBES + local];
}

inline RhiLightProbe *Light_Probes_At(RhiLightProbes &probes, int i, int j, int k)
{
	return const_cast<RhiLightProbe *>(Light_Probes_At(static_cast<const RhiLightProbes &>(probes), i, j, k));
}

inline void Light_Probe_Position(const RhiLightProbes &probes, int i, int j, int k, float pos[3])
{
	const int index[3] = { i, j, k };
	for (int a = 0; a < 3; ++a) pos[a] = probes.Origin[a] + float(index[a]) * (a == 2 ? probes.SpacingZ : probes.Spacing);
}

// Irradiance at world position pos on a surface with unit normal n: trilinear over the 8 surrounding probes, each weighted by
// its validity and by where it lies relative to the surface (where it was baked: grid point + lift; (1 + cos) / 2 squared, at least LIGHT_PROBE_NORMAL_WEIGHT_FLOOR:
// probes behind the surface count little, which keeps light from leaking through walls). The SH are blended, then
// reconstructed. False (rgb 0) where no valid probe is near. open_out: the probes' open share, weighted alike (1 where none is).
inline bool Light_Probes_Irradiance(const RhiLightProbes &probes, const float pos[3], const float n[3], float rgb[3], float *open_out = nullptr)
{
	rgb[0] = rgb[1] = rgb[2] = 0.0f;
	if (open_out) *open_out = 1.0f;
	if (probes.Probes.empty() || !(probes.Spacing > 0.0f) || !(probes.SpacingZ > 0.0f)) return false;
	int base[3];
	float frac[3];
	for (int a = 0; a < 3; ++a) {
		const float g = (pos[a] - probes.Origin[a]) / (a == 2 ? probes.SpacingZ : probes.Spacing);
		if (!(std::fabs(g) < 1e8f)) return false;
		const float f = std::floor(g);
		base[a] = int(f);
		frac[a] = g - f;
	}
	RhiProbeSh sum;
	float weight = 0.0f, open = 0.0f;
	for (int corner = 0; corner < 8; ++corner) {
		const int o[3] = { corner & 1, (corner >> 1) & 1, (corner >> 2) & 1 };
		float w = 1.0f;
		for (int a = 0; a < 3; ++a) w *= o[a] ? frac[a] : 1.0f - frac[a];
		if (w <= 0.0f) continue;
		const RhiLightProbe *probe = Light_Probes_At(probes, base[0] + o[0], base[1] + o[1], base[2] + o[2]);
		if (!probe) continue;
		const float validity = Light_Probe_Half_To_Float(probe->Validity);
		if (validity <= 0.0f) continue;
		float p[3];
		Light_Probe_Position(probes, base[0] + o[0], base[1] + o[1], base[2] + o[2], p);
		p[2] += Light_Probe_Lift(*probe);
		const float d[3] = { p[0] - pos[0], p[1] - pos[1], p[2] - pos[2] };
		const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		float facing = 1.0f;
		if (len > 1e-4f) {
			const float s = 0.5f * (1.0f + (d[0] * n[0] + d[1] * n[1] + d[2] * n[2]) / len);
			facing = std::max(LIGHT_PROBE_NORMAL_WEIGHT_FLOOR, s * s);
		}
		w *= validity * facing;
		const RhiProbeSh sh = Light_Probe_Unpack(*probe);
		for (int i = 0; i < 12; ++i) sum.C[i] += w * sh.C[i];
		open += w * Light_Probe_Open(*probe);
		weight += w;
	}
	if (weight <= 0.0f) return false;
	for (int i = 0; i < 12; ++i) sum.C[i] /= weight;
	if (open_out) *open_out = open / weight;
	Sh_Irradiance(sum, n, rgb);
	return true;
}

// ---- GPU layout (vk_light_probes.cpp uploads it, light_probes.glsl reads it)

// One storage buffer of 32-bit words: LIGHT_PROBE_GPU_HEADER words of header (0..2 origin as float bits, 3 spacing, 4..6
// bricks per axis, 7 brick count, 8 word offset of the brick map, 9 word offset of the probes, 10 vertical spacing as float
// bits, rest 0), the brick map (one
// int32 per brick slot, -1 empty), then the probes, 8 words each: RhiLightProbe as it is (the halves in pairs, low half
// first: unpackHalf2x16), so words 0..5 are the 12 SH coefficients, word 6's low half the validity and its high half the lift, word 7's low
// half the open share.
constexpr int LIGHT_PROBE_GPU_HEADER = 16;
constexpr int LIGHT_PROBE_GPU_WORDS = 8;
static_assert(sizeof(RhiLightProbe) == LIGHT_PROBE_GPU_WORDS * 4, "RhiLightProbe is 8 words");

inline std::vector<uint32_t> Light_Probes_Gpu_Pack(const RhiLightProbes &probes)
{
	const bool any = !probes.Probes.empty() && !probes.Bricks.empty();
	const size_t bricks = any ? probes.Bricks.size() : 0;
	const size_t words = any ? probes.Probes.size() * LIGHT_PROBE_GPU_WORDS : 0;
	std::vector<uint32_t> out(LIGHT_PROBE_GPU_HEADER + bricks + words, 0u);
	if (!any) return out;
	for (int a = 0; a < 3; ++a) {
		std::memcpy(&out[a], &probes.Origin[a], 4);
		out[4 + a] = uint32_t(probes.Dims[a]);
	}
	std::memcpy(&out[3], &probes.Spacing, 4);
	std::memcpy(&out[10], &probes.SpacingZ, 4);
	out[7] = uint32_t(probes.Probes.size() / LIGHT_PROBE_BRICK_PROBES);
	out[8] = uint32_t(LIGHT_PROBE_GPU_HEADER);
	out[9] = uint32_t(LIGHT_PROBE_GPU_HEADER + bricks);
	std::memcpy(&out[LIGHT_PROBE_GPU_HEADER], probes.Bricks.data(), bricks * 4);
	std::memcpy(&out[LIGHT_PROBE_GPU_HEADER + bricks], probes.Probes.data(), words * 4);
	return out;
}

// Light_Probes_Irradiance on the packed buffer, as light_probes.glsl does it (the tests hold the two together). False (rgb 0)
// where no valid probe is near, the buffer holds no probes or is too short.
inline bool Light_Probes_Gpu_Irradiance(const uint32_t *buffer, size_t size, const float pos[3], const float n[3], float rgb[3], float *open_out = nullptr)
{
	rgb[0] = rgb[1] = rgb[2] = 0.0f;
	if (open_out) *open_out = 1.0f;
	if (!buffer || size < size_t(LIGHT_PROBE_GPU_HEADER) || buffer[7] == 0) return false;
	float origin[3], spacing, spacing_z;
	int dims[3];
	for (int a = 0; a < 3; ++a) {
		std::memcpy(&origin[a], &buffer[a], 4);
		dims[a] = int(buffer[4 + a]);
	}
	std::memcpy(&spacing, &buffer[3], 4);
	std::memcpy(&spacing_z, &buffer[10], 4);
	const uint32_t brick_at = buffer[8], probe_at = buffer[9];
	const size_t slots = size_t(dims[0]) * dims[1] * dims[2];
	if (!(spacing > 0.0f) || !(spacing_z > 0.0f) || brick_at + slots > size || probe_at + size_t(buffer[7]) * LIGHT_PROBE_BRICK_PROBES * LIGHT_PROBE_GPU_WORDS > size) return false;
	const auto half = [&](uint32_t word, int high) { return Light_Probe_Half_To_Float(uint16_t(high ? word >> 16 : word & 0xffffu)); };
	int base[3];
	float frac[3];
	for (int a = 0; a < 3; ++a) {
		const float g = (pos[a] - origin[a]) / (a == 2 ? spacing_z : spacing);
		if (!(std::fabs(g) < 1e8f)) return false;
		const float f = std::floor(g);
		base[a] = int(f);
		frac[a] = g - f;
	}
	RhiProbeSh sum;
	float weight = 0.0f, open = 0.0f;
	for (int corner = 0; corner < 8; ++corner) {
		const int idx[3] = { base[0] + (corner & 1), base[1] + ((corner >> 1) & 1), base[2] + ((corner >> 2) & 1) };
		float w = 1.0f;
		for (int a = 0; a < 3; ++a) w *= (idx[a] - base[a]) ? frac[a] : 1.0f - frac[a];
		if (w <= 0.0f) continue;
		if (idx[0] < 0 || idx[1] < 0 || idx[2] < 0) continue;
		const int b[3] = { idx[0] / LIGHT_PROBE_BRICK, idx[1] / LIGHT_PROBE_BRICK, idx[2] / LIGHT_PROBE_BRICK };
		if (b[0] >= dims[0] || b[1] >= dims[1] || b[2] >= dims[2]) continue;
		const int32_t brick = int32_t(buffer[brick_at + (size_t(b[2]) * dims[1] + b[1]) * dims[0] + b[0]]);
		if (brick < 0) continue;
		const int local = (idx[0] % LIGHT_PROBE_BRICK) + (idx[1] % LIGHT_PROBE_BRICK) * LIGHT_PROBE_BRICK
			+ (idx[2] % LIGHT_PROBE_BRICK) * LIGHT_PROBE_BRICK * LIGHT_PROBE_BRICK;
		const uint32_t *probe = &buffer[probe_at + (size_t(brick) * LIGHT_PROBE_BRICK_PROBES + local) * LIGHT_PROBE_GPU_WORDS];
		const float validity = half(probe[6], 0);
		if (validity <= 0.0f) continue;
		const float d[3] = { origin[0] + float(idx[0]) * spacing - pos[0], origin[1] + float(idx[1]) * spacing - pos[1],
			origin[2] + float(idx[2]) * spacing_z + half(probe[6], 1) - pos[2] };
		const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		float facing = 1.0f;
		if (len > 1e-4f) {
			const float s = 0.5f * (1.0f + (d[0] * n[0] + d[1] * n[1] + d[2] * n[2]) / len);
			facing = std::max(LIGHT_PROBE_NORMAL_WEIGHT_FLOOR, s * s);
		}
		w *= validity * facing;
		for (int i = 0; i < 12; ++i) sum.C[i] += w * half(probe[i / 2], i & 1);
		open += w * half(probe[7], 0);
		weight += w;
	}
	if (weight <= 0.0f) return false;
	for (int i = 0; i < 12; ++i) sum.C[i] /= weight;
	if (open_out) *open_out = open / weight;
	Sh_Irradiance(sum, n, rgb);
	return true;
}

// ---- cache

// FNV-1a 64 (the level file's bytes; chain calls with the previous result as seed).
inline uint64_t Light_Probe_Hash(const void *data, size_t size, uint64_t seed = 0xcbf29ce484222325ull)
{
	const uint8_t *bytes = static_cast<const uint8_t *>(data);
	uint64_t h = seed;
	for (size_t i = 0; i < size; ++i) {
		h ^= bytes[i];
		h *= 0x100000001b3ull;
	}
	return h;
}

// "<level without extension>_<hash, 16 hex digits>.probes"
inline std::string Light_Probe_Cache_Name(const char *level, uint64_t hash)
{
	std::string name = level ? level : "";
	const size_t slash = name.find_last_of("/\\");
	if (slash != std::string::npos) name.erase(0, slash + 1);
	const size_t dot = name.find_last_of('.');
	if (dot != std::string::npos) name.erase(dot);
	char digits[17];
	std::snprintf(digits, sizeof(digits), "%016llx", static_cast<unsigned long long>(hash));
	return name + "_" + digits + ".probes";
}

// File layout (little endian): header, Bricks (int32 each), Probes (32 bytes each), then FNV-1a 64 of everything before it.
struct RhiLightProbeCacheHeader
{
	uint32_t Magic;
	uint32_t Format;
	uint32_t BakeVersion;
	float SpacingZ;			// format 2 (was padding)
	uint64_t LevelHash;
	float Origin[3];
	float Spacing;
	int32_t Dims[3];
	uint32_t ProbeCount;
};
static_assert(sizeof(RhiLightProbeCacheHeader) == 56, "RhiLightProbeCacheHeader layout");

inline std::vector<uint8_t> Light_Probes_Serialize(const RhiLightProbes &probes, uint32_t bake_version, uint64_t level_hash)
{
	RhiLightProbeCacheHeader header = {};
	header.Magic = LIGHT_PROBE_MAGIC;
	header.Format = LIGHT_PROBE_FORMAT;
	header.BakeVersion = bake_version;
	header.LevelHash = level_hash;
	for (int a = 0; a < 3; ++a) {
		header.Origin[a] = probes.Origin[a];
		header.Dims[a] = probes.Dims[a];
	}
	header.Spacing = probes.Spacing;
	header.SpacingZ = probes.SpacingZ;
	header.ProbeCount = uint32_t(probes.Probes.size());
	const size_t bricks = probes.Bricks.size() * sizeof(int32_t);
	const size_t probe_bytes = probes.Probes.size() * sizeof(RhiLightProbe);
	std::vector<uint8_t> data(sizeof(header) + bricks + probe_bytes + sizeof(uint64_t));
	uint8_t *out = data.data();
	std::memcpy(out, &header, sizeof(header));
	if (bricks) std::memcpy(out + sizeof(header), probes.Bricks.data(), bricks);
	if (probe_bytes) std::memcpy(out + sizeof(header) + bricks, probes.Probes.data(), probe_bytes);
	const uint64_t check = Light_Probe_Hash(out, data.size() - sizeof(uint64_t));
	std::memcpy(out + data.size() - sizeof(uint64_t), &check, sizeof(check));
	return data;
}

// Reads a cache; false (and out empty) unless it is complete, intact, of this bake version and this level, and within the cap.
inline bool Light_Probes_Deserialize(const uint8_t *data, size_t size, uint32_t bake_version, uint64_t level_hash, RhiLightProbes &out)
{
	out = RhiLightProbes();
	RhiLightProbeCacheHeader header;
	if (!data || size < sizeof(header) + sizeof(uint64_t)) return false;
	std::memcpy(&header, data, sizeof(header));
	if (header.Magic != LIGHT_PROBE_MAGIC || header.Format != LIGHT_PROBE_FORMAT || header.BakeVersion != bake_version
		|| header.LevelHash != level_hash) {
		return false;
	}
	if (!(header.Spacing > 0.0f) || !(header.Spacing < 1e6f) || !(header.SpacingZ > 0.0f) || !(header.SpacingZ < 1e6f)) return false;
	for (int a = 0; a < 3; ++a) {
		if (header.Dims[a] <= 0 || header.Dims[a] > LIGHT_PROBE_MAX_DIM || !(std::fabs(header.Origin[a]) < 1e8f)) return false;
	}
	if (header.ProbeCount > uint32_t(LIGHT_PROBE_MAX) || header.ProbeCount % LIGHT_PROBE_BRICK_PROBES != 0) return false;
	const size_t slots = size_t(header.Dims[0]) * header.Dims[1] * header.Dims[2];
	const size_t bricks = slots * sizeof(int32_t);
	const size_t probe_bytes = size_t(header.ProbeCount) * sizeof(RhiLightProbe);
	if (size != sizeof(header) + bricks + probe_bytes + sizeof(uint64_t)) return false;
	uint64_t check;
	std::memcpy(&check, data + size - sizeof(uint64_t), sizeof(check));
	if (check != Light_Probe_Hash(data, size - sizeof(uint64_t))) return false;

	RhiLightProbes probes;
	for (int a = 0; a < 3; ++a) {
		probes.Origin[a] = header.Origin[a];
		probes.Dims[a] = header.Dims[a];
	}
	probes.Spacing = header.Spacing;
	probes.SpacingZ = header.SpacingZ;
	probes.Bricks.resize(slots);
	std::memcpy(probes.Bricks.data(), data + sizeof(header), bricks);
	const int32_t brick_count = int32_t(header.ProbeCount / LIGHT_PROBE_BRICK_PROBES);
	std::vector<bool> used(size_t(brick_count), false);
	for (int32_t b : probes.Bricks) {
		if (b < -1 || b >= brick_count) return false;
		if (b >= 0) {
			if (used[size_t(b)]) return false;	// two slots sharing a brick
			used[size_t(b)] = true;
		}
	}
	probes.Probes.resize(header.ProbeCount);
	if (probe_bytes) std::memcpy(probes.Probes.data(), data + sizeof(header) + bricks, probe_bytes);
	out = std::move(probes);
	return true;
}

// Writes the cache to path + ".tmp", then renames it over path: an interrupted write leaves only the temp file, which no read
// opens. The target is removed first (rename does not replace on Windows); in between there is no cache, never a partial one.
inline bool Light_Probes_Write_File(const char *path, const RhiLightProbes &probes, uint32_t bake_version, uint64_t level_hash)
{
	if (!path) return false;
	const std::vector<uint8_t> data = Light_Probes_Serialize(probes, bake_version, level_hash);
	const std::string temp = std::string(path) + ".tmp";
	FILE *file = std::fopen(temp.c_str(), "wb");
	if (!file) return false;
	const bool written = std::fwrite(data.data(), 1, data.size(), file) == data.size();
	const bool flushed = std::fflush(file) == 0;
	const bool closed = std::fclose(file) == 0;
	if (!written || !flushed || !closed) {
		std::remove(temp.c_str());
		return false;
	}
	std::remove(path);
	if (std::rename(temp.c_str(), path) != 0) {
		std::remove(temp.c_str());
		return false;
	}
	return true;
}

inline bool Light_Probes_Read_File(const char *path, uint32_t bake_version, uint64_t level_hash, RhiLightProbes &out)
{
	out = RhiLightProbes();
	if (!path) return false;
	FILE *file = std::fopen(path, "rb");
	if (!file) return false;
	std::vector<uint8_t> data;
	uint8_t buffer[65536];
	size_t got;
	while ((got = std::fread(buffer, 1, sizeof(buffer), file)) > 0) {
		data.insert(data.end(), buffer, buffer + got);
		if (data.size() > (size_t(64) << 20)) {	// far above any valid cache (cap + 4096^3 is refused by the header anyway)
			std::fclose(file);
			return false;
		}
	}
	std::fclose(file);
	return Light_Probes_Deserialize(data.data(), data.size(), bake_version, level_hash, out);
}
