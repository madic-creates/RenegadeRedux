#pragma once

// CPU bake of the Relit world light probes (docs/specs/relit-world.md decision 4, plan Task 8). Portable, no engine types: the
// game copies the level's static triangles, their colours and the level lights into an RhiProbeBakeScene on the main thread at
// level load (lightprobebake.cpp), and a background job bakes from that copy alone, so it never touches the physics scene the
// game thread keeps changing. The tests drive the same code with synthetic geometry.
//
// Per probe: LIGHT_PROBE_BAKE_RAYS rays on a stratified sphere. A miss brings the sky (the level's ambient: the same "sky" the
// RT relight uses); a front-face hit brings one bounce, the hit surface's colour as the prelit draw shows it (mean texture x
// mean bake of its mesh); a back-face hit of a one-sided triangle brings nothing and counts towards invalid (more than
// LIGHT_PROBE_INVALID_BACKFACE_SHARE: the probe sits inside geometry). Level lights within range add their light when a
// visibility ray reaches them, with the W3D far fall-off (full to FarStart, linear to 0 at FarEnd); so do the glowing
// surfaces (lamps, panels, screens), made lights the way the RT path makes them (Light_Probe_Bake_Glow_Light). The sun is not
// in the probes (the shadow maps shade it per pixel).
//
// Units: engine colour units. A surface that shows colour V reflects radiance V / pi, the sky ambient A arrives as radiance
// A / pi from every open direction, so a probe under an open sky reconstructs irradiance A, as the engine's ambient term.

#include "rhi_glow.h"
#include "rhi_light_probes.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <vector>

constexpr int LIGHT_PROBE_BAKE_RAYS = 64;				// rays per probe (8 bands of 8)
constexpr float LIGHT_PROBE_BAKE_RAY_LENGTH = 2000.0f;	// metres a ray may travel before it counts as sky
constexpr size_t LIGHT_PROBE_BAKE_MAX_CELLS = size_t(64) << 20;	// placement mask bound; above it the spacing doubles

// Whether a level bakes its probes (lightprobebake.cpp Bake_Wanted). Only the non-RT path reads them: with the RT relight
// shading the world (RhiDevice::RelightsWorldByTracing) the bake would be wasted work, so it runs only with Relit world on and
// no RT relight. Checked every frame until it starts, so switching the RT relight off live starts the bake then.
// force_env: OPENW3D_PROBE_BAKE (a number, above 0 bakes, else never; unset or empty: the rule above).
inline bool Light_Probe_Bake_Wanted(const char *force_env, bool relit_world, bool rt_relights_world)
{
	if (force_env != nullptr && force_env[0] != 0) return std::atof(force_env) > 0.0;
	return relit_world && !rt_relights_world;
}

struct RhiProbeBakeTriangle
{
	float V[3][3];
	uint32_t Material;		// index into RhiProbeBakeScene::Colors
	uint32_t TwoSided;		// 1: both faces are fronts (never counts towards invalid)
};

constexpr uint32_t LIGHT_PROBE_BAKE_NO_MATERIAL = 0xFFFFFFFFu;

// Lamps, light panels and screens are not W3D level lights: in rooms such as the Hourglass power plants they are all the light
// there is. The RT path makes them lights (vk_raytrace.cpp Rt_Add_Emissive, vk_ceiling_fixture.h); the bake mirrors it with
// the same constants but its own gain (the bake only runs with Relit world). LightProbeTests checks the mirror against the
// vkrhi constants.
constexpr float LIGHT_PROBE_GLOW_STRENGTH = 0.4f;		// vk_device.h EmissiveStrength default
// The probes' own gain, not RELIT_EMISSIVE_GAIN (4). The roll-off below holds consoles and screens, so it mostly sets the ceiling
// lamps of rooms without level lights. Measured non-RT (Relit world on over off, frame means): 2.6 gives the Hourglass Nod power
// plant's door view 0.82 (spec: at least 0.8) and the GDI plant's MCT wall 1.11 (1.45 with HD textures at the default field of
// view); at 4 that wall washes out yellow. The C&C_Field rooms do not depend on it.
// OPENW3D_RELIT_PROBE_GLOW_GAIN overrides it (lightprobebake.cpp, in the cache hash).
constexpr float LIGHT_PROBE_GLOW_GAIN = 2.6f;
// A probe's summed glowing-surface light (luminance, gain applied) eases towards this cap above half of it and never falls
// below the light without the gain, as the RT path rolls off a pixel's (vk_relit_world.h RELIT_EMISSIVE_CAP,
// vk_ceiling_fixture.h Relit_Glow_Roll_Off; Light_Probe_Bake_Glow_Roll_Off mirrors it). Without it the C&C_Islands Hand of
// Nod's two purchase terminals, ten saturated status-strip lights (pterm_segs.tga red, yellow, green; hnd_pct_master.tga
// green) a few metres from the walls, turned the grey-blue panels greenish cream at 1.36x today's frame mean
// (sd_isl_hon_interior; docs/RHI_DESIGN.md "Relit world: glowing-surface roll-off in the probe bake").
// Ceiling lamps stay out of it: they are single lights that carry their whole room, not panels stacked on a console, and the
// roll-off halved the one lamp of the Hourglass Nod power plant; their light still counts towards the panels' cap. Light_Probe_Bake_Lamp_Scale holds them where level lights are.
// OPENW3D_RELIT_PROBE_GLOW_CAP overrides it (lightprobebake.cpp, in the cache hash).
constexpr float LIGHT_PROBE_GLOW_CAP = 0.25f;
constexpr float LIGHT_PROBE_CEILING_GAIN = 8.0f;		// vk_ceiling_fixture.h RT_CEILING_FIXTURE_GAIN
constexpr float LIGHT_PROBE_CEILING_DROP = 0.5f;		// RT_CEILING_FIXTURE_DROP
constexpr float LIGHT_PROBE_CEILING_RANGE = 9.0f;		// RT_CEILING_FIXTURE_RANGE


