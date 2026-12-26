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

#pragma once

// How many debris chunks an explosion throws (DebrisManager::On_Explosion, docs/DEBRIS.md). Vehicle deaths throw 4 to 8
// as before (DEBRIS_VEHICLE_BASE plus a random 0 - DEBRIS_VEHICLE_EXTRA the caller draws, big tanks 2 more, at most
// DEBRIS_VEHICLE_MAX). Other explosions throw nothing below DEBRIS_HEAVY_RADIUS (bullets, grenades, small shells keep the
// screen clean) and 4 to 8 chunks above it, growing with the damage radius. No game headers: the tests use it
// (tests/Combat/DebrisRulesTests.cpp).

// Chunks alive at once; at the cap the oldest makes room (Spawn_Chunks).
constexpr int DEBRIS_MAX_LIVE = 32;

// Vehicle deaths: base count, random extra on top and the upper limit (with the big-tank bonus).
constexpr int DEBRIS_VEHICLE_BASE = 4;
constexpr int DEBRIS_VEHICLE_EXTRA = 4;
constexpr int DEBRIS_VEHICLE_MAX = 8;

// Other explosions: from this damage radius (metres) on, DEBRIS_HEAVY_MIN chunks, one more every DEBRIS_HEAVY_STEP
// metres, at most DEBRIS_HEAVY_MAX (4 m: 4, 7 m: 6, 10 m and up: 8). Fewer (2 - 4 was tried) do not read in a still.
constexpr float DEBRIS_HEAVY_RADIUS = 4.0f;
constexpr float DEBRIS_HEAVY_STEP = 1.5f;
constexpr int DEBRIS_HEAVY_MIN = 4;
constexpr int DEBRIS_HEAVY_MAX = 8;

// Other explosions throw no wreck of their own, so the chunks must be big and fast enough to read in a still: the
// pieces (0.3 - 1.5 m as modelled) are drawn DEBRIS_HEAVY_CHUNK_SCALE times larger, and the launch speed (outward
// 3 - 8 m/s, upward 5 - 10 m/s at 1.0) is multiplied by Debris_Heavy_Launch, so they leave the fireball, rise above it
// and land a few metres outside it, where they show against terrain and sky.
constexpr float DEBRIS_HEAVY_CHUNK_SCALE = 2.5f;
constexpr float DEBRIS_HEAVY_LAUNCH_MIN = 1.5f;		// up to 6 m
constexpr float DEBRIS_HEAVY_LAUNCH_MAX = 2.0f;		// from 8 m on
constexpr float DEBRIS_HEAVY_LAUNCH_PER_M = 0.25f;

// Launch speed multiplier for a non-vehicle explosion of this damage radius.
inline float Debris_Heavy_Launch(float damage_radius)
{
	float launch = damage_radius * DEBRIS_HEAVY_LAUNCH_PER_M;
	if (!(launch >= DEBRIS_HEAVY_LAUNCH_MIN)) {		// also NaN
		return DEBRIS_HEAVY_LAUNCH_MIN;
	}
	return launch < DEBRIS_HEAVY_LAUNCH_MAX ? launch : DEBRIS_HEAVY_LAUNCH_MAX;
}

// Chunks for an explosion. For a vehicle death this is the base the caller adds its random extra to.
inline int Debris_Count(bool vehicle_death, float damage_radius)
{
	if (vehicle_death) {
		return DEBRIS_VEHICLE_BASE;
	}
	if (!(damage_radius >= DEBRIS_HEAVY_RADIUS)) {		// also NaN
		return 0;
	}
	float steps = (damage_radius - DEBRIS_HEAVY_RADIUS) / DEBRIS_HEAVY_STEP;
	if (steps >= float(DEBRIS_HEAVY_MAX - DEBRIS_HEAVY_MIN)) {
		return DEBRIS_HEAVY_MAX;
	}
	return DEBRIS_HEAVY_MIN + int(steps);
}
