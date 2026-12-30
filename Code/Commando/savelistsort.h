#pragma once

#include <chrono>

// Order of the time and date columns in the load and save game menus: the full time stamp of the file (date and time of day),
// never the shown text. Negative when the first save is older, positive when it is newer, 0 for the same time.
inline int Compare_Save_Times(std::chrono::system_clock::time_point time1, std::chrono::system_clock::time_point time2)
{
	if (time1 < time2) {
		return -1;
	}
	return time2 < time1 ? 1 : 0;
}
