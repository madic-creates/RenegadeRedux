#pragma once

// Which points PhysClass::Update_Sun_Status casts sun rays from to decide whether an object keeps the engine sun. Portable, no
// engine types: the tests use it.

enum class SunTest {
	CENTRE,				// one ray from the centre of the bounding sphere (the original test)
	CENTRE_OR_CORNERS,	// the centre, then the corners of the bounding box until one sees the sun
};

// With ray traced shadows a world object keeps the sun while any corner of its box sees it, because the RT pass removes the sun
// per pixel; one ray from the centre would switch a vehicle half in a building's shadow between sunlit and unlit while it moves.
// centre_only marks objects the RT pass cannot shade (the first-person weapon: own projection, no world position), which would
// otherwise keep the sun in a building's shade with nothing removing it again.
inline SunTest Sun_Test_For(bool ray_traced_shadows, bool centre_only)
{
	return (ray_traced_shadows && !centre_only) ? SunTest::CENTRE_OR_CORNERS : SunTest::CENTRE;
}

// View model sun fade (ViewModelSunFade, 2026-12-29). The first-person weapon cannot be shaded per pixel (own projection), so
// one ray from its centre decides whether it keeps the sun, four times per second. Applied as is, the whole gun snaps between
// sunlit and unlit in one frame as the player crosses a shadow edge. Instead its share of the sun moves toward the test's
// verdict over the fade time (one test interval), and the light follows a smoothstep of that share.
constexpr unsigned VIEW_MODEL_SUN_FADE_MS = 250;

// The share of the sun (0..1) after elapsed_ms toward in_sun; fade_ms 0 snaps like the original test.
inline float Sun_Fade_Step(float share, bool in_sun, unsigned elapsed_ms, unsigned fade_ms)
{
	const float target = in_sun ? 1.0f : 0.0f;
	if (fade_ms == 0) {
		return target;
	}
	const float step = float(elapsed_ms) / float(fade_ms);
	if (share < target) {
		return (share + step < target) ? share + step : target;
	}
	return (share - step > target) ? share - step : target;
}

// The factor on the sun's light for a share: a smoothstep, so the change starts and ends gently.
inline float Sun_Fade_Light(float share)
{
	const float s = share < 0.0f ? 0.0f : (share > 1.0f ? 1.0f : share);
	return s * s * (3.0f - 2.0f * s);
}
