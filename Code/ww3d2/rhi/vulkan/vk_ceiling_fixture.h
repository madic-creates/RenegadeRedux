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
** Glowing surfaces that are lamp panels in a ceiling (docs/RHI_DESIGN.md "Ceiling fixtures light the room"). Their light
** at the panel's centre lies in the ceiling's own plane: the ceiling next to the lamp gets none and the floor a fraction.
** Such a light is moved under the panel, reaches the floor and shines down (vk_raytrace.cpp, rt_dynlight.comp spot.w -4).
** Header-only so the choice is testable without the renderer (tests/ww3d2/CeilingFixtureTests.cpp).
*/

#pragma once

#include <cmath>

namespace vkrhi {

const float RT_CEILING_FIXTURE_DROP = 0.5f;		// m under the panel: the ceiling round it gets light at a slant
const float RT_CEILING_FIXTURE_RANGE = 9.0f;	// m: a room's height and some floor around the pool
const float RT_CEILING_FIXTURE_GAIN = 8.0f;		// over a glowing surface of its size (a lamp, not a screen); measured
												// 3 (invisible), 8, 14 (washes the floor out) on C&C_Field interiors

// flat: the surface's shortest axis is well under the other two; normal: that axis (unit, either sign); position: the
// panel's centre; eye: the camera. A ceiling lamp is a flat panel lying within 35 degrees of horizontal, more than 0.5 m
// above the eye (its lit face, the one the camera sees, looks down). Screens on walls and floor markers are left alone.
inline bool Rt_Ceiling_Fixture(bool flat, const float normal[3], const float position[3], const float eye[3])
{
	return flat && std::fabs(normal[2]) > 0.82f && position[2] > eye[2] + 0.5f;
}

} // namespace vkrhi
