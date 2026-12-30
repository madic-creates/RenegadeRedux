// Surface wear (vk_wear.h, docs/plans/2026-12-29-surface-detail.md Task 5): grime in the cavities, from the height and
// the material map's AO each relative to its local mean, the albedo change and the SurfaceWearStrength setting. (No edge
// wear: the 2002 building shells are smooth-shaded, user decision 2026-12-29.)

#include "vk_wear.h"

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

bool Near(float a, float b, float tolerance = 1e-4f)
{
	return std::fabs(a - b) <= tolerance;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Grime: none on a flat height whose AO equals its local mean, whatever that AO is (flat paint reads 0.5 to 0.7 AO in the
	// material maps: an absolute AO darkened whole walls); grows with the depth below the mean and with AO below its mean.
	Check(Near(Wear_Grime(0.0f, 1.0f, 1.0f), 0.0f), "grime: 0 flat at AO 1");
	Check(Near(Wear_Grime(0.0f, 0.55f, 0.55f), 0.0f), "grime: 0 on flat paint of low but even AO");
	Check(Near(Wear_Grime(0.0f, 0.3f, 0.3f), 0.0f), "grime: 0 on an evenly dark AO");
	Check(Near(Wear_Grime(-0.2f, 1.0f, 1.0f), 0.0f), "grime: 0 above the height's mean");
	Check(Near(Wear_Grime(0.0f, 0.8f, 0.6f), 0.0f), "grime: 0 where the AO is above its mean");
	Check(Wear_Grime(0.05f, 1.0f, 1.0f) > 0.0f, "grime: some in a shallow cavity");
	Check(Wear_Grime(0.1f, 1.0f, 1.0f) > Wear_Grime(0.05f, 1.0f, 1.0f), "grime: grows with depth");
	Check(Wear_Grime(0.0f, 0.4f, 0.6f) > Wear_Grime(0.0f, 0.5f, 0.6f), "grime: grows with the AO's shortfall from its mean");
	Check(Wear_Grime(0.0f, 0.5f, 0.6f) > 0.2f, "grime: a seam 0.1 darker in AO than around it is clearly grimy");
	Check(Wear_Grime(0.05f, 0.5f, 0.6f) > Wear_Grime(0.05f, 0.6f, 0.6f), "grime: AO adds to the cavity");
	Check(Wear_Grime(5.0f, 0.0f, 1.0f) <= 1.0f && Near(Wear_Grime(5.0f, 0.0f, 1.0f), 1.0f), "grime: bounded by 1");
	Check(Wear_Grime(std::nanf(""), 1.0f, 1.0f) == 0.0f, "grime: NaN is none");
	Check(Wear_Grime(0.0f, std::nanf(""), 1.0f) == 0.0f && Wear_Grime(0.0f, 1.0f, std::nanf("")) == 0.0f, "grime: NaN AO is none");
	{
		bool monotonic = true;
		float last = -1.0f;
		for (float d = 0.0f; d <= 0.5f; d += 0.01f) {
			const float g = Wear_Grime(d, 0.6f, 0.6f);
			monotonic = monotonic && g >= last - 1e-6f && g >= 0.0f && g <= 1.0f;
			last = g;
		}
		Check(monotonic, "grime: monotonic in depth within 0..1");
	}

	// Albedo: the strength 0 changes nothing; grime darkens clearly; stays within 0..1.
	{
		const float rgb[3] = { 0.4f, 0.3f, 0.2f };
		float out[3];
		Wear_Albedo(rgb, 1.0f, 0.0f, out);
		Check(Near(out[0], 0.4f) && Near(out[1], 0.3f) && Near(out[2], 0.2f), "albedo: strength 0 is the picture");
		Wear_Albedo(rgb, 0.0f, 2.0f, out);
		Check(Near(out[0], 0.4f) && Near(out[1], 0.3f) && Near(out[2], 0.2f), "albedo: no grime is the picture");
		Wear_Albedo(rgb, 1.0f, 1.0f, out);
		Check(out[0] < 0.4f * 0.7f && out[1] < 0.3f * 0.7f, "albedo: grime darkens clearly");
		Wear_Albedo(rgb, -0.5f, 1.0f, out);
		Check(out[0] > 0.4f && out[1] > 0.3f && out[2] > 0.2f, "albedo: a lifted part brightens");
		Wear_Albedo(rgb, 1.0f, 2.0f, out);
		Check(out[0] >= 0.0f && out[0] <= 1.0f && out[1] >= 0.0f && out[2] <= 1.0f, "albedo: within 0..1 at 200 %");
	}

	// The lift on shaded walls: none on a bright bake, whole on a dark one; there the raised parts brighten as the cavities
	// darken, so the wall keeps its mean and a dark unit before it its contrast (readability views).
	{
		Check(Near(Wear_Lift(WEAR_LIGHT_LIT), 0.0f) && Near(Wear_Lift(1.0f), 0.0f), "lift: none on a lit wall");
		Check(Near(Wear_Lift(WEAR_LIGHT_DARK), 1.0f) && Near(Wear_Lift(0.0f), 1.0f), "lift: whole on a shaded wall");
		Check(WEAR_LIGHT_DARK >= 0.6f, "lift: whole on the readability views' shaded walls (bakes up to 0.6)");
		bool falls = true;
		for (int i = 0; i < 100; ++i) {
			falls = falls && Wear_Lift(float(i + 1) * 0.01f) <= Wear_Lift(float(i) * 0.01f) + 1e-6f;
		}
		Check(falls, "lift: falls with the light");
		Check(Wear_Lift(std::nanf("")) == 0.0f, "lift: NaN is none");

		Check(Near(Wear_Signed(0.05f, 0.6f, 0.7f, 0.0f), Wear_Grime(0.05f, 0.6f, 0.7f)), "signed: the grime alone without lift");
		Check(Near(Wear_Signed(-0.05f, 1.0f, 1.0f, 0.0f), 0.0f), "signed: a raised part stays as it is without lift");
		Check(Wear_Signed(-0.05f, 1.0f, 1.0f, 1.0f) < 0.0f, "signed: a raised part is lifted in the shade");
		Check(Near(Wear_Signed(0.05f, 1.0f, 1.0f, 1.0f), Wear_Grime(0.05f, 1.0f, 1.0f)), "signed: a cavity keeps its whole grime in the shade");
		float sum = 0.0f;
		for (int i = -50; i <= 50; ++i) {
			sum += Wear_Signed(float(i) * 0.002f, 0.6f + float(i) * 0.001f, 0.6f, 1.0f);
		}
		Check(std::fabs(sum) < 1e-3f, "signed: an even relief keeps its mean in the shade");
	}

	// Strength setting (SurfaceWearStrength, percent 0..200, default 100).
	Check(WEAR_STRENGTH_DEFAULT == 100, "strength: default 100 %");
	Check(Wear_Strength_Percent(-5) == 0 && Wear_Strength_Percent(250) == 200 && Wear_Strength_Percent(70) == 70, "strength: clamped 0..200");
	Check(Near(Wear_Strength(100), 1.0f) && Near(Wear_Strength(200), 2.0f) && Near(Wear_Strength(0), 0.0f), "strength: percent to a factor");

	// The local mean: the height and the AO are read with their UV gradients times this (a mip level about log2 of it coarser).
	Check(WEAR_GRIME_MEAN_SCALE > 2.0f, "grime mean over more than twice the texel footprint");

	if (Failures == 0) {
		std::cout << "All wear tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
