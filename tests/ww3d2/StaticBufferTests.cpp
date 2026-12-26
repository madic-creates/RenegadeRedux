// Placement of write-once GPU data (vk_static_buffer.h): which memory types are the BAR window, whether it spans VRAM
// (ReBAR, UMA), and the OPENW3D_STATIC_MEMORY proxy switch.

#include "vk_static_buffer.h"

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

const uint32_t DL = vkrhi::MEMORY_DEVICE_LOCAL, HV = vkrhi::MEMORY_HOST_VISIBLE, HC = vkrhi::MEMORY_HOST_COHERENT, CACHED = vkrhi::MEMORY_HOST_CACHED;
const uint64_t MB = 1024ull * 1024ull;

} // namespace

int main()
{
	using namespace vkrhi;

	// Discrete GPU without ReBAR: VRAM heap 0 (16 GB), host heap 1, BAR window heap 2 (256 MB).
	{
		const StaticMemoryType types[] = { { DL, 0 }, { HV | HC, 1 }, { HV | HC | CACHED, 1 }, { DL | HV | HC, 2 } };
		const StaticMemoryHeap heaps[] = { { 16384 * MB, DL }, { 24000 * MB, 0 }, { 256 * MB, DL } };
		Check("small BAR: bar bits", Static_Bar_Type_Bits(types, 4) == 0x8u);
		Check("small BAR: not large", !Static_Large_Bar(types, 4, heaps, 3));
	}
	// Same GPU with ReBAR: the host-visible device-local type sits in the VRAM heap.
	{
		const StaticMemoryType types[] = { { DL, 0 }, { HV | HC, 1 }, { HV | HC | CACHED, 1 }, { DL | HV | HC, 0 } };
		const StaticMemoryHeap heaps[] = { { 16384 * MB, DL }, { 24000 * MB, 0 } };
		Check("ReBAR: large", Static_Large_Bar(types, 4, heaps, 2));
	}
	// A BAR heap that is most of VRAM (some drivers report the window as its own heap of nearly full size).
	{
		const StaticMemoryType types[] = { { DL, 0 }, { HV | HC, 1 }, { DL | HV | HC, 2 } };
		const StaticMemoryHeap heaps[] = { { 8192 * MB, DL }, { 16000 * MB, 0 }, { 8176 * MB, DL } };
		Check("ReBAR, own heap: large", Static_Large_Bar(types, 3, heaps, 3));
	}
	// Integrated GPU (UMA): every device-local type is host-visible.
	{
		const StaticMemoryType types[] = { { DL | HV | HC, 0 }, { DL | HV | HC | CACHED, 0 } };
		const StaticMemoryHeap heaps[] = { { 8192 * MB, DL } };
		Check("UMA: large", Static_Large_Bar(types, 2, heaps, 1));
	}
	// No host-visible device-local type at all (old GPU, BAR not exposed).
	{
		const StaticMemoryType types[] = { { DL, 0 }, { HV | HC, 1 } };
		const StaticMemoryHeap heaps[] = { { 4096 * MB, DL }, { 8192 * MB, 0 } };
		Check("no BAR: bits", Static_Bar_Type_Bits(types, 2) == 0u);
		Check("no BAR: not large", !Static_Large_Bar(types, 2, heaps, 2));
	}

	// OPENW3D_STATIC_MEMORY=host: keep write-once data out of the BAR window (a proxy for a PC whose small BAR is full).
	Check("unset", !Static_Memory_No_Bar(nullptr));
	Check("host", Static_Memory_No_Bar("host"));
	Check("HOST", Static_Memory_No_Bar("HOST"));
	Check("hostile", !Static_Memory_No_Bar("hostile"));
	Check("hos", !Static_Memory_No_Bar("hos"));
	Check("empty", !Static_Memory_No_Bar(""));

	if (Failures == 0) {
		std::cout << "static buffer tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
