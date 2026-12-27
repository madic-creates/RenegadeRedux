// Sorting pool runs (sortingrun.h): each run of one mesh's triangles gets its own block of only the vertices it uses.

#include "sortingrun.h"

#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Check(const char *what, bool ok)
{
	if (!ok) {
		std::cerr << what << ": failed\n";
		++Failures;
	}
}

struct Tri
{
	unsigned int i, j, k;
};

struct Entry
{
	Tri tri;
	unsigned int idx;	// node
};

// The source vertex (node, node-local index) behind a compact index.
SortingSource Source_Of(const SortingRunBuilder &b, unsigned int compact)
{
	return b.Sources[compact];
}

bool Same(const SortingSource &s, unsigned int node, unsigned int vertex)
{
	return s.Node == node && s.Vertex == vertex;
}

} // namespace

int main()
{
	// Two meshes interleaved by depth: A(0) A(0) B(1) A(0). Mesh A has 1000 vertices, B 50.
	{
		std::vector<Entry> tris = {
			{ { 900, 901, 2 }, 0 },
			{ { 2, 901, 3 }, 0 },
			{ { 10, 11, 12 }, 1 },
			{ { 500, 501, 502 }, 0 },
		};
		const unsigned int counts[2] = { 1000, 50 };
		SortingRunBuilder b;
		b.Build(tris.data(), unsigned(tris.size()), counts, 2, true);

		Check("three runs", b.Runs.size() == 3);
		Check("run 0", b.Runs[0].StartTri == 0 && b.Runs[0].TriCount == 2 && b.Runs[0].Node == 0);
		Check("run 1", b.Runs[1].StartTri == 2 && b.Runs[1].TriCount == 1 && b.Runs[1].Node == 1);
		Check("run 2", b.Runs[2].StartTri == 3 && b.Runs[2].TriCount == 1 && b.Runs[2].Node == 0);

		// Run 0 uses 4 distinct vertices (shared ones once), not A's thousand.
		Check("run 0 block", b.Runs[0].FirstVertex == 0 && b.Runs[0].VertexCount == 4);
		Check("run 1 block", b.Runs[1].FirstVertex == 4 && b.Runs[1].VertexCount == 3);
		Check("run 2 block", b.Runs[2].FirstVertex == 7 && b.Runs[2].VertexCount == 3);
		Check("vertices written", b.Sources.size() == 10);

		// Every triangle's corners point into its run's block, at the same source vertices as before.
		const std::vector<Entry> before = {
			{ { 900, 901, 2 }, 0 },
			{ { 2, 901, 3 }, 0 },
			{ { 10, 11, 12 }, 1 },
			{ { 500, 501, 502 }, 0 },
		};
		bool inside = true, same = true;
		for (size_t t = 0; t < tris.size(); ++t) {
			const SortingRun &run = b.Runs[t < 2 ? 0 : t - 1];
			const unsigned int got[3] = { tris[t].tri.i, tris[t].tri.j, tris[t].tri.k };
			const unsigned int want[3] = { before[t].tri.i, before[t].tri.j, before[t].tri.k };
			for (int c = 0; c < 3; ++c) {
				inside &= got[c] >= run.FirstVertex && got[c] < run.FirstVertex + run.VertexCount;
				same &= Same(Source_Of(b, got[c]), before[t].idx, want[c]);
			}
		}
		Check("corners inside their block", inside);
		Check("corners keep their vertex", same);
		Check("node kept", tris[2].idx == 1);
	}

	// A degenerate run (one vertex) is padded to 3: DX8Wrapper::Draw widens a draw of fewer than 3 vertices to the whole
	// vertex buffer.
	{
		std::vector<Entry> tris = { { { 7, 7, 7 }, 0 } };
		const unsigned int counts[1] = { 20 };
		SortingRunBuilder b;
		b.Build(tris.data(), 1, counts, 1, true);
		Check("degenerate padded", b.Runs.size() == 1 && b.Runs[0].VertexCount == 3 && b.Sources.size() == 3);
		Check("degenerate corners", tris[0].tri.i == 0 && tris[0].tri.j == 0 && tris[0].tri.k == 0);
		Check("padding repeats a vertex", Same(b.Sources[1], 0, 7) && Same(b.Sources[2], 0, 7));
	}

	// Reused builder: the dedup of the last build does not leak into the next.
	{
		SortingRunBuilder b;
		std::vector<Entry> first = { { { 1, 2, 3 }, 0 } };
		const unsigned int counts[1] = { 10 };
		b.Build(first.data(), 1, counts, 1, true);
		std::vector<Entry> second = { { { 1, 2, 3 }, 0 } };
		b.Build(second.data(), 1, counts, 1, true);
		Check("rebuild block", b.Runs.size() == 1 && b.Runs[0].FirstVertex == 0 && b.Runs[0].VertexCount == 3 && b.Sources.size() == 3);
		Check("rebuild corners", second[0].tri.i == 0 && second[0].tri.j == 1 && second[0].tri.k == 2);
	}

	// compact = false: the layout before 2026-12-27 (OPENW3D_SORT_RUN_RANGE=0): every mesh's whole vertex range in node
	// order, each run drawn with its mesh's whole range.
	{
		std::vector<Entry> tris = {
			{ { 4, 5, 6 }, 1 },
			{ { 0, 1, 2 }, 0 },
		};
		const unsigned int counts[2] = { 3, 8 };
		SortingRunBuilder b;
		b.Build(tris.data(), 2, counts, 2, false);
		Check("whole sources", b.Sources.size() == 11 && Same(b.Sources[0], 0, 0) && Same(b.Sources[3], 1, 0) && Same(b.Sources[10], 1, 7));
		Check("whole runs", b.Runs.size() == 2 && b.Runs[0].Node == 1 && b.Runs[0].FirstVertex == 3 && b.Runs[0].VertexCount == 8 &&
			b.Runs[1].Node == 0 && b.Runs[1].FirstVertex == 0 && b.Runs[1].VertexCount == 3);
		Check("whole corners", tris[0].tri.i == 7 && tris[0].tri.k == 9 && tris[1].tri.j == 1);
	}

	// Which meshes skip the depth sort: no blending (or one that replaces the colour), depth written, a less(-or-equal)
	// depth test. Their pixels do not depend on the drawing order.
	{
		Check("opaque skips the sort", Sorting_Order_Independent(true, true, true));
		Check("blended is sorted", !Sorting_Order_Independent(false, true, true));
		Check("no depth write is sorted", !Sorting_Order_Independent(true, false, true));
		Check("other depth test is sorted", !Sorting_Order_Independent(true, true, false));
	}

	// Order of the pool's triangles: those of order-independent meshes first, by mesh and in their own order (one draw
	// each), then the rest, which are depth sorted. Triangles arrive grouped by mesh in mesh order.
	{
		const unsigned int node_of[7] = { 0, 0, 1, 1, 1, 2, 3 };
		const bool independent[4] = { false, true, false, true };
		std::vector<unsigned int> order;
		const unsigned int hoisted = Sorting_Hoist_Order(node_of, 7, independent, order);
		const std::vector<unsigned int> want = { 2, 3, 4, 6, 0, 1, 5 };
		Check("hoisted count", hoisted == 4);
		Check("hoisted order", order == want);

		// The builder then gives each hoisted mesh one run with its vertices, ahead of the sorted runs.
		std::vector<Entry> tris = {
			{ { 0, 1, 2 }, 1 }, { { 2, 1, 3 }, 1 }, { { 3, 4, 0 }, 1 },
			{ { 0, 1, 2 }, 3 },
			{ { 5, 6, 7 }, 0 }, { { 0, 1, 2 }, 2 }, { { 7, 6, 8 }, 0 },
		};
		const unsigned int counts[4] = { 9, 5, 3, 3 };
		SortingRunBuilder b;
		b.Build(tris.data(), unsigned(tris.size()), counts, 4, true);
		Check("hoisted runs", b.Runs.size() == 5 && b.Runs[0].Node == 1 && b.Runs[0].TriCount == 3 && b.Runs[0].VertexCount == 5 &&
			b.Runs[1].Node == 3 && b.Runs[1].StartTri == 3 && b.Runs[1].TriCount == 1);
	}

	// An order-independent pass over an earlier sorted pass of the same vertices (the buggy's tyre: blended pass 0,
	// opaque pass 1) keeps its place: both passes' triangles lie at the same depth, and drawing the opaque one first
	// would reverse the pass order. Meshes whose vertices no earlier sorted node uses are drawn first.
	{
		const bool candidate[5] = { false, true, true, true, true };
		const unsigned long long begin[5] = { 100, 150, 300, 120, 400 };
		const unsigned long long end[5] = { 200, 160, 350, 130, 450 };
		bool hoist[5];
		Sorting_Hoistable(candidate, begin, end, 5, hoist);
		Check("blended node stays", !hoist[0]);
		Check("pass over an earlier sorted node stays", !hoist[1] && !hoist[3]);
		Check("separate vertices hoisted", hoist[2] && hoist[4]);
	}
	// A sorted node after an order-independent one does not hold it back (the opaque pass comes first anyway), and
	// a node kept in place holds back the later passes over it.
	{
		const bool candidate[3] = { true, false, true };
		const unsigned long long begin[3] = { 0, 0, 0 };
		const unsigned long long end[3] = { 10, 10, 10 };
		bool hoist[3];
		Sorting_Hoistable(candidate, begin, end, 3, hoist);
		Check("first pass hoisted", hoist[0]);
		Check("pass after a sorted pass stays", !hoist[1] && !hoist[2]);
	}

	// Nothing order-independent: the order is unchanged.
	{
		const unsigned int node_of[3] = { 0, 1, 1 };
		const bool independent[2] = { false, false };
		std::vector<unsigned int> order;
		Check("none hoisted", Sorting_Hoist_Order(node_of, 3, independent, order) == 0 && order == std::vector<unsigned int>({ 0, 1, 2 }));
	}

	if (Failures == 0) {
		std::cout << "sorting run tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
