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
** Draws of the sorting pool (SortingRendererClass::Flush_Sorting_Pool). Header-only so it is testable without the
** renderer (tests/ww3d2/SortingRunTests.cpp).
**
** The pool sorts the triangles of all overlapping sorted meshes by depth and draws each run of consecutive triangles
** of one mesh as one draw. Interleaved meshes (decals and glass close together, far more of them once subdivided)
** split into hundreds of runs of one or two triangles. Each run used to be drawn with its mesh's whole vertex range,
** which the backend copies per draw (35 MB a frame with the level 2 subdivided vehicles), and the smallest to largest
** index of a run is not much better: a subdivided mesh appends its new vertices at the end. So the dynamic vertex
** buffer is laid out per run instead: each run gets a block of just the vertices it uses, each once.
*/

#pragma once

#include <vector>

struct SortingRun
{
	unsigned int StartTri = 0;		// first triangle in the sorted order
	unsigned int TriCount = 0;
	unsigned int Node = 0;			// mesh (index into the pool's nodes)
	unsigned int FirstVertex = 0;	// its block in the dynamic vertex buffer
	unsigned int VertexCount = 0;
};

struct SortingSource
{
	unsigned int Node = 0;			// mesh
	unsigned int Vertex = 0;		// vertex index local to the mesh
};

class SortingRunBuilder
{
public:
	std::vector<SortingRun> Runs;
	std::vector<SortingSource> Sources;	// what to write at each vertex of the dynamic buffer

	// tris[0..count): depth-sorted entries with .idx (mesh) and .tri.i/.j/.k (mesh-local vertex indices, below
	// node_vertex_counts[mesh]). Their indices are rewritten to indices into the dynamic buffer that Sources describes.
	// compact = false keeps the layout before 2026-12-27 (OPENW3D_SORT_RUN_RANGE=0, for comparisons): every mesh's whole
	// range in mesh order, each run drawn with it.
	template <class Entry>
	void Build(Entry *tris, unsigned int count, const unsigned int *node_vertex_counts, unsigned int node_count, bool compact)
	{
		Runs.clear();
		Sources.clear();
		Compact = compact;
		NodeBase.resize(node_count);
		unsigned int total = 0;
		for (unsigned int n = 0; n < node_count; ++n) {
			NodeBase[n] = total;
			total += node_vertex_counts[n];
		}
		if (!compact) {
			for (unsigned int n = 0; n < node_count; ++n) {
				for (unsigned int v = 0; v < node_vertex_counts[n]; ++v) {
					Sources.push_back({ n, v });
				}
			}
		} else {
			Slot.resize(total);
			Stamp.assign(total, 0u);
		}
		for (unsigned int t = 0; t < count; ++t) {
			const unsigned int node = tris[t].idx;
			if (Runs.empty() || Runs.back().Node != node) {
				Close_Run();
				SortingRun run;
				run.StartTri = t;
				run.Node = node;
				run.FirstVertex = compact ? unsigned(Sources.size()) : NodeBase[node];
				run.VertexCount = compact ? 0 : node_vertex_counts[node];
				Runs.push_back(run);
			}
			++Runs.back().TriCount;
			unsigned int *corners[3] = { &tris[t].tri.i, &tris[t].tri.j, &tris[t].tri.k };
			for (unsigned int *c : corners) {
				if (!compact) {
					*c += NodeBase[node];
					continue;
				}
				const unsigned int key = NodeBase[node] + *c;
				const unsigned int stamp = unsigned(Runs.size());	// this run; 0 = never
				if (Stamp[key] != stamp) {
					Stamp[key] = stamp;
					Slot[key] = unsigned(Sources.size());
					Sources.push_back({ node, *c });
				}
				*c = Slot[key];
			}
		}
		Close_Run();
	}

private:
	std::vector<unsigned int> NodeBase;	// first vertex of each mesh in one numbering of all meshes
	std::vector<unsigned int> Slot;		// per vertex of that numbering: where the current run wrote it
	std::vector<unsigned int> Stamp;		// per vertex: run (1-based) that wrote Slot
	bool Compact = true;

	// Ends the compact block of the last run. DX8Wrapper::Draw widens a draw of fewer than 3 vertices to the whole vertex
	// buffer, so a degenerate run's block is padded with copies of its first vertex.
	void Close_Run()
	{
		if (!Compact || Runs.empty()) {
			return;
		}
		SortingRun &run = Runs.back();
		while (Sources.size() - run.FirstVertex < 3) {
			Sources.push_back(Sources[run.FirstVertex]);
		}
		run.VertexCount = unsigned(Sources.size()) - run.FirstVertex;
	}
};
