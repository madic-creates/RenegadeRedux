#pragma once

// Sun-lit clouds (RhiEnhancement::CLOUDS, docs/RHI_DESIGN.md "Clouds lit by the sun, own option"). When the cloud layer is
// drawn, and the two colours sky_clouds.glsl shades it with: the side that faces the sun and the side in the clouds' own
// shade. vk_weather.cpp computes both once a frame with these functions and hands them to the shader, so what the tests
// check is what the sky shows. Portable, no Vulkan: the tests use it.

#include "vk_blue_noise.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace vkrhi {

// Where the sky's steps through the cloud layer start within a step, per pixel (sky_clouds.glsl Cloud_Start): the blue
// noise tile of the smoke (vk_blue_noise.h) over a whole step, moved on by the golden ratio every frame with a temporal
// upscaler ('frame' = fall[1].w, 0 without one). The nine steps undersample the layer; with a fifth of a step of
// interleaved gradient noise each cloud's edge showed nine times, stacked: horizontal streaks. A whole step spreads that
// error over the steps, and blue noise makes it a fine grain without the diagonal hatch of interleaved gradient noise.
constexpr float CLOUD_MARCH_JITTER = 1.0f;

inline float Cloud_March_Start(uint8_t blue, float frame)
{
	const float v = (float(blue) + 0.5f) / 256.0f + 0.61803399f * frame;
	return (v - std::floor(v)) * CLOUD_MARCH_JITTER;
}

// The tile as a 64 x 64 BGRA picture for the sky draw (the value in every channel), read with texelFetch.
inline std::vector<uint8_t> Cloud_Blue_Texels()
{
	const std::vector<uint8_t> &tile = Blue_Noise_Tile();
	std::vector<uint8_t> texels(tile.size() * 4);
	for (size_t i = 0; i < tile.size(); ++i) {
		texels[i * 4] = texels[i * 4 + 1] = texels[i * 4 + 2] = texels[i * 4 + 3] = tile[i];
	}
	return texels;
}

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
constexpr float CLOUD_SHADE_DIM = 0.55f;
// How much of its colour the shade side loses by day (greyer than the sky around it: a cloud that reads as a cloud).
constexpr float CLOUD_SHADE_GREY = 0.35f;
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
	const float grey = (0.299f * out_shade[0] + 0.587f * out_shade[1] + 0.114f * out_shade[2]) * CLOUD_SHADE_GREY * day;
	for (int k = 0; k < 3; ++k) {
		out_shade[k] = out_shade[k] * (1.0f - CLOUD_SHADE_GREY * day) + grey;
	}
}

// The engine's sky draws, in its order (Combat/backgroundmgr.cpp SkyClass::Render): the first cloud picture, the sun's
// halo, the second cloud picture, the sun's disc. What each becomes with the clouds on.
enum class CloudSkyDraw {
	KEEP = 0,		// not a sky draw of the clouds: as the engine draws it
	SKIP = 1,		// left out
	CLOUDS = 2,		// the cloud layer (sky_clouds.glsl)
	SUN = 3,		// the sun's disc, dimmed by the clouds in front of it
	CLEAR = 4,		// the clear sky between the clouds, under the sun's halo (sky_clouds.glsl, mode 2)
};

// sky_kind: Texture::Sky (1 cloud picture, 2 the sun's disc); first_layer: the first cloud picture of this frame.
// By day the first picture becomes the clear sky, so that the halo drawn after it still glows through; at night it is
// left out (the dome and its stars show between the clouds).
constexpr CloudSkyDraw Cloud_Sky_Draw(int sky_kind, bool first_layer, bool night)
{
	return sky_kind == 0 ? CloudSkyDraw::KEEP
		: sky_kind == 2 ? CloudSkyDraw::SUN
		: !first_layer ? CloudSkyDraw::CLOUDS
		: night ? CloudSkyDraw::SKIP : CloudSkyDraw::CLEAR;
}

// What a draw of the engine's sky becomes (vk_weather.cpp Weather_Sky_Draw). clouds: the cloud layer can be drawn (option
// on, weather and noise picture there); sun_gain: the sun's disc gets the HDR gain (vk_filmic.h Sun_Disc_Gain). Without
// the clouds everything is drawn as the engine draws it, except the sun's disc with the gain: it still goes the sun's way
// (not dimmed then, Weather_Sky_Constants).
constexpr CloudSkyDraw Sky_Draw(int sky_kind, bool clouds, bool first_layer, bool night, bool sun_gain)
{
	return clouds ? Cloud_Sky_Draw(sky_kind, first_layer, night)
		: sky_kind == 2 && sun_gain ? CloudSkyDraw::SUN : CloudSkyDraw::KEEP;
}

// The level's cloud cover as drawn: sparser at night.
constexpr float Cloud_Cover(float cover, bool night)
{
	return night ? cover * CLOUD_NIGHT_COVER : cover;
}

// Darkening of the cloud shadows on the ground (rt_weather.comp). clouds_on: the clouds option; sun: the level has a sun;
// noise: the cloud noise picture exists; strength: OPENW3D_CLOUD_SHADOWS (0.62 by default); cover: the weather's cloud
// cover; sun_luma: brightness of the sun's colour. Few clouds: clear shadows. A closed cover lets only diffuse light
// through, and by night there is little to take away.
constexpr float Cloud_Shadow_Strength(bool clouds_on, bool sun, bool noise, float strength, float cover, bool night, float sun_luma)
{
	return clouds_on && sun && noise
		? strength * Cloud_Smoothstep(0.0f, 0.12f, cover) * (1.0f - 0.72f * Cloud_Smoothstep(0.45f, 0.95f, cover)) * (night ? 0.35f : 1.0f) *
			Cloud_Smoothstep(0.05f, 0.25f, sun_luma)
		: 0.0f;
}

// Wet ground (rt_weather.comp): the weather's wetness, 0..1, with the option on.
constexpr float Ground_Wetness(bool wet_on, float wetness)
{
	return wet_on ? std::min(std::max(wetness, 0.0f), 1.0f) : 0.0f;
}

// The weather pass draws something. With the RT idle skip (Rt_Scene_Wanted) the frame then needs its RT scene.
constexpr bool Weather_Pass_Draws(float shadow, float wetness)
{
	return shadow > 0.0f || wetness > 0.0f;
}

} // namespace vkrhi
