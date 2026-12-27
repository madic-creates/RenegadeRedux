// Draw-path counters of OPENW3D_PERF_LOG and the memory-type description logged for the frame rings (vk_draw_perf.h).

#include "vk_draw_perf.h"

#include <cmath>
#include <iostream>
#include <string>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

void Expect_Text(const std::string &got, const char *expected)
{
	if (got != expected) {
		std::cerr << "got \"" << got << "\", expected \"" << expected << "\"\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// Per-frame averages over the frames since the last reset.
	vkrhi::DrawPerf perf;
	perf.Add_Draw(1000);
	perf.Add_Draw(3000);
	perf.Add_Time(0.5);
	perf.Add_Draw(2u << 20);
	perf.Add_Time(1.5);
	perf.Add_Copy_Time(0.25);
	vkrhi::DrawPerfAverages avg = perf.Averages(2);
	Expect(std::fabs(avg.Draws - 1.5) < 1e-9, "draws per frame");
	Expect(std::fabs(avg.MegaBytes - (4000.0 + double(2u << 20)) / 2.0 / (1024.0 * 1024.0)) < 1e-9, "MB per frame");
	Expect(std::fabs(avg.Ms - 1.0) < 1e-9, "ms per frame");
	Expect(std::fabs(avg.CopyMs - 0.125) < 1e-9, "copy ms per frame");
	// Smooth silhouettes: welded-normal rebuilds (count, vertices welded, CPU time) per frame.
	perf.Add_Weld(5000, 0.2);
	perf.Add_Weld(3000, 0.1);
	perf.Add_Weld(2000, 0.3);
	avg = perf.Averages(2);
	Expect(std::fabs(avg.Welds - 1.5) < 1e-9, "welds per frame");
	Expect(std::fabs(avg.WeldVertices - 5000.0) < 1e-9, "welded vertices per frame");
	Expect(std::fabs(avg.WeldMs - 0.3) < 1e-9, "weld ms per frame");
	// World-pass triangles (input triangles of tessellated draws) and the number of PN-tessellated draws.
	perf.Add_Triangles(900, false);
	perf.Add_Triangles(300, true);
	perf.Add_Triangles(100, true);
	avg = perf.Averages(2);
	Expect(std::fabs(avg.Triangles - 650.0) < 1e-9, "triangles per frame");
	Expect(std::fabs(avg.TessDraws - 1.0) < 1e-9, "tessellated draws per frame");
	Expect(std::fabs(avg.Draws - 1.5) < 1e-9, "triangles do not count as draws");
	perf.Reset();
	avg = perf.Averages(2);
	Expect(avg.Draws == 0.0 && avg.MegaBytes == 0.0 && avg.Ms == 0.0 && avg.CopyMs == 0.0 && avg.Triangles == 0.0 && avg.TessDraws == 0.0,
		"reset");
	Expect(avg.Welds == 0.0 && avg.WeldVertices == 0.0 && avg.WeldMs == 0.0, "reset welds");
	avg = perf.Averages(0);
	Expect(avg.Draws == 0.0 && avg.MegaBytes == 0.0 && avg.Ms == 0.0 && avg.CopyMs == 0.0 && avg.Triangles == 0.0 && avg.TessDraws == 0.0,
		"no frames");

	// Triangles of a draw: lists, strips and fans count their primitives, points and lines none (D3DPRIMITIVETYPE values).
	Expect(vkrhi::Draw_Triangles(4, 10) == 10, "triangle list");
	Expect(vkrhi::Draw_Triangles(5, 10) == 10, "triangle strip");
	Expect(vkrhi::Draw_Triangles(6, 10) == 10, "triangle fan");
	Expect(vkrhi::Draw_Triangles(1, 10) == 0, "points");
	Expect(vkrhi::Draw_Triangles(2, 10) == 0, "lines");
	Expect(vkrhi::Draw_Triangles(3, 10) == 0, "line strip");

	// Memory placement (VkMemoryPropertyFlags / VkMemoryHeapFlags bits).
	Expect_Text(vkrhi::Memory_Placement(0x1 | 0x2 | 0x4, 0x1), "device-local, host-visible (ReBAR/BAR)");
	Expect_Text(vkrhi::Memory_Placement(0x2 | 0x4 | 0x8, 0x0), "host memory (GPU reads over PCIe)");
	Expect_Text(vkrhi::Memory_Placement(0x2 | 0x4, 0x0), "host memory (GPU reads over PCIe)");
	Expect_Text(vkrhi::Memory_Placement(0x1, 0x1), "device-local, not host-visible");
	// Integrated GPUs: one device-local heap that is system RAM anyway.
	Expect_Text(vkrhi::Memory_Placement(0x1 | 0x2 | 0x4 | 0x8, 0x1), "device-local, host-visible (ReBAR/BAR)");
	Expect_Text(vkrhi::Memory_Flags(0x1 | 0x2 | 0x4 | 0x8), "DEVICE_LOCAL|HOST_VISIBLE|HOST_COHERENT|HOST_CACHED");
	Expect_Text(vkrhi::Memory_Flags(0), "none");

	// OPENW3D_RING_MEMORY: "host" forces the rings into host memory (no-ReBAR proxy), anything else keeps the default.
	Expect(vkrhi::Ring_Prefer_Host("host"), "host");
	Expect(vkrhi::Ring_Prefer_Host("HOST"), "HOST");
	Expect(!vkrhi::Ring_Prefer_Host("device"), "device");
	Expect(!vkrhi::Ring_Prefer_Host(""), "empty");
	Expect(!vkrhi::Ring_Prefer_Host(nullptr), "unset");
	return Failures == 0 ? 0 : 1;
}
