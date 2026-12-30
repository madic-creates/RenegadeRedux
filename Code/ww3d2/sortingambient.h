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
** Global ambient (D3DRS_AMBIENT) of the sorted draws (SortingRendererClass). Header-only so it is testable without the
** renderer (tests/ww3d2/SortingAmbientTests.cpp).
**
** DX8Wrapper::Set_Light_Environment writes the ambient straight to the device, so it is not part of the RenderStateStruct
** a sorted draw is saved with. The lights came back at the flush, the ambient did not: a sorted lit mesh was lit with the
** ambient of the last light environment set before the flush, whichever mesh that was for, and any change of the draw
** order could change its brightness. Now each draw is saved with its ambient.
*/

#pragma once

// DX8Wrapper's marker for a render state not set since its cache was invalidated (Invalidate_Cached_Render_States).
constexpr unsigned SORTING_AMBIENT_UNKNOWN = 0x12345678;

// Around the draws of a flush: Apply before each draw; the ambient from before comes back at the end, for what is drawn
// after the flush without a light environment of its own. Device: static Get_Ambient() and Set_Ambient(unsigned).
template <class Device>
class SortingAmbientScope
{
public:
	SortingAmbientScope() : Old(Device::Get_Ambient()) {}
	~SortingAmbientScope() { Apply(Old); }
	SortingAmbientScope(const SortingAmbientScope &) = delete;
	SortingAmbientScope &operator=(const SortingAmbientScope &) = delete;

	void Apply(unsigned ambient)
	{
		if (ambient != SORTING_AMBIENT_UNKNOWN) {
			Device::Set_Ambient(ambient);
		}
	}

private:
	unsigned Old;
};