struct RhiProbeBakeLight
{
	float Position[3];
	float Rgb[3];			// diffuse x intensity
	float FarStart;			// full light up to here (m)
	float FarEnd;			// none from here (m)
	float SpotDir[3];		// unit; only with Spot
	float SpotCos;			// cosine of the half angle
	bool Spot;
	bool DownLobe = false;	// a ceiling lamp: full straight down, half sideways and up (rt_dynlight.comp spot.w -4)
	uint32_t Ignore = LIGHT_PROBE_BAKE_NO_MATERIAL;	// a glowing surface's own material: its faces do not block its light
	bool Glow = false;		// a console's, screen's or sign's light (Light_Probe_Bake_Glow_Light): summed and rolled off per probe; not a ceiling lamp's
};

struct RhiProbeBakeNode
{
	float Min[3], Max[3];
	uint32_t First;			// leaf: first triangle; inner: left child (right = First + 1)
	uint32_t Count;			// leaf: triangle count; 0 = inner
};

struct RhiProbeBakeScene
{
	std::vector<RhiProbeBakeTriangle> Triangles;
	std::vector<float> Colors;		// 3 per material: what the prelit draw shows (mean texture x mean bake)
	std::vector<RhiProbeBakeLight> Lights;
	float Sky[3] = {};				// the level's ambient
	float GlowGain = LIGHT_PROBE_GLOW_GAIN;	// the gain the glow lights carry (their roll-off keeps at least light / gain)
	float GlowCap = LIGHT_PROBE_GLOW_CAP;	// Light_Probe_Bake_Glow_Roll_Off's cap (0 = none)
	bool Lift = true;				// probes just inside a floor are baked above it, on a ceiling below it (Light_Probe_Bake_Lift, _Drop)
	std::vector<RhiProbeBakeNode> Nodes;	// Light_Probe_Bake_Build
};

struct RhiProbeBakeHit
{
	float T = 0.0f;
	uint32_t Triangle = 0;
	bool Front = false;
};

// ---- tracing

inline void Light_Probe_Bake_Tri_Bounds(const RhiProbeBakeTriangle &t, float mn[3], float mx[3])
{
	for (int a = 0; a < 3; ++a) {
		mn[a] = std::min(t.V[0][a], std::min(t.V[1][a], t.V[2][a]));
		mx[a] = std::max(t.V[0][a], std::max(t.V[1][a], t.V[2][a]));
	}
}

// Builds the BVH over the triangles (reorders them). Median split on the widest centroid axis, leaves of at most 4.
inline void Light_Probe_Bake_Build(RhiProbeBakeScene &scene)
{
	scene.Nodes.clear();
	const uint32_t count = uint32_t(scene.Triangles.size());
	if (count == 0) return;
	std::vector<float> centroid(size_t(count) * 3);
	for (uint32_t i = 0; i < count; ++i) {
		for (int a = 0; a < 3; ++a) {
			const RhiProbeBakeTriangle &t = scene.Triangles[i];
			centroid[size_t(i) * 3 + a] = (t.V[0][a] + t.V[1][a] + t.V[2][a]) / 3.0f;
		}
	}
	std::vector<uint32_t> order(count);
	for (uint32_t i = 0; i < count; ++i) order[i] = i;
	struct Task { uint32_t Node, First, Count; };
	std::vector<Task> stack;
	scene.Nodes.reserve(size_t(count) * 2 / 3 + 1);
	scene.Nodes.push_back(RhiProbeBakeNode{});
	stack.push_back({ 0, 0, count });
	while (!stack.empty()) {
		const Task task = stack.back();
		stack.pop_back();
		RhiProbeBakeNode node;
		float cmin[3] = { 1e30f, 1e30f, 1e30f }, cmax[3] = { -1e30f, -1e30f, -1e30f };
		for (int a = 0; a < 3; ++a) { node.Min[a] = 1e30f; node.Max[a] = -1e30f; }
		for (uint32_t i = task.First; i < task.First + task.Count; ++i) {
			float mn[3], mx[3];
			Light_Probe_Bake_Tri_Bounds(scene.Triangles[order[i]], mn, mx);
			for (int a = 0; a < 3; ++a) {
				node.Min[a] = std::min(node.Min[a], mn[a]);
				node.Max[a] = std::max(node.Max[a], mx[a]);
				cmin[a] = std::min(cmin[a], centroid[size_t(order[i]) * 3 + a]);
				cmax[a] = std::max(cmax[a], centroid[size_t(order[i]) * 3 + a]);
			}
		}
		int axis = 0;
		for (int a = 1; a < 3; ++a) {
			if (cmax[a] - cmin[a] > cmax[axis] - cmin[axis]) axis = a;
		}
		if (task.Count <= 4 || !(cmax[axis] - cmin[axis] > 0.0f)) {
			node.First = task.First;
			node.Count = task.Count;
			scene.Nodes[task.Node] = node;
			continue;
		}
		const uint32_t half = task.Count / 2;
		std::nth_element(order.begin() + task.First, order.begin() + task.First + half, order.begin() + task.First + task.Count,
			[&](uint32_t l, uint32_t r) { return centroid[size_t(l) * 3 + axis] < centroid[size_t(r) * 3 + axis]; });
		node.First = uint32_t(scene.Nodes.size());
		node.Count = 0;
		scene.Nodes[task.Node] = node;
		scene.Nodes.push_back(RhiProbeBakeNode{});
		scene.Nodes.push_back(RhiProbeBakeNode{});
		stack.push_back({ node.First, task.First, half });
		stack.push_back({ node.First + 1, task.First + half, task.Count - half });
	}
	std::vector<RhiProbeBakeTriangle> sorted(count);
	for (uint32_t i = 0; i < count; ++i) sorted[i] = scene.Triangles[order[i]];
	scene.Triangles.swap(sorted);
}

