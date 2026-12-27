// The level name the renderer picks its per-level settings by (level_render_name.h): a map started directly keeps its
// name, a savegame resolves to the map it was saved on, so a loaded campaign save gets the same colour grade (and
// pipeline manifest) as the mission started from the menu.

#include "level_render_name.h"

#include <iostream>
#include <string>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// Maps started directly keep their name.
	Check(Level_Render_Name("M02.mix", nullptr) == "M02.mix", "M02.mix stays M02.mix");
	Check(Level_Render_Name("C&C_Islands.mix", "") == "C&C_Islands.mix", "a multiplayer map keeps its name");
	Check(Level_Render_Name("M02.MIX", "M05.mix") == "M02.MIX", "a .mix name wins over a saved map name");
	// A level's .lsd becomes its .mix.
	Check(Level_Render_Name("M02.lsd", nullptr) == "M02.mix", "M02.lsd -> M02.mix");
	// A savegame becomes the map it was saved on (stored as .mix or .lsd, with or without a directory).
	Check(Level_Render_Name("savegame19.sav", "M02.mix") == "M02.mix", "savegame on M02.mix -> M02.mix");
	Check(Level_Render_Name("savegame19.sav", "M02.lsd") == "M02.mix", "savegame on M02.lsd -> M02.mix");
	Check(Level_Render_Name("data\\save\\savegame3.sav", "data\\M07.lsd") == "M07.mix", "directories are dropped");
	Check(Level_Render_Name("savegame3.sav", "levels/M11") == "M11.mix", "a saved name without extension gets .mix");
	// Without a saved map name the load name stays (nothing better is known).
	Check(Level_Render_Name("savegame19.sav", nullptr) == "savegame19.sav", "unknown save keeps its name");
	Check(Level_Render_Name("savegame19.sav", "") == "savegame19.sav", "empty saved name keeps the load name");
	Check(Level_Render_Name(nullptr, nullptr).empty(), "nullptr gives an empty name");
	// Needs_Saved_Map_Name: only names that are neither .mix nor .lsd need the save to be read.
	Check(!Needs_Saved_Map_Name("M02.mix"), "M02.mix needs no save lookup");
	Check(!Needs_Saved_Map_Name("m02.LSD"), "m02.LSD needs no save lookup");
	Check(Needs_Saved_Map_Name("savegame19.sav"), "a .sav needs the save lookup");
	Check(!Needs_Saved_Map_Name(nullptr), "nullptr needs no save lookup");
	Check(!Needs_Saved_Map_Name(""), "an empty name needs no save lookup");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "LevelRenderNameTests: all passed\n";
	return 0;
}
