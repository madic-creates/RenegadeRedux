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
** Placement of write-once GPU data (grass tufts, BLAS inputs; Device::Create_Static_Buffer). The GPU reads it every
** frame, so it belongs in device-local memory. Where all of VRAM is host-visible (ReBAR, or an integrated GPU) it is
** written through its mapping. On a discrete GPU without ReBAR the host-visible device-local window is small (typically
** 256 MB); data that lands there crowds out the per-frame rings, and once the window is full VMA falls back to host
** memory, which the GPU reads over PCIe. There the data goes into plain device-local memory instead, filled by a copy
** from staging memory in the frame's upload command buffer. Portable, no Vulkan headers (vk_draw_perf.h's bits).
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
// Then write-once data is written through its mapping; otherwise it is staged.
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

// Memory types a staged buffer may use: everything but the BAR window, unless every device-local type is in it (UMA).
inline uint32_t Static_Staged_Type_Bits(const StaticMemoryType *types, uint32_t count)
{
	const uint32_t bar = Static_Bar_Type_Bits(types, count);
	for (uint32_t i = 0; i < count && i < 32; ++i) {
		if ((types[i].PropertyFlags & MEMORY_DEVICE_LOCAL) != 0 && (bar & (1u << i)) == 0) {
			return ~bar;
		}
	}
	return ~0u;
}

// OPENW3D_STATIC_MEMORY: unset or "auto" = the placement above; "legacy" = mapped wherever VMA puts it (before
// 2026-12-26); "host" = legacy without the BAR window, a proxy for a PC whose small BAR is full (host memory);
// "nobar" = the placement above as if the BAR window were small (staged into device-local memory).
struct StaticMemoryMode { bool Staging; bool NoBar; };

inline StaticMemoryMode Static_Memory_Mode(const char *value)
{
	const auto is = [value](const char *name) {
		for (int i = 0;; ++i) {
			const char c = value[i];
			if ((c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c) != name[i]) return false;
			if (c == '\0') return true;
		}
	};
	if (value == nullptr) return { true, false };
	if (is("legacy")) return { false, false };
	if (is("host")) return { false, true };
	if (is("nobar")) return { true, true };
	return { true, false };
}

} // namespace vkrhi
