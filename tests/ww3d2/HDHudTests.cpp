// HD HUD pictures (hdtexture_hud.h): the HdHud switch and which folder a texture's replacement comes from.

#include "hdtexture_hud.h"

#include <cstdio>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

int main()
{
	using hdhud::Source;
	using hdhud::Switch;

	// The switch: on by default (the code default of RhiEnhancement::HD_HUD); the INI value is a default, which capture
	// runs count as off; an explicit value (command line, environment, options screen) wins in both.
	{
		Switch s;
		CHECK(s.Is_On());
		s.Set_Default(false);
		CHECK(!s.Is_On());
		s.Set_Default(true);
		CHECK(s.Is_On());
		s.Set_Capture_Mode(true);
		CHECK(!s.Is_On());				// regression captures compare against the original HUD
		s.Set_Enabled(true);
		CHECK(s.Is_On());				// unless switched on explicitly
		s.Set_Default(false);			// a default does not override an explicit value
		CHECK(s.Is_On());
		s.Set_Enabled(false);
		CHECK(!s.Is_On());
		s.Set_Capture_Mode(false);
		CHECK(!s.Is_On());
	}

	// Pick: a world replacement (Data\HD) when the HD textures are on, else the HUD folder (Data\HD\hud) when HD HUD is
	// on, else the original. The two are independent: HD HUD works with the world textures off and the other way round.
	CHECK(hdhud::Pick(true, true, false, false) == Source::WORLD);
	CHECK(hdhud::Pick(true, true, true, true) == Source::WORLD);
	CHECK(hdhud::Pick(false, true, true, true) == Source::HUD);
	CHECK(hdhud::Pick(false, false, true, true) == Source::HUD);
	CHECK(hdhud::Pick(true, false, true, true) == Source::HUD);
	CHECK(hdhud::Pick(false, true, true, false) == Source::NONE);
	CHECK(hdhud::Pick(true, false, false, true) == Source::NONE);
	CHECK(hdhud::Pick(false, false, false, false) == Source::NONE);


	if (Failures == 0) {
		std::printf("hd hud tests passed\n");
	}
	return Failures == 0 ? 0 : 1;
}
