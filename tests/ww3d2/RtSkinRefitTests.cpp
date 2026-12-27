// Skin refit plan (vk_rt_skin_refit.h): which frame slot a skinned mesh's BLAS is built in, whether it is refitted or
// built anew, and how big the kept BLAS scratch buffer of a frame slot grows.

#include "vk_rt_skin_refit.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(const char *what, bool ok)
{
	if (!ok) {
		std::cerr << what << ": failed\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;
	const uint64_t MB = 1024 * 1024;

	// Built last frame: the other slot (two frames old) is built now, refitted from last frame's tree.
	RtSkinStep step = Rt_Skin_Step(100, 101, 5, 32);
	Check("last frame swaps", step.Swap);
	Check("last frame refits", step.Update);
	// The staggered full rebuild: still swaps (last frame's slot may be in flight), but builds anew.
	step = Rt_Skin_Step(100, 101, 32 - 101 % 32, 32);
	Check("rebuild swaps", step.Swap);
	Check("rebuild builds", !step.Update);
	// Two skins drawn since the same frame rebuild on different frames.
	int rebuilds_a = 0, rebuilds_b = 0, same_frame = 0;
	for (uint32_t frame = 2; frame < 2 + 32; ++frame) {
		const bool a = !Rt_Skin_Step(frame - 1, frame, 7, 32).Update;
		const bool b = !Rt_Skin_Step(frame - 1, frame, 8, 32).Update;
		rebuilds_a += a;
		rebuilds_b += b;
		same_frame += a && b;
	}
	Check("one rebuild per interval a", rebuilds_a == 1);
	Check("one rebuild per interval b", rebuilds_b == 1);
	Check("staggered", same_frame == 0);
	// Missed a frame (not drawn, a frame without tracing, a failed batch): both slots are finished, so no swap, and
	// the tree is two or more poses old: full build.
	step = Rt_Skin_Step(99, 101, 5, 32);
	Check("gap no swap", !step.Swap);
	Check("gap builds", !step.Update);
	step = Rt_Skin_Step(0, 101, 5, 32);
	Check("never built no swap", !step.Swap);
	Check("never built builds", !step.Update);
	// Rebuild interval 1: every frame a full build.
	Check("interval 1", !Rt_Skin_Step(100, 101, 5, 1).Update);
	// Interval 0 (bad setting) acts as 1 instead of dividing by zero.
	Check("interval 0", !Rt_Skin_Step(100, 101, 5, 0).Update);
	// The default interval: 256 frames. The trace passes cost the same with trees refitted for 5000 frames as with
	// fresh builds (docs/BENCHMARK.md "RT skin refit under big pose changes"), so the rebuild is only a bound.
	Check("default interval", RT_SKIN_REBUILD_FRAMES == 256);
	// A crowd of 192 skins drawn since the same frame: over one default interval each rebuilds once, spread over
	// many frames rather than bunched.
	{
		int per_frame_max = 0, total = 0;
		for (uint32_t frame = 2; frame < 2 + RT_SKIN_REBUILD_FRAMES; ++frame) {
			int n = 0;
			for (uint64_t skin = 0; skin < 192; ++skin) {
				const uint64_t key = (skin + 1) * 0x9E3779B97F4A7C15ull;	// keys are hashes (Mix)
				n += !Rt_Skin_Step(frame - 1, frame, key, RT_SKIN_REBUILD_FRAMES).Update;
			}
			total += n;
			per_frame_max = n > per_frame_max ? n : per_frame_max;
		}
		Check("crowd: one rebuild per skin per interval", total == 192);
		Check("crowd: rebuilds spread", per_frame_max <= 6);
	}

	// Kept scratch: none needed keeps what there is; growing goes 1.5x (at least 1 MB, at most the cap); a batch over
	// the cap gets a buffer of its own (0 = not pooled).
	Check("fits", Rt_Blas_Scratch_Pool_Size(4 * MB, 2 * MB, 16 * MB) == 4 * MB);
	Check("grows 1.5x", Rt_Blas_Scratch_Pool_Size(0, 4 * MB, 16 * MB) == 6 * MB);
	Check("grows at least 1 MB", Rt_Blas_Scratch_Pool_Size(0, 1000, 16 * MB) == 1 * MB);
	Check("grows to the cap", Rt_Blas_Scratch_Pool_Size(0, 12 * MB, 16 * MB) == 16 * MB);
	Check("over the cap", Rt_Blas_Scratch_Pool_Size(4 * MB, 17 * MB, 16 * MB) == 0);

	// Candidates: a dynamic draw is kept and refitted only once its key was drawn in the frame before too. Keys that
	// change every frame (a relocked dynamic index buffer, a particle group whose count changes) never become kept skins.
	{
		RtSkinCandidates candidates;
		Check("first sighting is no skin", !candidates.Seen(1));
		Check("same frame again is no skin", !candidates.Seen(1));
		candidates.End_Frame();
		Check("drawn last frame becomes a skin", candidates.Seen(1));
		candidates.End_Frame();
		Check("still drawn: still a skin", candidates.Seen(1));
		candidates.End_Frame();
		candidates.End_Frame();		// a frame without it
		Check("gap: a candidate again", !candidates.Seen(1));
		// A key that changes every frame never qualifies.
		int skins = 0;
		for (uint64_t frame = 10; frame < 110; ++frame) {
			skins += candidates.Seen(frame * 1000) ? 1 : 0;
			candidates.End_Frame();
		}
		Check("changing keys never become skins", skins == 0);
		Check("only last frame's keys are kept", candidates.Tracked() == 1);
		candidates.Clear();
		Check("cleared", candidates.Tracked() == 0 && !candidates.Seen(109000));
	}

	if (Failures == 0) {
		std::cout << "RtSkinRefitTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
