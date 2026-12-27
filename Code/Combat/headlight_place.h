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

// Headlight lamp out of its own vehicle (VehicleGameObj::Update_Headlight_Beam). Some models carry their HEADLIGHT bones
// inside the hull: the GDI harvester's sit at the back of its cab roof, 3.8 m behind the cab's front face. With ray traced
// dynamic lights (rt_dynlight.comp) every shadow ray of such a lamp leaves through the vehicle's own mesh, so the beam is
// lost whenever the vehicle is drawn (units are in the ray traced scene only in frames that draw them): the light came
// and went with the camera. The lamp is moved forward out of every mesh box it is in. No game headers: the tests use it
// (tests/Combat/HeadlightPlaceTests.cpp).

#include <algorithm>

// How far 'point' must move along the unit 'direction' to leave the box (centre, half extents), all in one space; 0 when
// it is outside the box, on its surface, or the direction is zero.
inline float Box_Exit_Distance(const float point[3], const float direction[3], const float centre[3], const float extent[3])
{
	for (int k = 0; k < 3; ++k) {
		if (!(point[k] > centre[k] - extent[k] && point[k] < centre[k] + extent[k])) {
			return 0.0f;
		}
	}
	float exit = -1.0f;
	for (int k = 0; k < 3; ++k) {
		if (direction[k] == 0.0f) {
			continue;
		}
		const float face = centre[k] + (direction[k] > 0.0f ? extent[k] : -extent[k]);
		const float t = (face - point[k]) / direction[k];
		exit = exit < 0.0f ? t : std::min(exit, t);
	}
	return std::max(exit, 0.0f);
}
