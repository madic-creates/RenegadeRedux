// Generated materials in shading (vk_materials.h): the CPU reference of the specular lobe in ffp.frag, the reflectance at
// normal incidence, and the scale of the sun's highlight.

#include "vk_materials.h"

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

	// The lobe peaks where the half vector meets the normal.
	const float peak = Specular_Ggx(1.0f, 0.7f, 0.7f, 0.5f, 0.04f);
	Check(peak > Specular_Ggx(0.99f, 0.7f, 0.7f, 0.5f, 0.04f), "Specular_Ggx peaks at n_dot_h == 1 (0.99)");
	Check(peak > Specular_Ggx(0.9f, 0.7f, 0.7f, 0.5f, 0.04f), "Specular_Ggx peaks at n_dot_h == 1 (0.9)");
	Check(peak > Specular_Ggx(0.5f, 0.7f, 0.7f, 0.5f, 0.04f), "Specular_Ggx peaks at n_dot_h == 1 (0.5)");

	// A smooth surface's highlight is small and bright, a rough one's broad and dim: relative to its own peak the
	// smooth lobe has fallen further at the same angle.
	const float smooth_ratio = Specular_Ggx(0.95f, 0.7f, 0.7f, 0.2f, 0.04f) / Specular_Ggx(1.0f, 0.7f, 0.7f, 0.2f, 0.04f);
	const float rough_ratio = Specular_Ggx(0.95f, 0.7f, 0.7f, 0.8f, 0.04f) / Specular_Ggx(1.0f, 0.7f, 0.7f, 0.8f, 0.04f);
	Check(smooth_ratio < rough_ratio, "Specular_Ggx falls off faster for roughness 0.2 than 0.8");
	Check(Specular_Ggx(1.0f, 0.7f, 0.7f, 0.2f, 0.04f) > Specular_Ggx(1.0f, 0.7f, 0.7f, 0.8f, 0.04f), "smooth peak brighter than rough");

	// Never negative, never NaN, also at the edges (grazing light or view, roughness 0 and 1).
	bool sane = true;
	for (float nh = 0.0f; nh <= 1.0001f; nh += 0.125f) {
		for (float nl = 0.0f; nl <= 1.0001f; nl += 0.25f) {
			for (float nv = 0.0f; nv <= 1.0001f; nv += 0.25f) {
				for (float r = 0.0f; r <= 1.0001f; r += 0.25f) {
					const float s = Specular_Ggx(nh, nl, nv, r, 0.04f);
					sane = sane && std::isfinite(s) && s >= 0.0f;
				}
			}
		}
	}
	Check(sane, "Specular_Ggx is finite and never negative");
	Check(Specular_Ggx(1.0f, 0.7f, 0.7f, 0.5f, 0.0f) == 0.0f, "f0 0: no specular");

	// Reflectance at normal incidence: dielectrics 4 %, metals take their albedo.
	Check(Material_F0(0.0f, 0.3f) == 0.04f, "Material_F0(0, x) == 0.04");
	Check(Material_F0(0.0f, 0.9f) == 0.04f, "Material_F0(0, 0.9) == 0.04");
	Check(std::fabs(Material_F0(1.0f, 0.7f) - 0.7f) < 1e-6f, "Material_F0(1, 0.7) == 0.7");
	Check(Material_F0(0.5f, 0.7f) > 0.04f && Material_F0(0.5f, 0.7f) < 0.7f, "Material_F0 blends in between");

	// Roughness is clamped before shading: a mirror-like entry would alias into sparkles at render resolution.
	Check(Material_Roughness(0.0f) == MATERIAL_MIN_ROUGHNESS, "Material_Roughness floors at MATERIAL_MIN_ROUGHNESS");
	Check(Material_Roughness(0.9f) == 0.9f, "Material_Roughness keeps rough entries");
	Check(Material_Roughness(2.0f) == 1.0f, "Material_Roughness caps at 1");

	// The highlight added to a pixel is bounded (readability: no white-out of a soldier in front of a sheet of metal).
	Check(Material_Highlight(1.0f, 1.0f, 1.0f, MATERIAL_MIN_ROUGHNESS, 1.0f, 1.0f) <= MATERIAL_MAX_HIGHLIGHT,
		"Material_Highlight capped at MATERIAL_MAX_HIGHLIGHT");

	// What a pixel gains in all (sun highlight plus sky, per channel) is capped, so bare metal facing the low sun keeps its
	// colour instead of turning white (user decision 2026-12-26: no blown-out metal), while faint sheens pass unchanged.
	Check(Material_Added(5.0f, 5.0f) == MATERIAL_MAX_ADDED, "Material_Added caps a metal peak");
	Check(std::fabs(Material_Added(0.1f, 0.05f) - 0.15f) < 1e-6f, "Material_Added keeps a faint sheen as it is");
	Check(Material_Added(-1.0f, 0.0f) == 0.0f, "Material_Added never darkens");
	Check(MATERIAL_MAX_ADDED <= 0.75f, "the cap keeps a soldier in front of a lit panel readable");
	Check(MATERIAL_MAX_HIGHLIGHT <= MATERIAL_MAX_ADDED, "the lobe cap is inside the total cap");
	Check(Material_Highlight(1.0f, 0.0f, 1.0f, 0.5f, 0.04f, 1.0f) == 0.0f, "Material_Highlight: no light from behind");
	Check(Material_Highlight(1.0f, 0.8f, 0.8f, 0.5f, 0.04f, 0.0f) == 0.0f, "Material_Highlight: strength 0 adds nothing");
	// Metal visibly catches the sun, rough concrete barely does.
	const float metal = Material_Highlight(1.0f, 0.8f, 0.8f, 0.45f, Material_F0(0.6f, 0.5f), 1.0f);
	const float concrete = Material_Highlight(1.0f, 0.8f, 0.8f, 0.9f, Material_F0(0.0f, 0.5f), 1.0f);
	Check(metal > 0.25f, "metal highlight clearly visible (> 0.25)");
	Check(concrete < 0.05f, "rough concrete stays matte (< 0.05)");

	// Activation: the option, and an entry for the texture.
	Check(Materials_Active(true, true), "option on, entry: on");
	Check(!Materials_Active(false, true), "option off: off");
	Check(!Materials_Active(true, false), "no entry: today's look");

	if (Failures != 0) {
		std::cerr << Failures << " check(s) failed\n";
		return 1;
	}
	std::cout << "materials tests passed\n";
	return 0;
}
