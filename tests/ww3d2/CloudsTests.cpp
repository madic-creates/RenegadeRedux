// Sun-lit clouds (vk_clouds.h): when they are drawn, and the colours of their lit and shaded sides.

#include "vk_clouds.h"

#include <iostream>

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

	// Night: sparser clouds; by day the level's cover is kept.
	Check(Cloud_Cover(0.6f, false) == 0.6f, "day: cover kept");
	Check(Cloud_Cover(0.6f, true) < 0.6f, "night: sparser");
	Check(Cloud_Cover(0.0f, true) == 0.0f, "night: no cloud stays no cloud");

	if (Failures == 0) {
		std::cout << "All clouds tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