inline bool Light_Probe_Bake_Box_Hit(const RhiProbeBakeNode &n, const float o[3], const float inv[3], float tmax)
{
	float t0 = 0.0f, t1 = tmax;
	for (int a = 0; a < 3; ++a) {
		float n0 = (n.Min[a] - o[a]) * inv[a];
		float f0 = (n.Max[a] - o[a]) * inv[a];
		if (n0 > f0) std::swap(n0, f0);
		t0 = std::max(t0, n0);
		t1 = std::min(t1, f0);
		if (t0 > t1) return false;
	}
	return true;
}

// Nearest hit along o + t dir, 0 < t < tmax (dir unit). any = true stops at the first hit (visibility rays). Triangles of
// material ignore are passed through.
inline bool Light_Probe_Bake_Trace(const RhiProbeBakeScene &scene, const float o[3], const float dir[3], float tmax, RhiProbeBakeHit &hit, bool any = false,
	uint32_t ignore = LIGHT_PROBE_BAKE_NO_MATERIAL)
{
	if (scene.Nodes.empty()) return false;
	float inv[3];
	for (int a = 0; a < 3; ++a) inv[a] = 1.0f / (std::fabs(dir[a]) > 1e-12f ? dir[a] : (dir[a] < 0.0f ? -1e-12f : 1e-12f));
	uint32_t stack[64];
	int top = 0;
	stack[top++] = 0;
	bool found = false;
	float best = tmax;
	while (top > 0) {
		const RhiProbeBakeNode &node = scene.Nodes[stack[--top]];
		if (!Light_Probe_Bake_Box_Hit(node, o, inv, best)) continue;
		if (node.Count == 0) {
			if (top + 2 > 64) continue;		// deeper than any median split of 2^32 triangles
			stack[top++] = node.First;
			stack[top++] = node.First + 1;
			continue;
		}
		for (uint32_t i = node.First; i < node.First + node.Count; ++i) {
			const RhiProbeBakeTriangle &t = scene.Triangles[i];
			if (t.Material == ignore) continue;
			float e1[3], e2[3], s[3];
			for (int a = 0; a < 3; ++a) {
				e1[a] = t.V[1][a] - t.V[0][a];
				e2[a] = t.V[2][a] - t.V[0][a];
				s[a] = o[a] - t.V[0][a];
			}
			const float p[3] = { dir[1] * e2[2] - dir[2] * e2[1], dir[2] * e2[0] - dir[0] * e2[2], dir[0] * e2[1] - dir[1] * e2[0] };
			const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
			if (std::fabs(det) < 1e-12f) continue;
			const float id = 1.0f / det;
			const float u = (s[0] * p[0] + s[1] * p[1] + s[2] * p[2]) * id;
			if (u < 0.0f || u > 1.0f) continue;
			const float q[3] = { s[1] * e1[2] - s[2] * e1[1], s[2] * e1[0] - s[0] * e1[2], s[0] * e1[1] - s[1] * e1[0] };
			const float v = (dir[0] * q[0] + dir[1] * q[1] + dir[2] * q[2]) * id;
			if (v < 0.0f || u + v > 1.0f) continue;
			const float tt = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) * id;
			if (tt <= 1e-4f || tt >= best) continue;
			best = tt;
			found = true;
			hit.T = tt;
			hit.Triangle = i;
			// normal n = e1 x e2 (W3D's plane equation); det = e1 . (dir x e2) = -dir . n, so the ray meets the front
			// (runs against n) when det > 0.
			hit.Front = t.TwoSided != 0 || det > 0.0f;
			if (any) return true;
		}
	}
	return found;
}

// ---- rays and lights

