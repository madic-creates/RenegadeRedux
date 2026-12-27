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

// Smooth vehicle meshes (GEO-02, docs/plans/2026-12-27-visual-geometry-improvements.md Task 2): the index of
// <HD folder>\meshes\meshes.json that setup/hd/hd_meshes.py writes, and the lookup behind HDMeshes::Find (hdmesh.h).
// Portable and header only, so tests/ww3d2/HDMeshTests.cpp checks it without the game.

#include <cctype>
#include <string>
#include <unordered_set>
#include <utility>

namespace hdmesh
{
	// The lower-case file name of a model name, without its folder: "Data\\V_Humvee.W3D" -> "v_humvee.w3d".
	inline std::string Base_Name(const char *name)
	{
		std::string out;
		if (name == nullptr) {
			return out;
		}
		const char *base = name;
		for (const char *p = name; *p != 0; ++p) {
			if (*p == '\\' || *p == '/') {
				base = p + 1;
			}
		}
		for (const char *p = base; *p != 0; ++p) {
			out += char(std::tolower((unsigned char)*p));
		}
		return out;
	}

	// The strings of the "files" array of meshes.json, as base names; empty when there is none or it is malformed.
	// meshes.json is the generator's own simple JSON ({"version": n, "level": n, "skins": b, "files": [...], and
	// "pending": [...] while a run is busy}); only "files" lists meshes the game may load.
	inline std::unordered_set<std::string> Parse_Index(const std::string &json)
	{
		std::unordered_set<std::string> files;
		const size_t key = json.find("\"files\"");
		if (key == std::string::npos) {
			return files;
		}
		size_t i = json.find_first_not_of(" \t\r\n", key + 7);
		if (i == std::string::npos || json[i] != ':') {
			return files;
		}
		i = json.find_first_not_of(" \t\r\n", i + 1);
		if (i == std::string::npos || json[i] != '[') {
			return files;
		}
		std::unordered_set<std::string> found;
		for (++i; i < json.size(); ++i) {
			const char c = json[i];
			if (c == ']') {
				return found;
			}
			if (c == '"') {
				const size_t end = json.find('"', i + 1);
				if (end == std::string::npos) {
					break;
				}
				const std::string name = json.substr(i + 1, end - i - 1);
				if (name.find('\\') == std::string::npos && name.find('/') == std::string::npos && !name.empty()) {
					found.insert(Base_Name(name.c_str()));
				}
				i = end;
			} else if (c != ',' && c != ' ' && c != '\t' && c != '\r' && c != '\n') {
				break;		// not a list of strings
			}
		}
		return files;	// unterminated: nothing
	}

	// The SmoothVehicles switch and the index. An explicit value (command line, environment, options screen) wins; the
	// INI value or --visual-defaults is a default, which capture runs (--capture-map) count as off, so regression
	// baselines stay comparable whether or not the meshes are generated (as HDTextures::Is_Enabled).
	class Index
	{
	public:
		void Set_Files(std::unordered_set<std::string> files) { Files = std::move(files); }
		void Set_Default(bool on)
		{
			if (Current == Setting::DEFAULT_ON || Current == Setting::DEFAULT_OFF) {
				Current = on ? Setting::DEFAULT_ON : Setting::DEFAULT_OFF;
			}
		}
		void Set_Enabled(bool on) { Current = on ? Setting::ON : Setting::OFF; }
		void Set_Capture_Mode(bool capture) { Capture = capture; }

		bool Has_Files() const { return !Files.empty(); }
		size_t Count() const { return Files.size(); }

		bool Is_Enabled() const
		{
			if (Files.empty()) {
				return false;
			}
			return Current == Setting::ON || (Current == Setting::DEFAULT_ON && !Capture);
		}

		bool Find(const char *w3d_name) const
		{
			if (w3d_name == nullptr || *w3d_name == 0 || !Is_Enabled()) {
				return false;
			}
			return Files.find(Base_Name(w3d_name)) != Files.end();
		}

	private:
		enum class Setting { DEFAULT_ON, DEFAULT_OFF, ON, OFF };
		Setting Current = Setting::DEFAULT_ON;		// the code default of RhiEnhancement::SMOOTH_VEHICLES
		bool Capture = false;
		std::unordered_set<std::string> Files;
	};
}
