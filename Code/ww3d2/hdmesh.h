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

#include "hdmesh_index.h"

#include <string>

// ----------------------------------------------------------------------------
//
// Smooth vehicle, character and building meshes (RhiEnhancement::SMOOTH_VEHICLES, GEO-02; SMOOTH_CHARACTERS;
// SMOOTH_BUILDINGS).
//
// The setup option "Smooth vehicle and character shapes" runs setup/hd/make_hd.py --meshes 1|2, which writes
// subdivided copies of the vehicle, prop and character models (v_*, dsp_*, p_*, w_rock*, c_*) to
// <HD folder>\meshes\<file>.w3d and lists them in meshes.json. When the file's option is on (c_* files:
// SmoothCharacters, the others: SmoothVehicles; hdmesh::Group_Of), WW3DAssetManager::Load_3D_Assets(const char *) loads
// such a file from there instead of from the archives. The index is read once (hdmesh_index.h); without it the options
// do nothing.
//
// Buildings (mg<xxx>_* / mn<xxx>_* files, and the building shells in the map terrain files that meshes.json lists under
// "buildings", e.g. mp_field.w3d; SmoothBuildings) are bevelled, not subdivided: their hard edges get a narrow
// rounded strip, so the shape differs from the original by a few centimetres. Building shells are terrain the level
// places mesh by mesh and that collides, so the vehicles' hidden-copy trick does not apply; instead the asset manager
// reads the archive's file too and gives each replacement mesh the original model as its collision shape
// (MeshModelClass::Set_Collision_Model): collision, hits and building damage stay exactly as before, and a level's vertex
// light solve, stored for the original's vertices, is carried over (MeshClass::Load_User_Lighting). A terrain file is
// megabytes of ground and rocks around a few shells, so for those the generator writes an overlay (meshes.json
// "overlays"): only the bevelled meshes. The asset manager loads them first, then the original file, whose meshes of the
// same name it does not add but uses as the collision shape of the bevelled ones.
//
// Switches: --smooth-vehicles on|off, OPENW3D_SMOOTH_VEHICLES=1|0, --smooth-characters on|off,
// OPENW3D_SMOOTH_CHARACTERS=1|0, --smooth-buildings on|off, OPENW3D_SMOOTH_BUILDINGS=1|0 (explicit), the INI values
// SmoothVehicles, SmoothCharacters and SmoothBuildings (default on; count as off in capture runs). OPENW3D_HD_MESHES_LOG=1 logs each replacement to _hdtextures.log.
//
// When a change applies: models are loaded on first use and freed when a level ends (WW3DAssetManager::Free_Assets
// from the level unload), so a change made during a map applies to the models loaded after it, fully from the next map.
//
// ----------------------------------------------------------------------------

namespace HDMeshes
{
	// If this model file has a generated replacement and the option is on, returns true and stores its on-disk path.
	bool Find(const char *w3d_name, std::string *path = nullptr);

	using Group = hdmesh::Group;

	// explicit: command line, environment, options screen
	void Set_Enabled(bool enabled, Group group = Group::VEHICLES);
	// the INI value or --visual-defaults; capture runs count it as off
	void Set_Default_Enabled(bool enabled, Group group = Group::VEHICLES);
	bool Is_Enabled(Group group = Group::VEHICLES);

	// meshes.json lists at least one file of the group (the options screen greys its checkbox out otherwise).
	bool Is_Generated(Group group = Group::VEHICLES);
	// The generated file holds only the meshes that changed (meshes.json "overlays": the map terrain files with building
	// shells, HD version 17 on); WW3DAssetManager loads the original file with them in place of its own.
	bool Is_Overlay(const char *w3d_name);
	// The switch a model file follows (hdmesh::Index::Group_Of: by name, and the map terrain files with building shells).
	Group Group_Of(const char *w3d_name);
	unsigned Get_Count();
}