// Direction r of n (8 bands equal in area, 8 azimuths each, each band turned by the golden angle).
inline void Light_Probe_Bake_Ray(int r, float dir[3])
{
	const int bands = 8, per = LIGHT_PROBE_BAKE_RAYS / 8;
	const int band = r / per, step = r % per;
	const float z = 1.0f - 2.0f * (float(band) + 0.5f) / float(bands);
	const float phi = 6.28318530718f * (float(step) + 0.5f) / float(per) + 2.39996322973f * float(band);
	const float s = std::sqrt(std::max(0.0f, 1.0f - z * z));
	dir[0] = s * std::cos(phi);
	dir[1] = s * std::sin(phi);
	dir[2] = z;
}

// The W3D far fall-off: 1 up to start, linear to 0 at end (end <= start: a hard edge at start).
inline float Light_Probe_Bake_Falloff(float distance, float start, float end)
{
	if (distance <= start) return 1.0f;
	if (end <= start || distance >= end) return 0.0f;
	return (end - distance) / (end - start);
}

// The roll-off of a probe's summed glowing-surface light, the mirror of vk_ceiling_fixture.h Relit_Glow_Roll_Off: 'glow' is
// the summed light's luminance with the gain applied; up to half of 'cap' it is kept, above that it eases towards 'cap', and
// it never falls below glow / gain. cap <= 0: no roll-off. A NaN or non-positive light gives 0.
inline float Light_Probe_Bake_Glow_Roll_Off(float glow, float gain, float cap)
{
	if (!(glow > 0.0f)) return 0.0f;
	if (!(cap > 0.0f)) return glow;
	const float knee = 0.5f * cap, span = cap - knee;
	const float eased = glow <= knee ? glow : knee + span * (1.0f - std::exp(-(glow - knee) / span));
	return std::max(eased, glow / std::max(gain, 1.0f));
}

// What a probe keeps of its ceiling lamps' light (gain applied) when W3D level lights of summed luminance 'level' reach it: all
// without level light (the Hourglass power plants have none, their lamps carry the room), easing to 1 / gain with it. A room
// with level lights has them where its fixtures hang (the C&C_Islands Hand of Nod: six of each), so the gain would light it
// twice. cap <= 0 (no roll-off) or gain <= 1: all.
inline float Light_Probe_Bake_Lamp_Scale(float level, float gain, float cap)
{
	if (!(cap > 0.0f) || !(gain > 1.0f) || !(level > 0.0f)) return 1.0f;
	return (1.0f + (gain - 1.0f) * std::exp(-level / cap)) / gain;
}

// A probe under the level (below a building's foundation, whose underside fronts down) sees no sky above and nothing but void
// below, and the void counted as sky: on C&C_Mesa such probes lit the rooms' floors and walls above them with half a sky.
// Invalid when at least this share of its downward rays leaves the level and hardly any upward ray does.
constexpr float LIGHT_PROBE_UNDER_VOID_SHARE = 0.5f;
constexpr float LIGHT_PROBE_UNDER_SKY_SHARE = 0.07f;

