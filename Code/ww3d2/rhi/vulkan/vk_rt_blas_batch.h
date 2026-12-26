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
** BLAS build batch of a frame (vk_raytrace.cpp, step 1). Header-only so it is testable without the renderer
** (tests/ww3d2/RtBlasBatchTests.cpp).
**
** All pending BLAS builds of a frame share one scratch buffer sized to the sum of their scratch needs. When that
** allocation fails (little VRAM, a big batch at level start), the static builds go back into the pending list and the
** frame's scratch budget drops to half of what the failed batch asked for, so the next frames build the backlog in
** smaller pieces. A frame whose batch left nothing behind lets the budget grow back until it is unlimited again.
** Budget 0 means unlimited (the default).
*/

#pragma once

#include <cstddef>
#include <cstdint>

namespace vkrhi {

// Past this budget a drained batch makes the budget unlimited again.
const uint64_t RT_SCRATCH_BUDGET_CAP = 1024ull * 1024 * 1024;

// Whether a build with build_scratch bytes of scratch joins this frame's batch, which so far has batch_builds builds
// needing batch_scratch bytes. The first build always joins (one build can't be split); dynamic (transient) geometry
// is built for this frame only and always joins.
inline bool Rt_Blas_Joins_Batch(uint64_t batch_scratch, uint64_t build_scratch, size_t batch_builds, bool transient, uint64_t budget)
{
	return budget == 0 || transient || batch_builds == 0 || batch_scratch + build_scratch <= budget;
}

// The budget after a batch that asked for failed_scratch bytes could not get its scratch buffer.
inline uint64_t Rt_Scratch_Budget_After_Failure(uint64_t failed_scratch)
{
	const uint64_t half = failed_scratch / 2;
	return half > 0 ? half : 1;
}

// The budget after a frame whose batch built everything that was pending.
inline uint64_t Rt_Scratch_Budget_After_Drained(uint64_t budget)
{
	if (budget == 0 || budget >= RT_SCRATCH_BUDGET_CAP) {
		return 0;
	}
	return budget * 2;
}

// OPENW3D_RT_FAIL_SCRATCH=N (test switch): the first N batch scratch allocations fail. True if this one is to fail.
inline bool Rt_Take_Forced_Failure(uint32_t &left)
{
	if (left == 0) {
		return false;
	}
	--left;
	return true;
}

} // namespace vkrhi
