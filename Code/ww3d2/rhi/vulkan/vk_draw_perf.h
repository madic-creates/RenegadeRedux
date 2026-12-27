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
** Draw-path counters for the OPENW3D_PERF_LOG line (draws that copy into the frame ring, bytes copied, CPU time
** in DrawIndexedPrimitive, the part of it spent in the copies, world-pass triangles, PN-tessellated draws and the smooth silhouette weld rebuilds) and the description of where the frame rings and
** staging buffers were placed. Header-only and free of Vulkan headers (the flag bits are the VkMemoryPropertyFlagBits /
** VkMemoryHeapFlagBits values), so it is testable without the renderer (tests/ww3d2/DrawPerfTests.cpp).
*/

#pragma once

#include <cstdint>
#include <string>

namespace vkrhi {

struct DrawPerfAverages
{
	double Draws;		// per frame
	double MegaBytes;	// per frame (MiB)
	double Ms;			// per frame
	double CopyMs;		// per frame, the part of Ms spent copying vertices, indices, motion and normals into the ring
	double Welds;		// per frame, smooth silhouette welded-normal rebuilds (Get_Welded_Normals)
	double WeldVertices;	// per frame, vertices those rebuilds welded
	double WeldMs;		// per frame, CPU time of those rebuilds (part of Ms)
	double Triangles;	// per frame, world-pass triangles (tessellated draws by their input triangles)
	double TessDraws;	// per frame, world-pass draws with the PN tessellation pipeline (smooth silhouettes)
};

// Triangles of one draw of D3DPRIMITIVETYPE `type` (4 list, 5 strip, 6 fan; points and lines have none).
inline unsigned Draw_Triangles(unsigned type, unsigned prim_count)
{
	return type >= 4 && type <= 6 ? prim_count : 0;
}

struct DrawPerf
{
	unsigned Draws = 0;
	uint64_t Bytes = 0;
	double Ms = 0.0;
	double CopyMs = 0.0;
	unsigned Welds = 0;
	uint64_t WeldVertices = 0;
	double WeldMs = 0.0;
	uint64_t Triangles = 0;
	unsigned TessDraws = 0;

	void Add_Draw(uint64_t bytes) { ++Draws; Bytes += bytes; }
	void Add_Triangles(unsigned triangles, bool tessellated) { Triangles += triangles; TessDraws += tessellated ? 1 : 0; }
	void Add_Time(double ms) { Ms += ms; }
	void Add_Copy_Time(double ms) { CopyMs += ms; }
	void Add_Weld(uint64_t vertices, double ms) { ++Welds; WeldVertices += vertices; WeldMs += ms; }
	void Reset(void) { Draws = 0; Bytes = 0; Ms = 0.0; CopyMs = 0.0; Welds = 0; WeldVertices = 0; WeldMs = 0.0; Triangles = 0; TessDraws = 0; }
	DrawPerfAverages Averages(unsigned frames) const
	{
		DrawPerfAverages avg = { 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0 };
		if (frames != 0) {
			avg.Draws = double(Draws) / frames;
			avg.MegaBytes = double(Bytes) / (1024.0 * 1024.0) / frames;
			avg.Ms = Ms / frames;
			avg.CopyMs = CopyMs / frames;
			avg.Welds = double(Welds) / frames;
			avg.WeldVertices = double(WeldVertices) / frames;
			avg.WeldMs = WeldMs / frames;
			avg.Triangles = double(Triangles) / frames;
			avg.TessDraws = double(TessDraws) / frames;
		}
		return avg;
	}
};

static const uint32_t MEMORY_DEVICE_LOCAL = 0x1;		// VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, also VK_MEMORY_HEAP_DEVICE_LOCAL_BIT
static const uint32_t MEMORY_HOST_VISIBLE = 0x2;
static const uint32_t MEMORY_HOST_COHERENT = 0x4;
static const uint32_t MEMORY_HOST_CACHED = 0x8;

inline std::string Memory_Flags(uint32_t property_flags)
{
	static const struct { uint32_t Bit; const char *Name; } names[] = {
		{ MEMORY_DEVICE_LOCAL, "DEVICE_LOCAL" }, { MEMORY_HOST_VISIBLE, "HOST_VISIBLE" },
		{ MEMORY_HOST_COHERENT, "HOST_COHERENT" }, { MEMORY_HOST_CACHED, "HOST_CACHED" },
	};
	std::string text;
	for (const auto &name : names) {
		if (property_flags & name.Bit) {
			if (!text.empty()) text += "|";
			text += name.Name;
		}
	}
	return text.empty() ? "none" : text;
}

// Where an allocation of that memory type lives, as seen from the GPU. On a discrete GPU without Resizable BAR the
// device-local host-visible window is small (typically 256 MB) and VMA falls back to host memory once it is full.
inline const char *Memory_Placement(uint32_t property_flags, uint32_t heap_flags)
{
	const bool device = (property_flags & MEMORY_DEVICE_LOCAL) != 0 && (heap_flags & MEMORY_DEVICE_LOCAL) != 0;
	const bool host = (property_flags & MEMORY_HOST_VISIBLE) != 0;
	if (device) {
		return host ? "device-local, host-visible (ReBAR/BAR)" : "device-local, not host-visible";
	}
	return "host memory (GPU reads over PCIe)";
}

// OPENW3D_RING_MEMORY=host: put the frame rings in host memory, a proxy for a PC without Resizable BAR.
inline bool Ring_Prefer_Host(const char *value)
{
	if (value == nullptr) return false;
	const char *host = "host";
	for (int i = 0; i < 4; ++i) {
		const char c = value[i];
		if ((c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c) != host[i]) return false;
	}
	return value[4] == '\0';
}

} // namespace vkrhi
