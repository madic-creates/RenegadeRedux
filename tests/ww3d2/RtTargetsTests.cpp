// Sizes and lifetimes of the RT render targets (vk_rt_targets.h): the half resolution fog / smoke image holds every cell
// the shaders touch at any render size, and the light images of a pass are kept only while that pass needs them.

#include "vk_rt_targets.h"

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

	// The half resolution image: one cell per 2 x 2 pixels, rounded up.
	Check(Rt_Half_Extent(3440) == 1720, "even width halves");
	Check(Rt_Half_Extent(1441) == 721, "odd width rounds up");
	Check(Rt_Half_Extent(1) == 1, "one pixel keeps one cell");
	Check(Rt_Half_Extent(0) == 1, "never an empty image");

	// Every cell the shaders read or write lies inside it, at odd and even sizes.
	bool covered = true;
	for (int w = 1; w <= 4099; ++w) {
		const int extent = int(Rt_Half_Extent(unsigned(w)));
		const int march_cells = (w + 1) / 2;		// rt_volumetric.comp run 0: cells with cell * 2 < render
		const int apply_last = (w - 1) / 2;			// rt_volumetric.comp apply_fog: q clamped to last
		const int resolve_cells = (w + 1) / 2;		// rt_volumetric.comp resolve_fog: cells
		const int smoke_cells = w / 2;				// rt_smoke.comp mode 1 writes p < half_size, mode 2 reads q < half_size
		if (march_cells > extent || apply_last >= extent || resolve_cells > extent || smoke_cells > extent) {
			covered = false;
		}
	}
	Check(covered, "the march, upsample, resolve and smoke cells fit the half image");

	// A quarter of the full image's bytes (about), not all of it.
	Check(Rt_Image_Bytes(Rt_Half_Extent(3440), Rt_Half_Extent(1440), 8) * 4 == Rt_Image_Bytes(3440, 1440, 8), "a quarter of the bytes");
	Check(Rt_Image_Bytes(3840, 2160, 8) == 66355200ull, "RGBA16F at 4K");

	// Relighting's light images: needed for relighting, not for the surface detail alone (DETAIL_ONLY in place).
	Check(Rt_Relight_Light_Images(1.0f, 0.0f, true, 0, true), "relighting on needs them");
	Check(!Rt_Relight_Light_Images(0.0f, 1.0f, true, 0, true), "surface detail only, in place: no light images");
	Check(Rt_Relight_Light_Images(0.0f, 1.0f, false, 0, true), "detail only switched off: the full passes");
	Check(Rt_Relight_Light_Images(0.0f, 1.0f, true, 1, true), "a debug view: the full passes");
	Check(Rt_Relight_Light_Images(0.0f, 1.0f, true, 0, false), "not in place: the full passes");
	Check(!Rt_Relight_Light_Images(0.0f, 0.0f, true, 0, true), "relighting and detail off: none");
	Check(!Rt_Relight_Light_Images(0.0f, 0.0f, false, 0, false), "off is off whatever the path");

	if (Failures == 0) {
		std::cout << "RtTargetsTests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
