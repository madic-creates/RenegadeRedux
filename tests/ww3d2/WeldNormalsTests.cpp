// Smooth silhouette welded normals and the range a draw welds (vk_weld.h).

#include "vk_weld.h"

#include <cmath>
#include <cstring>
#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAILED: " << what << "\n";
		++Failures;
	}
}

// XYZ + normal + 8 bytes of other data: 32-byte vertices.
const unsigned STRIDE = 32;

void Put(std::vector<uint8_t> &data, size_t v, float x, float y, float z, float nx, float ny, float nz)
{
	const float f[6] = { x, y, z, nx, ny, nz };
	memcpy(data.data() + v * STRIDE, f, sizeof(f));
}

// A cube corner made of three faces (hard: weight 0) and a gently bent strip (smooth: weight 1), at an offset.
void Put_Mesh(std::vector<uint8_t> &data, size_t first, float offset)
{
	Put(data, first + 0, offset, 0, 0, 1, 0, 0);
	Put(data, first + 1, offset, 0, 0, 0, 1, 0);
	Put(data, first + 2, offset, 0, 0, 0, 0, 1);
	Put(data, first + 3, offset + 1, 0, 0, 0, 0.1f, 1);
	Put(data, first + 4, offset + 1, 0, 0, 0, -0.1f, 1);
	Put(data, first + 5, offset + 2, 0, 0, 0, 0, 1);
}

bool Near(float a, float b) { return std::fabs(a - b) < 1e-5f; }

} // namespace

