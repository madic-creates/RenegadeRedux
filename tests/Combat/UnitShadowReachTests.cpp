// Off-screen units for ray traced shadows (unit_shadow_reach.h): a unit the camera does not draw still casts a shadow into
// the view when the capsule its shadow sweeps (its bounding sphere moved away from the sun) is inside the frustum.

#include "unit_shadow_reach.h"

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

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

// An axis-aligned "view": the box -10..10 in x and y, 0..20 in z (outside: dot(p, N) - D > 0, as WWMath's frustum planes).
void Box_Planes(UnitShadowPlane planes[6])
{
	const float normals[6][3] = { { 1, 0, 0 }, { -1, 0, 0 }, { 0, 1, 0 }, { 0, -1, 0 }, { 0, 0, 1 }, { 0, 0, -1 } };
	const float d[6] = { 10, 10, 10, 10, 20, 0 };
	for (int i = 0; i < 6; ++i) {
		for (int k = 0; k < 3; ++k) {
			planes[i].N[k] = normals[i][k];
		}
		planes[i].D = d[i];
	}
}

} // namespace

int main()
{
	// Shadow length: the drop from the top of the sphere to ground below it, along the ray away from the sun.
	Check(Near(Unit_Shadow_Length(1.0f, 1.0f), 2.0f + UNIT_SHADOW_SLACK, 1e-4f), "sun overhead: the sphere's height plus slack");
	Check(Near(Unit_Shadow_Length(1.0f, 0.5f), 2.0f * (2.0f + UNIT_SHADOW_SLACK), 1e-4f), "sun at 30 degrees: twice as long");
	Check(Unit_Shadow_Length(1.0f, 0.0f) == UNIT_SHADOW_MAX_LENGTH, "sun on the horizon: capped");
	Check(Unit_Shadow_Length(1.0f, -0.3f) == UNIT_SHADOW_MAX_LENGTH, "sun below the horizon: capped");

	UnitShadowPlane planes[6];
	Box_Planes(planes);
	const float overhead[3] = { 0.0f, 0.0f, 1.0f };
	const float low_east[3] = { 0.6f, 0.0f, 0.8f };		// sun in +x, shadows fall towards -x

	{
		const float inside[3] = { 0.0f, 0.0f, 5.0f };
		Check(Unit_Shadow_May_Reach_View(planes, 6, inside, 1.0f, overhead), "a unit inside the view");
	}
	{
		// Just beyond the +x side, the sun behind it in +x: its shadow falls into the view.
		const float east[3] = { 14.0f, 0.0f, 2.0f };
		Check(Unit_Shadow_May_Reach_View(planes, 6, east, 1.0f, low_east), "shadow falls into the view");
	}
	{
		// Beyond the -x side with the same sun: its shadow falls further away from the view.
		const float west[3] = { -14.0f, 0.0f, 2.0f };
		Check(!Unit_Shadow_May_Reach_View(planes, 6, west, 1.0f, low_east), "shadow falls away from the view");
	}
	{
		// Far beyond +x: the shadow is capped at its length and does not reach.
		const float far_east[3] = { 200.0f, 0.0f, 2.0f };
		Check(!Unit_Shadow_May_Reach_View(planes, 6, far_east, 1.0f, low_east), "too far for its shadow");
	}
	{
		// Above the view with the sun overhead: the shadow goes straight down into it.
		const float above[3] = { 0.0f, 0.0f, 24.0f };
		Check(Unit_Shadow_May_Reach_View(planes, 6, above, 1.0f, overhead), "above the view, sun overhead");
		const float beside[3] = { 0.0f, 13.0f, 5.0f };
		Check(!Unit_Shadow_May_Reach_View(planes, 6, beside, 1.0f, overhead), "beside the view, sun overhead");
		Check(Unit_Shadow_May_Reach_View(planes, 6, beside, 3.5f, overhead), "beside the view but wide enough to overlap");
	}

	// Distance cap: a unit far from the camera (the harvester across the map, culled by the level's visibility but inside
	// the long frustum) is not drawn for its shadow; its radius counts towards the distance.
	{
		const float eye[3] = { 0.0f, 0.0f, 2.0f };
		const float near_unit[3] = { 30.0f, 0.0f, 2.0f };
		const float far_unit[3] = { UNIT_SHADOW_MAX_DISTANCE + 10.0f, 0.0f, 2.0f };
		Check(Unit_Shadow_Near_Enough(eye, near_unit, 1.0f), "near unit");
		Check(!Unit_Shadow_Near_Enough(eye, far_unit, 1.0f), "far unit");
		Check(Unit_Shadow_Near_Enough(eye, far_unit, 12.0f), "far but large enough to reach in");
	}

	if (Failures == 0) {
		std::cout << "unit shadow reach tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
