/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** The lingering smoke column of a heavy explosion (blasteffects.cpp, VU-16): a dark column that rises from the blast
** for a few seconds after the fireball and its own short smoke are gone. Portable (no engine headers), so the rules
** have a plain test (tests/Combat/SmokeColumnTests.cpp).
**
** Readability: small blasts get none; the column is fed for 2 s only, so its base clears and it lifts off the ground
** while the soldiers below stay visible; it lives at most 12 s; at most three stand at a time.
*/

#ifndef SMOKE_COLUMN_H
#define SMOKE_COLUMN_H

struct SmokeColumn
{
	float life_s;		// from the blast until the last particle is gone
	float rise_mps;		// how fast the smoke climbs
	float radius_m;		// a particle's radius at birth (it grows to SMOKE_COLUMN_GROWTH times that)
	float darkness;		// 0 light grey .. 1 black
};

constexpr int SMOKE_COLUMNS_MAX = 3;
constexpr float SMOKE_COLUMN_LIFE_MAX = 12.0f;
constexpr float SMOKE_COLUMN_MIN_RADIUS = 4.0f;		// damage radius (m) from which an explosion leaves a column
constexpr float SMOKE_COLUMN_FULL_RADIUS = 12.0f;	// damage radius of the largest column
constexpr float SMOKE_COLUMN_RADIUS_MAX = 1.8f;
constexpr float SMOKE_COLUMN_FEED_S = 2.0f;			// the base is fed this long
constexpr float SMOKE_COLUMN_GROWTH = 2.5f;			// particles end this many times their birth size

// The column of an explosion with this damage radius; false (and *out untouched) below SMOKE_COLUMN_MIN_RADIUS.
inline bool Smoke_Column_For(float damage_radius, SmokeColumn *out)
{
	if (out == nullptr || !(damage_radius >= SMOKE_COLUMN_MIN_RADIUS)) {
		return false;
	}
	float t = (damage_radius - SMOKE_COLUMN_MIN_RADIUS) / (SMOKE_COLUMN_FULL_RADIUS - SMOKE_COLUMN_MIN_RADIUS);
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	out->life_s = 8.0f + 4.0f * t;			// 8 .. 12 s
	out->rise_mps = 2.6f + 1.0f * t;		// tops out at 20 - 30 m; leaves the ground within a second
	out->radius_m = 0.9f + 0.9f * t;		// 0.9 .. 1.8 m
	out->darkness = 0.45f + 0.25f * t;
	return true;
}

inline float Smoke_Column_Feed_Seconds(const SmokeColumn &column)
{
	return column.life_s < SMOKE_COLUMN_FEED_S ? column.life_s * 0.5f : SMOKE_COLUMN_FEED_S;
}

// A particle born at the end of the feed is gone when the column's life ends.
inline float Smoke_Column_Particle_Life(const SmokeColumn &column)
{
	return column.life_s - Smoke_Column_Feed_Seconds(column);
}

// Where a new column goes: a free slot, else the oldest one (it is replaced).
inline int Smoke_Column_Slot(const float (&born)[SMOKE_COLUMNS_MAX], const bool (&live)[SMOKE_COLUMNS_MAX])
{
	int oldest = 0;
	for (int i = 0; i < SMOKE_COLUMNS_MAX; ++i) {
		if (!live[i]) {
			return i;
		}
		if (born[i] < born[oldest]) {
			oldest = i;
		}
	}
	return oldest;
}

#endif
