// Explosion light size, brightness and life by damage radius (transientlights_scale.h): small and medium blasts keep
// today's light, heavy ones light a larger area, brighter, both capped.

#include "transientlights_scale.h"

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

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

} // namespace

int main()
{
	// Small and medium blasts: today's clamp(r * 3, 8, 30).
	Check(Near(Explosion_Light_Radius(1.0f), 8.0f, 1e-5f), "Explosion_Light_Radius(1) == 8");
	Check(Near(Explosion_Light_Radius(5.0f), 15.0f, 1e-5f), "Explosion_Light_Radius(5) == 15");
	Check(Near(Explosion_Light_Radius(10.0f), 30.0f, 1e-5f), "Explosion_Light_Radius(10) == 30");
	Check(Near(Explosion_Light_Radius(0.0f), 8.0f, 1e-5f), "Explosion_Light_Radius(0) == 8");
	// Heavy blasts reach further, up to EXPLOSION_LIGHT_MAX_RADIUS.
	Check(EXPLOSION_LIGHT_MAX_RADIUS == 45.0f, "EXPLOSION_LIGHT_MAX_RADIUS is 45");
	Check(Explosion_Light_Radius(15.0f) > 30.0f, "Explosion_Light_Radius(15) > 30");
	Check(Explosion_Light_Radius(15.0f) <= 45.0f, "Explosion_Light_Radius(15) <= 45");
	Check(Near(Explosion_Light_Radius(1000.0f), 45.0f, 1e-5f), "Explosion_Light_Radius(1000) == 45");

	// Brightness: 1 for small blasts, capped for heavy ones.
	Check(EXPLOSION_LIGHT_MAX_GAIN == 2.5f, "EXPLOSION_LIGHT_MAX_GAIN is 2.5");
	Check(Near(Explosion_Light_Gain(1.0f), 1.0f, 1e-6f), "Explosion_Light_Gain(1) == 1");
	Check(Explosion_Light_Gain(100.0f) <= 2.5f, "Explosion_Light_Gain(100) <= 2.5");
	Check(Near(Explosion_Light_Gain(100.0f), 2.5f, 1e-5f), "Explosion_Light_Gain(100) reaches the cap");
	Check(Explosion_Light_Gain(10.0f) > 1.5f, "Explosion_Light_Gain(10) clearly brighter");

	// Life: today's 0.35 + min(r, 10) * 0.04.
	Check(Near(Explosion_Light_Life(0.0f), 0.35f, 1e-6f), "Explosion_Light_Life(0) == 0.35");
	Check(Near(Explosion_Light_Life(5.0f), 0.55f, 1e-6f), "Explosion_Light_Life(5) == 0.55");
	Check(Near(Explosion_Light_Life(50.0f), 0.75f, 1e-6f), "Explosion_Light_Life(50) == 0.75");

	// Height above the ground point: small blasts keep 0.6 m, heavy ones sit in the fireball (up to 4 m) so the light
	// reaches the ground around them at a useful angle.
	Check(EXPLOSION_LIGHT_MAX_HEIGHT == 4.0f, "EXPLOSION_LIGHT_MAX_HEIGHT is 4");
	Check(Near(Explosion_Light_Height(1.0f), 0.6f, 1e-6f), "Explosion_Light_Height(1) == 0.6");
	Check(Near(Explosion_Light_Height(4.0f), 0.6f, 1e-6f), "Explosion_Light_Height(4) == 0.6");
	Check(Explosion_Light_Height(8.0f) > 1.5f, "Explosion_Light_Height(8) clearly higher");
	Check(Near(Explosion_Light_Height(100.0f), 4.0f, 1e-5f), "Explosion_Light_Height(100) == 4");
	Check(Near(Explosion_Light_Height(std::nanf("")), 0.6f, 1e-6f), "Explosion_Light_Height(NaN) == 0.6");

	// Monotonic in the damage radius; NaN and negative radii behave like 0.
	bool monotonic = true;
	float radius = 0.0f, gain = 0.0f, life = 0.0f, height = 0.0f;
	for (float r = 0.0f; r <= 60.0f; r += 0.25f) {
		monotonic = monotonic && Explosion_Light_Radius(r) >= radius && Explosion_Light_Gain(r) >= gain && Explosion_Light_Life(r) >= life
			&& Explosion_Light_Height(r) >= height;
		height = Explosion_Light_Height(r);
		radius = Explosion_Light_Radius(r);
		gain = Explosion_Light_Gain(r);
		life = Explosion_Light_Life(r);
	}
	Check(monotonic, "radius, gain, life and height never fall as the damage radius grows");
	Check(Near(Explosion_Light_Radius(-3.0f), 8.0f, 1e-5f) && Near(Explosion_Light_Gain(-3.0f), 1.0f, 1e-6f), "negative radius as 0");
	Check(Near(Explosion_Light_Radius(std::nanf("")), 8.0f, 1e-5f) && Near(Explosion_Light_Gain(std::nanf("")), 1.0f, 1e-6f)
		&& Near(Explosion_Light_Life(std::nanf("")), 0.35f, 1e-6f), "NaN radius as 0");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "transient lights scale tests passed\n";
	return 0;
}