// Bakes one probe at pos; returns its validity (0 inside geometry or under the level, else 1). open: the share of all its rays that
// go up and reach the sky (RhiLightProbe::Open). The glowing surfaces' lights are summed apart
// and that sum rolled off (Light_Probe_Bake_Glow_Roll_Off on the luminance they bring at normal incidence, all channels
// alike, so the hue stays), as the RT path rolls off a pixel's glowing-surface light.
inline float Light_Probe_Bake_Probe(const RhiProbeBakeScene &scene, const float pos[3], RhiProbeSh &sh, float *open = nullptr)
{
	constexpr float PI = 3.14159265358979f;
	sh = RhiProbeSh();
	const float solid = 4.0f * PI / float(LIGHT_PROBE_BAKE_RAYS);
	const float sky[3] = { scene.Sky[0] / PI, scene.Sky[1] / PI, scene.Sky[2] / PI };
	int back = 0, up_sky = 0, down_void = 0;
	for (int r = 0; r < LIGHT_PROBE_BAKE_RAYS; ++r) {
		float dir[3];
		Light_Probe_Bake_Ray(r, dir);
		RhiProbeBakeHit hit;
		if (!Light_Probe_Bake_Trace(scene, pos, dir, LIGHT_PROBE_BAKE_RAY_LENGTH, hit)) {
			Sh_Add_Radiance(sh, dir, sky, solid);
			++(dir[2] > 0.0f ? up_sky : down_void);
		} else if (!hit.Front) {
			++back;
		} else {
			const uint32_t m = scene.Triangles[hit.Triangle].Material;
			if (size_t(m) * 3 + 2 < scene.Colors.size()) {
				const float rgb[3] = { scene.Colors[m * 3] / PI, scene.Colors[m * 3 + 1] / PI, scene.Colors[m * 3 + 2] / PI };
				Sh_Add_Radiance(sh, dir, rgb, solid);
			}
		}
	}
	if (open) *open = float(up_sky) / float(LIGHT_PROBE_BAKE_RAYS);
	const float half_rays = 0.5f * float(LIGHT_PROBE_BAKE_RAYS);
	const bool under_level = float(down_void) >= LIGHT_PROBE_UNDER_VOID_SHARE * half_rays && float(up_sky) <= LIGHT_PROBE_UNDER_SKY_SHARE * half_rays;
	if (under_level || float(back) > LIGHT_PROBE_INVALID_BACKFACE_SHARE * float(LIGHT_PROBE_BAKE_RAYS)) {
		sh = RhiProbeSh();
		return 0.0f;
	}
	RhiProbeSh glow_sh, lamp_sh;
	float glow_luma = 0.0f, lamp_luma = 0.0f, level_luma = 0.0f;
	for (const RhiProbeBakeLight &light : scene.Lights) {
		float d[3] = { light.Position[0] - pos[0], light.Position[1] - pos[1], light.Position[2] - pos[2] };
		const float dist = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		if (dist < 1e-3f) continue;
		const float fall = Light_Probe_Bake_Falloff(dist, light.FarStart, light.FarEnd);
		if (fall <= 0.0f) continue;
		for (float &c : d) c /= dist;
		if (light.Spot && -(d[0] * light.SpotDir[0] + d[1] * light.SpotDir[1] + d[2] * light.SpotDir[2]) < light.SpotCos) continue;
		RhiProbeBakeHit block;
		if (Light_Probe_Bake_Trace(scene, pos, d, dist - 1e-2f, block, true, light.Ignore)) continue;
		// d runs from the probe to the light: a probe below a ceiling lamp has d.z > 0.
		const float lobe = light.DownLobe ? 0.5f + 0.5f * std::min(std::max(d[2], 0.0f), 1.0f) : 1.0f;
		const float rgb[3] = { light.Rgb[0] * fall * lobe, light.Rgb[1] * fall * lobe, light.Rgb[2] * fall * lobe };
		const float luma = 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
		if (light.Glow) {
			Sh_Add_Radiance(glow_sh, d, rgb, 1.0f);
			glow_luma += luma;
		} else if (light.DownLobe) {
			Sh_Add_Radiance(lamp_sh, d, rgb, 1.0f);
			lamp_luma += luma;
		} else {
			Sh_Add_Radiance(sh, d, rgb, 1.0f);
			level_luma += luma;
		}
	}
	if (glow_luma > 0.0f) {
		// The lamps' light counts towards the panels' cap, but is not rolled off itself.
		const float sum = glow_luma + lamp_luma;
		const float scale = Light_Probe_Bake_Glow_Roll_Off(sum, scene.GlowGain, scene.GlowCap) / sum;
		for (int i = 0; i < 12; ++i) sh.C[i] += glow_sh.C[i] * scale;
	}
	const float lamp_scale = Light_Probe_Bake_Lamp_Scale(level_luma, scene.GlowGain, scene.GlowCap);
	for (int i = 0; i < 12; ++i) sh.C[i] += lamp_sh.C[i] * lamp_scale;
	return 1.0f;
}

// ---- lifting probes out of floors

// A probe of a layer that lies just inside a floor is invalid, and the floor above then reads only the next layer up: in a
// 3.5 m room with layers 2 m apart that one stands 1.5 m over the floor and 1.4 m under the ceiling lamp, so it sees the
// lamp at a slant and the floor stays at 0.4..0.6 of Relit world off away from the lamp (the Hourglass power plants'
// far floors and Nod door view), while the RT relight lights each floor pixel straight. Such a probe is baked this far above
// the floor instead, and the lookup weighs it by that place (RhiLightProbe::Lift).
constexpr float LIGHT_PROBE_LIFT_CLEARANCE = 0.25f;	// metres above the floor's top
// A floor this close to the grid point, above or below, counts as lying on it. Buildings stand at whole metres, so floors
// often lie exactly on a layer (C&C_Field and C&C_Mesa: z 0). A probe there misses its own floor and sees the foundation from
// inside; the ray that looks for the floor has to start below it.
constexpr float LIGHT_PROBE_FLOOR_ON_LAYER = 0.05f;

// How far above pos (a grid point whose probe came out invalid) to bake it: straight up from LIGHT_PROBE_FLOOR_ON_LAYER below
// it, the first surface whose back is hit (a floor's top seen from below) within half the vertical spacing, plus
// LIGHT_PROBE_LIFT_CLEARANCE, if that stays within half the vertical spacing (the probe stays nearer its own layer than the
// next). 0: no lift (no such floor; inside a wall or a thick slab, the probe stays invalid).
inline float Light_Probe_Bake_Lift(const RhiProbeBakeScene &scene, const float pos[3], float spacing_z)
{
	const float reach = 0.5f * spacing_z;
	if (!(reach > LIGHT_PROBE_LIFT_CLEARANCE)) return 0.0f;
	const float up[3] = { 0.0f, 0.0f, 1.0f }, from[3] = { pos[0], pos[1], pos[2] - LIGHT_PROBE_FLOOR_ON_LAYER };
	RhiProbeBakeHit hit;
	if (!Light_Probe_Bake_Trace(scene, from, up, reach - LIGHT_PROBE_LIFT_CLEARANCE + LIGHT_PROBE_FLOOR_ON_LAYER, hit) || hit.Front) return 0.0f;
	return hit.T - LIGHT_PROBE_FLOOR_ON_LAYER + LIGHT_PROBE_LIFT_CLEARANCE;
}

