#pragma once

// The level name the renderer picks its per-level settings by (Rhi_Set_Level_Name: the colour grade of vk_filmic.h
// Level_Grade, the pipeline manifest). CombatManager::Load_Level_Threaded gets the name the level is loaded from: a
// map ("M02.mix"), a level's .lsd, or a savegame ("savegame19.sav"). A savegame would get the default grade and no
// manifest, so a campaign mission loaded from a save looked different from the same mission started from the menu
// (the snow of M02 pink and blown out without its SNOW_GRADE). The save names its map (SaveGameManager::Peek_Map_Name);
// that map's .mix name is used instead. Portable, no engine types: the tests use it.

#include <cstring>
#include <string>

namespace level_render_name_detail {

inline bool Ends_With_No_Case(const char *text, const char *suffix)
{
	const size_t n = std::strlen(text);
	const size_t m = std::strlen(suffix);
	if (n < m) {
		return false;
	}
	for (size_t i = 0; i < m; ++i) {
		char a = text[n - m + i];
		char b = suffix[i];
		a = (a >= 'A' && a <= 'Z') ? char(a - 'A' + 'a') : a;
		b = (b >= 'A' && b <= 'Z') ? char(b - 'A' + 'a') : b;
		if (a != b) {
			return false;
		}
	}
	return true;
}

// File name without directory and extension.
inline std::string Stem(const char *path)
{
	const char *name = path;
	for (const char *p = path; *p != '\0'; ++p) {
		if (*p == '/' || *p == '\\') {
			name = p + 1;
		}
	}
	std::string stem(name);
	const size_t dot = stem.rfind('.');
	if (dot != std::string::npos && dot != 0) {
		stem.erase(dot);
	}
	return stem;
}

} // namespace level_render_name_detail

// True if load_name is neither a map (.mix) nor a level (.lsd): a savegame, whose map has to be read from the file.
inline bool Needs_Saved_Map_Name(const char *load_name)
{
	if (load_name == nullptr || *load_name == '\0') {
		return false;
	}
	return !level_render_name_detail::Ends_With_No_Case(load_name, ".mix") &&
		!level_render_name_detail::Ends_With_No_Case(load_name, ".lsd");
}

// load_name: what the level is loaded from. saved_map: the map name stored in the savegame (only read when
// Needs_Saved_Map_Name), nullptr or empty if unknown.
inline std::string Level_Render_Name(const char *load_name, const char *saved_map)
{
	if (load_name == nullptr) {
		return std::string();
	}
	if (level_render_name_detail::Ends_With_No_Case(load_name, ".mix")) {
		return load_name;
	}
	if (level_render_name_detail::Ends_With_No_Case(load_name, ".lsd")) {
		return level_render_name_detail::Stem(load_name) + ".mix";
	}
	if (saved_map != nullptr && *saved_map != '\0') {
		return level_render_name_detail::Stem(saved_map) + ".mix";
	}
	return load_name;
}
