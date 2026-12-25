// Filmic tone curve and per-level colour grades (vk_filmic.h).

#include "vk_filmic.h"

#include <cmath>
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

bool Same(const vkrhi::Grade &a, const vkrhi::Grade &b)
{
	return a.exposure == b.exposure && a.contrast == b.contrast && a.saturation == b.saturation && a.white_balance[0] == b.white_balance[0] &&
		a.white_balance[1] == b.white_balance[1] && a.white_balance[2] == b.white_balance[2] && a.black_floor == b.black_floor;
}

void Check_Readable(const char *map)
{
	const vkrhi::Grade grade = vkrhi::Level_Grade(map);
	if (grade.black_floor < 0.02f || grade.saturation < 0.75f) {
		std::cerr << "FAIL: grade of " << map << " below the readability floor (black floor " << grade.black_floor << ", saturation "
			<< grade.saturation << ")\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Curve: starts at black, rises everywhere, keeps mid-grey, approaches white without reaching it.
	Check(Filmic_Curve(0.0f) == 0.0f, "Filmic_Curve(0) == 0");
	float previous = Filmic_Curve(0.0f);
	bool monotonic = true;
	for (int i = 1; i <= 1600; ++i) {
		const float value = Filmic_Curve(float(i) * 0.01f);
		if (!(value > previous)) {
			std::cerr << "not increasing at " << float(i) * 0.01f << ": " << value << " after " << previous << "\n";
			monotonic = false;
		}
		previous = value;
	}
	Check(monotonic, "Filmic_Curve monotonic over 0..16");
	Check(Filmic_Curve(0.18f) >= 0.16f && Filmic_Curve(0.18f) <= 0.20f, "0.16 <= Filmic_Curve(0.18) <= 0.20");
	Check(Filmic_Curve(16.0f) < 1.0f, "Filmic_Curve(16) < 1");
	Check(Filmic_Curve(16.0f) > 0.97f, "Filmic_Curve(16) > 0.97");

	// Only with HDR: the LDR path stays exactly as before.
	Check(!Filmic_Active(false, true), "Filmic_Active(false, true) == false");
	Check(!Filmic_Active(true, false), "Filmic_Active(true, false) == false");
	Check(Filmic_Active(true, true), "Filmic_Active(true, true) == true");

	// Per-level grades, matched case-insensitively on the file name.
	Check(!Same(Level_Grade("c&c_islands.mix"), Level_Grade("unknown.mix")), "Islands has its own grade");
	Check(Same(Level_Grade("C&C_Islands.mix"), Level_Grade("c&c_islands.mix")), "map names match case-insensitively");
	Check(!Same(Level_Grade("C&C_Field.mix"), Level_Grade("unknown.mix")), "Field has its own grade");
	Check(Same(Level_Grade(nullptr), Level_Grade("unknown.mix")), "no map name gives the default grade");
	Check(Same(Level_Grade(""), Level_Grade("unknown.mix")), "an empty map name gives the default grade");
	Check(!Same(Level_Grade("C&C_Islands_Extra.mix"), Level_Grade("C&C_Islands.mix")), "the whole name must match, not a prefix");
	Check(Level_Grade("C&C_Islands.mix").white_balance[0] > Level_Grade("C&C_Islands.mix").white_balance[2], "Islands is warmer");
	Check(Level_Grade("C&C_Field.mix").white_balance[2] >= Level_Grade("C&C_Field.mix").white_balance[0], "Field is not warm");
	Check(Level_Grade("C&C_Field.mix").black_floor > Level_Grade("unknown.mix").black_floor, "Field's blacks are lifted, not crushed");

	// Readability floor for every grade.
	for (const char *map : { "unknown.mix", "C&C_Islands.mix", "C&C_Field.mix", "C&C_City.mix", "C&C_City_Flying.mix", "C&C_Glacier_Flying.mix" }) {
		Check_Readable(map);
	}
	for (const GradeEntry &entry : LevelGrades) {
		Check_Readable(entry.map);
	}
	return Failures == 0 ? 0 : 1;
}
