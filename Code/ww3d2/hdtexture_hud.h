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

// HD HUD pictures (RhiEnhancement::HD_HUD, HdHud): the switch and which folder a texture's replacement comes from.
// Portable and header only, so tests/ww3d2/HDHudTests.cpp checks it without the game; HDTextures (hdtexture.h) uses it.
//
// The HD generator (setup/hd/make_hd.py make_hud) writes the 2D pictures of the HUD and the purchase screen (hud_*,
// hd_reticle*) to <HD folder>\hud\<stem>.dds, 4x the original. They follow their own option, not the HD textures switch:
// a player can keep the original world textures and still get a sharp HUD, or the other way round.

namespace hdhud
{
	// HdHud. An explicit value (command line, environment, options screen) wins; the INI value or --visual-defaults is a
	// default, which capture runs (--capture-map) count as off, so regression baselines keep the original HUD whether or
	// not the pictures are generated (as HDTextures::Is_Enabled and the smooth meshes).
	class Switch
	{
	public:
		void Set_Default(bool on)
		{
			if (Current == Setting::DEFAULT_ON || Current == Setting::DEFAULT_OFF) {
				Current = on ? Setting::DEFAULT_ON : Setting::DEFAULT_OFF;
			}
		}
		void Set_Enabled(bool on) { Current = on ? Setting::ON : Setting::OFF; }
		void Set_Capture_Mode(bool capture) { Capture = capture; }
		bool Is_On() const { return Current == Setting::ON || (Current == Setting::DEFAULT_ON && !Capture); }

	private:
		enum class Setting { DEFAULT_ON, DEFAULT_OFF, ON, OFF };
		Setting Current = Setting::DEFAULT_ON;		// the code default of RhiEnhancement::HD_HUD
		bool Capture = false;
	};

	enum class Source { NONE, WORLD, HUD };

	// in_world / in_hud: the stem has a file in <HD folder> / <HD folder>\hud; world_on / hud_on: HD textures / HD HUD.
	inline Source Pick(bool in_world, bool world_on, bool in_hud, bool hud_on)
	{
		if (in_world && world_on) {
			return Source::WORLD;
		}
		if (in_hud && hud_on) {
			return Source::HUD;
		}
		return Source::NONE;
	}
}
