#pragma once

// Vehicle headlights as spot lights (RhiEnhancement::HEADLIGHTS, docs/RHI_DESIGN.md "Headlights"). The game sends each
// vehicle's beam as a SPOT light among the dynamic lights (TransientLights::Add_Headlight, at most the 10 nearest); this
// header decides who lights what and holds the portable math of headlights.comp. No Vulkan: the tests use it.
//
//   - RT with the dynamic light pass (rt_dynlight.comp): the beams light the surfaces there, with a ray traced shadow ray
//     each; the screen-space pass only adds the beam in the air.
//   - Otherwise (no RT, or RT without Weapon lights and Glowing surfaces): headlights.comp lights the surfaces from the
//     depth buffer (albedo from the pixel's colour and the scene's light level, normal from the depth), shadowed by a
//     screen-space march toward the lamp, and adds the beam in the air.
//   - The beam in the air (the light cone) is always the screen-space pass's, also with the RT volumetric fog on: the fog
//     leaves the SPOT lights out (rt_volumetric.comp), its thin medium hardly showed them, and the cone looks the same in
//     every mode. The fog composite after the pass dims it with the fog's transmittance.
// Off: the SPOT lights are dropped from the dynamic light list (Headlight_Keep), the glow sprites stay.
//
// Weapon lights without RT (RhiEnhancement::DYNAMIC_LIGHTS, docs/RHI_DESIGN.md "Weapon lights without RT"): the POINT
// dynamic lights (muzzle flashes, explosions, TransientLights) go through the same pass when the RT dynamic light pass does
// not light them: no cone, no beam in the air, the same fall-off, N.L, albedo estimate and shadow march (only for the
// HEADLIGHT_POINT_SHADOWS strongest), their light per pixel capped (less on the first-person weapon). Beams and points share
// the HEADLIGHT_MAX places, the strongest at the camera first (Headlight_Light_Score, Headlight_Select).

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Lights the pass reads (headlights.comp's uniform block); the game sends at most 10 (MAX_HEADLIGHT_BEAMS).
constexpr int HEADLIGHT_MAX = 16;
// Strength of the beams on surfaces in the screen-space pass (OPENW3D_HEADLIGHT_STRENGTH): the game's colour already
// carries the night factor (x 4 at night, TransientLights::Get_Headlight_Need).
constexpr float HEADLIGHT_STRENGTH = 0.8f;
// The beam in the air: light scattered per metre of the cone (OPENW3D_HEADLIGHT_BEAM, 0 = none), sampled
// HEADLIGHT_BEAM_STEPS times along the view ray's stretch inside the light's range, forward peaked (Henyey-Greenstein g).
constexpr float HEADLIGHT_BEAM = 0.06f;
constexpr int HEADLIGHT_BEAM_STEPS = 10;
constexpr float HEADLIGHT_BEAM_G = 0.35f;
// The beam is not drawn closer than this to the eye (m): driving a vehicle, its own beam would veil the view.
constexpr float HEADLIGHT_BEAM_NEAR = 2.0f;
// Screen-space shadow toward the lamp (no RT): taps along the way, an occluder's assumed thickness behind its visible
// surface (m, plus a share of the distance), the bias a surface must lie in front of the ray point, and how far short of
// the lamp the march stops (the lamp sits on its own vehicle's front).
constexpr int HEADLIGHT_SHADOW_STEPS = 12;
constexpr float HEADLIGHT_SHADOW_THICKNESS = 1.2f;
constexpr float HEADLIGHT_SHADOW_THICKNESS_PER_METRE = 0.02f;
constexpr float HEADLIGHT_SHADOW_BIAS = 0.05f;
constexpr float HEADLIGHT_SHADOW_BIAS_PER_METRE = 0.004f;
constexpr float HEADLIGHT_SHADOW_LAMP_GAP = 0.6f;
// What is left of a beam behind an occluder (soft, never pitch black: the march only sees what is on screen).
constexpr float HEADLIGHT_SHADOW_FLOOR = 0.1f;
// Albedo of a pixel without RT: its colour divided by the scene's light level (ambient + half the sun), which is clamped
// to this range so a black night does not blow the colour up and a bright day does not hide the beam.
constexpr float HEADLIGHT_LIGHT_LEVEL_MIN = 0.25f;
constexpr float HEADLIGHT_LIGHT_LEVEL_MAX = 1.0f;

// Flashes and blasts (POINT lights): strength on surfaces (times OPENW3D_DYNAMIC_LIGHT_STRENGTH, as rt_dynlight.comp), how
// many of them march a shadow (the strongest; a flash lives 0.07 s), and the cap of their summed light per pixel (luma, in
// units of the albedo): HEADLIGHT_POINT_MAX from HEADLIGHT_POINT_FAR_M on, HEADLIGHT_POINT_NEAR_MAX up to
// HEADLIGHT_POINT_NEAR_M from the eye (the first-person weapon, so sustained fire does not strobe it).
constexpr float HEADLIGHT_POINT_STRENGTH = 1.0f;
constexpr int HEADLIGHT_POINT_SHADOWS = 2;
constexpr float HEADLIGHT_POINT_MAX = 2.5f;
constexpr float HEADLIGHT_POINT_NEAR_MAX = 0.8f;
constexpr float HEADLIGHT_POINT_NEAR_M = 1.5f;
constexpr float HEADLIGHT_POINT_FAR_M = 4.0f;

// Whether the screen-space pass runs at all: it works in place on the HDR float image, for the beams (Headlights) and the
// flashes and blasts (Weapon lights).
constexpr bool Headlights_Pass_Active(bool headlights_on, bool weapon_lights_on, bool hdr_on)
{
	return (headlights_on || weapon_lights_on) && hdr_on;
}

// Whether the screen-space pass lights the POINT lights: Weapon lights on and the RT dynamic light pass not lighting them.
constexpr bool Point_Lights_On_Screen(bool weapon_lights_on, bool rt_lights_points)
{
	return weapon_lights_on && !rt_lights_points;
}

// Whether the screen-space pass lights the surfaces: not when the RT dynamic light pass does it (with shadow rays).
constexpr bool Headlight_Surfaces_On_Screen(bool rt_dynamic_light_pass)
{
	return !rt_dynamic_light_pass;
}

// Whether the screen-space pass draws the beam in the air (in every mode; 0 = OPENW3D_HEADLIGHT_BEAM=0).
constexpr bool Headlight_Beam_On_Screen(float beam)
{
	return beam > 0.0f;
}

// Whether a light's beam shows in the air: only a narrow one. The lamps of aircraft (Code/Combat/aircraft_lamp.h) are SPOT lights with
// a cone of 70 degrees to each side or all round, whose beam would be a ball of fog.
constexpr float HEADLIGHT_BEAM_MIN_COS = 0.7f;
constexpr bool Headlight_Beam_Shows(float spot_cos)
{
	return spot_cos >= HEADLIGHT_BEAM_MIN_COS;
}

// Which dynamic lights the device keeps (SetDynamicLights): headlights are the SPOT ones; with the option off they go.
constexpr bool Headlight_Keep(bool is_spot, bool headlights_on)
{
	return !is_spot || headlights_on;
}

// A light's claim to one of the pass's places: its brightness (luma), full while the camera is within its range, falling
// with the square of the distance beyond (a fight sends many short flashes; the ones round the player matter).
inline float Headlight_Light_Score(const float color[3], float range, float distance_to_eye)
{
	const float luma = color[0] * 0.299f + color[1] * 0.587f + color[2] * 0.114f;
	const float d = std::max(distance_to_eye, range);
	return luma * (range * range) / std::max(d * d, 1e-6f);
}

// Picks the lights for the pass: indices of the n candidates, strongest score first (stable), at most HEADLIGHT_MAX, into
// order[]; shadow[] says which march a shadow (beams always, points only the HEADLIGHT_POINT_SHADOWS strongest; none with
// shadows_on false). Returns how many were kept.
inline int Headlight_Select(const float *score, const bool *point, int n, bool shadows_on, int *order, bool *shadow)
{
	int kept = 0;
	for (int i = 0; i < n; ++i) {
		// Insertion into the sorted head; a candidate weaker than a full list's last is dropped.
		int at = kept;
		while (at > 0 && score[order[at - 1]] < score[i]) {
			--at;
		}
		if (at >= HEADLIGHT_MAX) {
			continue;
		}
		for (int k = std::min(kept, HEADLIGHT_MAX - 1); k > at; --k) {
			order[k] = order[k - 1];
		}
		order[at] = i;
		kept = std::min(kept + 1, HEADLIGHT_MAX);
	}
	int points = 0;
	for (int k = 0; k < kept; ++k) {
		const bool is_point = point[order[k]];
		shadow[k] = shadows_on && (!is_point || points < HEADLIGHT_POINT_SHADOWS);
		points += is_point ? 1 : 0;
	}
	return kept;
}

// The cap of the POINT lights' summed light at a pixel distance_m from the eye (headlights.comp point_cap).
inline float Headlight_Point_Cap(float distance_m)
{
	const float t = std::min(std::max((distance_m - HEADLIGHT_POINT_NEAR_M) / (HEADLIGHT_POINT_FAR_M - HEADLIGHT_POINT_NEAR_M), 0.0f), 1.0f);
	return HEADLIGHT_POINT_NEAR_MAX + (HEADLIGHT_POINT_MAX - HEADLIGHT_POINT_NEAR_MAX) * t;
}

inline float Headlight_Smoothstep(float low, float high, float x)
{
	const float t = std::min(std::max((x - low) / (high - low), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// The cone as rt_dynlight.comp has it: cos_angle = dot(spot direction, lamp -> point), spot_cos = cos of the half angle.
inline float Headlight_Cone(float cos_angle, float spot_cos)
{
	const float c = std::min(std::max((cos_angle - spot_cos) / std::max(1.0f - spot_cos, 1e-3f), 0.0f), 1.0f);
	return Headlight_Smoothstep(0.0f, 0.75f, c);
}

// W3D linear fall-off: full up to start, none from end.
inline float Headlight_Attenuation(float distance, float start, float end)
{
	return std::min(std::max((end - distance) / std::max(end - start, 1e-3f), 0.0f), 1.0f);
}

inline float Headlight_Light_Level(const float ambient[3], const float sun[3])
{
	const auto luma = [](const float *c) { return c[0] * 0.299f + c[1] * 0.587f + c[2] * 0.114f; };
	return std::min(std::max(luma(ambient) + 0.5f * luma(sun), HEADLIGHT_LIGHT_LEVEL_MIN), HEADLIGHT_LIGHT_LEVEL_MAX);
}

// Strength of an aircraft lamp on surfaces, times HEADLIGHT_STRENGTH. These also shine by day, where they matter in the shade: a
// shaded pixel has only a part of the scene's light level, so the albedo estimate from it is that much too dark. Made up for as
// the level rises from a night's (0.7 on C&C_Field) to a day's (0.95 on M01); at night there is nothing to make up for.
inline float Headlight_Lamp_Strength(float light_level)
{
	return 1.0f + 1.8f * Headlight_Smoothstep(0.7f, 1.0f, light_level);
}

// One channel of the albedo estimate of a pixel without RT.
inline float Headlight_Albedo(float color, float light_level)
{
	return std::min(std::max(color / std::max(light_level, HEADLIGHT_LIGHT_LEVEL_MIN), 0.0f), 1.0f);
}

inline float Headlight_Shadow_Thickness(float distance_m)
{
	return HEADLIGHT_SHADOW_THICKNESS + HEADLIGHT_SHADOW_THICKNESS_PER_METRE * distance_m;
}

inline float Headlight_Shadow_Bias(float distance_m)
{
	return HEADLIGHT_SHADOW_BIAS + HEADLIGHT_SHADOW_BIAS_PER_METRE * distance_m;
}

// One tap of the shadow march: ray_m is the view depth of the point on the way to the lamp, scene_m the view depth the depth
// buffer holds at its pixel. 1 when the scene lies in front of the ray point by more than the bias and up to the thickness.
inline float Headlight_Shadow_Hit(float ray_m, float scene_m)
{
	const float in_front = ray_m - scene_m;
	if (!(in_front > Headlight_Shadow_Bias(scene_m))) {
		return 0.0f;
	}
	const float thickness = Headlight_Shadow_Thickness(scene_m);
	return 1.0f - Headlight_Smoothstep(thickness, thickness * 1.5f, in_front);
}

// The beam's light factor from the march's strongest hit.
inline float Headlight_Shadow_Factor(float occlusion)
{
	return std::max(1.0f - std::min(std::max(occlusion, 0.0f), 1.0f), HEADLIGHT_SHADOW_FLOOR);
}

// Henyey-Greenstein phase (per steradian), as rt_volumetric.comp's phase_hg.
inline float Headlight_Phase(float cos_theta, float g)
{
	const float d = 1.0f + g * g - 2.0f * g * cos_theta;
	return (1.0f - g * g) / (4.0f * 3.14159265f * d * std::sqrt(std::max(d, 1e-6f)));
}

// The stretch [t0, t1] of a view ray (origin o, unit direction d) inside a sphere (centre c, radius r), clipped to
// [near, far]. False when the ray misses it.
inline bool Headlight_Ray_Sphere(const float o[3], const float d[3], const float c[3], float r, float near_t, float far_t,
	float &t0, float &t1)
{
	const float oc[3] = { o[0] - c[0], o[1] - c[1], o[2] - c[2] };
	const float b = oc[0] * d[0] + oc[1] * d[1] + oc[2] * d[2];
	const float cc = oc[0] * oc[0] + oc[1] * oc[1] + oc[2] * oc[2] - r * r;
	const float disc = b * b - cc;
	if (disc <= 0.0f) {
		return false;
	}
	const float s = std::sqrt(disc);
	t0 = std::max(-b - s, near_t);
	t1 = std::min(-b + s, far_t);
	return t1 > t0;
}

// Whether point x lies inside the forward cone (apex, unit axis, cos of the half angle).
inline bool Headlight_In_Cone(const float x[3], const float apex[3], const float axis[3], float spot_cos)
{
	const float v[3] = { x[0] - apex[0], x[1] - apex[1], x[2] - apex[2] };
	const float along = v[0] * axis[0] + v[1] * axis[1] + v[2] * axis[2];
	return along > 0.0f && along * along >= spot_cos * spot_cos * (v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

// Clips [t0, t1] of a view ray (origin o, unit direction d) to the forward cone. A line meets a convex cone (half angle
// below 90 degrees) in one interval: between the two roots of the cone's quadric, or beyond one of them. False when the
// clipped stretch is empty. headlights.comp does the same (beam_cone).
inline bool Headlight_Ray_Cone(const float o[3], const float d[3], const float apex[3], const float axis[3], float spot_cos,
	float &t0, float &t1)
{
	const float c2 = spot_cos * spot_cos;
	const float v[3] = { o[0] - apex[0], o[1] - apex[1], o[2] - apex[2] };
	const float da = d[0] * axis[0] + d[1] * axis[1] + d[2] * axis[2];
	const float va = v[0] * axis[0] + v[1] * axis[1] + v[2] * axis[2];
	const float dv = d[0] * v[0] + d[1] * v[1] + d[2] * v[2];
	const float vv = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
	const float a = da * da - c2;
	const float b = 2.0f * (da * va - c2 * dv);
	const float c = va * va - c2 * vv;
	const auto inside = [&](float t) {
		const float x[3] = { o[0] + d[0] * t, o[1] + d[1] * t, o[2] + d[2] * t };
		return Headlight_In_Cone(x, apex, axis, spot_cos);
	};
	float lo = -1e30f, hi = 1e30f;
	const float disc = b * b - 4.0f * a * c;
	if (std::fabs(a) < 1e-6f || disc < -1e-5f * b * b) {
		// Parallel to the surface or no crossing: the whole stretch is inside or outside (taken at its middle).
		if (!inside(0.5f * (t0 + t1))) {
			return false;
		}
	} else {
		const float s = std::sqrt(std::max(disc, 0.0f));		// 0: through the apex
		float r1 = (-b - s) / (2.0f * a), r2 = (-b + s) / (2.0f * a);
		if (r1 > r2) {
			std::swap(r1, r2);
		}
		if (inside(0.5f * (r1 + r2))) {
			lo = r1;
			hi = r2;
		} else if (inside(r2 + 1.0f + std::fabs(r2))) {
			lo = r2;
		} else if (inside(r1 - 1.0f - std::fabs(r1))) {
			hi = r1;
		} else {
			return false;
		}
	}
	t0 = std::max(t0, lo);
	t1 = std::min(t1, hi);
	return t1 > t0;
}

} // namespace vkrhi
