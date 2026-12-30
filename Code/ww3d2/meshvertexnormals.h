/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

// Vertex normals of a mesh's draws (docs/RHI_DESIGN.md "Prelit meshes keep their vertex normals"). Lit meshes carry them
// for the lighting. Prelit meshes (PRELIT_MASK) did not: their light is baked, so DX8FVFCategoryContainer::Define_FVF left
// D3DFVF_NORMAL out unless an environment mapper read it. The W3D files store them all the same (smooth per smoothing
// group), and surface detail wanted them (SurfaceWear's planned edge mask, dropped: the shells are smooth-shaded; SurfaceWear
// keeps the DETAIL mark as its "static prelit mesh" test). Prelit meshes now
// carry them as DETAIL normals: the draw tells the backend (RhiDevice::SetDrawDetailNormal), which keeps them out of the
// lighting, ray tracing and grass placement, so the baked look stays as it was. No ww3d2 types: the tests use it.

#include <cstdlib>

enum class MeshVertexNormalUse
{
	NONE,		// not in the vertex: prelit with the switch off (the original behaviour)
	LIGHTING,	// lit at run time, or read by a mapper (environment maps): normals as D3D9 has them
	DETAIL,		// prelit: carried for surface detail only, never lit
};

// prelit: the mesh has PRELIT_MASK set; mappers_need_normals: one of its texture mappers reads normals
// (MeshMatDescClass::Do_Mappers_Need_Normals); prelit_normals_on: Prelit_Vertex_Normals_On(); sorted_fvf: the mesh is
// drawn with the sorting renderer's fixed FVF (dynamic_fvf_type, DX8FVFCategoryContainer::Define_FVF: SORT flag with
// sorting on). That FVF always carried the normal and its draws always lit with it, so such meshes stay LIGHTING whatever
// the rest: as DETAIL they got container lists of their own, which changed the draw order and with it the render states
// (D3DRS_AMBIENT of the last light environment) the sorted draws inherited at the flush (C&C_Field's waterfall went darker).
// The ambient is saved with each sorted draw since (sortingambient.h).
inline MeshVertexNormalUse Mesh_Vertex_Normal_Use(bool prelit, bool mappers_need_normals, bool prelit_normals_on, bool sorted_fvf)
{
	if (!prelit || mappers_need_normals || sorted_fvf) {
		return MeshVertexNormalUse::LIGHTING;
	}
	return prelit_normals_on ? MeshVertexNormalUse::DETAIL : MeshVertexNormalUse::NONE;
}

inline bool Mesh_Vertex_Normal_In_Fvf(MeshVertexNormalUse use)
{
	return use != MeshVertexNormalUse::NONE;
}

// Default of OPENW3D_PRELIT_NORMALS (docs/RHI_DESIGN.md: measured on C&C_Field, the cost is negligible).
constexpr bool PRELIT_VERTEX_NORMALS_DEFAULT = true;

// The switch's value: unset or empty keeps the default, else numeric like the other OPENW3D_ switches (atof: "on" is 0).
inline bool Prelit_Vertex_Normals_Switch(const char *env, bool default_on)
{
	if (env == nullptr || env[0] == '\0') {
		return default_on;
	}
	return std::atof(env) != 0.0;
}

// Read once: meshes are registered with their FVF at load, so the switch cannot change while a level is loaded.
inline bool Prelit_Vertex_Normals_On(void)
{
	static const bool on = Prelit_Vertex_Normals_Switch(std::getenv("OPENW3D_PRELIT_NORMALS"), PRELIT_VERTEX_NORMALS_DEFAULT);
	return on;
}
