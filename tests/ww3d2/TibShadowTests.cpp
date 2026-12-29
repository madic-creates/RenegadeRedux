// Sun shadows of the tiberium crystals on their soil (vk_tib_shadow.h, shaders/cracks.glsl Tib_Shadow): each cluster is a
// half ellipsoid that blocks the ray from a ground point towards the sun.

#include "vk_tib_shadow.h"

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

} // namespace

int main()
{
	using namespace vkrhi;

	// Islands sunset: the sun's direction has z 0.47, here from +x.
	const float sz = 0.47f, sx = std::sqrt(1.0f - sz * sz), sy = 0.0f;
	const float rise = sz / sx;
	const float length = TIB_SHADOW_HEIGHT / rise;		// shadow of a 1 m cluster: about 1.8 m
	Check(length > 1.5f && length < 2.1f, "a 1 m rosette at sunset throws a 1.5 .. 2 m shadow");

	// Away from the sun (the cluster lies towards it) the soil is shaded, most of all near the foot.
	Check(Tib_Shadow_Cluster(0.7f, 0.0f, 1.0f, sx, sy, sz) > 0.6f, "shaded just behind the cluster");
	Check(Tib_Shadow_Cluster(1.2f, 0.0f, 1.0f, sx, sy, sz) > 0.3f, "shaded a metre and more behind it");
	Check(Tib_Shadow_Cluster(0.7f, 0.0f, 1.0f, sx, sy, sz) <= TIB_SHADOW_CORE + 1e-6f, "never more than the core share");
	Check(Tib_Shadow_Cluster(length + 0.8f, 0.0f, 1.0f, sx, sy, sz) < 0.05f, "nothing beyond the shadow's end");
	// On the sunny side, and beside it, nothing.
	Check(Tib_Shadow_Cluster(-0.8f, 0.0f, 1.0f, sx, sy, sz) == 0.0f, "nothing on the side towards the sun");
	Check(Tib_Shadow_Cluster(0.8f, 0.9f, 1.0f, sx, sy, sz) < 0.02f, "nothing a metre beside the shadow");
	// Smaller clusters, shorter shadows.
	Check(Tib_Shadow_Cluster(1.2f, 0.0f, 0.5f, sx, sy, sz) < Tib_Shadow_Cluster(1.2f, 0.0f, 1.0f, sx, sy, sz), "a small cluster shades less far");
	// A higher sun, a shorter shadow.
	const float hz = 0.9f, hx = std::sqrt(1.0f - hz * hz);
	Check(Tib_Shadow_Cluster(1.2f, 0.0f, 1.0f, hx, 0.0f, hz) < Tib_Shadow_Cluster(1.2f, 0.0f, 1.0f, sx, sy, sz), "midday: shorter shadow");
	// The direction counts, not only x.
	Check(std::fabs(Tib_Shadow_Cluster(0.0f, 0.9f, 1.0f, 0.0f, sx, sz) - Tib_Shadow_Cluster(0.9f, 0.0f, 1.0f, sx, 0.0f, sz)) < 1e-5f, "same shadow for a sun from +y");
	// No sun (below the horizon, straight above is fine).
	Check(Tib_Shadow_Cluster(0.7f, 0.0f, 1.0f, sx, sy, -0.2f) == 0.0f, "sun below the horizon: no shadow");
	Check(Tib_Shadow_Cluster(0.7f, 0.0f, 1.0f, 0.0f, 0.0f, 1.0f) == 0.0f, "sun straight above: no direction, no shadow");
	// A very low sun: clusters beyond the reach fade out (the shader does not look that far).
	const float lz = 0.1f, lx = std::sqrt(1.0f - lz * lz);
	Check(Tib_Shadow_Cluster(TIB_SHADOW_REACH + 0.01f, 0.0f, 1.0f, lx, 0.0f, lz) == 0.0f, "beyond the reach: nothing");
	Check(Tib_Shadow_Cluster(TIB_SHADOW_REACH - TIB_SHADOW_FADE - 0.1f, 0.0f, 1.0f, lx, 0.0f, lz) > 0.3f, "within the reach: shaded");

	// The 3 x 3 cells around TIB_SHADOW_AHEAD hold every cluster that can shade: centres up to 1.2 cells (2.28 m) from that
	// point in x and y are always among them.
	const float held = 1.2f * 1.9f, radius = TIB_SHADOW_RADIUS * 1.0f;
	Check(TIB_SHADOW_REACH - TIB_SHADOW_AHEAD + radius <= held, "the far end of the reach lies in the cells looked at");
	Check(TIB_SHADOW_AHEAD + radius <= held, "clusters at the point itself lie in the cells looked at");

	// Strength: the default by day, the moon's share at night, OPENW3D_TIB_SHADOW overrides.
	Check(Tib_Shadow_Base(nullptr) == TIB_SHADOW_STRENGTH, "no override: the default");
	Check(Tib_Shadow_Base("") == TIB_SHADOW_STRENGTH, "empty override: the default");
	Check(Tib_Shadow_Base("0") == 0.0f, "0 turns it off");
	Check(Tib_Shadow_Base("0.3") == 0.3f, "a strength");
	Check(Tib_Shadow_Base("4") == 1.0f, "clamped to 1");
	Check(Tib_Shadow_Strength(0.5f, false) == 0.5f, "day: the strength");
	Check(std::fabs(Tib_Shadow_Strength(0.5f, true) - 0.5f * TIB_SHADOW_NIGHT_SHARE) < 1e-6f, "night: the moon's share");
	Check(Tib_Shadow_Factor(1.0f, 0.5f) == 0.5f && Tib_Shadow_Factor(0.0f, 0.5f) == 1.0f, "factor on the soil");

	if (Failures == 0) {
		std::cout << "tib shadow tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
