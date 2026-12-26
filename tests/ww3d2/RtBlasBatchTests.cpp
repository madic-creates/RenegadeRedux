// BLAS build batch of a frame (vk_rt_blas_batch.h): which pending builds join it under the scratch budget, and how
// the budget follows a failed or a drained batch.

#include "vk_rt_blas_batch.h"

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

	// No budget (the default): everything joins.
	Check("unlimited", Rt_Blas_Joins_Batch(900 * MB, 900 * MB, 50, false, 0));
	// The first build always joins, even when it alone is over the budget (it can't be split).
	Check("first over budget", Rt_Blas_Joins_Batch(0, 100 * MB, 0, false, 8 * MB));
	// Within the budget: joins; over it: waits for the next frame.
	Check("fits", Rt_Blas_Joins_Batch(4 * MB, 4 * MB, 3, false, 8 * MB));
	Check("over", !Rt_Blas_Joins_Batch(4 * MB, 5 * MB, 3, false, 8 * MB));
	// Dynamic (skinned) geometry is built for this frame only: never deferred.
	Check("transient over", Rt_Blas_Joins_Batch(4 * MB, 50 * MB, 3, true, 8 * MB));

	// A failed batch halves the budget to half of what it asked for.
	Check("failure halves", Rt_Scratch_Budget_After_Failure(200 * MB) == 100 * MB);
	Check("failure never unlimited", Rt_Scratch_Budget_After_Failure(1) != 0);
	Check("failure of nothing", Rt_Scratch_Budget_After_Failure(0) != 0);

	// A batch that left nothing behind lets the budget grow back; past the cap it is unlimited again.
	Check("unlimited stays", Rt_Scratch_Budget_After_Drained(0) == 0);
	Check("drained doubles", Rt_Scratch_Budget_After_Drained(100 * MB) == 200 * MB);
	Check("drained to unlimited", Rt_Scratch_Budget_After_Drained(RT_SCRATCH_BUDGET_CAP) == 0);

	// Forced failures (OPENW3D_RT_FAIL_SCRATCH=N): the first N batch allocations fail.
	uint32_t left = 2;
	Check("forced 1", Rt_Take_Forced_Failure(left) && left == 1);
	Check("forced 2", Rt_Take_Forced_Failure(left) && left == 0);
	Check("forced done", !Rt_Take_Forced_Failure(left) && left == 0);

	if (Failures == 0) {
		std::cout << "RtBlasBatchTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
