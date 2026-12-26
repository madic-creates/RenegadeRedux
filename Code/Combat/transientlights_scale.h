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

// Explosion lights by damage radius (TransientLights::Add_Explosion, docs/RHI_DESIGN.md "Stronger lights for heavy
// explosions"). Small and medium blasts keep the light they had; heavy ones (artillery, MRLS, C4, large vehicle deaths)
// light a larger area, brighter and from higher up (in the fireball), all capped so a blast never washes out the whole
// view. The ion cannon's 170 m burst is
// set apart in Add_Explosion and does not use these. No game headers: the tests use it
// (tests/Combat/TransientLightsScaleTests.cpp).

#include <algorithm>

// Damage radius (metres) up to which the light keeps the old clamp(r * 3, 8, 30); 10 m reaches 30 m.
constexpr float EXPLOSION_LIGHT_HEAVY_RADIUS = 10.0f;
// Light radius at the old cap and the new one; beyond EXPLOSION_LIGHT_HEAVY_RADIUS the light grows 1.5 m per metre of
// damage radius, so the cap is reached at 20 m.
constexpr float EXPLOSION_LIGHT_OLD_MAX_RADIUS = 30.0f;
constexpr float EXPLOSION_LIGHT_MAX_RADIUS = 45.0f;
// Brightness factor: 1 up to EXPLOSION_LIGHT_GAIN_START, rising linearly to EXPLOSION_LIGHT_MAX_GAIN at
// EXPLOSION_LIGHT_GAIN_FULL (a rocket or tank shell stays as it was, artillery and C4 light their surroundings clearly).
constexpr float EXPLOSION_LIGHT_GAIN_START = 4.0f;
constexpr float EXPLOSION_LIGHT_GAIN_FULL = 12.0f;
constexpr float EXPLOSION_LIGHT_MAX_GAIN = 2.5f;
// Height of the light above the ground point (metres), over the same ramp. The light is a point with N.L shading: at
// 0.6 m it grazes the ground a few metres out (N.L about 0.04 at 15 m) and lights only the smoke; in the fireball of a
// heavy blast it lights the ground and walls around it (N.L about 0.26 at 15 m from 4 m).
constexpr float EXPLOSION_LIGHT_MIN_HEIGHT = 0.6f;
constexpr float EXPLOSION_LIGHT_MAX_HEIGHT = 4.0f;

// Negative and NaN radii as 0.
inline float Explosion_Damage_Radius_Sane(float damage_radius)
{
	return damage_radius > 0.0f ? damage_radius : 0.0f;
}

inline float Explosion_Light_Radius(float damage_radius)
{
	const float r = Explosion_Damage_Radius_Sane(damage_radius);
	if (r <= EXPLOSION_LIGHT_HEAVY_RADIUS) {
		return std::min(std::max(r * 3.0f, 8.0f), EXPLOSION_LIGHT_OLD_MAX_RADIUS);
	}
	return std::min(EXPLOSION_LIGHT_OLD_MAX_RADIUS + (r - EXPLOSION_LIGHT_HEAVY_RADIUS) * 1.5f, EXPLOSION_LIGHT_MAX_RADIUS);
}

// 0 up to EXPLOSION_LIGHT_GAIN_START, 1 from EXPLOSION_LIGHT_GAIN_FULL: how heavy the blast is.
inline float Explosion_Heaviness(float damage_radius)
{
	const float r = Explosion_Damage_Radius_Sane(damage_radius);
	return std::min(std::max((r - EXPLOSION_LIGHT_GAIN_START) / (EXPLOSION_LIGHT_GAIN_FULL - EXPLOSION_LIGHT_GAIN_START), 0.0f), 1.0f);
}

inline float Explosion_Light_Gain(float damage_radius)
{
	return 1.0f + Explosion_Heaviness(damage_radius) * (EXPLOSION_LIGHT_MAX_GAIN - 1.0f);
}

inline float Explosion_Light_Height(float damage_radius)
{
	return EXPLOSION_LIGHT_MIN_HEIGHT + Explosion_Heaviness(damage_radius) * (EXPLOSION_LIGHT_MAX_HEIGHT - EXPLOSION_LIGHT_MIN_HEIGHT);
}

// Seconds the light lasts (it fades over them): 0.35 s, 0.04 s more per metre of damage radius up to 10 m.
inline float Explosion_Light_Life(float damage_radius)
{
	return 0.35f + std::min(Explosion_Damage_Radius_Sane(damage_radius), 10.0f) * 0.04f;
}