// Whether a floor lies on the grid point (LIGHT_PROBE_FLOOR_ON_LAYER): such a probe is lifted even if it comes out valid,
// since what it sees below is the inside of the floor.
inline bool Light_Probe_Bake_On_Floor(const RhiProbeBakeScene &scene, const float pos[3])
{
	const float up[3] = { 0.0f, 0.0f, 1.0f }, from[3] = { pos[0], pos[1], pos[2] - LIGHT_PROBE_FLOOR_ON_LAYER };
	RhiProbeBakeHit hit;
	return Light_Probe_Bake_Trace(scene, from, up, 2.0f * LIGHT_PROBE_FLOOR_ON_LAYER, hit) && !hit.Front;
}

// The same for a ceiling that lies on a layer (the C&C_Field weapons factory: z 4): how far to move the probe (a negative
// lift), LIGHT_PROBE_LIFT_CLEARANCE below the ceiling. 0: no ceiling there.
inline float Light_Probe_Bake_Drop(const RhiProbeBakeScene &scene, const float pos[3])
{
	const float down[3] = { 0.0f, 0.0f, -1.0f }, from[3] = { pos[0], pos[1], pos[2] + LIGHT_PROBE_FLOOR_ON_LAYER };
	RhiProbeBakeHit hit;
	if (!Light_Probe_Bake_Trace(scene, from, down, 2.0f * LIGHT_PROBE_FLOOR_ON_LAYER, hit) || hit.Front) return 0.0f;
	return LIGHT_PROBE_FLOOR_ON_LAYER - hit.T - LIGHT_PROBE_LIFT_CLEARANCE;
}

// ---- level lights

// The level's point and spot lights as the RT relight takes them (Device::SetSceneLights, fed by
// LightEnvironmentClass::Describe_Light from combat.cpp): the diffuse colour without the light's intensity, the far
// attenuation range as the linear fall-off, none without a range (end <= start) or beyond 500 m, none dimmer than 0.02 in
// every channel. The bake took diffuse x intensity, gave lights without far attenuation 100 m and kept switched-off ones,
// and the C&C_Field rooms came out 2..2.5x brighter on the probe path than with the RT relight (td-a4e495).
constexpr float LIGHT_PROBE_LEVEL_LIGHT_MAX_RANGE = 500.0f;	// Describe_Light
constexpr float LIGHT_PROBE_LEVEL_LIGHT_MIN_DIFFUSE = 0.02f;	// SetSceneLights
inline bool Light_Probe_Bake_Level_Light(const float position[3], const float diffuse[3], float atten_start, float atten_end, bool spot,
	const float spot_dir[3], float spot_cos, RhiProbeBakeLight &out)
{
	out = RhiProbeBakeLight{};
	if (!(atten_end > atten_start) || !(atten_end <= LIGHT_PROBE_LEVEL_LIGHT_MAX_RANGE)) return false;
	if (!(std::max(diffuse[0], std::max(diffuse[1], diffuse[2])) >= LIGHT_PROBE_LEVEL_LIGHT_MIN_DIFFUSE)) return false;
	for (int a = 0; a < 3; ++a) {
		out.Position[a] = position[a];
		out.Rgb[a] = std::max(diffuse[a], 0.0f);
	}
	out.FarStart = atten_start;
	out.FarEnd = atten_end;
	if (spot) {
		for (int a = 0; a < 3; ++a) out.SpotDir[a] = spot_dir[a];
		out.SpotCos = spot_cos;
		out.Spot = true;
	}
	return true;
}

// ---- glowing surfaces

// One glowing surface: the polygons of one mesh drawn with a glowing texture.
struct RhiProbeBakeGlow
{
	float Center[3];		// world centre of their bounds
	float Half[3];			// half extents along the mesh's own axes, in metres
	float Normal[3];		// world unit direction of the thinnest of those axes
	float Glow[3];			// the texture's glow colour (brightest quarter) x the draw's tint
	bool FacesDown;			// the lit face looks down (mean face normal z < 0)
	uint32_t Material;		// the mesh's material: its own faces do not block the light
};

