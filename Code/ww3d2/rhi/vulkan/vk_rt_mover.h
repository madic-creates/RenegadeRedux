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
** Moving prelit / level geometry in the RT scene (vk_raytrace.cpp). Kept instances are keyed by BLAS and transform
** (RtPersistent), so a door or an elevator that is prelit would leave each old placement in the TLAS for the keep window
** (vk_rt_residency.h): a trail of ghost shadows and occluders. As the sun shadow map's kept casters (vk_shadowmap.cpp
** SHADOW_MOVING_RUN), a geometry with a new placement on RT_MOVING_RUN frames in a row moves, and is then traced only
** where it is drawn this frame.
**
** One step further than the shadow map: the new placement has to lie within `reach` (half the placed BLAS's diagonal) of
** the previous frame's first new placement. Copies of one mesh that come into view one per frame while the camera turns
** (lamp posts, fence segments) are at least a mesh length apart and stay kept; a moving thing travels far less than its
** own size per frame. Header-only so it is testable without the renderer (tests/ww3d2/RtMoverTests.cpp).
*/

#pragma once

#include <cstdint>

namespace vkrhi {

constexpr int RT_MOVING_RUN = 8;	// new placements on this many frames in a row: it moves

struct RtMoverState
{
	uint32_t LastNewPlace = 0;	// frame of the last new placement
	int Run = 0;				// frames in a row with a new placement near the previous one
	bool Moving = false;		// sticks: the geometry is no longer kept
	float Last[3] = { 0.0f, 0.0f, 0.0f };	// centre of the first new placement in frame LastNewPlace
};

// A placement of the geometry that is not kept yet, drawn at `frame` with its world-space centre at `centre`. Returns
// whether the geometry moves (from now on).
inline bool Rt_Mover_New_Placement(RtMoverState &s, uint32_t frame, const float centre[3], float reach)
{
	if (s.Moving) {
		return true;
	}
	if (s.Run > 0 && s.LastNewPlace == frame) {
		return false;	// another copy in the same frame: the first one is followed
	}
	const float d[3] = { centre[0] - s.Last[0], centre[1] - s.Last[1], centre[2] - s.Last[2] };
	const bool within = d[0] * d[0] + d[1] * d[1] + d[2] * d[2] <= reach * reach;
	s.Run = (s.Run > 0 && s.LastNewPlace + 1 == frame && within) ? s.Run + 1 : 1;
	s.LastNewPlace = frame;
	for (int k = 0; k < 3; ++k) {
		s.Last[k] = centre[k];
	}
	if (s.Run >= RT_MOVING_RUN) {
		s.Moving = true;
	}
	return s.Moving;
}

} // namespace vkrhi
