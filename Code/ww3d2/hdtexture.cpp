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

#include "hdtexture.h"
#include "hdtexture_hud.h"
#include "hdmaterial_line.h"
#include "hdnormal_line.h"
#include "wwdebug.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <system_error>
#include <unordered_map>
#include <unordered_set>

namespace
{
	enum class Setting { DEFAULT, ON, OFF };

	Setting EnabledSetting = Setting::DEFAULT;
	bool SetByCommandLine = false;	// --hd-textures was given (the options screen greys its checkbox)
	unsigned MaxSize = 2048;
	std::string Directory = "Data\\HD";
	bool LogLoads = false;
	bool ConfigRead = false;
	bool CaptureMode = false;		// --capture-map: regression captures compare against the original textures

	std::once_flag IndexOnce;
	std::unordered_set<std::string> Index;		// lower case stems of the .dds files in Directory
	std::unordered_set<std::string> HudIndex;	// the same of Directory\hud (HD HUD, hdtexture_hud.h)
	hdhud::Switch HudSwitch;
	std::atomic<unsigned> LoggedLoads{0};

	struct Material { float Roughness, Metalness, Ao, Skin, Glass; };
	std::once_flag MaterialsOnce;
	std::unordered_map<std::string, Material> Materials;	// lower case stem -> materials.txt entry
	std::once_flag NormalsOnce;
	std::unordered_map<std::string, float> Normals;		// lower case stem -> relief depth (cm) of normals.txt

	std::string Lower(std::string s)
	{
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
		return s;
	}

	bool Parse_Switch(const char* value, bool& on)
	{
		if (!value) return false;
		if (!_stricmp(value, "on") || !_stricmp(value, "1") || !_stricmp(value, "true") || !_stricmp(value, "yes")) { on = true; return true; }
		if (!_stricmp(value, "off") || !_stricmp(value, "0") || !_stricmp(value, "false") || !_stricmp(value, "no")) { on = false; return true; }
		return false;
	}

	unsigned Round_Down_Pow2(unsigned v)
	{
		unsigned p = 1;
		while (p * 2 <= v && p < (1u << 15)) p *= 2;
		return p;
	}

	void Log(const char* text)
	{
		// Find() can run on several texture loader threads at once.
		static std::mutex log_mutex;
		std::lock_guard<std::mutex> lock(log_mutex);
		WWDEBUG_SAY(("%s\n", text));
		if (FILE* f = fopen("_hdtextures.log", "a")) {
			fprintf(f, "%s\n", text);
			fclose(f);
		}
	}

	// Environment defaults; the command line (parsed later in WinMain) overrides them.
	void Read_Environment()
	{
		if (ConfigRead) return;
		ConfigRead = true;
		bool on;
		if (Parse_Switch(getenv("OPENW3D_HD_TEXTURES"), on)) {
			EnabledSetting = on ? Setting::ON : Setting::OFF;
		}
		if (const char* v = getenv("OPENW3D_HD_TEXTURES_MAX")) {
			const int n = atoi(v);
			if (n >= 64) MaxSize = Round_Down_Pow2(unsigned(n));
		}
		if (const char* v = getenv("OPENW3D_HD_TEXTURES_DIR")) {
			if (*v) Directory = v;
		}
		LogLoads = Parse_Switch(getenv("OPENW3D_HD_TEXTURES_LOG"), on) && on;
	}

	void Index_Folder(const std::string& folder, std::unordered_set<std::string>& index)
	{
		std::error_code ec;
		std::filesystem::directory_iterator it(folder, ec), end;
		for (; !ec && it != end; it.increment(ec)) {
			if (!it->is_regular_file(ec)) continue;
			const std::filesystem::path& p = it->path();
			if (Lower(p.extension().string()) != ".dds") continue;
			index.insert(Lower(p.stem().string()));
		}
	}

	void Build_Index()
	{
		Read_Environment();
		Index_Folder(Directory, Index);
		Index_Folder(Directory + "\\hud", HudIndex);
		HudSwitch.Set_Capture_Mode(CaptureMode);
		char line[512];
		const bool enabled = !Index.empty() && EnabledSetting != Setting::OFF && !(EnabledSetting == Setting::DEFAULT && CaptureMode);
		snprintf(line, sizeof(line), "HD textures: %u replacements in %s, %s, max size %u; HD HUD: %u pictures, %s",
			unsigned(Index.size()), Directory.c_str(), enabled ? "enabled" : "disabled", MaxSize,
			unsigned(HudIndex.size()), !HudIndex.empty() && HudSwitch.Is_On() ? "enabled" : "disabled");
		Log(line);
	}

