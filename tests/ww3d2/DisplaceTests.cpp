// Geometry probe 1 (docs/plans/2026-12-27-visual-geometry-audit.md, Task 4): tessellated rock displaced by its relief.
// The edge level depends only on the edge (its length and distance), so both patches at an edge agree; far rock stays
// one triangle; the displacement fades out before the tessellation stops, so nothing pops where it starts. The option
// (RockDisplacement, RockDisplacementHeight) and when it is effective.

#include "vk_displace.h"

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
	return std::fabs(a - b) < 1e-4f;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// 1440 px high, 60 degree vertical field of view: cot(30 deg) = 1.732; one metre at 10 m is ~125 px.
	const float scale = 1.7320508f * 0.5f * 1440.0f;
	DisplaceSettings s;
	s.PixelsPerSegment = 8.0f;
	s.MaxLevel = 16.0f;
	s.FarMetres = 40.0f;

	Check(Near(Displace_Edge_Level(1.0f, 10.0f, scale, s), 124.7077f / 8.0f), "1 m at 10 m: 125 px / 8 px");
	Check(Near(Displace_Edge_Level(10.0f, 10.0f, scale, s), 16.0f), "long edge: clamped to the maximum level");
	Check(Near(Displace_Edge_Level(0.01f, 10.0f, scale, s), 1.0f), "tiny edge: at least level 1");
	Check(Near(Displace_Edge_Level(2.0f, 40.0f, scale, s), 1.0f), "at the far cut-off: not tessellated");
	Check(Near(Displace_Edge_Level(2.0f, 80.0f, scale, s), 1.0f), "beyond the far cut-off: not tessellated");
	Check(Displace_Edge_Level(2.0f, 39.0f, scale, s) > 1.0f, "just before the cut-off: still tessellated");
	Check(Near(Displace_Edge_Level(1.0f, 0.0f, scale, s), 16.0f), "distance 0 does not divide by zero");

	// Displacement fade: full near, none from the far cut-off on, falling in between.
	Check(Near(Displace_Fade(5.0f, s), 1.0f), "near: full displacement");
	Check(Near(Displace_Fade(s.FarMetres, s), 0.0f), "at the cut-off: none");
	Check(Near(Displace_Fade(100.0f, s), 0.0f), "far: none");
	const float mid = Displace_Fade(s.FarMetres * 0.8f, s);
	Check(mid > 0.0f && mid < 1.0f, "between: partly");
	Check(Displace_Fade(20.0f, s) >= Displace_Fade(25.0f, s), "fade falls with distance");

	// RockDisplacement option and RockDisplacementHeight (cm, clamped 35..100, default 70).
	Check(!Displace_From_Options(false, 70).On, "option off: off");
	Check(Displace_From_Options(true, 70).On, "option on: on");
	Check(Near(Displace_From_Options(true, 70).HeightMetres, 0.70f), "70 cm");
	Check(Near(Displace_From_Options(true, 20).HeightMetres, 0.35f), "below 35 cm: clamped to 35 cm");
	Check(Near(Displace_From_Options(true, 200).HeightMetres, 1.00f), "above 100 cm: clamped to 100 cm");
	Check(Near(DisplaceSettings().HeightMetres, 0.70f) && DISPLACE_HEIGHT_DEFAULT_CM == 70, "default 70 cm");
	Check(Near(Displace_From_Options(true, 70).PixelsPerSegment, 6.0f), "6 px per segment, a constant");
	Check(Displace_Height_Cm(20) == 35 && Displace_Height_Cm(200) == 100 && Displace_Height_Cm(55) == 55, "height clamp in cm");

	// Effective only with the option, Bump maps (the rock relief) and tessellation.
	Check(Displace_Effective(true, true, true), "all three: displaced");
	Check(!Displace_Effective(false, true, true), "option off: today's rock");
	Check(!Displace_Effective(true, false, true), "Bump maps off: today's rock");
	Check(!Displace_Effective(true, true, false), "no tessellation: today's rock");
	Check(!Displace_Effective(false, false, false), "nothing: today's rock");

	// Without tessellation the switch is a failed enhancement ("Could not turn on"); with Bump maps off it is only inactive.
	Check(Displace_Failed(true, false), "wanted without tessellation: failed");
	Check(!Displace_Failed(true, true), "wanted with tessellation: fine");
	Check(!Displace_Failed(false, false), "not wanted: not failed");

	if (Failures == 0) {
		std::cout << "DisplaceTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
