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

	// The strings of the "files" array of meshes.json (or of another array, by its key), as base names; empty when there
	// is none or it is malformed. meshes.json is the generator's own simple JSON ({"version": n, "level": n, "skins": b,
	// "files": [...], "buildings": [...], "overlays": [...], and "pending": [...] while a run is busy}); only "files"
	// lists meshes the game may load, "buildings" the map terrain files among them whose building shells were bevelled
	// (SmoothBuildings), "overlays" the files among them that hold only their changed meshes (HD version 17: the
	// terrain files; the game loads the original file and takes these meshes in place of its own).
	inline std::unordered_set<std::string> Parse_Index(const std::string &json, const char *array = "files")
	{
		std::unordered_set<std::string> files;
		const std::string quoted = std::string("\"") + array + "\"";
		const size_t key = json.find(quoted);
		if (key == std::string::npos) {
			return files;
		}
		size_t i = json.find_first_not_of(" \t\r\n", key + quoted.size());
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

	// Which switch a model file follows: characters (c_* files: bodies, heads, their LODs) follow SmoothCharacters, the
	// base buildings (mg<xxx>_* GDI and mn<xxx>_* Nod structures: exteriors, interiors, MCTs) SmoothBuildings, every other
	// generated file (v_*, dsp_*, p_*, w_rock*) SmoothVehicles.
	enum class Group { VEHICLES, CHARACTERS, BUILDINGS, COUNT };

	inline bool Is_Building_Name(const std::string &base)
	{
		if (base.size() < 6 || base[0] != 'm' || (base[1] != 'g' && base[1] != 'n') || base[5] != '_') {
			return false;
		}
		for (int i = 2; i < 5; ++i) {
			if (!std::isalpha((unsigned char)base[i])) {
				return false;
			}
		}
		return true;
	}

	inline Group Group_Of(const char *w3d_name)
	{
		const std::string base = Base_Name(w3d_name);
		if (base.compare(0, 2, "c_") == 0) {
			return Group::CHARACTERS;
		}
		return Is_Building_Name(base) ? Group::BUILDINGS : Group::VEHICLES;
	}

	// The SmoothVehicles, SmoothCharacters and SmoothBuildings switches and the index. An explicit value (command line, environment,
	// options screen) wins; the INI value or --visual-defaults is a default, which capture runs (--capture-map) count as
	// off, so regression baselines stay comparable whether or not the meshes are generated (as HDTextures::Is_Enabled).
	// The group argument defaults to the vehicles, the switch this index had first.
	class Index
	{
	public:
		// buildings: the listed map terrain files with bevelled building shells (meshes.json "buildings"); overlays: the
		// listed files that hold only their changed meshes (meshes.json "overlays").
		void Set_Files(std::unordered_set<std::string> files, std::unordered_set<std::string> buildings = {},
			std::unordered_set<std::string> overlays = {})
		{
			Files = std::move(files);
			Buildings = std::move(buildings);
			Overlays = std::move(overlays);
			for (size_t &n : Counts) {
				n = 0;
			}
			for (const std::string &name : Files) {
				++Counts[int(Group_Of(name.c_str()))];
			}
		}

		// hdmesh::Group_Of, plus the terrain files listed under "buildings".
		Group Group_Of(const char *w3d_name) const
		{
			const Group group = hdmesh::Group_Of(w3d_name);
			if (group == Group::VEHICLES && !Buildings.empty() && Buildings.count(Base_Name(w3d_name)) != 0) {
				return Group::BUILDINGS;
			}
			return group;
		}
		void Set_Default(bool on, Group group = Group::VEHICLES)
		{
			Setting &current = Current[int(group)];
			if (current == Setting::DEFAULT_ON || current == Setting::DEFAULT_OFF) {
				current = on ? Setting::DEFAULT_ON : Setting::DEFAULT_OFF;
			}
		}
		void Set_Enabled(bool on, Group group = Group::VEHICLES) { Current[int(group)] = on ? Setting::ON : Setting::OFF; }
		void Set_Capture_Mode(bool capture) { Capture = capture; }

		bool Has_Files() const { return !Files.empty(); }
		bool Has_Files(Group group) const { return Counts[int(group)] != 0; }
		size_t Count() const { return Files.size(); }
		size_t Count(Group group) const { return Counts[int(group)]; }

		bool Is_Enabled(Group group = Group::VEHICLES) const
		{
			if (!Has_Files(group)) {
				return false;
			}
			const Setting current = Current[int(group)];
			return current == Setting::ON || (current == Setting::DEFAULT_ON && !Capture);
		}

		// The file holds only replacement meshes, to be loaded together with the original file (Find decides whether).
		bool Is_Overlay(const char *w3d_name) const
		{
			const std::string base = Base_Name(w3d_name);
			return Overlays.count(base) != 0 && Files.count(base) != 0;
		}

		bool Find(const char *w3d_name) const
		{
			if (w3d_name == nullptr || *w3d_name == 0 || !Is_Enabled(Group_Of(w3d_name))) {
				return false;
			}
			return Files.find(Base_Name(w3d_name)) != Files.end();
		}

	private:
		enum class Setting { DEFAULT_ON, DEFAULT_OFF, ON, OFF };
		// The code defaults of RhiEnhancement::SMOOTH_VEHICLES, SMOOTH_CHARACTERS and SMOOTH_BUILDINGS.
		Setting Current[int(Group::COUNT)] = { Setting::DEFAULT_ON, Setting::DEFAULT_ON, Setting::DEFAULT_ON };
		bool Capture = false;
		std::unordered_set<std::string> Files;
		std::unordered_set<std::string> Buildings;
		std::unordered_set<std::string> Overlays;
		size_t Counts[int(Group::COUNT)] = {};
	};
}
