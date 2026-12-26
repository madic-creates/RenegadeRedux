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
** Placement of write-once GPU data (grass tufts, tree meshes, BLAS inputs; Device::Create_Static_Buffer). It is mapped
** and written once, then read by the GPU every frame. VMA prefers the host-visible device-local memory for it: all of
** VRAM with Resizable BAR or on an integrated GPU, a window of typically 256 MB on a discrete GPU without ReBAR, after
** which VMA falls back to host memory that the GPU reads over PCIe. Measured 2026-12-26 (docs/BENCHMARK.md, "Write-once
** GPU data placement"): the data is 7-11 MB per level and host memory costs at most 0.15 ms, so it is not staged into
** plain VRAM; the level log (Log_Static_Placement) shows where it landed. Portable, no Vulkan headers.
*/

#pragma once

#include "vk_draw_perf.h"

#include <cstdint>

namespace vkrhi {

struct StaticMemoryType { uint32_t PropertyFlags; uint32_t HeapIndex; };
struct StaticMemoryHeap { uint64_t Size; uint32_t Flags; };

// Memory types that are device-local and host-visible (the BAR window, all of VRAM with ReBAR, all memory on UMA).
inline uint32_t Static_Bar_Type_Bits(const StaticMemoryType *types, uint32_t count)
{
	uint32_t bits = 0;
	for (uint32_t i = 0; i < count && i < 32; ++i) {
		if ((types[i].PropertyFlags & (MEMORY_DEVICE_LOCAL | MEMORY_HOST_VISIBLE)) == (MEMORY_DEVICE_LOCAL | MEMORY_HOST_VISIBLE)) {
			bits |= 1u << i;
		}
	}
	return bits;
}

// Whether host-visible device-local memory spans (at least half of) the largest device-local heap: ReBAR or UMA.
inline bool Static_Large_Bar(const StaticMemoryType *types, uint32_t type_count, const StaticMemoryHeap *heaps, uint32_t heap_count)
{
	uint64_t vram = 0;
	for (uint32_t h = 0; h < heap_count; ++h) {
		if ((heaps[h].Flags & MEMORY_DEVICE_LOCAL) != 0 && heaps[h].Size > vram) {
			vram = heaps[h].Size;
		}
	}
	const uint32_t bar = Static_Bar_Type_Bits(types, type_count);
	for (uint32_t i = 0; i < type_count && i < 32; ++i) {
		if ((bar & (1u << i)) != 0 && types[i].HeapIndex < heap_count && heaps[types[i].HeapIndex].Size * 2 >= vram) {
			return true;
		}
	}
	return false;
}

// OPENW3D_STATIC_MEMORY=host: write-once data avoids the host-visible device-local types and lands in host memory, a
// proxy for a PC without ReBAR whose BAR window is full.
inline bool Static_Memory_No_Bar(const char *value)
{
	return Ring_Prefer_Host(value);
}

} // namespace vkrhi
