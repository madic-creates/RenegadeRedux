// Vehicle headlights as spot lights (vk_headlights.h): who lights what (RT dynamic light pass or the screen-space pass),
// the option dropping the beams, and the portable math of headlights.comp (cone, fall-off, albedo estimate, shadow march,
// beam stretch).

#include "vk_headlights.h"
#include "rhi_enhancements.h"

#include <cmath>
#include <cstring>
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

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// The option row: on by default, every GPU, live.
	const RhiEnhancementInfo &row = Rhi_Enhancement_Info(RhiEnhancement::HEADLIGHTS);
	Check(std::strcmp(row.ini_key, "Headlights") == 0, "INI key");
	Check(std::strcmp(row.flag, "--headlights") == 0, "flag");
	Check(row.env != nullptr && std::strcmp(row.env, "OPENW3D_HEADLIGHTS") == 0, "environment override");
	Check(row.default_on, "on by default");
	Check(!row.needs_ray_query, "works without RT");
	Check(!row.restart, "applies live");

	// The pass works in place on the HDR image.
	// The pass works in place on the HDR image; it is there for the beams and for the weapon lights.
	Check(Headlights_Pass_Active(true, true, true), "on with HDR");
	Check(Headlights_Pass_Active(true, false, true), "headlights alone");
	Check(Headlights_Pass_Active(false, true, true), "weapon lights alone");
	Check(!Headlights_Pass_Active(false, false, true), "off when both options are off");
	Check(!Headlights_Pass_Active(true, true, false), "off without HDR");

	// Weapon lights (POINT dynamic lights: muzzle flashes, explosions) work without RT now.
	const RhiEnhancementInfo &weapon = Rhi_Enhancement_Info(RhiEnhancement::DYNAMIC_LIGHTS);
	Check(weapon.default_on, "weapon lights on by default");
	Check(!weapon.needs_ray_query, "weapon lights work without RT");
	// The screen-space pass lights them only when the RT dynamic light pass does not.
	Check(Point_Lights_On_Screen(true, false), "no RT dynamic light pass: flashes on screen");
	Check(!Point_Lights_On_Screen(true, true), "RT lights the flashes: not twice");
	Check(!Point_Lights_On_Screen(false, false), "weapon lights off: none");

	// Which lights win the pass's 16 places: the brightest reaching the camera; far ones fade with the square of the distance.
	const float flash[3] = { 1.2f, 0.85f, 0.45f };
	const float blast[3] = { 2.6f, 1.6f, 0.7f };
	Check(Near(Headlight_Light_Score(flash, 7.0f, 3.0f), Headlight_Light_Score(flash, 7.0f, 6.9f)), "full score within the range");
	Check(Headlight_Light_Score(flash, 7.0f, 14.0f) < Headlight_Light_Score(flash, 7.0f, 7.0f), "weaker out of range");
	Check(Near(Headlight_Light_Score(flash, 7.0f, 14.0f), 0.25f * Headlight_Light_Score(flash, 7.0f, 7.0f)), "inverse square beyond the range");
	Check(Headlight_Light_Score(blast, 7.0f, 3.0f) > Headlight_Light_Score(flash, 7.0f, 3.0f), "brighter wins");

	// Selection: strongest first, at most HEADLIGHT_MAX; beams always march, points only the HEADLIGHT_POINT_SHADOWS strongest.
	{
		const int n = 24;
		float score[n];
		bool point[n];
		for (int i = 0; i < n; ++i) {
			score[i] = float(i + 1);
			point[i] = i != 0;		// one beam, the weakest
		}
		int order[HEADLIGHT_MAX];
		bool shadow[HEADLIGHT_MAX];
		const int kept = Headlight_Select(score, point, n, true, order, shadow);
		Check(kept == HEADLIGHT_MAX, "at most 16");
		Check(order[0] == n - 1 && order[1] == n - 2, "strongest first");
		int marched_points = 0;
		for (int i = 0; i < kept; ++i) {
			marched_points += shadow[i] && point[order[i]] ? 1 : 0;
		}
		Check(marched_points == HEADLIGHT_POINT_SHADOWS, "points: only the strongest march");
		Check(shadow[0] && shadow[HEADLIGHT_POINT_SHADOWS - 1] && !shadow[HEADLIGHT_POINT_SHADOWS], "the first ones march");
		const int few = Headlight_Select(score, point, 3, true, order, shadow);
		Check(few == 3 && order[2] == 0 && shadow[2], "the beam keeps its march");
		Headlight_Select(score, point, 3, false, order, shadow);
		Check(!shadow[0] && !shadow[1] && !shadow[2], "OPENW3D_HEADLIGHT_SHADOWS=0: no march");
		Check(Headlight_Select(score, point, 0, true, order, shadow) == 0, "nothing to light");
	}

	// The flashes' light on the first-person weapon is capped (no strobing in sustained fire); farther surfaces take more.
	Check(Headlight_Point_Cap(0.5f) == HEADLIGHT_POINT_NEAR_MAX, "weapon: the near cap");
	Check(Headlight_Point_Cap(50.0f) == HEADLIGHT_POINT_MAX, "far: the full cap");
	Check(Headlight_Point_Cap(2.5f) > HEADLIGHT_POINT_NEAR_MAX && Headlight_Point_Cap(2.5f) < HEADLIGHT_POINT_MAX, "in between");
	Check(HEADLIGHT_POINT_NEAR_MAX < HEADLIGHT_POINT_MAX, "the weapon gets less");

	// RT dynamic light pass lights the surfaces with shadow rays; otherwise the screen-space pass does.
	Check(Headlight_Surfaces_On_Screen(false), "no RT dynamic light pass: surfaces on screen");
	Check(!Headlight_Surfaces_On_Screen(true), "RT dynamic light pass: not twice");
	// The beam in the air: in every mode (the RT volumetric fog leaves the beams out), off with a strength of 0.
	Check(Headlight_Beam_On_Screen(HEADLIGHT_BEAM), "beam on by default");
	Check(!Headlight_Beam_On_Screen(0.0f), "beam strength 0: none");

	// Option off drops the beams (SPOT dynamic lights) only; flashes stay.
	Check(Headlight_Keep(true, true), "spot kept with the option on");
	Check(!Headlight_Keep(true, false), "spot dropped with the option off");
	Check(Headlight_Keep(false, false), "point lights stay");

	// Cone: full on the axis, none outside the half angle, soft in between (as rt_dynlight.comp).
	const float spot_cos = 0.82f;
	Check(Near(Headlight_Cone(1.0f, spot_cos), 1.0f), "full on the axis");
	Check(Headlight_Cone(spot_cos, spot_cos) == 0.0f, "none at the edge");
	Check(Headlight_Cone(0.5f, spot_cos) == 0.0f, "none outside");
	const float mid = Headlight_Cone(0.5f * (1.0f + spot_cos), spot_cos);
	Check(mid > 0.0f && mid < 1.0f, "soft towards the edge");
	Check(Headlight_Cone(0.95f, spot_cos) > Headlight_Cone(0.9f, spot_cos), "brighter towards the axis");

	// Linear fall-off of the game's range (start = 0.15 x range).
	Check(Headlight_Attenuation(3.0f, 5.7f, 38.0f) == 1.0f, "full near the lamp");
	Check(Headlight_Attenuation(38.0f, 5.7f, 38.0f) == 0.0f, "none at the range");
	Check(Near(Headlight_Attenuation(21.85f, 5.7f, 38.0f), 0.5f), "half way");

	// Light level and albedo: dark nights are clamped (no blown-up colours), the albedo never exceeds 1.
	const float black[3] = { 0.0f, 0.0f, 0.0f };
	const float dim[3] = { 0.3f, 0.3f, 0.3f };
	const float bright[3] = { 1.5f, 1.5f, 1.5f };
	Check(Near(Headlight_Light_Level(black, black), HEADLIGHT_LIGHT_LEVEL_MIN), "black night: the floor");
	Check(Near(Headlight_Light_Level(dim, dim), 0.45f), "ambient + half the sun");
	Check(Near(Headlight_Light_Level(bright, bright), HEADLIGHT_LIGHT_LEVEL_MAX), "day: the ceiling");
	Check(Near(Headlight_Albedo(0.1f, 0.25f), 0.4f), "colour / light level");
	Check(Headlight_Albedo(0.9f, 0.25f) == 1.0f, "albedo at most 1");
	Check(Headlight_Albedo(-0.1f, 0.5f) == 0.0f, "no negative albedo");

	// Shadow march tap: nothing in front, a soldier in front, a far wall behind which the ray passes (thickness).
	Check(Headlight_Shadow_Hit(10.0f, 10.0f) == 0.0f, "the surface itself does not shadow");
	Check(Headlight_Shadow_Hit(10.0f, 9.5f) == 1.0f, "an occluder half a metre in front");
	Check(Headlight_Shadow_Hit(10.0f, 4.0f) == 0.0f, "much nearer: the ray passes behind it");
	Check(Headlight_Shadow_Hit(10.0f, 10.5f) == 0.0f, "the scene behind the ray point");
	Check(Near(Headlight_Shadow_Factor(0.0f), 1.0f), "open: full light");
	Check(Near(Headlight_Shadow_Factor(1.0f), HEADLIGHT_SHADOW_FLOOR), "blocked: the floor");

	// Phase: forward peaked, a probability density (integral over the sphere 1).
	Check(Headlight_Phase(1.0f, HEADLIGHT_BEAM_G) > Headlight_Phase(-1.0f, HEADLIGHT_BEAM_G), "forward peaked");
	{
		double sum = 0.0;
		const int n = 2000;
		for (int i = 0; i < n; ++i) {
			const float mu = -1.0f + 2.0f * (float(i) + 0.5f) / float(n);
			sum += Headlight_Phase(mu, HEADLIGHT_BEAM_G) * 2.0 * 3.14159265 * (2.0 / n);
		}
		Check(std::fabs(sum - 1.0) < 1e-3, "phase integrates to 1");
	}

	// The view ray's stretch inside a light's range.
	{
		const float o[3] = { 0.0f, 0.0f, 0.0f }, d[3] = { 1.0f, 0.0f, 0.0f };
		const float c[3] = { 10.0f, 0.0f, 0.0f };
		float t0 = 0.0f, t1 = 0.0f;
		Check(Headlight_Ray_Sphere(o, d, c, 3.0f, 0.0f, 100.0f, t0, t1) && Near(t0, 7.0f) && Near(t1, 13.0f), "through the sphere");
		Check(Headlight_Ray_Sphere(o, d, c, 3.0f, 0.0f, 9.0f, t0, t1) && Near(t1, 9.0f), "clipped by the surface");
		Check(!Headlight_Ray_Sphere(o, d, c, 3.0f, 0.0f, 6.0f, t0, t1), "the surface before the sphere");
		const float side[3] = { 10.0f, 5.0f, 0.0f };
		Check(!Headlight_Ray_Sphere(o, d, side, 3.0f, 0.0f, 100.0f, t0, t1), "missed");
		const float around[3] = { 1.0f, 0.0f, 0.0f };
		Check(Headlight_Ray_Sphere(o, d, around, 5.0f, HEADLIGHT_BEAM_NEAR, 100.0f, t0, t1) && Near(t0, HEADLIGHT_BEAM_NEAR) && Near(t1, 6.0f),
			"eye inside: from the near limit");
	}

	// The view ray's stretch inside the cone (apex at 0, axis +x, 35 degrees half angle).
	{
		const float apex[3] = { 0.0f, 0.0f, 0.0f }, axis[3] = { 1.0f, 0.0f, 0.0f };
		const float sc = 0.82f;
		const float tan_half = std::sqrt(1.0f - sc * sc) / sc;
		// Across the cone at x = 10: inside where |y| < 10 tan.
		const float o[3] = { 10.0f, -20.0f, 0.0f }, d[3] = { 0.0f, 1.0f, 0.0f };
		float t0 = 0.0f, t1 = 100.0f;
		Check(Headlight_Ray_Cone(o, d, apex, axis, sc, t0, t1) && Near(t0, 20.0f - 10.0f * tan_half, 1e-3f) && Near(t1, 20.0f + 10.0f * tan_half, 1e-3f),
			"across the cone");
		// Along the axis from behind the lamp: inside from the apex on.
		const float back[3] = { -5.0f, 0.0f, 0.0f }, fwd[3] = { 1.0f, 0.0f, 0.0f };
		t0 = 0.0f;
		t1 = 100.0f;
		Check(Headlight_Ray_Cone(back, fwd, apex, axis, sc, t0, t1) && Near(t0, 5.0f, 1e-3f) && Near(t1, 100.0f), "along the axis, from behind");
		// Looking into the lamp from in front: inside until the apex.
		const float front[3] = { 20.0f, 0.0f, 0.0f }, into[3] = { -1.0f, 0.0f, 0.0f };
		t0 = 0.0f;
		t1 = 100.0f;
		Check(Headlight_Ray_Cone(front, into, apex, axis, sc, t0, t1) && Near(t0, 0.0f) && Near(t1, 20.0f, 1e-3f), "into the lamp");
		// Beside the cone, parallel to the axis: never inside.
		const float beside[3] = { 0.0f, 0.0f, 30.0f };
		t0 = 0.0f;
		t1 = 20.0f;
		Check(!Headlight_Ray_Cone(beside, fwd, apex, axis, sc, t0, t1), "parallel beside: outside over the stretch");
		// Behind the lamp only (the backward nappe): nothing.
		const float behind[3] = { -10.0f, -20.0f, 0.0f };
		t0 = 0.0f;
		t1 = 100.0f;
		Check(!Headlight_Ray_Cone(behind, d, apex, axis, sc, t0, t1), "the backward nappe is no light");
		const float xin[3] = { 5.0f, 0.0f, 0.0f }, xout[3] = { -5.0f, 0.0f, 0.0f };
		Check(Headlight_In_Cone(xin, apex, axis, sc) && !Headlight_In_Cone(xout, apex, axis, sc), "in cone");
	}

	{
		// Only a narrow beam shows in the air: a wide landing light would be a ball of fog.
		Check(Headlight_Beam_Shows(0.82f), "vehicle headlight beam in the air");
		Check(!Headlight_Beam_Shows(0.35f) && !Headlight_Beam_Shows(-1.0f), "aircraft lamps: no beam in the air");
		Check(Near(Headlight_Lamp_Strength(HEADLIGHT_LIGHT_LEVEL_MIN), 1.0f) && Near(Headlight_Lamp_Strength(0.7f), 1.0f) &&
			Headlight_Lamp_Strength(HEADLIGHT_LIGHT_LEVEL_MAX) > 2.0f, "aircraft lamps by day: the shade's dark albedo estimate made up for");
	}

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "headlight tests passed\n";
	return 0;
}
