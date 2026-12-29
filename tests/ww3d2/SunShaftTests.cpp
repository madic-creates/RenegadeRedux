// Screen-space sun shafts (vk_sun_shafts.h): when the pass runs, where the sun sits on the screen, its weight and tint.

#include "vk_sun_shafts.h"

#include <cmath>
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

// A camera at the origin looking along world +y, z up, x right, 90 degree field of view: clip = (x, z, ., y).
void Camera(float m[4][4])
{
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 4; ++j) {
			m[i][j] = 0.0f;
		}
	}
	m[0][0] = 1.0f;		// x -> clip x
	m[2][1] = 1.0f;		// z -> clip y
	m[1][2] = 1.0f;		// y -> clip z
	m[1][3] = 1.0f;		// y -> clip w
	m[3][2] = -0.1f;
}

void Unit(float x, float y, float z, float out[3])
{
	const float length = std::sqrt(x * x + y * y + z * z);
	out[0] = x / length;
	out[1] = y / length;
	out[2] = z / length;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Volumetric fog draws the real shafts: never both.
	Check(Sun_Shafts_Active(true, false), "shafts on without fog");
	Check(!Sun_Shafts_Active(true, true), "no shafts while volumetric fog runs");
	Check(!Sun_Shafts_Active(false, false), "shafts off by the option");
	Check(!Sun_Shafts_Active(false, true), "shafts off by the option, fog on");

	float m[4][4];
	Camera(m);
	float sun[3], uv[2];

	// Straight ahead: the screen centre.
	Unit(0.0f, 1.0f, 0.0f, sun);
	Check(Sun_Shaft_Screen(m, sun, uv), "sun ahead is on screen");
	Check(std::fabs(uv[0] - 0.5f) < 1e-5f && std::fabs(uv[1] - 0.5f) < 1e-5f, "sun ahead: screen centre");
	// A little up and to the right: above and right of the centre (uv y grows downward).
	Unit(0.2f, 1.0f, 0.1f, sun);
	Check(Sun_Shaft_Screen(m, sun, uv), "sun up right on screen");
	Check(uv[0] > 0.5f && uv[1] < 0.5f, "sun up right: right of and above the centre");
	Check(std::fabs(uv[0] - 0.6f) < 1e-4f && std::fabs(uv[1] - 0.45f) < 1e-4f, "sun up right: projected place");
	// Behind the camera or exactly at the side: not on screen.
	Unit(0.0f, -1.0f, 0.1f, sun);
	Check(!Sun_Shaft_Screen(m, sun, uv), "sun behind: not on screen");
	Unit(1.0f, 0.0f, 0.1f, sun);
	Check(!Sun_Shaft_Screen(m, sun, uv), "sun at the side: not on screen");

	// Screen fade: full on screen, falling off past the edge, none far out.
	{
		const float centre[2] = { 0.5f, 0.5f }, corner[2] = { 0.0f, 1.0f };
		const float near_out[2] = { 1.1f, 0.5f }, far_out[2] = { 1.0f + SUN_SHAFT_OFFSCREEN_FADE + 0.01f, 0.5f };
		const float above[2] = { 0.5f, -0.2f };
		Check(Sun_Shaft_Screen_Fade(centre) == 1.0f, "on screen: full weight");
		Check(Sun_Shaft_Screen_Fade(corner) == 1.0f, "screen corner: full weight");
		Check(Sun_Shaft_Screen_Fade(near_out) > 0.0f && Sun_Shaft_Screen_Fade(near_out) < 1.0f, "just past the edge: partial");
		Check(Sun_Shaft_Screen_Fade(above) < Sun_Shaft_Screen_Fade(near_out), "further out: weaker");
		Check(Sun_Shaft_Screen_Fade(far_out) == 0.0f, "far off screen: none");
	}

	// Height fade: none below the horizon, full a little above it, none at night.
	Check(Sun_Shaft_Height_Fade(-0.1f, false) == 0.0f, "sun below the horizon: none");
	Check(Sun_Shaft_Height_Fade(0.1f, false) == 1.0f, "sun above the horizon: full");
	Check(Sun_Shaft_Height_Fade(0.9f, false) == 1.0f, "high sun: full");
	Check(Sun_Shaft_Height_Fade(0.02f, false) > 0.0f && Sun_Shaft_Height_Fade(0.02f, false) < 1.0f, "at the horizon: fading");
	Check(Sun_Shaft_Height_Fade(0.3f, true) == 0.0f, "night: none");

	// Frame weight.
	Unit(0.2f, 1.0f, 0.1f, sun);
	Check(Sun_Shaft_Weight(m, sun, false, uv) == 1.0f, "low sun in view: full weight");
	Check(Sun_Shaft_Weight(m, sun, true, uv) == 0.0f, "night: skipped");
	Unit(0.0f, -1.0f, 0.1f, sun);
	Check(Sun_Shaft_Weight(m, sun, false, uv) == 0.0f, "sun behind: skipped");
	Unit(3.0f, 1.0f, 0.2f, sun);		// clip x / w = 3: uv x = 2, far past the right edge
	Check(Sun_Shaft_Weight(m, sun, false, uv) == 0.0f, "sun far off to the side: skipped");
	Unit(0.2f, 1.0f, -0.1f, sun);
	Check(Sun_Shaft_Weight(m, sun, false, uv) == 0.0f, "sun under the horizon in view: skipped");

	// Tint: the sun's hue at unit brightness, warmer when low.
	{
		const float orange[3] = { 0.9f, 0.55f, 0.25f }, white[3] = { 1.0f, 1.0f, 1.0f }, black[3] = { 0.0f, 0.0f, 0.0f };
		float t[3], high[3], low[3], none[3];
		Sun_Shaft_Tint(orange, 0.6f, t);
		Check(std::fabs(t[0] - 1.0f) < 1e-5f && t[1] < t[0] && t[2] < t[1], "orange sun: orange tint at unit peak");
		Sun_Shaft_Tint(white, 0.8f, high);
		Sun_Shaft_Tint(white, 0.05f, low);
		Check(high[0] == high[1] && high[1] == high[2], "high white sun: white");
		Check(low[0] - low[2] > high[0] - high[2], "low sun warmer than high sun");
		Sun_Shaft_Tint(black, 0.3f, none);
		Check(none[0] > 0.5f && none[2] > 0.3f, "no sun colour: warm white, not black");
		for (float c : low) {
			Check(c >= 0.0f && c <= 1.0f, "tint in range");
		}
	}

	// Constants sane.
	Check(SUN_SHAFT_SAMPLES >= 16 && SUN_SHAFT_SAMPLES <= 64, "sample count");
	Check(SUN_SHAFT_DECAY > 0.8f && SUN_SHAFT_DECAY < 1.0f, "decay");
	Check(SUN_SHAFT_STRENGTH > 0.0f && SUN_SHAFT_MAX_ADD > 0.0f, "strength and clamp");

	if (Failures == 0) {
		std::cout << "All sun shaft tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