// The light a glowing surface gives, as Rt_Add_Emissive and the ceiling-fixture rule make it: intensity by size, range
// 2.5..8 m, linear fall-off. A flat horizontal panel whose face looks down is a ceiling lamp (the RT path asks that it is
// above the eye; the bake has no eye, so the face direction tells it from a floor marker): moved under the panel, brighter,
// reaching the floor, shining down. False when it is too dark to light anything, degenerate or a whole level chunk.
inline bool Light_Probe_Bake_Glow_Light(const RhiProbeBakeGlow &glow, RhiProbeBakeLight &out, float gain = LIGHT_PROBE_GLOW_GAIN)
{
	out = RhiProbeBakeLight{};
	if (0.299f * glow.Glow[0] + 0.587f * glow.Glow[1] + 0.114f * glow.Glow[2] < 0.2f) return false;
	const float size = 2.0f * std::sqrt(glow.Half[0] * glow.Half[0] + glow.Half[1] * glow.Half[1] + glow.Half[2] * glow.Half[2]);
	if (!(size > 0.05f) || size > 30.0f) return false;
	const float radius = std::min(std::max(2.5f + 1.5f * size, 2.5f), 8.0f);
	const float intensity = LIGHT_PROBE_GLOW_STRENGTH * std::min(std::max(size, 0.4f), 1.5f) * 0.2f * gain;
	for (int a = 0; a < 3; ++a) {
		out.Position[a] = glow.Center[a];
		out.Rgb[a] = glow.Glow[a] * intensity;
	}
	out.FarStart = 0.0f;
	out.FarEnd = radius;
	out.Ignore = glow.Material;
	out.Glow = true;
	const int thin = glow.Half[0] <= glow.Half[1] && glow.Half[0] <= glow.Half[2] ? 0 : (glow.Half[1] <= glow.Half[2] ? 1 : 2);
	const bool flat = glow.Half[thin] <= 0.25f * std::min(glow.Half[(thin + 1) % 3], glow.Half[(thin + 2) % 3]);
	if (flat && std::fabs(glow.Normal[2]) > 0.82f && glow.FacesDown) {
		out.Position[2] -= LIGHT_PROBE_CEILING_DROP;
		out.FarEnd = std::max(radius, LIGHT_PROBE_CEILING_RANGE);
		for (float &c : out.Rgb) c *= LIGHT_PROBE_CEILING_GAIN;
		out.DownLobe = true;
		out.Glow = false;	// the room's lamp, not a stacked panel: not rolled off
	}
	return true;
}

// Gives a glowing surface's light the colour of the level light beside it (rhi_glow.h Rhi_Glow_Take_Colour), the nearest of the
// scene's first 'level_lights' lights (the level's own; the glowing surfaces' follow them). False without one, or for a ceiling lamp.
inline bool Light_Probe_Bake_Take_Own_Colour(const RhiProbeBakeScene &scene, size_t level_lights, RhiProbeBakeLight &light)
{
	if (light.DownLobe) return false;
	const RhiProbeBakeLight *own = nullptr;
	float nearest = RHI_GLOW_OWN_LIGHT_DISTANCE * RHI_GLOW_OWN_LIGHT_DISTANCE;
	for (size_t i = 0; i < level_lights && i < scene.Lights.size(); ++i) {
		if (Rhi_Is_Glows_Own_Light(light.Position, scene.Lights[i].Position, nearest)) own = &scene.Lights[i];
	}
	if (own == nullptr) return false;
	Rhi_Glow_Take_Colour(light.Rgb, own->Rgb);
	return true;
}

// ---- placement

// Lays a grid of the given spacings (x and y, z) over the triangles and adds a brick wherever its probes' cells lie within
// LIGHT_PROBE_NEAR_GEOMETRY of a triangle's bounds. False when there is no geometry or the bricks do not fit max_bricks, the
// grid LIGHT_PROBE_MAX_DIM or the placement mask LIGHT_PROBE_BAKE_MAX_CELLS (probes is then empty).
inline bool Light_Probe_Bake_Place_At(const RhiProbeBakeScene &scene, RhiLightProbes &probes, float spacing, float spacing_z,
	size_t max_bricks = size_t(LIGHT_PROBE_MAX_BRICKS))
{
	probes = RhiLightProbes();
	if (scene.Triangles.empty() || !(spacing > 0.0f) || !(spacing_z > 0.0f)) return false;
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	for (const RhiProbeBakeTriangle &t : scene.Triangles) {
		float mn[3], mx[3];
		Light_Probe_Bake_Tri_Bounds(t, mn, mx);
		for (int a = 0; a < 3; ++a) {
			lo[a] = std::min(lo[a], mn[a]);
			hi[a] = std::max(hi[a], mx[a]);
		}
	}
	for (int a = 0; a < 3; ++a) {
		if (!(std::fabs(lo[a]) < 1e7f) || !(std::fabs(hi[a]) < 1e7f)) return false;
	}
	const float reach = LIGHT_PROBE_NEAR_GEOMETRY;
	const float step[3] = { spacing, spacing, spacing_z };
	float brick[3], origin[3];
	int dims[3];
	for (int a = 0; a < 3; ++a) {
		brick[a] = step[a] * LIGHT_PROBE_BRICK;
		origin[a] = std::floor((lo[a] - reach) / step[a]) * step[a];
		const float count = std::floor((hi[a] + reach - origin[a]) / brick[a]) + 1.0f;
		if (!(count <= float(LIGHT_PROBE_MAX_DIM))) return false;
		dims[a] = int(count);
	}
	if (size_t(dims[0]) * dims[1] * dims[2] > LIGHT_PROBE_BAKE_MAX_CELLS) return false;
	std::vector<uint8_t> mark(size_t(dims[0]) * dims[1] * dims[2], 0);
	size_t marked = 0;
	for (const RhiProbeBakeTriangle &t : scene.Triangles) {
		float mn[3], mx[3];
		Light_Probe_Bake_Tri_Bounds(t, mn, mx);
		int b0[3], b1[3];
		for (int a = 0; a < 3; ++a) {
			// A brick's probes cover [start, start + brick) of the trilinear lookup.
			b0[a] = std::max(0, int(std::floor((mn[a] - reach - origin[a]) / brick[a])));
			b1[a] = std::min(dims[a] - 1, int(std::floor((mx[a] + reach - origin[a]) / brick[a])));
		}
		for (int z = b0[2]; z <= b1[2]; ++z) {
			for (int y = b0[1]; y <= b1[1]; ++y) {
				for (int x = b0[0]; x <= b1[0]; ++x) {
					uint8_t &m = mark[(size_t(z) * dims[1] + y) * dims[0] + x];
					if (!m) { m = 1; ++marked; }
				}
			}
		}
		if (marked > max_bricks || marked > size_t(LIGHT_PROBE_MAX_BRICKS)) return false;
	}
	Light_Probes_Init(probes, origin, spacing, dims[0], dims[1], dims[2], spacing_z);
	for (int z = 0; z < dims[2]; ++z) {
		for (int y = 0; y < dims[1]; ++y) {
			for (int x = 0; x < dims[0]; ++x) {
				if (mark[(size_t(z) * dims[1] + y) * dims[0] + x]) Light_Probes_Add_Brick(probes, x, y, z);
			}
		}
	}
	return true;
}

