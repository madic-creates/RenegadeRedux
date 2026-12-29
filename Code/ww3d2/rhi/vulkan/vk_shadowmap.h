#pragma once

// Cascaded sun shadow maps for GPUs without ray tracing (docs/RHI_DESIGN.md "Sun shadow maps without ray tracing"). The
// portable math of vk_shadowmap.cpp and the CPU reference of what ffp.frag does with the map. No Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstdint>

#include "vk_rt_defaults.h"

namespace vkrhi {

// Three cascades over the first 150 m of the view: the first sharp around the player (under 25 m), the last reaching
// buildings and rocks across the field. Beyond 150 m the baked lighting alone shades.
constexpr int SHADOW_CASCADES = 3;
constexpr float SHADOW_DISTANCE = 150.0f;
constexpr float SHADOW_NEAR = 0.5f;
// Practical split scheme: 0.7 of the logarithmic split plus 0.3 of the uniform one (17 m / 46 m / 150 m).
constexpr float SHADOW_SPLIT_LAMBDA = 0.7f;
// How far toward the sun beyond a cascade's sphere a caster may stand and still be drawn (a tall building or cliff
// outside the view casting into it).
constexpr float SHADOW_CASTER_REACH = 200.0f;
// The last fraction of the shadow distance fades into the baked lighting, so no hard edge at 150 m.
constexpr float SHADOW_FADE = 0.1f;

// Practical split scheme (Zhang et al.): the far end of each cascade, out_splits[count - 1] == far_m.
inline void Cascade_Splits(float near_m, float far_m, int count, float lambda, float out_splits[])
{
	for (int i = 1; i <= count; ++i) {
		const float f = float(i) / float(count);
		const float log_split = near_m * std::pow(far_m / near_m, f);
		const float uniform = near_m + (far_m - near_m) * f;
		out_splits[i - 1] = lambda * log_split + (1.0f - lambda) * uniform;
	}
	out_splits[count - 1] = far_m;
}

// Square map per cascade: 2048 up to a render height of 1080 rows, 4096 above (render size, not window size: DLSS 67 % of
// 1440 rows renders 965 and gets 2048).
inline int Shadow_Map_Size(int render_height)
{
	return render_height <= 1080 ? 2048 : 4096;
}

// RT sun shadows win when they run; otherwise the option decides.
constexpr bool Shadow_Maps_Active(bool option_on, bool rt_shadows_running)
{
	return option_on && !rt_shadows_running;
}

// Bounding sphere of the view frustum between the depths d0 and d1 (tan_x, tan_y: half-angle tangents of the view). The
// centre lies on the view axis at *depth, where the near and far corners are equally far; the result only depends on
// the slice and the field of view, so the sphere does not breathe while the camera turns (stable shadow edges).
inline void Cascade_Sphere(float d0, float d1, float tan_x, float tan_y, float *depth, float *radius)
{
	const float k = tan_x * tan_x + tan_y * tan_y;
	const float z = std::min(0.5f * (d0 + d1) * (1.0f + k), d1);
	*depth = z;
	*radius = std::sqrt((d1 - z) * (d1 - z) + d1 * d1 * k);
}

// Light view-projection of one cascade in D3D layout (row vector times matrix, row-major out[16]): an orthographic box
// around the sphere (centre, radius) seen from the sun, extended by `reach` toward it for casters outside the view.
// x, y in -1..1 over the sphere; depth 0 at the sun side .. 1 at the far side. The centre is snapped to whole texels of a
// map_size map, so the shadow edges do not shimmer as the camera moves.
inline void Shadow_Cascade_Matrix(const float centre[3], float radius, const float toward_sun[3], int map_size, float reach, float out[16])
{
	float f[3] = { -toward_sun[0], -toward_sun[1], -toward_sun[2] };		// the direction the light travels
	const float fl = std::sqrt(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
	for (float &v : f) {
		v = fl > 1e-6f ? v / fl : 0.0f;
	}
	if (fl <= 1e-6f) {
		f[2] = -1.0f;
	}
	const bool zenith = std::fabs(f[2]) > 0.99f;		// world z is up; with the sun overhead y serves
	const float up[3] = { 0.0f, zenith ? 1.0f : 0.0f, zenith ? 0.0f : 1.0f };
	float r[3] = { up[1] * f[2] - up[2] * f[1], up[2] * f[0] - up[0] * f[2], up[0] * f[1] - up[1] * f[0] };
	const float rl = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
	for (float &v : r) {
		v /= rl;
	}
	const float u[3] = { f[1] * r[2] - f[2] * r[1], f[2] * r[0] - f[0] * r[2], f[0] * r[1] - f[1] * r[0] };

	const float texel = 2.0f * radius / float(std::max(map_size, 1));
	const float cx = std::floor((centre[0] * r[0] + centre[1] * r[1] + centre[2] * r[2]) / texel) * texel;
	const float cy = std::floor((centre[0] * u[0] + centre[1] * u[1] + centre[2] * u[2]) / texel) * texel;
	const float cz = centre[0] * f[0] + centre[1] * f[1] + centre[2] * f[2];
	const float depth_range = 2.0f * radius + reach;

	for (int i = 0; i < 3; ++i) {
		out[i * 4 + 0] = r[i] / radius;
		out[i * 4 + 1] = u[i] / radius;
		out[i * 4 + 2] = f[i] / depth_range;
		out[i * 4 + 3] = 0.0f;
	}
	out[12] = -cx / radius;
	out[13] = -cy / radius;
	out[14] = (radius + reach - cz) / depth_range;
	out[15] = 1.0f;
}

// Whether a caster's bounding sphere (world space) reaches the box of one layer's light matrix (Shadow_Cascade_Matrix
// layout): x, y within -1..1 and depth within 0..1, each widened by the radius in that axis' units.
inline bool Shadow_Sphere_Reaches(const float light[16], const float centre[3], float radius)
{
	const float *p = centre;
	const float x = p[0] * light[0] + p[1] * light[4] + p[2] * light[8] + light[12];
	const float y = p[0] * light[1] + p[1] * light[5] + p[2] * light[9] + light[13];
	const float z = p[0] * light[2] + p[1] * light[6] + p[2] * light[10] + light[14];
	const float xy_scale = std::sqrt(light[0] * light[0] + light[4] * light[4] + light[8] * light[8]);
	const float depth_scale = std::sqrt(light[2] * light[2] + light[6] * light[6] + light[10] * light[10]);
	const float rxy = radius * xy_scale, rz = radius * depth_scale;
	return std::fabs(x) <= 1.0f + rxy && std::fabs(y) <= 1.0f + rxy && z >= -rz && z <= 1.0f + rz;
}

// Lit surfaces (characters, vehicles, doors) lose the sun's share of their light, as the RT sun shadows do:
// S N.L / (S N.L + 1), S = the sun's diffuse over the rest of the draw's light (Rt_Record_Draw's SunRatio).
inline float Shadow_Sun_Share(float sun_ratio, float n_dot_l)
{
	const float s = std::max(sun_ratio, 0.0f) * std::max(n_dot_l, 0.0f);
	return s / (s + 1.0f);
}

// lit_fraction: 0 = the map says fully shadowed, 1 = in the sun. Result multiplies the pixel's colour, never below the RT
// readability floor (RT_SHADOW_FLOOR, 0.3; ffp.frag gets it in the shadow state).
inline float Shadow_Lit_Factor(float sun_share, float lit_fraction)
{
	return std::max(1.0f - sun_share * (1.0f - lit_fraction), 0.3f);
}

// Prelit receivers (the level). The engine's bake has no sun shadows of buildings and rocks (Islands: the grass next to the
// Nod refinery is evenly lit), so outdoors every caster shades them. Under a roof the bake is the light of the room, and the
// roof would put the whole room in the sun's shadow (what OPENW3D_RT_SHADOWS=2 did indoors): there only dynamic casters
// count, where no static caster blocks the sun. "Under a roof" comes from a top-down depth layer of the static casters:
// something more than SHADOW_ROOF_MARGIN above the surface. outdoor: 1 outdoors .. 0 under a roof (filtered at the edges).
// Result: how much of the sun is blocked, 0..1.
constexpr float SHADOW_ROOF_MARGIN = 1.0f;
inline float Shadow_Prelit_Blocked(float lit_static, float lit_dynamic, float outdoor)
{
	const float indoor = (1.0f - lit_dynamic) * lit_static;
	const float outside = 1.0f - std::min(lit_static, lit_dynamic);
	return indoor + (outside - indoor) * outdoor;
}

// What a prelit pixel's colour is multiplied by: the blocked share of the sun at the given strength, never below the
// readability floor (shadow_map.glsl Shadow_Prelit_Factor).
inline float Shadow_Prelit_Factor(float blocked, float strength, float floor)
{
	return std::max(1.0f - strength * blocked, floor);
}

// The strength of the shadow on prelit receivers. By day the sun shadow removes the sun's direct share of the bake; the sky
// light and bounce stay (clear-day shade sits at a third to a half of the sunlit brightness). The bake does not say how much
// of it came from the sun, and the full RT strength (0.7, floor 0.3) on the legacy gamma colours plus the filmic toe put grass
// in a building's shadow at 0.15 of the sunlit grass on screen (Islands Nod refinery), where the RT path, which fills the
// shade with GI, AO and the relight, shows 0.5. By day the shadow maps take SHADOW_DAY_PRELIT_SHARE of the RT strength (0.4:
// a fully blocked bake keeps 0.72, on screen 0.44 of the sunlit grass). day_share: OPENW3D_SHADOW_DAY_SHARE overrides it
// (0..1, 1 = the old full strength by day). At night (the level's light is the moon's, RhiWeather::night) the bake is mostly the level's lamps and ambient light,
// which no moon shadow touches: at full strength a moon shadow put the foot of every street lamp on Field at 0.3 of its bake
// (lamp foot 17 against moonlit ground 34). The moon then takes SHADOW_NIGHT_PRELIT_SHARE of the strength: a fully blocked
// pixel keeps about 0.72 of its bake, so moon shadows stay visible and lamp pools stay lit. Lit (dynamically lit) receivers
// are unchanged: their moon light is computed, not baked. share: OPENW3D_SHADOW_NIGHT_SHARE overrides it (0..1, 1 = the
// old full strength at night).
constexpr float SHADOW_NIGHT_PRELIT_SHARE = 0.4f;
constexpr float SHADOW_DAY_PRELIT_SHARE = 0.4f;
inline float Shadow_Prelit_Strength(bool night, float night_share = SHADOW_NIGHT_PRELIT_SHARE, float day_share = SHADOW_DAY_PRELIT_SHARE)
{
	return RT_SHADOW_STRENGTH * std::min(std::max(night ? night_share : day_share, 0.0f), 1.0f);
}

// Grass and scatter rubble (vk_grass.cpp, grass.frag, scatter.frag) lie on the ground and carry its baked colour, so they
// take the sun shadows as up-facing prelit receivers, like the ground under them. They sample the map only when the pass
// runs, last frame's map is there and this frame's state for the world camera has been written (Shadow_Prepare_State).
constexpr bool Shadow_Clutter_Receives(bool active, bool map_valid, bool state_ready)
{
	return active && map_valid && state_ready;
}

// Only surfaces facing up (ground, roofs, slopes) count as outdoors: a ceiling or the top of a wall lies within the margin
// of the roof above it and would otherwise be shaded by its own building. up_dot: the surface normal's world z.
inline float Shadow_Outdoor_Facing(float up_dot)
{
	const float t = std::min(std::max((up_dot - 0.2f) / 0.3f, 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// The sun ratio travels in ps_flags.w bits 8..31 as a fixed-point number (1/256).
constexpr float SHADOW_RATIO_MAX = 60000.0f;
inline int32_t Shadow_Encode_Ratio(float ratio)
{
	const float r = std::min(std::max(ratio, 0.0f), SHADOW_RATIO_MAX);
	return int32_t(r * 256.0f + 0.5f);
}
inline float Shadow_Decode_Ratio(int32_t bits)
{
	return float(bits) / 256.0f;
}

// ps_flags.w bits (ffp.frag): bit 0 debug draw (existing), bit 1 prelit receiver (shadows of dynamic casters where no static
// caster blocks the sun), bit 2 lit receiver with the sun in its lights, bits 3..4 the sun's light slot, bits 8..31 the
// sun ratio.
constexpr int32_t SHADOW_RECEIVE_PRELIT = 2;
constexpr int32_t SHADOW_RECEIVE_LIT = 4;
constexpr int SHADOW_SUN_SLOT_SHIFT = 3;
constexpr int SHADOW_RATIO_SHIFT = 8;

} // namespace vkrhi
