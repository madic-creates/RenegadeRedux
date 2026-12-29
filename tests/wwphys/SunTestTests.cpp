// Which points PhysClass::Update_Sun_Status casts sun rays from (sun_test.h).

#include "sun_test.h"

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
	// Without ray traced shadows nothing removes the sun per pixel, so the original centre test decides alone.
	Check(Sun_Test_For(false, false) == SunTest::CENTRE, "no RT shadows: centre test");
	Check(Sun_Test_For(false, true) == SunTest::CENTRE, "no RT shadows, centre only: centre test");

	// With ray traced shadows a world object keeps the sun while any corner of its box sees it; the RT pass removes it per pixel.
	Check(Sun_Test_For(true, false) == SunTest::CENTRE_OR_CORNERS, "RT shadows: centre or corners");

	// The first-person weapon has its own projection and no world position in the RT pass, so nothing would remove the sun
	// again: it must use the centre test even with RT shadows, or it lights up in a building's shade.
	Check(Sun_Test_For(true, true) == SunTest::CENTRE, "RT shadows, centre only (view model): centre test");

	// View model shadows (ViewModelShadows, 2026-12-29): the RT pass and the shadow maps shade the weapon per pixel, so it keeps
	// the sun while any corner of its box sees it, like a vehicle. Without per-pixel shadows (RT shadows and shadow maps off)
	// nothing would remove the sun, so the centre test stays.
	Check(Sun_Test_For(true, true, true) == SunTest::CENTRE_OR_CORNERS, "view model shadows: centre or corners");
	Check(Sun_Test_For(false, true, true) == SunTest::CENTRE, "view model shadows without per-pixel shadows: centre test");
	Check(Sun_Test_For(true, true, false) == SunTest::CENTRE, "view model shadows off: centre test");
	Check(Sun_Test_For(true, false, true) == SunTest::CENTRE_OR_CORNERS, "world object: unchanged by the option");

	// View model sun fade: the share of the sun moves linearly toward the test's verdict over the fade time.
	Check(Sun_Fade_Step(0.0f, true, 125, 250) == 0.5f, "half the fade time: half the sun");
	Check(Sun_Fade_Step(1.0f, false, 125, 250) == 0.5f, "half the fade time out: half the sun");
	Check(Sun_Fade_Step(0.5f, true, 1000, 250) == 1.0f, "a long pause ends at full sun, no overshoot");
	Check(Sun_Fade_Step(0.5f, false, 1000, 250) == 0.0f, "a long pause ends at no sun, no undershoot");
	Check(Sun_Fade_Step(0.3f, true, 0, 250) == 0.3f, "no time passed: unchanged");
	Check(Sun_Fade_Step(0.0f, true, 1, 0) == 1.0f, "fade time 0 (switched off): snaps like the original");
	Check(Sun_Fade_Step(1.0f, false, 0, 0) == 0.0f, "fade time 0, no time passed: snaps too");
	{
		// Four frames of 16 ms climb steadily, none jumps by more than its share of the fade.
		float share = 0.0f;
		for (int i = 0; i < 4; ++i) {
			const float next = Sun_Fade_Step(share, true, 16, 250);
			Check(next > share && next - share <= 16.0f / 250.0f + 1e-6f, "steady climb per frame");
			share = next;
		}
	}

	// The light follows a smoothstep of the share: ends unchanged, middle unchanged, gentle at both ends.
	Check(Sun_Fade_Light(0.0f) == 0.0f, "no share: no sun light");
	Check(Sun_Fade_Light(1.0f) == 1.0f, "full share: full sun light");
	Check(Sun_Fade_Light(0.5f) == 0.5f, "half share: half sun light");
	Check(Sun_Fade_Light(0.1f) < 0.1f && Sun_Fade_Light(0.9f) > 0.9f, "gentle start and end");
	Check(Sun_Fade_Light(-1.0f) == 0.0f && Sun_Fade_Light(2.0f) == 1.0f, "clamped");

	if (Failures == 0) {
		std::cout << "sun test: all checks passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
