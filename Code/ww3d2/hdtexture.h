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
// High resolution texture pack override.
//
// Replacement textures are DXT1/DXT5 .dds files, or BC7 in a DX10 header (full mip chain), in an
// override folder, Data\HD\ by default, named after the original texture with a
// .dds extension (foo.tga or foo.dds -> Data\HD\foo.dds). When the pack is
// enabled, DDSFileClass reads the replacement from disk instead of the copy in
// the .mix archives; textures without a replacement load as before.
//
// Switches (the command line wins over the environment):
//   --hd-textures on|off          OPENW3D_HD_TEXTURES=1|0     (default: off)
//   --hd-textures-max <pixels>    OPENW3D_HD_TEXTURES_MAX=N   (largest mip 0 side used, default 2048;
//                                                              bigger replacements drop top mips)
//   --hd-textures-dir <path>      OPENW3D_HD_TEXTURES_DIR=... (override folder)
//
// HD HUD (hdtexture_hud.h): the HUD and purchase-screen pictures the setup upscaled are in the hud subfolder
// (Data\HD\hud\hud_main.dds). They follow their own option HdHud (--hd-hud, OPENW3D_HD_HUD, on by default, counts as off
// in capture runs unless explicit), not the switches above; a world replacement of the same name wins while HD textures
// are on. The HUD's 2D coordinates are pixels of the original (TextureClass::Get_Original_Width).
//
// ----------------------------------------------------------------------------

namespace HDTextures
{
	// Removes the --hd-textures* arguments from argv (so the regular parser never
	// sees them) and applies them. Returns the new argc; -1 on a malformed value.
	int Consume_Arguments(int argc, char* argv[]);

	void Set_Enabled(bool enabled);
	void Set_Default_Enabled(bool enabled);	// Video option: only turns it off, and only without an explicit switch
	bool Is_Enabled();
	bool Is_Set_By_Command_Line();	// --hd-textures on|off was given

	// Largest top-level dimension an HD replacement may load at (power of two).
	unsigned Get_Max_Size();

	// If an HD replacement exists for this texture name (any extension, path is
	// ignored), returns true and stores the on-disk path of the .dds in path.
	bool Find(const char* texture_name, std::string* path = nullptr);

	// Generated material of a texture (hdtex/build_materials.py: <dir>\materials\materials.txt, the
	// averages of <stem>_mat.png). Independent of the HD switch: originals have entries too. Returns
	// false when there is no entry; values are 0..1 (roughness, metalness, ambient occlusion).
	bool Find_Material(const char* texture_name, float* roughness, float* metalness, float* ao);

	// Share of skin texels of a texture (materials.txt sixth column, the material map's alpha; HD version 12): 0 without an
	// entry or the column (older sets, whose maps carry 255 in alpha everywhere).
	float Find_Skin(const char* texture_name);

	// Share of glass texels of a texture (materials.txt seventh column; the alpha of the maps of pictures without skin, HD
	// version 22, vk_glass.h): 0 without an entry or the column.
	float Find_Glass(const char* texture_name);

	// The per-pixel material map of a texture (<dir>\materials\<stem>_mat.png: R roughness, G metalness, B AO, A skin or glass). True
	// when materials.txt has an entry for it; path receives where the PNG should be (it may still be missing).
	bool Find_Material_Map(const char* texture_name, std::string* path);

	// The generated height and normal map of a texture (<dir>\normals\<stem>_nrm.png: RGB tangent-space normal, A height;
	// setup/hd/hd_height.py, HD version 23) and its relief depth in cm (normals.txt, hdnormal_line.h). True when normals.txt
	// lists it; path receives where the PNG should be (it may still be missing). Independent of the HD switch, like the
	// materials; the game option GeneratedNormalMaps decides whether the renderer uses it.
	bool Find_Normal_Map(const char* texture_name, std::string* path, float* depth_cm);

	// Textures listed in normals.txt (0: not generated; the options screen greys Generated normal maps).
	unsigned Get_Normal_Map_Count();

	// Where a close-range detail tile should be (<dir>\detail\<stem>.png, setup/hd/build_detail.py; it may be missing).
	// Independent of the HD switch, like the materials.
	std::string Detail_Tile_Path(const char* stem);

	// Number of replacements found in the override folder.
	unsigned Get_Count();

	// HD HUD (hdtexture_hud.h). explicit: command line, environment, options screen; default: the INI value or
	// --visual-defaults, which capture runs count as off.
	void Set_Hud_Enabled(bool enabled);
	void Set_Hud_Default_Enabled(bool enabled);
	bool Is_Hud_Enabled();			// on and the pictures are there
	unsigned Get_Hud_Count();		// pictures in the hud subfolder (0: not generated)

	// The override folder (Data\HD unless --hd-textures-dir / OPENW3D_HD_TEXTURES_DIR); the smooth vehicle meshes live in
	// its meshes subfolder (hdmesh.h).
	std::string Get_Directory();

	// --capture-map was given: regression captures, where generated replacements count as off unless switched on.
	bool Is_Capture_Mode();
}
