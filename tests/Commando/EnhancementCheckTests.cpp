// Enhancement checkboxes of the options tabs (enhancementcheck.h): what a box shows when the options open and what
// closing them writes back. A box that opened off for an option that was on (Sharp HUD text) turned the option off
// on the next close.

#include "enhancementcheck.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAILED: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	// Not forced: the box shows the INI value, whatever the environment says.
	Check(Enhancement_Check_Shown(1, false, false), "option on shows on");
	Check(!Enhancement_Check_Shown(0, false, true), "option off shows off");
	Check(Enhancement_Check_Shown(2, false, false), "any non-zero option value shows on");
	// Forced (command line or environment): the box shows the value this run uses.
	Check(Enhancement_Check_Shown(0, true, true), "forced on shows on");
	Check(!Enhancement_Check_Shown(1, true, false), "forced off shows off");

	// Closing writes the box for an option that is not forced, nothing for a forced one.
	int value = -1;
	Check(Enhancement_Check_Written(true, false, value) && value == 1, "checked writes 1");
	Check(Enhancement_Check_Written(false, false, value) && value == 0, "unchecked writes 0");
	value = 7;
	Check(!Enhancement_Check_Written(true, true, value) && value == 7, "forced writes nothing");

	// Round trip: opening and closing the options without a click keeps every option value.
	for (int option = 0; option <= 1; ++option) {
		for (int effective = 0; effective <= 1; ++effective) {
			int written = -1;
			const bool wrote = Enhancement_Check_Written(Enhancement_Check_Shown(option, false, effective != 0), false, written);
			Check(wrote && written == option, "open and close without a click keeps the option");
		}
	}

	return Failures == 0 ? 0 : 1;
}
