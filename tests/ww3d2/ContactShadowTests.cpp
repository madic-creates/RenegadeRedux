// Screen-space contact shadows without RT sun shadows (vk_contact_shadows.h): when the pass runs, the march toward the sun,
// the hit test against the depth buffer and the darkening with its gates (sun height, facing, shadow map, roof).

#include "vk_contact_shadows.h"
#include "vk_rt_defaults.h"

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

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// RT sun shadows already give contact shadows; the pass works on the HDR float image in place.
	Check(Contact_Shadows_Active(true, false, true), "on without RT sun shadows, with HDR");
	Check(!Contact_Shadows_Active(true, true, true), "off while RT sun shadows run");
	Check(!Contact_Shadows_Active(false, false, true), "off when the option is off");
	Check(!Contact_Shadows_Active(true, false, false), "off without HDR");

	// Sun height: none below the horizon, full once the sun stands clear of it.
	Check(Contact_Sun_Weight(-0.2f) == 0.0f, "sun below the horizon: no contact shadows");
	Check(Contact_Sun_Weight(0.0f) == 0.0f, "sun on the horizon: none");
	Check(Contact_Sun_Weight(CONTACT_SUN_LOW) == 0.0f, "weight 0 at CONTACT_SUN_LOW");
	Check(Contact_Sun_Weight(CONTACT_SUN_HIGH) == 1.0f, "weight 1 at CONTACT_SUN_HIGH");
	Check(Contact_Sun_Weight(1.0f) == 1.0f, "sun overhead: full");
	const float mid = Contact_Sun_Weight(0.5f * (CONTACT_SUN_LOW + CONTACT_SUN_HIGH));
	Check(mid > 0.0f && mid < 1.0f, "weight between 0 and 1 in the fade");

	// World direction into view space: D3D row vectors (v_view = v_world x M, upper 3 x 3), normalised.
	{
		// View looking along world +y with world z up: view x = world x, view y = world z, view z = -world y (right-handed).
		const float view[16] = {
			1.0f, 0.0f, 0.0f, 0.0f,
			0.0f, 0.0f, -1.0f, 0.0f,
			0.0f, 1.0f, 0.0f, 0.0f,
			5.0f, 6.0f, 7.0f, 1.0f,
		};
		const float toward_sun[3] = { 0.0f, 0.0f, 2.0f };
		float out[3] = {};
		Check(Contact_View_Direction(view, toward_sun, out), "a valid direction transforms");
		Check(Near(out[0], 0.0f) && Near(out[1], 1.0f) && Near(out[2], 0.0f), "world up becomes view up, normalised, translation ignored");
		const float behind[3] = { 0.0f, 1.0f, 0.0f };
		Check(Contact_View_Direction(view, behind, out) && Near(out[2], -1.0f), "world +y is in front: view z -1");
		const float zero[3] = { 0.0f, 0.0f, 0.0f };
		Check(!Contact_View_Direction(view, zero, out), "a zero direction is rejected");
	}

	// Steps: spread over the whole ray, the jitter moves them within one step, never past the end.
	Check(Near(Contact_Step_Fraction(0, 16, 0.0f), 1.0f / 16.0f), "first step at 1 / steps without jitter");
	Check(Near(Contact_Step_Fraction(15, 16, 0.0f), 1.0f), "last step at the ray's end without jitter");
	Check(Near(Contact_Step_Fraction(0, 16, 0.5f), 0.5f / 16.0f), "jitter 0.5 moves the first step half a step back");
	Check(Contact_Step_Fraction(15, 16, 0.999f) > 0.9f && Contact_Step_Fraction(15, 16, 0.999f) <= 1.0f, "jittered last step stays on the ray");
	for (int i = 1; i < 16; ++i) {
		Check(Contact_Step_Fraction(i, 16, 0.3f) > Contact_Step_Fraction(i - 1, 16, 0.3f), "steps grow along the ray");
	}

	// Hit test: the scene surface at the ray point's pixel lies in front of the ray point (closer to the camera) by more
	// than the bias and less than the thickness. Behind it, or far in front (a wall far ahead of a soldier), no hit.
	const float thickness = Contact_Thickness(10.0f);
	Check(thickness >= CONTACT_THICKNESS && thickness <= CONTACT_THICKNESS * 2.0f, "thickness grows a little with distance");
	Check(Contact_Hit(10.0f, 10.2f, thickness) == 0.0f, "scene behind the ray point: no hit");
	Check(Contact_Hit(10.0f, 10.0f, thickness) == 0.0f, "scene at the ray point: no hit (the receiver itself)");
	Check(Contact_Hit(10.1f, 10.0f, thickness) == 1.0f, "scene 10 cm in front of the ray point: hit");
	Check(Contact_Hit(10.0f + thickness * 3.0f, 10.0f, thickness) == 0.0f, "scene far in front: thinner than that, no hit");
	const float edge = Contact_Hit(10.0f + thickness * 1.25f, 10.0f, thickness);
	Check(edge > 0.0f && edge < 1.0f, "the far end of the thickness fades, no hard cut-off");

	// Later hits shadow less (a soft end of the shadow instead of a hard line at the ray length).
	Check(Near(Contact_Hit_Weight(0.0f), 1.0f), "a hit at the start counts fully");
	Check(Contact_Hit_Weight(0.5f) < 1.0f && Contact_Hit_Weight(0.5f) > Contact_Hit_Weight(0.9f), "hit weight falls along the ray");
	Check(Contact_Hit_Weight(1.0f) > 0.0f, "a hit at the end still counts");

	// Distance: full up close, none beyond CONTACT_FADE_END; nothing in front of the near fade (weapon, own body).
	Check(Contact_Distance_Fade(0.3f) == 0.0f, "none in front of the near fade");
	Check(Contact_Distance_Fade(5.0f) == 1.0f, "full at 5 m");
	Check(Contact_Distance_Fade(CONTACT_FADE_END + 1.0f) == 0.0f, "none past the far fade");
	const float far_mid = Contact_Distance_Fade(0.5f * (CONTACT_FADE_START + CONTACT_FADE_END));
	Check(far_mid > 0.0f && far_mid < 1.0f, "fades out between start and end");

	// Facing: surfaces turned away from the sun are not sunlit anyway; no contact shadow there.
	Check(Contact_Facing(-0.5f) == 0.0f, "facing away from the sun: none");
	Check(Contact_Facing(0.0f) == 0.0f, "grazing: none");
	Check(Contact_Facing(1.0f) == 1.0f, "facing the sun: full");

	// Darkening: as the sun shadows (RT_SHADOW_STRENGTH, floor RT_SHADOW_FLOOR). Where the shadow map already shades the
	// pixel (visible 0) or the roof layer says indoors (outdoor 0), nothing more: no double shadow, no sun indoors.
	Check(Contact_Factor(0.0f, 1.0f, 1.0f, CONTACT_STRENGTH) == 1.0f, "no occlusion: unchanged");
	Check(Near(Contact_Factor(1.0f, 1.0f, 1.0f, CONTACT_STRENGTH), std::max(1.0f - CONTACT_STRENGTH, RT_SHADOW_FLOOR)), "full occlusion: the sun shadow's darkening");
	Check(Contact_Factor(1.0f, 0.0f, 1.0f, CONTACT_STRENGTH) == 1.0f, "already in the shadow map's shadow: unchanged");
	Check(Contact_Factor(1.0f, 1.0f, 0.0f, CONTACT_STRENGTH) == 1.0f, "under a roof: unchanged");
	Check(Contact_Factor(1.0f, 1.0f, 1.0f, 4.0f) == RT_SHADOW_FLOOR, "the readability floor holds for any strength");
	const float half = Contact_Factor(1.0f, 0.5f, 1.0f, CONTACT_STRENGTH);
	Check(half > Contact_Factor(1.0f, 1.0f, 1.0f, CONTACT_STRENGTH) && half < 1.0f, "half in the map's shadow: half the darkening");
	Check(CONTACT_STRENGTH == RT_SHADOW_STRENGTH, "same strength as the sun shadows");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "contact shadow tests passed\n";
	return 0;
}
