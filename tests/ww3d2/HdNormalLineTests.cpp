// One line of Data\HD\normals\normals.txt (hdnormal_line.h, written by setup/hd/make_hd.py write_normals_index):
// "stem<TAB>depth_cm<TAB>relief". Stems may hold spaces; comments, junk and flat entries are no map.

#include "hdnormal_line.h"

#include <cmath>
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

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	std::string stem;
	float depth = -1.0f, relief = -1.0f;

	// A valid line, with the newline make_hd.py writes; the stem is lower-cased (the game's lookups are).
	Check(Parse_Hd_Normal_Line("l01-Brick\t0.8\t0.0731\n", &stem, &depth, &relief), "valid line parses");
	Check(stem == "l01-brick", "stem lower case");
	Check(Near(depth, 0.8f), "depth_cm read");
	Check(Near(relief, 0.0731f), "relief read");

	// A stem with spaces, Windows line end.
	Check(Parse_Hd_Normal_Line("rock wall 2\t3.0\t0.2\r\n", &stem, &depth, &relief), "stem with spaces parses");
	Check(stem == "rock wall 2", "stem with spaces kept");
	Check(Near(depth, 3.0f), "depth of stem with spaces");

	// Missing relief column: still a map (the relief is only a statistic), relief 0.
	Check(Parse_Hd_Normal_Line("conc01\t0.8\n", &stem, &depth, &relief), "missing relief column parses");
	Check(stem == "conc01" && Near(depth, 0.8f) && Near(relief, 0.0f), "missing relief reads 0");

	// Null outputs are allowed.
	Check(Parse_Hd_Normal_Line("conc01\t0.8\t0.1", nullptr, nullptr, nullptr), "null outputs allowed");

	// Junk, comments and empty lines: no entry.
	Check(!Parse_Hd_Normal_Line("# stem<TAB>depth_cm<TAB>relief\n", &stem, &depth, &relief), "comment rejected");
	Check(!Parse_Hd_Normal_Line("", &stem, &depth, &relief), "empty rejected");
	Check(!Parse_Hd_Normal_Line(nullptr, &stem, &depth, &relief), "null rejected");
	Check(!Parse_Hd_Normal_Line("no tabs at all\n", &stem, &depth, &relief), "no tab rejected");
	Check(!Parse_Hd_Normal_Line("\t0.8\t0.1\n", &stem, &depth, &relief), "empty stem rejected");
	Check(!Parse_Hd_Normal_Line("conc01\tdeep\t0.1\n", &stem, &depth, &relief), "non-number depth rejected");
	Check(!Parse_Hd_Normal_Line("conc01\tnan\t0.1\n", &stem, &depth, &relief), "NaN depth rejected");

	// Depth 0 (or below): a flat texture, no map (make_hd.py writes none, but an edited file may hold one).
	Check(!Parse_Hd_Normal_Line("glass01\t0\t0\n", &stem, &depth, &relief), "depth 0 rejected");
	Check(!Parse_Hd_Normal_Line("glass01\t-1\t0\n", &stem, &depth, &relief), "negative depth rejected");

	// Absurd depths are clamped to the parallax's limit (HD_NORMAL_MAX_DEPTH_CM).
	Check(Parse_Hd_Normal_Line("cliff\t500\t0.3\n", &stem, &depth, &relief), "huge depth parses");
	Check(Near(depth, HD_NORMAL_MAX_DEPTH_CM), "huge depth clamped");

	if (Failures == 0) {
		std::cout << "HdNormalLineTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
