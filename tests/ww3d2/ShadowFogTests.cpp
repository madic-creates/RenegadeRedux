// Volumetric fog without ray queries (vk_shadow_fog.h) and the medium both fog paths share (vk_volumetric_quality.h).

#include "vk_shadow_fog.h"

#include <cmath>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool condition, const char *what)
{
	if (!condition) {
		std::cerr << "FAILED: " << what << "\n";
		++Failures;
	}
}

bool Near(float a, float b)
{
	return std::fabs(a - b) <= 1e-5f * (1.0f + std::fabs(b));
}

struct Light
{
	float position[3];
	float color[3];
	float atten_end;
};

} // namespace

int main()
{
	using namespace vkrhi;

	// Runs only where the RT fog does not, with HDR and a storage scene image.
	Check(Shadow_Fog_Active(true, false, true, true), "on without the RT fog");
	Check(!Shadow_Fog_Active(true, true, true, true), "off while the RT fog runs");
	Check(!Shadow_Fog_Active(false, false, true, true), "off with the option off");
	Check(!Shadow_Fog_Active(true, false, false, true), "off without HDR");
	Check(!Shadow_Fog_Active(true, false, true, false), "off without a storage scene image");

	// March samples by quality, clamped.
	Check(Shadow_Fog_Steps(1) == 12 && Shadow_Fog_Steps(2) == 16 && Shadow_Fog_Steps(3) == 24, "steps per quality");
	Check(Shadow_Fog_Steps(0) == 12 && Shadow_Fog_Steps(9) == 24, "steps clamp");

	// Sun visibility: the smaller cascade lit fraction inside the cascades, the roof layer beyond.
	Check(Near(Shadow_Fog_Sun_Lit(true, 0.25f, 0.75f, 1.0f), 0.25f), "static caster shades");
	Check(Near(Shadow_Fog_Sun_Lit(true, 1.0f, 0.5f, 0.0f), 0.5f), "dynamic caster shades, roof ignored inside the cascades");
	Check(Near(Shadow_Fog_Sun_Lit(false, 0.0f, 0.0f, 1.0f), 1.0f), "open sky beyond the cascades");
	Check(Near(Shadow_Fog_Sun_Lit(false, 1.0f, 1.0f, 0.0f), 0.0f), "under a roof beyond the cascades");

	// Shaft cover from the roof samples, then the RT fog's rule.
	Check(Near(Shadow_Fog_Cover(48, 64), 0.75f) && Near(Shadow_Fog_Cover(0, 0), 0.0f), "cover share");
	Check(Fog_Shaft_Cover(Shadow_Fog_Cover(56, 64), 0.5f), "a cave roof with a sunlit opening has shafts");
	Check(!Fog_Shaft_Cover(Shadow_Fog_Cover(8, 64), 0.2f), "open ground has none");
	Check(SHADOW_FOG_SHAFT_SPAN_M <= FOG_SHAFT_RANGE_M * 0.5f, "fixed span within the RT fog's limit");

	// Light score: brighter and nearer first, nothing beyond the reach.
	Check(Shadow_Fog_Light_Score(0.0f, 8.0f, 1.0f) == 0.0f, "black light");
	Check(Shadow_Fog_Light_Score(1.0f, 0.0f, 1.0f) == 0.0f, "no range");
	Check(Shadow_Fog_Light_Score(1.0f, 8.0f, 8.0f + SHADOW_FOG_LIGHT_REACH_M + 0.1f) == 0.0f, "beyond the reach");
	Check(Shadow_Fog_Light_Score(1.0f, 8.0f, 5.0f) > Shadow_Fog_Light_Score(1.0f, 8.0f, 20.0f), "nearer first");
	Check(Shadow_Fog_Light_Score(2.0f, 8.0f, 10.0f) > Shadow_Fog_Light_Score(1.0f, 8.0f, 10.0f), "brighter first");

	// Selection: by score, capped, far lights left out.
	{
		const Light lights[4] = {
			{ { 100.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, 8.0f },		// out of reach
			{ { 10.0f, 0.0f, 0.0f }, { 0.5f, 0.2f, 0.1f }, 8.0f },
			{ { 3.0f, 0.0f, 0.0f }, { 0.1f, 0.9f, 0.1f }, 8.0f },
			{ { 20.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, 8.0f },
		};
		const float eye[3] = { 0.0f, 0.0f, 0.0f };
		int picked[SHADOW_FOG_MAX_LIGHTS] = {};
		const int n = Shadow_Fog_Select_Lights(lights, 4, eye, SHADOW_FOG_MAX_LIGHTS, picked);
		Check(n == 3, "three lights within reach");
		Check(n == 3 && picked[0] == 2 && picked[1] == 1 && picked[2] == 3, "ordered by score");
		int two[2] = {};
		Check(Shadow_Fog_Select_Lights(lights, 4, eye, 2, two) == 2 && two[0] == 2 && two[1] == 1, "capped at the best two");
	}

	// The medium both fog paths take from the level's fog.
	{
		const VolumetricMedium fog = Volumetric_Medium(true, 50.0f, 400.0f, 0.003f, 2.0f);
		Check(Near(fog.Density, 0.0015f) && Near(fog.MaxDistance, 400.0f) && fog.UseFogColor, "from the level's fog");
		const VolumetricMedium far_fog = Volumetric_Medium(true, 50.0f, 2000.0f, 0.003f, 2.0f);
		Check(Near(far_fog.Density, 0.0005f) && Near(far_fog.MaxDistance, 500.0f), "far fog: density floor, distance cap");
		const VolumetricMedium none = Volumetric_Medium(false, 0.0f, 0.0f, 0.003f, 2.0f);
		Check(Near(none.Density, 0.006f) && Near(none.MaxDistance, 250.0f) && !none.UseFogColor, "no fog: the faint haze");
		const VolumetricMedium broken = Volumetric_Medium(true, 300.0f, 100.0f, 0.003f, 2.0f);
		Check(!broken.UseFogColor, "end before start counts as no fog");
	}

	if (Failures == 0) {
		std::cout << "shadow fog tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
