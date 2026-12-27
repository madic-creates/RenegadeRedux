// LOD polygon budget of PhysicsSceneClass::Optimize_LODs and its probe scale (lod_budget.h).

#include "lod_budget.h"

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

bool Near(float a, float b)
{
	return std::fabs(a - b) <= 1.0e-3f * std::fabs(b);
}

} // namespace

int main()
{
	// Original: the budget alone.
	Check(Near(Lod_Budget_Cost(10000, 1.0f, 1.0f, false), 10000.0f), "budget at scale 1");

	// Draw distance scales the budget by the visible area (scale^2), the probe scale multiplies on top.
	Check(Near(Lod_Budget_Cost(10000, 1.5f, 1.0f, false), 22500.0f), "draw distance 150 %");
	Check(Near(Lod_Budget_Cost(10000, 1.5f, 2.0f, false), 45000.0f), "draw distance 150 %, budget x2");
	Check(Near(Lod_Budget_Cost(4000, 1.0f, 4.0f, false), 16000.0f), "budget x4");

	// Max LOD detail lifts the budget whatever the other values are.
	Check(Lod_Budget_Cost(100, 1.0f, 0.5f, true) >= 1.0e9f, "max LOD: no limit");

	// Probe scale from OPENW3D_LOD_BUDGET_SCALE: unset or unusable means 1, values are clamped to 0.01..100.
	Check(Lod_Budget_Scale_From_Text(nullptr) == 1.0f, "unset: 1");
	Check(Lod_Budget_Scale_From_Text("") == 1.0f, "empty: 1");
	Check(Lod_Budget_Scale_From_Text("abc") == 1.0f, "not a number: 1");
	Check(Lod_Budget_Scale_From_Text("0") == 1.0f, "zero: 1");
	Check(Lod_Budget_Scale_From_Text("-2") == 1.0f, "negative: 1");
	Check(Near(Lod_Budget_Scale_From_Text("2"), 2.0f), "2");
	Check(Near(Lod_Budget_Scale_From_Text("0.5"), 0.5f), "0.5");
	Check(Near(Lod_Budget_Scale_From_Text("0.001"), 0.01f), "clamped low");
	Check(Near(Lod_Budget_Scale_From_Text("1000"), 100.0f), "clamped high");

	// OPENW3D_LOD_LOG: unset or unusable is off (0), 1 the averages, 2 also every LOD change and the LOD state per camera move.
	Check(Lod_Log_Level_From_Text(nullptr) == 0, "log unset");
	Check(Lod_Log_Level_From_Text("") == 0, "log empty");
	Check(Lod_Log_Level_From_Text("x") == 0, "log unusable");
	Check(Lod_Log_Level_From_Text("0") == 0, "log off");
	Check(Lod_Log_Level_From_Text("1") == 1, "log averages");
	Check(Lod_Log_Level_From_Text("2") == 2, "log changes");
	Check(Lod_Log_Level_From_Text("7") == 2, "log clamped high");
	Check(Lod_Log_Level_From_Text("-3") == 0, "log clamped low");

	// LOD statistics: an object counts as reduced when it has more than one LOD and is not at its top one.
	LodStats stats;
	stats.Add(0, 1, 50.0f);		// single LOD mesh
	stats.Add(2, 3, 300.0f);	// HLOD at its top LOD
	stats.Add(0, 3, 40.0f);		// HLOD at its lowest LOD
	stats.Add(1, 3, 120.0f);	// HLOD one below the top
	Check(stats.Objects == 4, "objects counted");
	Check(stats.MultiLod == 3, "objects with several LODs");
	Check(stats.Reduced == 2, "objects below their top LOD");
	Check(Near(stats.Cost, 510.0f), "cost summed");

	if (Failures == 0) {
		std::cout << "lod budget: all checks passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
