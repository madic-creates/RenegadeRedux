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
#include <unordered_set>

namespace vkrhi {

// Default full-rebuild interval of a refitted skin (OPENW3D_RT_SKIN_REBUILD overrides it). The trace passes cost the
// same with trees refitted for about 5000 frames under big pose changes as with a fresh build every frame, while
// rebuilding every 32 frames cost about 0.055 ms of GPU per frame at 64 soldiers (docs/BENCHMARK.md "RT skin refit
// under big pose changes"). 256 frames (2-4 s) keeps the rebuild as a bound on tree age at an eighth of that cost.
const uint32_t RT_SKIN_REBUILD_FRAMES = 256;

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

// Which dynamic draws become kept, refitted skins. A kept skin costs two BLASes with their storage and inputs, made
// once and refitted every frame, which pays only when the same key comes back next frame. Draws with a dynamic vertex
// buffer whose key changes every frame (a relocked dynamic index buffer, a particle group whose count changes) would
// make two new BLASes each frame that nobody refits, kept until the eviction (M01 after the intro: about 300 such draws,
// 9000 kept BLASes, 360 ms of BLAS work per frame). So a key becomes a skin only when it was drawn last frame as well;
// until then the draw is built for this frame only, as every dynamic draw was before the refit.
class RtSkinCandidates
{
public:
	// Notes the key for the next frame; true when it was drawn last frame too.
	bool Seen(uint64_t key)
	{
		Now.insert(key);
		return Last.count(key) != 0;
	}
	// Once per frame, before its draws: this frame's keys become last frame's.
	void End_Frame()
	{
		Last.swap(Now);
		Now.clear();
	}
	void Clear()
	{
		Last.clear();
		Now.clear();
	}
	size_t Tracked() const { return Last.size() + Now.size(); }

private:
	std::unordered_set<uint64_t> Last, Now;
};

} // namespace vkrhi
