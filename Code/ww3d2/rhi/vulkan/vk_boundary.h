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
** World-phase boundaries (vk_scene.cpp): the decisions behind skipping the back buffer / depth buffer copies.
** Header-only so they are testable without the renderer (tests/ww3d2/BoundaryClearTests.cpp).
*/

#pragma once

namespace vkrhi {

struct BoundaryRect
{
	long X1, Y1, X2, Y2;
};

// Does a D3D9 clear (limited to the viewport, and to 'rects' if any) cover a whole image of width x height?
// Several rects that only together cover it count as partial: the tracking then just copies as before.
inline bool Clear_Covers_Image(const BoundaryRect &viewport, unsigned long count, const BoundaryRect *rects, unsigned width,
	unsigned height)
{
	if (viewport.X1 > 0 || viewport.Y1 > 0 || viewport.X2 < long(width) || viewport.Y2 < long(height)) {
		return false;
	}
	if (count == 0 || rects == nullptr) {
		return true;
	}
	for (unsigned long i = 0; i < count; ++i) {
		if (rects[i].X1 <= 0 && rects[i].Y1 <= 0 && rects[i].X2 >= long(width) && rects[i].Y2 >= long(height)) {
			return true;
		}
	}
	return false;
}

// Does a draw read or write the depth/stencil buffer? 2D draws keep depth on with ZFUNC ALWAYS (8) and no writes.
inline bool Draw_Uses_Depth(bool z_enable, unsigned z_func, bool z_write, bool stencil_enable)
{
	const unsigned ALWAYS = 8;	// D3DCMP_ALWAYS
	return stencil_enable || (z_enable && (z_func != ALWAYS || z_write));
}

// OPENW3D_VK_BOUNDARY_CLEARS: on unless it starts with '0' (then both boundaries always copy, the old behaviour).
inline bool Boundary_Clears_Enabled(const char *env)
{
	return env == nullptr || env[0] != '0';
}

} // namespace vkrhi
