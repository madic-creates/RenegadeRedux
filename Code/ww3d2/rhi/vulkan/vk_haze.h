#pragma once

// Aerial perspective (RhiEnhancement::AERIAL_HAZE, docs/RHI_DESIGN.md "Aerial perspective"). The CPU reference of what
// aerial_haze.comp does: how much haze lies between the camera and a surface (distance and height), and its colour (the
// sky's horizon colour plus sunlight scattered forward, warmer toward a low sun). vk_haze.cpp computes the per-frame
// colour terms with these functions and hands them to the shader, which has the same amount and forward-scattering
// formulas. Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Extinction per metre at the ground reference. Chosen by eye on islands_beach_n and islands_distance_haze: 0.0015 read as
// barely there; 0.002 gives clearly hazed far rocks (about 0.33 at 200 m, 0.45 at 300 m, 0.86 at 1000 m) while a soldier
// at 100 m stays readable (0.18 <= HAZE_MAX_AT_100M).
constexpr float HAZE_DENSITY = 0.002f;
// Density halves about every 87 m above the ground reference (exp(-0.008 h)): hill tops and the high sky are clearer.
constexpr float HAZE_HEIGHT_FALLOFF = 0.008f;
// Readability: at the default density, at most this much haze over something 100 m away at ground height.
constexpr float HAZE_MAX_AT_100M = 0.25f;
// The ground reference lies this far below the camera (the haze layer sits on the ground the player stands on).
constexpr float HAZE_EYE_HEIGHT = 2.0f;
// How much sunlight the haze scatters toward the camera at its strongest (looking into a low sun).
constexpr float HAZE_SUN_SCATTER = 0.6f;
// Moonlight scatters this fraction of what the sun does: night haze stays dim.
constexpr float HAZE_NIGHT_SCATTER = 0.15f;

// Volumetric fog already carries a haze share (vk_volumetric_quality.h FOG_HAZE_SHARE): never both in one frame.
constexpr bool Aerial_Haze_Active(bool haze_option, bool fog_running)
{
	return haze_option && !fog_running;
}

// Haze over a view ray of distance_m metres whose mean height above the ground reference is height_m metres:
// 1 - exp(-density * distance * height_falloff), height_falloff = exp(-HAZE_HEIGHT_FALLOFF * max(height, 0)).
inline float Haze_Amount(float distance_m, float height_m, float density)
{
	if (distance_m <= 0.0f || density <= 0.0f) {
		return 0.0f;
	}
	const float falloff = std::exp(-HAZE_HEIGHT_FALLOFF * std::max(height_m, 0.0f));
	return 1.0f - std::exp(-density * distance_m * falloff);
}

// Forward scattering by the angle to the sun (cos_to_sun = view direction . toward sun): a tight glow around the sun
// and a broad warm side of the sky; 0 when looking away. aerial_haze.comp has the same formula.
inline float Haze_Forward(float cos_to_sun)
{
	const float c = std::min(std::max(cos_to_sun, 0.0f), 1.0f);
	const float c2 = c * c, c4 = c2 * c2;
	return 0.6f * c4 * c4 + 0.25f * c2;
}

// The sunlight the haze scatters at full forward scattering (multiplied by Haze_Forward per pixel). sun_elevation is
// the sine of the sun's height over the horizon. A low sun scatters more and warmer (longer path through the air);
// below the horizon it fades out; the moon scatters little.
inline void Haze_Sun_Term(const float sun_color[3], float sun_elevation, bool night, float out[3])
{
	const float low = 1.0f - std::min(std::max(sun_elevation / 0.5f, 0.0f), 1.0f);
	const float up = std::min(std::max((sun_elevation + 0.1f) / 0.15f, 0.0f), 1.0f);
	const float strength = HAZE_SUN_SCATTER * (0.4f + 0.6f * low) * up * (night ? HAZE_NIGHT_SCATTER : 1.0f);
	const float warm[3] = { 1.0f + 0.10f * low, 1.0f - 0.15f * low, 1.0f - 0.40f * low };
	for (int k = 0; k < 3; ++k) {
		out[k] = std::max(sun_color[k], 0.0f) * warm[k] * strength;
	}
}

// The haze colour along a view direction: the horizon colour plus the forward-scattered sunlight.
inline void Haze_Color(const float horizon[3], const float sun_color[3], float sun_elevation, float cos_to_sun, bool night, float out[3])
{
	float sun[3];
	Haze_Sun_Term(sun_color, sun_elevation, night, sun);
	const float forward = Haze_Forward(cos_to_sun);
	for (int k = 0; k < 3; ++k) {
		out[k] = std::max(horizon[k], 0.0f) + sun[k] * forward;
	}
}

} // namespace vkrhi
