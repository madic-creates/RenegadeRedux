#pragma once

// Screen-space contact shadows for GPUs or settings without RT sun shadows (RhiEnhancement::CONTACT_SHADOWS,
// docs/RHI_DESIGN.md "Screen-space contact shadows"). The portable math of vk_contact_shadows.cpp and the CPU reference of
// what contact_shadows.comp and contact_shadows_apply.comp do. No Vulkan: the tests use it.

#include "vk_rt_defaults.h"
#include "vk_ssao.h"

#include <algorithm>
#include <cmath>

namespace vkrhi {

// How far each pixel marches toward the sun (metres). Long enough for the gap between a soldier's boots or a vehicle's
// wheels and the ground and for the short shadow of a crate or a rock chip, short enough that a screen-space ray (which
// only sees what is on screen) rarely meets something unrelated.
constexpr float CONTACT_LENGTH = 1.0f;
// Depth taps per ray (contact_shadows.comp specialization constant). The start is dithered per pixel and smoothed by the
// depth-aware 3 x 3 filter of the apply pass; under a temporal upscaler the dither also moves every frame.
constexpr int CONTACT_STEPS = 16;
// Thickness an occluder is assumed to have behind its visible surface (metres): a soldier in front of a far wall does not
// throw a shadow onto it. Grows a little with distance (Contact_Thickness): the depth buffer is coarser far away.
constexpr float CONTACT_THICKNESS = 0.3f;
constexpr float CONTACT_THICKNESS_PER_METRE = 0.01f;
// The scene must lie this much in front of the ray point to count (metres, plus a share of the distance), so a surface does
// not shadow itself through depth quantisation.
constexpr float CONTACT_BIAS = 0.02f;
constexpr float CONTACT_BIAS_PER_METRE = 0.002f;
// Darkening as the sun shadows (the RT shadows and the shadow maps): what a fully blocked sun removes from a prelit surface,
// down to the readability floor RT_SHADOW_FLOOR.
constexpr float CONTACT_STRENGTH = RT_SHADOW_STRENGTH;
// Distance fade: full up to CONTACT_FADE_START, none from CONTACT_FADE_END (the 0.6 m ray is a few pixels there). In front of
// the SSAO near fade nothing (the first-person weapon has its own projection, the player's body is at the camera).
constexpr float CONTACT_FADE_START = 60.0f;
constexpr float CONTACT_FADE_END = 90.0f;
// Sun height (world z of the normalised direction toward it): none at or below CONTACT_SUN_LOW (sunset, the march would
// run along the ground), full from CONTACT_SUN_HIGH.
constexpr float CONTACT_SUN_LOW = 0.03f;
constexpr float CONTACT_SUN_HIGH = 0.12f;
// Facing (N.L of the depth normal): surfaces turned away from the sun are in their own shade already.
constexpr float CONTACT_FACING_LOW = 0.0f;
constexpr float CONTACT_FACING_HIGH = 0.2f;
// The apply pass's 3 x 3 filter: a neighbour more than this fraction of the centre's distance nearer or farther does not count.
constexpr float CONTACT_BLUR_DEPTH_TOLERANCE = 0.03f;

// RT sun shadows give contact shadows themselves; the pass works on the HDR float image in place (as SSAO).
constexpr bool Contact_Shadows_Active(bool option_on, bool rt_shadows_running, bool hdr_on)
{
	return option_on && !rt_shadows_running && hdr_on;
}

inline float Contact_Smoothstep(float low, float high, float x)
{
	const float t = std::min(std::max((x - low) / (high - low), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// sun_z: world z of the normalised direction toward the sun.
inline float Contact_Sun_Weight(float sun_z)
{
	return Contact_Smoothstep(CONTACT_SUN_LOW, CONTACT_SUN_HIGH, sun_z);
}

// A world direction in view space (D3D row vectors: v_view = v_world x view, upper 3 x 3; view is row-major [16]),
// normalised. False for a zero direction.
inline bool Contact_View_Direction(const float view[16], const float world[3], float out[3])
{
	for (int j = 0; j < 3; ++j) {
		out[j] = world[0] * view[0 * 4 + j] + world[1] * view[1 * 4 + j] + world[2] * view[2 * 4 + j];
	}
	const float len = std::sqrt(out[0] * out[0] + out[1] * out[1] + out[2] * out[2]);
	if (!(len > 1e-6f)) {
		return false;
	}
	for (int j = 0; j < 3; ++j) {
		out[j] /= len;
	}
	return true;
}

// A world point in view space (D3D row vectors: p_view = (p_world, 1) x view; view is row-major [16]).
inline void Contact_View_Point(const float view[16], const float world[3], float out[3])
{
	for (int j = 0; j < 3; ++j) {
		out[j] = world[0] * view[0 * 4 + j] + world[1] * view[1 * 4 + j] + world[2] * view[2 * 4 + j] + view[3 * 4 + j];
	}
}

// Fraction of the ray length at step i (0 .. steps - 1) with the pixel's dither jitter (0..1): (i + 1 - jitter) / steps.
inline float Contact_Step_Fraction(int i, int steps, float jitter)
{
	return (float(i) + 1.0f - jitter) / float(std::max(steps, 1));
}

inline float Contact_Thickness(float distance_m)
{
	return CONTACT_THICKNESS + CONTACT_THICKNESS_PER_METRE * distance_m;
}

inline float Contact_Bias(float distance_m)
{
	return CONTACT_BIAS + CONTACT_BIAS_PER_METRE * distance_m;
}

// ray_m: view depth of the ray point; scene_m: view depth of the surface the depth buffer holds at its pixel. 1 when the
// scene lies in front of the ray point by more than the bias and up to the thickness, fading to 0 over the next half
// thickness (no hard cut where the assumed thickness ends).
inline float Contact_Hit(float ray_m, float scene_m, float thickness)
{
	const float in_front = ray_m - scene_m;
	if (!(in_front > Contact_Bias(scene_m))) {
		return 0.0f;
	}
	return 1.0f - Contact_Smoothstep(thickness, thickness * 1.5f, in_front);
}

// A hit at fraction t of the ray counts 1 - 0.6 t^2: the shadow fades toward the ray's end instead of stopping in a line.
inline float Contact_Hit_Weight(float t)
{
	const float c = std::min(std::max(t, 0.0f), 1.0f);
	return 1.0f - 0.6f * c * c;
}

// Distance to the camera: the SSAO near fade (weapon, own body), full in the middle, out between the fade distances.
inline float Contact_Distance_Fade(float distance_m)
{
	return Ssao_Near_Fade(distance_m) * (1.0f - Contact_Smoothstep(CONTACT_FADE_START, CONTACT_FADE_END, distance_m));
}

inline float Contact_Facing(float n_dot_l)
{
	return Contact_Smoothstep(CONTACT_FACING_LOW, CONTACT_FACING_HIGH, n_dot_l);
}

// The colour's factor. occlusion: the march's result with the sun, facing and distance weights (0..1); visible: the shadow
// map's lit fraction at the pixel (1 without shadow maps), so a pixel already in a cast shadow is not darkened twice;
// outdoor: the shadow map's roof layer (1 without shadow maps), so no sun contact shadow under a roof.
inline float Contact_Factor(float occlusion, float visible, float outdoor, float strength)
{
	const float o = std::min(std::max(occlusion, 0.0f), 1.0f) * std::min(std::max(visible, 0.0f), 1.0f) * std::min(std::max(outdoor, 0.0f), 1.0f);
	return std::max(1.0f - strength * o, RT_SHADOW_FLOOR);
}

// Local lights (the level's point and spot lights, SetSceneLights): the non-RT path has no light list on the GPU, so the
// pass takes the strongest few near the camera each frame and marches toward each of them as toward the sun. Not gated by
// the shadow map or the roof layer: interiors are where they matter.
constexpr int CONTACT_MAX_LIGHTS = 4;
// Intensity by the luminance of the light's colour: none up to CONTACT_LIGHT_DIM, full from CONTACT_LIGHT_BRIGHT.
constexpr float CONTACT_LIGHT_DIM = 0.1f;
constexpr float CONTACT_LIGHT_BRIGHT = 0.5f;
// The march stops this far short of the lamp (metres): its fixture and the wall it hangs on are no occluders.
constexpr float CONTACT_LIGHT_CLEARANCE = 0.25f;
// Share of the way to a lamp that is marched: only occluders nearer the receiver than the lamp cast. One nearer the lamp
// throws a magnified shadow, not a contact one, and the screen-space march cannot tell a fixture from an occluder: the
// glow lamp a level puts 0.2 m in front of its MCT panel drew a 1.5 m dark patch of the panel on the wall around it
// (docs/RHI_DESIGN.md "Contact shadows: the receiver's half of the way"). Lamps from CONTACT_LENGTH / this on keep the
// full contact length.
constexpr float CONTACT_LIGHT_REACH = 0.5f;
// A hit on a surface this close to the lamp (metres) is its fixture and does not count: none up to
// CONTACT_LIGHT_FIXTURE_INNER, full from CONTACT_LIGHT_FIXTURE. A wide fixture (the MCT panel reaches ~1.5 m from its glow
// lamp) still throws a ring along its rim through the receiver's half of the way alone.
constexpr float CONTACT_LIGHT_FIXTURE_INNER = 1.0f;
constexpr float CONTACT_LIGHT_FIXTURE = 1.5f;
// Below this length (metres) a light's march is skipped.
constexpr float CONTACT_LIGHT_MIN_LENGTH = 0.05f;
// Spot cone rim: the share of (1 - spot_cos) over which the cone fades in.
constexpr float CONTACT_SPOT_SOFT = 0.25f;
// By day, outdoors (the shadow map's roof layer), the sun outshines the lamps: their contact shadows keep 1 - this.
constexpr float CONTACT_LIGHT_DAY_DAMP = 0.75f;
// Sun colour luminance for "day": the damping starts at CONTACT_DAY_LOW and is full from CONTACT_DAY_HIGH.
constexpr float CONTACT_DAY_LOW = 0.1f;
constexpr float CONTACT_DAY_HIGH = 0.5f;

inline float Contact_Luminance(const float rgb[3])
{
	return 0.299f * rgb[0] + 0.587f * rgb[1] + 0.114f * rgb[2];
}

inline float Contact_Light_Intensity(const float color[3])
{
	return Contact_Smoothstep(CONTACT_LIGHT_DIM, CONTACT_LIGHT_BRIGHT, Contact_Luminance(color));
}

// The light's own fall-off (RhiLightSource: 1 at atten_start, 0 at atten_end), smoothed.
inline float Contact_Light_Falloff(float distance_m, float atten_start, float atten_end)
{
	if (!(atten_end > atten_start)) {
		return distance_m < atten_end ? 1.0f : 0.0f;
	}
	return 1.0f - Contact_Smoothstep(atten_start, atten_end, distance_m);
}

// cos_angle: cosine between the spot's direction and the way from the light to the pixel; spot_cos below -1: a point light.
inline float Contact_Light_Spot(float cos_angle, float spot_cos)
{
	if (spot_cos < -1.0f) {
		return 1.0f;
	}
	return Contact_Smoothstep(spot_cos, spot_cos + CONTACT_SPOT_SOFT * (1.0f - spot_cos), cos_angle);
}

// How far to march toward a light distance_m away: the contact length, at most CONTACT_LIGHT_REACH of the way and stopping
// CONTACT_LIGHT_CLEARANCE short of the lamp; 0 (no march) below CONTACT_LIGHT_MIN_LENGTH.
inline float Contact_Light_Length(float distance_m, float length)
{
	const float l = std::min(std::min(length, CONTACT_LIGHT_REACH * distance_m), distance_m - CONTACT_LIGHT_CLEARANCE);
	return l >= CONTACT_LIGHT_MIN_LENGTH ? l : 0.0f;
}

// Weight of a local light's hit by the hit surface's distance to the lamp (contact_shadows.comp contact_march).
inline float Contact_Light_Fixture(float surface_to_lamp_m)
{
	return Contact_Smoothstep(CONTACT_LIGHT_FIXTURE_INNER, CONTACT_LIGHT_FIXTURE, surface_to_lamp_m);
}

// How much daylight there is (0..1): the sun's height weight times its colour's brightness (the moon is dim).
inline float Contact_Sun_Daylight(float sun_weight, float sun_luminance)
{
	return std::min(std::max(sun_weight, 0.0f), 1.0f) * Contact_Smoothstep(CONTACT_DAY_LOW, CONTACT_DAY_HIGH, sun_luminance);
}

// The lamps' weight at a pixel: outdoor is the roof layer (1 open sky, 0 indoors).
inline float Contact_Light_Daylight(float outdoor, float sun_weight, float sun_luminance)
{
	return 1.0f - CONTACT_LIGHT_DAY_DAMP * std::min(std::max(outdoor, 0.0f), 1.0f) * Contact_Sun_Daylight(sun_weight, sun_luminance);
}

// How much a light matters for this frame's contact shadows: its intensity, more for a wide reach, less far from the camera;
// 0 when its reach ends before the far fade.
inline float Contact_Light_Score(float intensity, float atten_end, float eye_distance_m)
{
	if (!(intensity > 0.0f) || !(atten_end > 0.0f) || eye_distance_m - atten_end > CONTACT_FADE_END) {
		return 0.0f;
	}
	return intensity * atten_end * atten_end / (atten_end * atten_end + eye_distance_m * eye_distance_m);
}

// Indices of up to max_out lights (any type with position[3], color[3], atten_end) by falling score, ties by index;
// returns how many. Lights scoring 0 are never picked.
template <class Light>
int Contact_Select_Lights(const Light *lights, size_t count, const float eye[3], int max_out, int *out)
{
	float scores[64];
	const int cap = std::min(max_out, 64);
	int n = 0;
	for (size_t i = 0; i < count && cap > 0; ++i) {
		const Light &light = lights[i];
		const float dx = light.position[0] - eye[0], dy = light.position[1] - eye[1], dz = light.position[2] - eye[2];
		const float score = Contact_Light_Score(Contact_Light_Intensity(light.color), light.atten_end, std::sqrt(dx * dx + dy * dy + dz * dz));
		if (!(score > 0.0f) || (n == cap && score <= scores[n - 1])) {
			continue;
		}
		int k = n < cap ? n++ : n - 1;		// insertion: the last slot is dropped when full
		while (k > 0 && scores[k - 1] < score) {
			scores[k] = scores[k - 1];
			out[k] = out[k - 1];
			--k;
		}
		scores[k] = score;
		out[k] = int(i);
	}
	return n;
}

} // namespace vkrhi
