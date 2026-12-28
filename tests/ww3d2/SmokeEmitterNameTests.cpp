// Which emitters become volumetric smoke (smoke_emitter_name.h), by the stock emitter names.

#include "smoke_emitter_name.h"

#include <iostream>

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
	// Smoke and smoke trails in the air are gas.
	Check(Smoke_Emitter_Name("e_fiery_smoke"), "explosion smoke is gas");
	Check(Smoke_Emitter_Name("e_mz_smoke_X2"), "muzzle smoke is gas");
	Check(Smoke_Emitter_Name("e_Tshell_trail2"), "a tank shell's smoke trail is gas");
	Check(Smoke_Emitter_Name("E_TSHELL_TRAIL1"), "case does not matter");
	Check(Smoke_Emitter_Name("E_C4_SMOKETRAIL"), "the C4 smoke trail is gas");
	Check(Smoke_Emitter_Name("smoke_column"), "the lingering smoke column is gas");

	// Solid bits and fire are not.
	Check(!Smoke_Emitter_Name(nullptr), "no name");
	Check(!Smoke_Emitter_Name("e_rock"), "rock chips");
	Check(!Smoke_Emitter_Name("e_tk_roll_dirt"), "track dirt (no gas word)");
	Check(!Smoke_Emitter_Name("e_trailfire_1"), "a fire trail is fire");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "smoke emitter name tests passed\n";
	return 0;
}
