// The volumetric smoke composites only the tiles it changes (vk_smoke_tiles.h): the march lists the 8 x 8 tiles where a ray
// meets smoke or heat haze, and only those are copied back into the world image, instead of the whole image every frame.

#include "vk_smoke_tiles.h"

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

	// The tile copy needs the world image as a storage image (Rt_In_Place) and the tile buffer; OPENW3D_SMOKE_TILE_COPY=0
	// gives the old full-image copy (comparison).
	Check(Smoke_Tile_Copy(true, true, nullptr), "on by default");
	Check(!Smoke_Tile_Copy(false, true, nullptr), "off without a storage world image");
	Check(!Smoke_Tile_Copy(true, false, nullptr), "off without the tile buffer");
	Check(!Smoke_Tile_Copy(true, true, "0"), "OPENW3D_SMOKE_TILE_COPY=0 turns it off");
	Check(Smoke_Tile_Copy(true, true, "1"), "OPENW3D_SMOKE_TILE_COPY=1 keeps it on");

	// The march's mode (rt_smoke.comp params.y): 0 full resolution, 1 half resolution march, 2 its full resolution pass;
	// + SMOKE_LIST_TILES when it lists its tiles and leaves the others unwritten. The quarter-size march of mode 1 writes
	// its own image, so it never lists.
	Check(Smoke_March_Mode(0, false) == 0.0f, "full resolution, whole image");
	Check(Smoke_March_Mode(0, true) == float(SMOKE_LIST_TILES), "full resolution, listed");
	Check(Smoke_March_Mode(2, true) == float(SMOKE_LIST_TILES + 2), "half resolution's full pass, listed");
	Check(Smoke_March_Mode(1, true) == 1.0f, "the quarter-size march never lists");

	// The tile header (rt_tiles.glsl RtTiles): one indirect dispatch per list, then the view-projection.
	Check(Rt_Tiles_Header_Bytes(5) == 5 * 16 + 64, "header with five lists");

	if (Failures == 0) {
		std::cout << "all smoke tile tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
