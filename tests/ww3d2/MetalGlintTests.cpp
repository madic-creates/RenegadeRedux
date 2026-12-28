// Glinting bare metal at fresh bullet holes (rhi_metal_glint.h): where it shows, how long, how strong, the switch.

#include "rhi_metal_glint.h"
#include "rhi_enhancements.h"
#include "rhi_live_options.h"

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

} // namespace

int main()
{
	// Fresh holes shine, old ones are dull.
	Check(Metal_Glint_Freshness(0.0f) == 1.0f, "a new hole: full shine");
	Check(Metal_Glint_Freshness(METAL_GLINT_FRESH) == 1.0f, "still full at the end of the fresh time");
	Check(Metal_Glint_Freshness(METAL_GLINT_DULL) == 0.0f, "gone once dull");
	Check(Metal_Glint_Freshness(1000.0f) == 0.0f, "and stays gone");
	Check(Metal_Glint_Freshness(60.0f) > Metal_Glint_Freshness(100.0f), "it fades with age");
	Check(METAL_GLINT_DULL < 300.0f, "dull before the hole itself fades (HOLE_LIFE 300 s)");

	// Only the bare ring of the metal picture: not the paint, not the hole.
	Check(Metal_Glint_Bare(1.42f / 2.0f, 1.0f) > 0.95f, "bare metal (factor 1.42)");
	Check(Metal_Glint_Bare(0.78f / 2.0f, 1.0f) == 0.0f, "paint around it (0.78)");
	Check(Metal_Glint_Bare(0.10f / 2.0f, 1.0f) == 0.0f, "the hole (0.10)");
	Check(Metal_Glint_Bare(1.42f / 2.0f, 0.0f) == 0.0f, "nothing outside the picture's cover");

	// The light: a sheen from every side, a clear highlight toward the light, none of it in the dark.
	const float side = Metal_Glint_Light(0.3f, 1.0f), mirror = Metal_Glint_Light(1.0f, 1.0f), away = Metal_Glint_Light(1.0f, -0.5f);
	Check(side >= METAL_GLINT_SHEEN * 0.99f, "sheen seen from the side");
	Check(mirror > side + 2.0f, "a strong highlight where the light is mirrored into the eye");
	Check(away < side && away > 0.0f, "a little sheen when the light is behind the surface");

	// Clearly visible: bare metal (1.42) at full strength in the highlight reaches the top of the multiply.
	const float gain = Metal_Glint_Gain(1.0f, 1.0f, 1.0f, mirror);
	Check(1.42f * gain >= METAL_GLINT_MAX_GAIN, "the highlight saturates the multiply");
	Check(1.42f * Metal_Glint_Gain(1.0f, 1.0f, 1.0f, side) > 1.42f * 1.5f, "the sheen alone brightens bare metal by half");
	Check(Metal_Glint_Gain(0.0f, 1.0f, 1.0f, mirror) == 1.0f, "off: the mark as before");
	Check(Metal_Glint_Gain(1.0f, 0.0f, 1.0f, mirror) == 1.0f, "paint: as before");
	Check(Metal_Glint_Gain(1.0f, 1.0f, 0.0f, mirror) == 1.0f, "an old hole: as before");
	Check(METAL_GLINT_MAX_GAIN > 2.0f, "brighter than any other mark may make its surface");

	// The strength the device sends.
	Check(Metal_Glint_Strength(false, 1.0f) == 0.0f, "off");
	Check(Metal_Glint_Strength(true, 1.0f) == 1.0f, "default");
	Check(Metal_Glint_Strength(true, 0.5f) == 0.5f, "weaker");
	Check(Metal_Glint_Strength(true, 99.0f) == METAL_GLINT_MAX_STRENGTH, "bounded");
	Check(Metal_Glint_Strength(true, -1.0f) == 0.0f, "negative: off");
	Check(Metal_Glint_Strength(true, std::nanf("")) == 0.0f, "not a number: off");

	// The option row: on by default, live, no ray queries.
	const RhiEnhancementInfo &info = Rhi_Enhancement_Info(RhiEnhancement::METAL_GLINT);
	Check(std::strcmp(info.ini_key, "MetalGlint") == 0, "INI key");
	Check(std::strcmp(info.flag, "--metal-glint") == 0, "flag");
	Check(info.env != nullptr && std::strcmp(info.env, "OPENW3D_METAL_GLINT") == 0, "environment variable");
	Check(info.default_on && !info.needs_ray_query && !info.restart, "on by default, any GPU, live");
	Check(Live_Enhancement_Rebuild(RhiEnhancement::METAL_GLINT) == 0, "read by the trace pass every frame: nothing rebuilt");

	if (Failures == 0) {
		std::cout << "metal glint tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