// Places the level's grid: LIGHT_PROBE_SPACING every way if the bricks fit max_bricks (LIGHT_PROBE_MAX), else the horizontal
// spacing doubles and, at each, the vertical one goes from LIGHT_PROBE_SPACING up to it (4 x 2 m, 4 x 4 m, 8 x 2 m, ...), so
// a large level gets coarser across before it gets coarser between layers: interiors are 3.5..4 m tall (the Hourglass power
// plants at 4 m every way had their layers inside the floor and under the ceiling, the floors stayed dark). False when there
// is no geometry.
inline bool Light_Probe_Bake_Place(const RhiProbeBakeScene &scene, RhiLightProbes &probes, size_t max_bricks = size_t(LIGHT_PROBE_MAX_BRICKS))
{
	probes = RhiLightProbes();
	if (scene.Triangles.empty()) return false;
	for (float spacing = LIGHT_PROBE_SPACING; spacing <= 1024.0f; spacing *= 2.0f) {
		for (float spacing_z = LIGHT_PROBE_SPACING; spacing_z <= spacing; spacing_z *= 2.0f) {
			if (Light_Probe_Bake_Place_At(scene, probes, spacing, spacing_z, max_bricks)) return true;
		}
	}
	return false;
}

// Bakes the probes [first, end) of a placed grid (probe index = brick x 64 + local). A worker each takes a range; cancel stops
// early (the result is then incomplete and must not be written). Returns false when cancelled.
inline bool Light_Probe_Bake_Range(const RhiProbeBakeScene &scene, RhiLightProbes &probes, size_t first, size_t end, const std::atomic<bool> *cancel = nullptr)
{
	// Brick slot of each brick index (the reverse of Bricks), found once per call.
	std::vector<int> slot_of(probes.Probes.size() / LIGHT_PROBE_BRICK_PROBES, -1);
	for (size_t s = 0; s < probes.Bricks.size(); ++s) {
		if (probes.Bricks[s] >= 0) slot_of[size_t(probes.Bricks[s])] = int(s);
	}
	end = std::min(end, probes.Probes.size());
	for (size_t p = first; p < end; ++p) {
		if (cancel && (p & 63) == 0 && cancel->load(std::memory_order_relaxed)) return false;
		const size_t brick = p / LIGHT_PROBE_BRICK_PROBES;
		const int local = int(p % LIGHT_PROBE_BRICK_PROBES);
		const int s = slot_of[brick];
		if (s < 0) continue;
		const int bx = s % probes.Dims[0], by = (s / probes.Dims[0]) % probes.Dims[1], bz = s / (probes.Dims[0] * probes.Dims[1]);
		const int i = bx * LIGHT_PROBE_BRICK + local % LIGHT_PROBE_BRICK;
		const int j = by * LIGHT_PROBE_BRICK + (local / LIGHT_PROBE_BRICK) % LIGHT_PROBE_BRICK;
		const int k = bz * LIGHT_PROBE_BRICK + local / (LIGHT_PROBE_BRICK * LIGHT_PROBE_BRICK);
		float pos[3];
		Light_Probe_Position(probes, i, j, k, pos);
		RhiProbeSh sh;
		float open = 0.0f;
		float validity = Light_Probe_Bake_Probe(scene, pos, sh, &open);
		float lift = 0.0f;
		const auto move = [&](float by) {
			if (by == 0.0f) return;
			const float moved[3] = { pos[0], pos[1], pos[2] + by };
			RhiProbeSh moved_sh;
			float moved_open = 0.0f;
			if (Light_Probe_Bake_Probe(scene, moved, moved_sh, &moved_open) <= 0.0f) return;
			validity = 1.0f;
			lift = by;
			sh = moved_sh;
			open = moved_open;
		};
		if (scene.Lift && (validity <= 0.0f || Light_Probe_Bake_On_Floor(scene, pos))) move(Light_Probe_Bake_Lift(scene, pos, probes.SpacingZ));
		if (scene.Lift && validity <= 0.0f) move(Light_Probe_Bake_Drop(scene, pos));
		probes.Probes[p] = Light_Probe_Pack(sh, validity, lift, open);
	}
	return true;
}
