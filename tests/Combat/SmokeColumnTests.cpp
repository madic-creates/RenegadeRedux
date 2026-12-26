// The lingering smoke column of heavy explosions (smoke_column.h): none for small blasts, short-lived, rising,
// capped at three; the feed stops early so the base clears.

#include "smoke_column.h"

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
	SmokeColumn c = {};

	// Small explosions (bullets, grenades, light rockets): none.
	Check(!Smoke_Column_For(0.0f, &c), "Smoke_Column_For(0) == false");
	Check(!Smoke_Column_For(2.0f, &c), "Smoke_Column_For(2) == false");
	Check(!Smoke_Column_For(3.99f, &c), "Smoke_Column_For(3.99) == false");
	Check(!Smoke_Column_For(8.0f, nullptr), "Smoke_Column_For(8, nullptr) == false");

	// Heavy explosions: a column that rises and lives at most SMOKE_COLUMN_LIFE_MAX.
	Check(Smoke_Column_For(8.0f, &c), "Smoke_Column_For(8) == true");
	Check(c.life_s > 0.0f && c.life_s <= SMOKE_COLUMN_LIFE_MAX, "life within (0, SMOKE_COLUMN_LIFE_MAX]");
	Check(c.rise_mps > 0.0f, "rise_mps > 0");
	Check(c.radius_m > 0.0f, "radius_m > 0");
	Check(c.darkness > 0.0f && c.darkness <= 1.0f, "darkness in (0, 1]");
	Check(SMOKE_COLUMNS_MAX == 3, "SMOKE_COLUMNS_MAX == 3");
	Check(SMOKE_COLUMN_LIFE_MAX == 12.0f, "SMOKE_COLUMN_LIFE_MAX == 12");

	// Bigger blasts: never smaller, never shorter; still capped.
	SmokeColumn last = {};
	Smoke_Column_For(SMOKE_COLUMN_MIN_RADIUS, &last);
	for (float r = SMOKE_COLUMN_MIN_RADIUS; r <= 200.0f; r += 0.5f) {
		SmokeColumn now = {};
		Check(Smoke_Column_For(r, &now), "heavy blast has a column");
		Check(now.life_s >= last.life_s && now.radius_m >= last.radius_m, "life and radius monotonic");
		Check(now.life_s <= SMOKE_COLUMN_LIFE_MAX, "life capped");
		Check(now.radius_m <= SMOKE_COLUMN_RADIUS_MAX, "radius capped");
		last = now;
	}

	// Readability: the feed stops after 2 s (the base thins out and the column lifts off), and the particles
	// live out the rest of the column's life.
	Smoke_Column_For(8.0f, &c);
	Check(Smoke_Column_Feed_Seconds(c) <= 2.0f && Smoke_Column_Feed_Seconds(c) > 0.0f, "feed in (0, 2] s");
	Check(Smoke_Column_Particle_Life(c) > 0.0f, "particle life > 0");
	Check(Smoke_Column_Feed_Seconds(c) + Smoke_Column_Particle_Life(c) <= c.life_s + 1e-4f, "feed + particle life <= column life");

	// The column cap: a new column takes a free slot, else replaces the oldest.
	float born[SMOKE_COLUMNS_MAX] = { 5.0f, 2.0f, 9.0f };
	bool live[SMOKE_COLUMNS_MAX] = { true, true, true };
	Check(Smoke_Column_Slot(born, live) == 1, "all live: the oldest slot");
	live[2] = false;
	Check(Smoke_Column_Slot(born, live) == 2, "a free slot first");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "smoke column tests passed\n";
	return 0;
}
