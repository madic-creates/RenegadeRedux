// VMA allocator flags (vk_allocator_flags.h): the memory budget flag and the buffer device address flag are combined,
// not one overwriting the other, and each is set only when its extension or feature is enabled on the device.

#include "vk_allocator_flags.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;

	// The values mirror VMA's (static_assert in vk_device.cpp); they must be distinct single bits.
	Check(ALLOCATOR_MEMORY_BUDGET != 0 && (ALLOCATOR_MEMORY_BUDGET & (ALLOCATOR_MEMORY_BUDGET - 1)) == 0, "budget flag is one bit");
	Check(ALLOCATOR_BUFFER_DEVICE_ADDRESS != 0 && (ALLOCATOR_BUFFER_DEVICE_ADDRESS & (ALLOCATOR_BUFFER_DEVICE_ADDRESS - 1)) == 0, "BDA flag is one bit");
	Check(ALLOCATOR_MEMORY_BUDGET != ALLOCATOR_BUFFER_DEVICE_ADDRESS, "flags are distinct");

	Check(Allocator_Flags(false, false) == 0, "nothing enabled: no flags");
	Check(Allocator_Flags(true, false) == ALLOCATOR_MEMORY_BUDGET, "budget only");
	Check(Allocator_Flags(false, true) == ALLOCATOR_BUFFER_DEVICE_ADDRESS, "BDA only (ray tracing without VK_EXT_memory_budget)");
	// The bug: with ray tracing on, the BDA assignment replaced the budget flag, so heap budgets were VMA's estimates.
	Check(Allocator_Flags(true, true) == (ALLOCATOR_MEMORY_BUDGET | ALLOCATOR_BUFFER_DEVICE_ADDRESS), "both: budget survives BDA");

	if (Failures == 0) {
		std::cout << "AllocatorFlagsTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
