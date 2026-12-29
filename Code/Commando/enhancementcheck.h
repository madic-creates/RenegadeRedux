#pragma once

// OpenW3D: enhancement checkboxes of the options tabs (dlgconfigvideotab.cpp, rhi_enhancements.h rows): what a box
// shows when the options open and what closing them writes back. Every row of a tab's table goes through both, so a
// row cannot open off while its option is on (and then turn the option off on the next close). Portable, header
// only: tests/Commando/EnhancementCheckTests.cpp.

// Shown when the options open: the player's option; a forced one (command line, environment) shows the value this run
// uses (the device's value with the environment winning, Effective_Enhancement).
inline bool Enhancement_Check_Shown(int option_value, bool forced, bool effective)
{
	return forced ? effective : option_value != 0;
}

// Written when the options close: 1 or 0 for the box; nothing for a forced one (the INI keeps the player's value and
// the forced one stays in effect). Returns whether there is a value to write.
inline bool Enhancement_Check_Written(bool checked, bool forced, int &value)
{
	if (forced) {
		return false;
	}
	value = checked ? 1 : 0;
	return true;
}