	void Ensure_Index()
	{
		std::call_once(IndexOnce, Build_Index);
	}

	// "path\foo.tga" -> "foo"
	std::string Stem_Of(const char* name)
	{
		const char* base = name;
		for (const char* p = name; *p; ++p) {
			if (*p == '\\' || *p == '/') base = p + 1;
		}
		std::string s(base);
		const size_t dot = s.find_last_of('.');
		if (dot != std::string::npos) s.resize(dot);
		return Lower(s);
	}
}

int HDTextures::Consume_Arguments(int argc, char* argv[])
{
	Read_Environment();
	int out = 1;
	for (int i = 1; i < argc; ++i) {
		const char* a = argv[i];
		const bool has_value = i + 1 < argc;
		if (!strcmp(a, "--capture-map")) {
			CaptureMode = true;	// kept for the game's own parser
		}
		if (!strcmp(a, "--hd-textures")) {
			bool on;
			if (!has_value || !Parse_Switch(argv[i + 1], on)) return -1;
			EnabledSetting = on ? Setting::ON : Setting::OFF;
			SetByCommandLine = true;
			++i;
			continue;
		}
		if (!strcmp(a, "--hd-textures-max")) {
			if (!has_value || atoi(argv[i + 1]) < 64) return -1;
			MaxSize = Round_Down_Pow2(unsigned(atoi(argv[i + 1])));
			++i;
			continue;
		}
		if (!strcmp(a, "--hd-textures-dir")) {
			if (!has_value) return -1;
			Directory = argv[i + 1];
			++i;
			continue;
		}
		argv[out++] = argv[i];
	}
	if (out < argc) argv[out] = nullptr;
	return out;
}

void HDTextures::Set_Default_Enabled(bool enabled)
{
	Read_Environment();
	if (EnabledSetting == Setting::DEFAULT && !enabled) {
		EnabledSetting = Setting::OFF;	// the Video option; an explicit switch (command line, environment) wins
	}
}

void HDTextures::Set_Enabled(bool enabled)
{
	Read_Environment();
	EnabledSetting = enabled ? Setting::ON : Setting::OFF;
}

bool HDTextures::Is_Set_By_Command_Line()
{
	return SetByCommandLine;
}

bool HDTextures::Is_Enabled()
{
	Ensure_Index();
	// On by default when the pack is installed; capture runs (regression baselines of the original
	// textures) only use it when it is switched on explicitly.
	if (EnabledSetting == Setting::OFF || (EnabledSetting == Setting::DEFAULT && CaptureMode)) return false;
	return !Index.empty();
}

unsigned HDTextures::Get_Max_Size()
{
	Read_Environment();
	return MaxSize;
}

std::string HDTextures::Get_Directory()
{
	Read_Environment();
	return Directory;
}

bool HDTextures::Is_Capture_Mode()
{
	return CaptureMode;
}

unsigned HDTextures::Get_Count()
{
	Ensure_Index();
	return unsigned(Index.size());
}

void HDTextures::Set_Hud_Enabled(bool enabled)
{
	HudSwitch.Set_Enabled(enabled);		// the index sets only the capture mode, which an explicit value ignores
}

void HDTextures::Set_Hud_Default_Enabled(bool enabled)
{
	HudSwitch.Set_Default(enabled);
}

bool HDTextures::Is_Hud_Enabled()
{
	Ensure_Index();
	return !HudIndex.empty() && HudSwitch.Is_On();
}

unsigned HDTextures::Get_Hud_Count()
{
	Ensure_Index();
	return unsigned(HudIndex.size());
}

bool HDTextures::Find(const char* texture_name, std::string* path)
{
	if (!texture_name || !*texture_name) return false;
	Ensure_Index();
	const std::string stem = Stem_Of(texture_name);
	// Lightmaps ("name+\N.tga") and anything else not in the pack keep the original.
	const hdhud::Source source = hdhud::Pick(Index.count(stem) != 0, Is_Enabled(), HudIndex.count(stem) != 0, Is_Hud_Enabled());
	if (source == hdhud::Source::NONE) return false;
	if (path) {
		*path = Directory + (source == hdhud::Source::HUD ? "\\hud\\" : "\\") + stem + ".dds";
		if (LogLoads && LoggedLoads.fetch_add(1) < 4000) {
			Log(("HD texture: " + std::string(texture_name) + " -> " + *path).c_str());
		}
	}
	return true;
}

