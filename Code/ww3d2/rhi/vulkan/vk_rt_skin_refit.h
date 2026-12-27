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
** Skin refit plan (vk_raytrace.cpp, step 1). Header-only so it is testable without the renderer
** (tests/ww3d2/RtSkinRefitTests.cpp).
**
** A skinned mesh keeps two BLASes, one per frame in flight. A frame builds into the slot that the GPU has finished with:
** if the skin was built last frame, that frame may still be reading its slot, so the other one (two frames old) is
** taken and refitted from last frame's tree. After a gap both slots are finished and the tree is older than one pose,
** so it is built anew. A full rebuild also comes every rebuild_frames frames, staggered by the skin's key so that a
** crowd that appeared together does not rebuild together: a refit keeps the tree of the last build, whose boxes loosen
** as the pose moves away from it.
*/

#pragma once

#include <cstdint>

namespace vkrhi {

struct RtSkinStep
{
	bool Swap = false;		// build into the other slot (the last frame's may still be in use)
	bool Update = false;	// refit (MODE_UPDATE from the last frame's tree) rather than a full build
};

// skin_frame: the frame of the skin's last build or refit (0: none valid); frame: this frame.
inline RtSkinStep Rt_Skin_Step(uint32_t skin_frame, uint32_t frame, uint64_t key, uint32_t rebuild_frames)
{
	RtSkinStep step;
	step.Swap = skin_frame != 0 && skin_frame + 1 == frame;
	const uint32_t interval = rebuild_frames > 0 ? rebuild_frames : 1;
	step.Update = step.Swap && ((frame + uint32_t(key)) % interval) != 0;
	return step;
}

// Size of a frame slot's kept BLAS scratch buffer for a batch needing needed bytes, which now has size bytes: the same
// when it fits, else 1.5 times the need (at least 1 MB, at most cap). 0 when the batch is over cap: it gets a buffer
// of its own (a level's static geometry, once), so the kept one stays small.
inline uint64_t Rt_Blas_Scratch_Pool_Size(uint64_t size, uint64_t needed, uint64_t cap)
{
	if (needed > cap) {
		return 0;
	}
	if (size >= needed) {
		return size;
	}
	uint64_t grown = needed + needed / 2;
	if (grown < 1024 * 1024) {
		grown = 1024 * 1024;
	}
	return grown < cap ? grown : cap;
}

} // namespace vkrhi
