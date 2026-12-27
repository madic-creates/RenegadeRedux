// Geometry probe 1 (docs/plans/2026-12-27-visual-geometry-audit.md, Task 4): tessellated rock displaced by its relief.
// The edge level depends only on the edge (its length and distance), so both patches at an edge agree; far rock stays
// one triangle; the displacement fades out before the tessellation stops, so nothing pops where it starts.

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

	// Environment: OPENW3D_GEO_DISPLACE off by default, 1 rock, 2 rock plus terrain and walls; height and pixels clamped.
	DisplaceSettings d = Displace_Read(nullptr, nullptr, nullptr);
	Check(d.Mode == 0, "not set: off");
	Check(d.HeightMetres > 0.0f && d.PixelsPerSegment > 0.0f, "not set: sensible height and segment size");
	Check(Displace_Read("1", nullptr, nullptr).Mode == 1, "1: rock");
	Check(Displace_Read("2", nullptr, nullptr).Mode == 2, "2: rock, terrain and walls");
	Check(Displace_Read("7", nullptr, nullptr).Mode == 2, "above 2: clamped");
	Check(Displace_Read("-1", nullptr, nullptr).Mode == 0, "negative: off");
	Check(Near(Displace_Read("1", "30", nullptr).HeightMetres, 0.30f), "height in cm");
	Check(Near(Displace_Read("1", "5000", nullptr).HeightMetres, 1.0f), "height clamped to 1 m");
	Check(Near(Displace_Read("1", nullptr, "4").PixelsPerSegment, 4.0f), "pixels per segment");
	Check(Near(Displace_Read("1", nullptr, "0").PixelsPerSegment, 2.0f), "pixels per segment at least 2");

	// Which draws: only with tessellation, only rock (mode 1) and the soil lying on it.
	Check(!Displace_Draw(0, true, true), "off: never");
	Check(Displace_Draw(1, true, true), "rock with tessellation");
	Check(!Displace_Draw(1, false, true), "no tessellation: today's draw");
	Check(!Displace_Draw(1, true, false), "not rock: not displaced");

	if (Failures == 0) {
		std::cout << "DisplaceTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
