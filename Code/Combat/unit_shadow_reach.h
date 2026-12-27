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

// Off-screen units in the ray traced scene (CombatManager::Render). Units (vehicles, characters) are in the TLAS only in
// frames that draw them (vk_rt_instance.h: they move, so they are not kept like level geometry), and the scene draws only
// what is in the view: a tank just beside the screen, or behind the camera with a low sun in front, cast no ray traced
// shadow onto the ground the player sees, and the shadow popped in when the unit came on screen. Such a unit is drawn
// shadow only (RhiTraceMode::SHADOW_ONLY) when its shadow can reach the view: the capsule its bounding sphere sweeps
// away from the sun, as long as its shadow can be, is not outside any frustum plane. No game headers: the tests use it
// (tests/Combat/UnitShadowReachTests.cpp).

constexpr float UNIT_SHADOW_SLACK = 5.0f;			// m the ground may lie below the unit's bounding sphere (slopes, ledges)
constexpr float UNIT_SHADOW_MAX_LENGTH = 60.0f;		// m: cap for a low sun (and the cost of far units)
constexpr float UNIT_SHADOW_MIN_SUN_Z = 0.05f;
constexpr float UNIT_SHADOW_MAX_DISTANCE = 120.0f;	// m from the camera to the unit's bounding sphere: farther shadows are a few pixels

// A frustum plane as WWMath's PlaneClass: a point p is outside when dot(p, N) - D > 0.
struct UnitShadowPlane
{
	float N[3];
	float D;
};

// How far the shadow of a bounding sphere of `radius` reaches from its centre along the ray away from the sun, with the
// sun's direction (normalised, z up) at height `sun_z`.
inline float Unit_Shadow_Length(float radius, float sun_z)
{
	if (sun_z <= UNIT_SHADOW_MIN_SUN_Z) {
		return UNIT_SHADOW_MAX_LENGTH;
	}
	const float length = (2.0f * radius + UNIT_SHADOW_SLACK) / sun_z;
	return length < UNIT_SHADOW_MAX_LENGTH ? length : UNIT_SHADOW_MAX_LENGTH;
}

// Is the unit (bounding sphere `centre`, `radius`) close enough to the camera at `eye` for its shadow to matter?
inline bool Unit_Shadow_Near_Enough(const float eye[3], const float centre[3], float radius)
{
	const float d[3] = { centre[0] - eye[0], centre[1] - eye[1], centre[2] - eye[2] };
	const float reach = UNIT_SHADOW_MAX_DISTANCE + radius;
	return d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= reach * reach;
}

// Can the shadow of the unit (bounding sphere `centre`, `radius`) fall into the view bounded by `planes`? `to_sun` is the
// normalised direction to the sun. Conservative: the capsule is only rejected when it lies wholly outside one plane.
inline bool Unit_Shadow_May_Reach_View(const UnitShadowPlane *planes, int count, const float centre[3], float radius, const float to_sun[3])
{
	const float length = Unit_Shadow_Length(radius, to_sun[2]);
	const float tip[3] = { centre[0] - to_sun[0] * length, centre[1] - to_sun[1] * length, centre[2] - to_sun[2] * length };
	for (int i = 0; i < count; ++i) {
		const UnitShadowPlane &p = planes[i];
		const float a = centre[0] * p.N[0] + centre[1] * p.N[1] + centre[2] * p.N[2] - p.D;
		const float b = tip[0] * p.N[0] + tip[1] * p.N[1] + tip[2] * p.N[2] - p.D;
		if (a > radius && b > radius) {
			return false;
		}
	}
	return true;
}