// materials.txt: "stem<TAB>roughness<TAB>metalness<TAB>ao<TAB>category[<TAB>skin[<TAB>glass]]" (stems may contain spaces;
// hdmaterial_line.h: the skin share since HD version 12, the glass share since 22, 0 without them).
static void Load_Materials()
{
	Read_Environment();
	const std::string path = Directory + "\\materials\\materials.txt";
	FILE* f = fopen(path.c_str(), "r");
	if (!f) return;
	char line[1024];
	while (fgets(line, sizeof(line), f)) {
		if (line[0] == '#') continue;
		char* tab = strchr(line, '\t');
		if (!tab || tab == line) continue;
		*tab = 0;
		HDMaterialLine entry;
		if (!Parse_HD_Material_Line(tab + 1, entry)) continue;
		Materials[Lower(line)] = { entry.Roughness, entry.Metalness, entry.Ao, entry.Skin, entry.Glass };
	}
	fclose(f);
	char text[512];
	snprintf(text, sizeof(text), "HD textures: %u generated materials in %s", unsigned(Materials.size()), path.c_str());
	Log(text);
}

bool HDTextures::Find_Material(const char* texture_name, float* roughness, float* metalness, float* ao)
{
	if (!texture_name || !*texture_name) return false;
	std::call_once(MaterialsOnce, Load_Materials);
	const auto it = Materials.find(Stem_Of(texture_name));
	if (it == Materials.end()) return false;
	if (roughness) *roughness = it->second.Roughness;
	if (metalness) *metalness = it->second.Metalness;
	if (ao) *ao = it->second.Ao;
	return true;
}

float HDTextures::Find_Skin(const char* texture_name)
{
	if (!texture_name || !*texture_name) return 0.0f;
	std::call_once(MaterialsOnce, Load_Materials);
	const auto it = Materials.find(Stem_Of(texture_name));
	return it == Materials.end() ? 0.0f : it->second.Skin;
}

float HDTextures::Find_Glass(const char* texture_name)
{
	if (!texture_name || !*texture_name) return 0.0f;
	std::call_once(MaterialsOnce, Load_Materials);
	const auto it = Materials.find(Stem_Of(texture_name));
	return it == Materials.end() ? 0.0f : it->second.Glass;
}

// normals.txt: "stem<TAB>depth_cm<TAB>relief" (hdnormal_line.h); only textures with a relief have a line and a map.
static void Load_Normals()
{
	Read_Environment();
	const std::string path = Directory + "\\normals\\normals.txt";
	FILE* f = fopen(path.c_str(), "r");
	if (!f) return;
	char line[1024];
	std::string stem;
	float depth = 0.0f;
	while (fgets(line, sizeof(line), f)) {
		if (Parse_Hd_Normal_Line(line, &stem, &depth, nullptr)) {
			Normals[stem] = depth;
		}
	}
	fclose(f);
	char text[512];
	snprintf(text, sizeof(text), "HD textures: %u generated normal maps in %s", unsigned(Normals.size()), path.c_str());
	Log(text);
}

bool HDTextures::Find_Normal_Map(const char* texture_name, std::string* path, float* depth_cm)
{
	if (!texture_name || !*texture_name) return false;
	std::call_once(NormalsOnce, Load_Normals);
	const std::string stem = Stem_Of(texture_name);
	const auto it = Normals.find(stem);
	if (it == Normals.end()) return false;
	if (path) *path = Directory + "\\normals\\" + stem + "_nrm.png";
	if (depth_cm) *depth_cm = it->second;
	return true;
}

unsigned HDTextures::Get_Normal_Map_Count()
{
	std::call_once(NormalsOnce, Load_Normals);
	return unsigned(Normals.size());
}

std::string HDTextures::Detail_Tile_Path(const char* stem)
{
	Read_Environment();
	return Directory + "\\detail\\" + (stem ? stem : "") + ".png";
}

bool HDTextures::Find_Material_Map(const char* texture_name, std::string* path)
{
	if (!Find_Material(texture_name, nullptr, nullptr, nullptr)) return false;
	if (path) *path = Directory + "\\materials\\" + Stem_Of(texture_name) + "_mat.png";
	return true;
}
