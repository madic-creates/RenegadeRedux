#pragma once

// Sun-lit clouds (RhiEnhancement::CLOUDS, docs/RHI_DESIGN.md "Clouds lit by the sun, own option"). When the cloud layer is
// drawn, and the two colours sky_clouds.glsl shades it with: the side that faces the sun and the side in the clouds' own
// shade. vk_weather.cpp computes both once a frame with these functions and hands them to the shader, so what the tests
// check is what the sky shows. Portable, no Vulkan: the tests use it.

#include <algorithm>

namespace vkrhi {

// The sky draws the clouds with or without ray tracing (the noise picture and the sky shader need no RT scene).
constexpr bool Clouds_On(bool clouds_option, bool /*has_ray_query*/)
{
	return clouds_option;
}

// Their shadows on the ground (rt_weather.comp) trace rays against the RT scene: only with ray queries.
constexpr bool Cloud_Shadows_On(bool clouds_on, bool has_ray_query)
{
	return clouds_on && has_ray_query;
}

// How much of the sun's colour the lit side takes, at a high sun; the rest is sky light. Chosen by eye on
// islands/islands_sky_sun and islands_gdi_ref: below 0.6 the clouds still read as grey on the orange sky.
constexpr float CLOUD_SUN_SHARE = 0.75f;
// How much the shade side loses against the sky by day (the cloud blocks part of the sky above it).
constexpr float CLOUD_SHADE_DIM = 0.30f;
// The sun's light that bounces into the shade side.
constexpr float CLOUD_SHADE_BOUNCE = 0.08f;
// Night levels (moonlight): fewer clouds, so the dark dome is not covered by a busy pattern (field/field_sky).
constexpr float CLOUD_NIGHT_COVER = 0.6f;

constexpr float Cloud_Smoothstep(float low, float high, float x)
{
	const float t = std::min(std::max((x - low) / (high - low), 0.0f), 1.0f);
	return t * t * (3.0f - 2.0f * t);
}

// How much sunlight there is for the clouds: 0 with the sun below the horizon (and at night, see Cloud_Light's caller),
// 1 from a little above it.
constexpr float Cloud_Daylight(float sun_elevation)
{
	return Cloud_Smoothstep(-0.02f, 0.12f, sun_elevation);
}

// sun_color: the level's sun light colour (SetSunColor); sun_elevation: z of the unit vector towards the sun (pass a
// negative value at night); sky: the colour of the sky around the clouds (the level's horizon colour).
// out_lit: the colour of cloud the sun reaches; out_shade: cloud in its own shade. At sunset the lit side takes the orange
// of the sun; with no sun both are the sky colour (the clouds stay dim, no brighter than the sky).
inline void Cloud_Light(const float sun_color[3], float sun_elevation, const float sky[3], float out_lit[3], float out_shade[3])
{
	const float day = Cloud_Daylight(sun_elevation);
	for (int k = 0; k < 3; ++k) {
		const float sun = std::min(std::max(sun_color[k], 0.0f), 1.5f);
		const float air = std::max(sky[k], 0.0f);
		out_lit[k] = air * (1.0f - CLOUD_SUN_SHARE * day) + sun * CLOUD_SUN_SHARE * day;
		out_shade[k] = air * (1.0f - CLOUD_SHADE_DIM * day) + sun * CLOUD_SHADE_BOUNCE * day;
	}
}

// The level's cloud cover as drawn: sparser at night.
constexpr float Cloud_Cover(float cover, bool night)
{
	return night ? cover * CLOUD_NIGHT_COVER : cover;
}

} // namespace vkrhi
