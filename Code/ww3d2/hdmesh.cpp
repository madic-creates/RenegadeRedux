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

#include "hdmesh.h"
#include "hdmesh_index.h"
#include "hdtexture.h"
#include "wwdebug.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>

namespace
{
	hdmesh::Index Meshes;
	std::once_flag IndexOnce;
	bool LogLoads = false;

	std::string Folder()
	{
		return HDTextures::Get_Directory() + "\\meshes";
	}

	void Log(const char *text)
	{
		WWDEBUG_SAY(("%s\n", text));
		if (FILE *f = fopen("_hdtextures.log", "a")) {
			fprintf(f, "%s\n", text);
			fclose(f);
		}
	}

	void Load_Index()
	{
		const char *log = getenv("OPENW3D_HD_MESHES_LOG");
		LogLoads = log != nullptr && log[0] != 0 && strcmp(log, "0") != 0;
		Meshes.Set_Capture_Mode(HDTextures::Is_Capture_Mode());
		const std::string path = Folder() + "\\meshes.json";
		std::string json;
		if (FILE *f = fopen(path.c_str(), "rb")) {
			char buffer[4096];
			size_t n;
			while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0) {
				json.append(buffer, n);
			}
			fclose(f);
		}
		Meshes.Set_Files(hdmesh::Parse_Index(json), hdmesh::Parse_Index(json, "buildings"), hdmesh::Parse_Index(json, "overlays"));
		char line[512];
		snprintf(line, sizeof(line), "HD meshes: %u smooth models in %s, vehicles %u %s, characters %u %s, buildings %u %s",
			unsigned(Meshes.Count()), path.c_str(),
			unsigned(Meshes.Count(hdmesh::Group::VEHICLES)), Meshes.Is_Enabled(hdmesh::Group::VEHICLES) ? "enabled" : "disabled",
			unsigned(Meshes.Count(hdmesh::Group::CHARACTERS)), Meshes.Is_Enabled(hdmesh::Group::CHARACTERS) ? "enabled" : "disabled",
			unsigned(Meshes.Count(hdmesh::Group::BUILDINGS)), Meshes.Is_Enabled(hdmesh::Group::BUILDINGS) ? "enabled" : "disabled");
		Log(line);
	}

	void Ensure_Index()
	{
		std::call_once(IndexOnce, Load_Index);
	}
}

bool HDMeshes::Find(const char *w3d_name, std::string *path)
{
	Ensure_Index();
	if (!Meshes.Find(w3d_name)) {
		return false;
	}
	if (path != nullptr) {
		*path = Folder() + "\\" + hdmesh::Base_Name(w3d_name);
		if (LogLoads) {
			Log(("HD mesh: " + std::string(w3d_name) + " -> " + *path).c_str());
		}
	}
	return true;
}

// The setters do not read the index: they run while the command line is parsed, before the working directory is final.
void HDMeshes::Set_Enabled(bool enabled, Group group)
{
	Meshes.Set_Enabled(enabled, group);
}

void HDMeshes::Set_Default_Enabled(bool enabled, Group group)
{
	Meshes.Set_Default(enabled, group);
}

bool HDMeshes::Is_Enabled(Group group)
{
	Ensure_Index();
	return Meshes.Is_Enabled(group);
}

bool HDMeshes::Is_Generated(Group group)
{
	Ensure_Index();
	return Meshes.Has_Files(group);
}

bool HDMeshes::Is_Overlay(const char *w3d_name)
{
	Ensure_Index();
	return Meshes.Is_Overlay(w3d_name);
}

HDMeshes::Group HDMeshes::Group_Of(const char *w3d_name)
{
	Ensure_Index();
	return Meshes.Group_Of(w3d_name);
}

unsigned HDMeshes::Get_Count()
{
	Ensure_Index();
	return unsigned(Meshes.Count());
}
