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

#include <string>

// ----------------------------------------------------------------------------
//
// Smooth vehicle meshes (RhiEnhancement::SMOOTH_VEHICLES, GEO-02).
//
// The setup option "Smooth vehicle shapes" runs setup/hd/make_hd.py --meshes 1|2, which writes subdivided copies of
// the vehicle and prop models (v_*, dsp_*, p_*, w_rock*) to <HD folder>\meshes\<file>.w3d and lists them in
// meshes.json. When the option is on, WW3DAssetManager::Load_3D_Assets(const char *) loads such a file from there
// instead of from the archives. The index is read once (hdmesh_index.h); without it the option does nothing.
//
// Switches: --smooth-vehicles on|off, OPENW3D_SMOOTH_VEHICLES=1|0 (explicit), the INI value SmoothVehicles (default
// on; counts as off in capture runs). OPENW3D_HD_MESHES_LOG=1 logs each replacement to _hdtextures.log.
//
// When a change applies: models are loaded on first use and freed when a level ends (WW3DAssetManager::Free_Assets
// from the level unload), so a change made during a map applies to the models loaded after it, fully from the next map.
//
// ----------------------------------------------------------------------------

namespace HDMeshes
{
	// If this model file has a generated replacement and the option is on, returns true and stores its on-disk path.
	bool Find(const char *w3d_name, std::string *path = nullptr);

	void Set_Enabled(bool enabled);				// explicit: command line, environment, options screen
	void Set_Default_Enabled(bool enabled);		// the INI value or --visual-defaults; capture runs count it as off
	bool Is_Enabled();

	// meshes.json lists at least one file (the options screen greys the checkbox out otherwise).
	bool Is_Generated();
	unsigned Get_Count();
}
