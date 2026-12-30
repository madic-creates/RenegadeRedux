// Vertex normals of a mesh's draws (meshvertexnormals.h): which meshes carry their stored normals, and which of those
// carry them for surface detail only (prelit static meshes: the baked lighting must not start using them).

#include "meshvertexnormals.h"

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
	// Lit at run time: the normals light the mesh, whatever the switch.
	Check(Mesh_Vertex_Normal_Use(false, false, true, false) == MeshVertexNormalUse::LIGHTING, "dynamic mesh: LIGHTING");
	Check(Mesh_Vertex_Normal_Use(false, false, false, false) == MeshVertexNormalUse::LIGHTING, "dynamic mesh, switch off: LIGHTING");
	Check(Mesh_Vertex_Normal_Use(false, true, true, false) == MeshVertexNormalUse::LIGHTING, "dynamic mesh with env mapper: LIGHTING");

	// Prelit with a mapper that reads normals (environment maps): as before, the normals feed the mapper.
	Check(Mesh_Vertex_Normal_Use(true, true, true, false) == MeshVertexNormalUse::LIGHTING, "prelit with env mapper: LIGHTING");
	Check(Mesh_Vertex_Normal_Use(true, true, false, false) == MeshVertexNormalUse::LIGHTING, "prelit with env mapper, switch off: LIGHTING");

	// Plain prelit: the stored normals ride along for surface detail only, or not at all with the switch off.
	Check(Mesh_Vertex_Normal_Use(true, false, true, false) == MeshVertexNormalUse::DETAIL, "prelit: DETAIL");
	Check(Mesh_Vertex_Normal_Use(true, false, false, false) == MeshVertexNormalUse::NONE, "prelit, switch off: NONE (no normal in the FVF)");

	// Sorted meshes go into the sorting renderer's one FVF (dynamic_fvf_type), which always carried the normal and whose
	// draws always lit with it: prelit or not, switch on or off, they stay LIGHTING (no lists of their own, no detail flag),
	// so the order of the draws and the render states the sorted draws inherit stay as they were (C&C_Field waterfall).
	Check(Mesh_Vertex_Normal_Use(true, false, true, true) == MeshVertexNormalUse::LIGHTING, "sorted prelit: LIGHTING, as before");
	Check(Mesh_Vertex_Normal_Use(true, false, false, true) == MeshVertexNormalUse::LIGHTING, "sorted prelit, switch off: LIGHTING");
	Check(Mesh_Vertex_Normal_Use(true, true, true, true) == MeshVertexNormalUse::LIGHTING, "sorted prelit with env mapper: LIGHTING");
	Check(Mesh_Vertex_Normal_Use(false, false, true, true) == MeshVertexNormalUse::LIGHTING, "sorted dynamic mesh: LIGHTING");

	// The FVF gets D3DFVF_NORMAL for LIGHTING and DETAIL, not for NONE.
	Check(Mesh_Vertex_Normal_In_Fvf(MeshVertexNormalUse::LIGHTING), "LIGHTING puts the normal in the FVF");
	Check(Mesh_Vertex_Normal_In_Fvf(MeshVertexNormalUse::DETAIL), "DETAIL puts the normal in the FVF");
	Check(!Mesh_Vertex_Normal_In_Fvf(MeshVertexNormalUse::NONE), "NONE leaves the normal out of the FVF");

	// The switch: numeric like the other OPENW3D_ switches (atof), unset keeps the default.
	Check(Prelit_Vertex_Normals_Switch(nullptr, true), "unset: default on");
	Check(!Prelit_Vertex_Normals_Switch(nullptr, false), "unset: default off");
	Check(!Prelit_Vertex_Normals_Switch("0", true), "\"0\" turns it off");
	Check(Prelit_Vertex_Normals_Switch("1", false), "\"1\" turns it on");
	Check(!Prelit_Vertex_Normals_Switch("on", true), "\"on\" is not a number: off, like the other switches");
	Check(Prelit_Vertex_Normals_Switch("", true), "empty: default");

	if (Failures == 0) {
		std::cout << "mesh vertex normals tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
