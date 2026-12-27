// Sun-lit clouds (vk_clouds.h): when they are drawn, and the colours of their lit and shaded sides.

#include "vk_clouds.h"

#include <cmath>
#include <iostream>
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

float Luma(const float c[3])
{
	return 0.299f * c[0] + 0.587f * c[1] + 0.114f * c[2];
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Own option, drawn with or without ray tracing.
	Check(Clouds_On(true, false) == true, "clouds on without ray queries");
	Check(Clouds_On(true, true) == true, "clouds on with ray queries");
	Check(Clouds_On(false, true) == false, "clouds off by the option");
	Check(Clouds_On(false, false) == false, "clouds off by the option, no ray queries");
	// Ground shadows of the clouds need the RT scene.
	Check(Cloud_Shadows_On(true, true) == true, "cloud shadows with ray queries");
	Check(Cloud_Shadows_On(true, false) == false, "no cloud shadows without ray queries");
	Check(Cloud_Shadows_On(false, true) == false, "no cloud shadows without clouds");

	const float sky[3] = { 0.85f, 0.55f, 0.40f };		// a sunset horizon
	const float orange_sun[3] = { 1.0f, 0.55f, 0.25f };
	float lit[3], shade[3];

	// Low sun at sunset: the lit side takes the sun's colour (orange, not grey-blue).
	Cloud_Light(orange_sun, 0.05f, sky, lit, shade);
	Check(lit[0] > lit[2], "sunset: lit side warmer than blue");
	Check(Luma(lit) > Luma(shade), "sunset: lit side brighter than the shade side");

	// A blue sky does not make the lit side blue when the sun is orange.
	const float blue_sky[3] = { 0.35f, 0.45f, 0.65f };
	Cloud_Light(orange_sun, 0.05f, blue_sky, lit, shade);
	Check(lit[0] > lit[2], "sunset under a blue sky: lit side still warm");

	// Sun below the horizon (night): the lit side is no brighter than the shade side (dim, no bright pattern).
	Cloud_Light(orange_sun, -0.1f, sky, lit, shade);
	Check(Luma(lit) <= Luma(shade) * 1.1f, "night: lit side not brighter than the shade side");
	Check(Luma(lit) <= Luma(sky) * 1.001f, "night: lit side not brighter than the sky");

	// High sun: lit side clearly brighter than the shade side.
	const float white_sun[3] = { 1.0f, 0.97f, 0.92f };
	Cloud_Light(white_sun, 0.8f, sky, lit, shade);
	Check(Luma(lit) > Luma(shade) * 1.2f, "day: lit side clearly brighter");

	// By day the shade side is clearly darker and greyer than the sky around it, so the clouds read as clouds and do
	// not melt into a bright sunset sky (td-eb0c65: pale, washed-out clouds).
	Cloud_Light(orange_sun, 0.3f, sky, lit, shade);
	Check(Luma(shade) < Luma(sky) * 0.6f, "day: shade side clearly darker than the sky");
	const float sky_spread = sky[0] - sky[2], shade_spread = shade[0] - shade[2];
	Check(shade_spread / Luma(shade) < 0.85f * sky_spread / Luma(sky), "day: shade side greyer than the sky");
	// At night it stays the sky colour (no grey pattern on the night dome).
	Cloud_Light(orange_sun, -0.1f, sky, lit, shade);
	Check(shade[0] == sky[0] && shade[2] == sky[2], "night: shade side is the sky colour");

	// The engine's sky draws: first cloud picture, sun's halo, second cloud picture, sun's disc.
	Check(Cloud_Sky_Draw(0, true, false) == CloudSkyDraw::KEEP, "not a sky draw: kept");
	Check(Cloud_Sky_Draw(2, false, false) == CloudSkyDraw::SUN, "the sun's disc");
	Check(Cloud_Sky_Draw(2, true, true) == CloudSkyDraw::SUN, "the sun's disc, also at night");
	// By day the first picture becomes the clear sky (under the halo, which then still glows), the second the clouds.
	Check(Cloud_Sky_Draw(1, true, false) == CloudSkyDraw::CLEAR, "day: first picture is the clear sky");
	Check(Cloud_Sky_Draw(1, false, false) == CloudSkyDraw::CLOUDS, "day: second picture is the clouds");
	// At night the first is left out, so the dome and its stars show between the clouds.
	Check(Cloud_Sky_Draw(1, true, true) == CloudSkyDraw::SKIP, "night: first picture left out");
	Check(Cloud_Sky_Draw(1, false, true) == CloudSkyDraw::CLOUDS, "night: second picture is the clouds");
	// Without the clouds the sky is drawn as the engine draws it, except the sun's disc when it gets the HDR gain
	// (vk_filmic.h SUN_DISC_HDR_GAIN): it then still goes the sun's way (ffp.frag special material 8), unclouded.
	Check(Sky_Draw(2, false, false, false, true) == CloudSkyDraw::SUN, "no clouds, HDR: the sun's disc still gets its gain");
	Check(Sky_Draw(2, false, false, false, false) == CloudSkyDraw::KEEP, "no clouds, no HDR: the sun's disc as the engine draws it");
	Check(Sky_Draw(1, false, true, false, true) == CloudSkyDraw::KEEP, "no clouds: the cloud pictures as the engine draws them");
	Check(Sky_Draw(0, false, true, false, true) == CloudSkyDraw::KEEP, "no clouds: not a sky draw: kept");
	Check(Sky_Draw(1, true, true, false, true) == Cloud_Sky_Draw(1, true, false), "with the clouds: as Cloud_Sky_Draw");
	Check(Sky_Draw(2, true, false, true, false) == CloudSkyDraw::SUN, "with the clouds: the sun's disc, HDR or not");

	// Night: sparser clouds; by day the level's cover is kept.
	Check(Cloud_Cover(0.6f, false) == 0.6f, "day: cover kept");
	Check(Cloud_Cover(0.6f, true) < 0.6f, "night: sparser");
	Check(Cloud_Cover(0.0f, true) == 0.0f, "night: no cloud stays no cloud");

	// Strength of the RT weather pass (rt_weather.comp): cloud shadows on the ground and wet ground. With the RT idle skip,
	// a frame keeps its RT scene exactly when this pass draws something (Rt_Scene_Wanted), else they would vanish on frames
	// without other ray traced work.
	const float shadow_day = Cloud_Shadow_Strength(true, true, true, 0.62f, 0.4f, false, 0.8f);
	Check(shadow_day > 0.0f, "cloudy day: cloud shadows");
	Check(Cloud_Shadow_Strength(false, true, true, 0.62f, 0.4f, false, 0.8f) == 0.0f, "clouds off: no shadows");
	Check(Cloud_Shadow_Strength(true, false, true, 0.62f, 0.4f, false, 0.8f) == 0.0f, "no sun: no shadows");
	Check(Cloud_Shadow_Strength(true, true, false, 0.62f, 0.4f, false, 0.8f) == 0.0f, "no noise picture: no shadows");
	Check(Cloud_Shadow_Strength(true, true, true, 0.62f, 0.0f, false, 0.8f) == 0.0f, "clear sky: no shadows");
	Check(Cloud_Shadow_Strength(true, true, true, 0.0f, 0.4f, false, 0.8f) == 0.0f, "strength 0: no shadows");
	Check(Cloud_Shadow_Strength(true, true, true, 0.62f, 0.4f, false, 0.0f) == 0.0f, "black sun: no shadows");
	const float shadow_night = Cloud_Shadow_Strength(true, true, true, 0.62f, 0.4f, true, 0.8f);
	Check(shadow_night > 0.0f && shadow_night < shadow_day, "night: weaker shadows");
	Check(Cloud_Shadow_Strength(true, true, true, 0.62f, 1.0f, false, 0.8f) < shadow_day, "closed cover: weaker shadows");
	Check(Ground_Wetness(true, 0.5f) == 0.5f, "wet ground: the level's wetness");
	Check(Ground_Wetness(true, 3.0f) == 1.0f, "wetness clamped to 1");
	Check(Ground_Wetness(true, -1.0f) == 0.0f, "wetness clamped to 0");
	Check(Ground_Wetness(false, 0.5f) == 0.0f, "wet ground off: dry");
	Check(Weather_Pass_Draws(shadow_day, 0.0f), "shadows alone: the weather pass draws");
	Check(Weather_Pass_Draws(0.0f, 0.5f), "wet ground alone: the weather pass draws");
	Check(!Weather_Pass_Draws(0.0f, 0.0f), "neither: the weather pass draws nothing");

	// The sky's steps through the cloud layer start at a per-pixel offset from the blue noise tile, over a whole step
	// (sky_clouds.glsl). With a fifth of a step from interleaved gradient noise the nine steps showed as stacked copies of
	// each cloud's edge: horizontal streaks under the clouds.
	const std::vector<uint8_t> blue = Cloud_Blue_Texels();
	Check(blue.size() == size_t(BLUE_NOISE_SIZE) * BLUE_NOISE_SIZE * 4, "blue noise picture: 64 x 64 BGRA");
	bool same = true;
	for (size_t i = 0; i < blue.size(); i += 4) {
		same = same && blue[i] == Blue_Noise_Tile()[i / 4] && blue[i + 1] == blue[i] && blue[i + 2] == blue[i] && blue[i + 3] == blue[i];
	}
	Check(same, "blue noise picture: the smoke's tile in every channel");
	float lowest = 1.0f, highest = 0.0f;
	for (size_t i = 0; i < blue.size(); i += 4) {
		const float start = Cloud_March_Start(blue[i], 0.0f);
		lowest = std::min(lowest, start);
		highest = std::max(highest, start);
	}
	Check(lowest < 0.01f && highest > 0.99f, "march start: spread over the whole step");
	Check(CLOUD_MARCH_JITTER == 1.0f, "march start: a whole step of jitter");
	bool in_step = true;
	for (int frame = 0; frame < 64; ++frame) {
		const float start = Cloud_March_Start(200, float(frame));
		in_step = in_step && start >= 0.0f && start < 1.0f;
	}
	Check(in_step, "march start: within the step on every frame");
	Check(std::fabs(Cloud_March_Start(200, 1.0f) - Cloud_March_Start(200, 0.0f)) > 0.3f, "march start: moves on every frame (temporal upscaler)");

	if (Failures == 0) {
		std::cout << "All clouds tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