int main()
{
	// Weld range: the draw lies inside the buffer's last lock -> just that lock's vertices.
	vkrhi::WeldRange r = vkrhi::Weld_Range(320, 640, 32000, STRIDE, 12, 4);
	Expect(r.First == 10 && r.Count == 10, "draw inside the last lock welds the lock's range");
	// A lock of size 0 runs to the end of the buffer.
	r = vkrhi::Weld_Range(320, 32000, 32000, STRIDE, 900, 50);
	Expect(r.First == 10 && r.Count == 990, "lock to the end");
	// Draw outside or across the last lock -> the whole buffer.
	r = vkrhi::Weld_Range(320, 640, 32000, STRIDE, 5, 4);
	Expect(r.First == 0 && r.Count == 1000, "draw before the lock welds the whole buffer");
	r = vkrhi::Weld_Range(320, 640, 32000, STRIDE, 18, 4);
	Expect(r.First == 0 && r.Count == 1000, "draw across the lock end welds the whole buffer");
	// A lock not on a vertex boundary -> rounded out to whole vertices.
	r = vkrhi::Weld_Range(330, 630, 32000, STRIDE, 12, 4);
	Expect(r.First == 10 && r.Count == 10, "lock rounded out to whole vertices");
	// Never past the buffer's last whole vertex.
	r = vkrhi::Weld_Range(0, 32010, 32010, STRIDE, 0, 4);
	Expect(r.First == 0 && r.Count == 1000, "partial vertex at the end ignored");

	// Weld: corner vertices share one averaged normal with weight 0, the bent strip a normal with weight 1.
	std::vector<uint8_t> data(12 * STRIDE, 0);
	Put_Mesh(data, 0, 0.0f);
	Put_Mesh(data, 6, 10.0f);
	vkrhi::WeldScratch scratch;
	std::vector<float> whole(12 * 4), part(6 * 4);
	vkrhi::Weld_Normals(data.data(), 12, STRIDE, whole.data(), scratch);
	const float c = 1.0f / std::sqrt(3.0f);
	Expect(Near(whole[0], c) && Near(whole[1], c) && Near(whole[2], c) && Near(whole[3], 0.0f), "corner: averaged, hard");
	Expect(Near(whole[8], c) && Near(whole[11], 0.0f), "corner: every member the same");
	Expect(Near(whole[12], 0.0f) && Near(whole[13], 0.0f) && Near(whole[14], 1.0f) && Near(whole[15], 1.0f), "bent strip: averaged, smooth");
	Expect(Near(whole[16 + 2], 1.0f) && Near(whole[16 + 3], 1.0f), "bent strip: second member");
	Expect(Near(whole[20 + 2], 1.0f) && Near(whole[20 + 3], 1.0f), "single vertex: its own normal, smooth");

	// Welding just the second mesh's range gives the same normals as the whole-buffer weld for it, also with
	// the scratch reused from a larger weld.
	vkrhi::Weld_Normals(data.data() + 6 * STRIDE, 6, STRIDE, part.data(), scratch);
	Expect(memcmp(part.data(), whole.data() + 6 * 4, part.size() * sizeof(float)) == 0, "range weld equals whole-buffer weld");

	// Grouping kept between welds (skins: the same meshes moved): same result as a fresh weld, and the grouping is
	// reused while every vertex still sits on its group's first vertex.
	vkrhi::WeldGroups groups;
	std::vector<float> kept(12 * 4);
	Expect(!vkrhi::Weld_Normals(data.data(), 12, STRIDE, kept.data(), scratch, &groups), "first weld builds the grouping");
	Expect(memcmp(kept.data(), whole.data(), kept.size() * sizeof(float)) == 0, "weld with grouping equals plain weld");
	std::vector<uint8_t> moved = data;
	for (size_t v = 0; v < 12; ++v) {
		float *p = reinterpret_cast<float *>(moved.data() + v * STRIDE);
		p[0] += 0.5f; p[1] -= 2.0f;		// the whole mesh moved: coincident vertices stay coincident
		std::swap(p[3], p[5]);			// and turned (normals changed)
	}
	std::vector<float> fresh(12 * 4);
	vkrhi::Weld_Normals(moved.data(), 12, STRIDE, fresh.data(), scratch);
	Expect(vkrhi::Weld_Normals(moved.data(), 12, STRIDE, kept.data(), scratch, &groups), "moved mesh reuses the grouping");
	Expect(memcmp(kept.data(), fresh.data(), kept.size() * sizeof(float)) == 0, "reused grouping equals fresh weld");
	// A vertex left its group (other meshes in the lock): rebuilt, same as fresh.
	reinterpret_cast<float *>(moved.data() + 1 * STRIDE)[0] += 3.0f;
	vkrhi::Weld_Normals(moved.data(), 12, STRIDE, fresh.data(), scratch);
	Expect(!vkrhi::Weld_Normals(moved.data(), 12, STRIDE, kept.data(), scratch, &groups), "split group rebuilds the grouping");
	Expect(memcmp(kept.data(), fresh.data(), kept.size() * sizeof(float)) == 0, "rebuilt grouping equals fresh weld");
	// Another vertex count: rebuilt.
	Expect(!vkrhi::Weld_Normals(moved.data(), 6, STRIDE, kept.data(), scratch, &groups), "other count rebuilds the grouping");

	// Groupings kept per welded vertex count stay bounded (the shared skin buffer is drawn every frame, its lock counts
	// change with the characters in view): those not used for a while are dropped, the ones in use survive.
	vkrhi::KeptWeldGroupsByCount by_count;
	for (size_t c = 1; c <= 100; ++c) {
		vkrhi::Use_Weld_Groups(by_count, c, uint32_t(c)).Count = c;	// one new count per frame
	}
	vkrhi::Use_Weld_Groups(by_count, 7, 100);						// a count that repeats
	Expect(by_count.size() <= vkrhi::WELD_GROUPS_KEPT_MAX, "kept groupings capped");
	Expect(by_count.count(100) == 1 && by_count.count(7) == 1, "groupings in use survive the cap");
	Expect(by_count[100].Groups.Count == 100, "surviving grouping kept its contents");
	vkrhi::Prune_Weld_Groups(by_count, 100 + vkrhi::WELD_GROUPS_KEPT_FRAMES, vkrhi::WELD_GROUPS_KEPT_FRAMES);
	Expect(by_count.size() == 2, "recent groupings survive the sweep");
	vkrhi::Prune_Weld_Groups(by_count, 101 + vkrhi::WELD_GROUPS_KEPT_FRAMES, vkrhi::WELD_GROUPS_KEPT_FRAMES);
	Expect(by_count.empty(), "groupings unused for a while are dropped");

	// Degenerate normals: weight 0, zero normal.
	std::vector<uint8_t> zero(2 * STRIDE, 0);
	std::vector<float> out(2 * 4, 9.0f);
	vkrhi::Weld_Normals(zero.data(), 2, STRIDE, out.data(), scratch);
	Expect(out[0] == 0.0f && out[1] == 0.0f && out[2] == 0.0f && out[3] == 0.0f, "zero normals");
	vkrhi::Weld_Normals(zero.data(), 0, STRIDE, out.data(), scratch);	// no vertices: nothing written, no crash
	return Failures == 0 ? 0 : 1;
}
