// Close-range detail textures (vk_detail.h): the distance fade, the tile of each surface type and the surface type a
// texture name stands for.

#include "vk_detail.h"

#include <cmath>
#include <cstring>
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

	// Full detail at the eye, none from DETAIL_FADE_END on, smooth and never rising in between.
	Check(DETAIL_FADE_END == 15.0f, "DETAIL_FADE_END is 15 m");
	Check(Detail_Blend(0.0f) == 1.0f, "Detail_Blend(0) == 1");
	Check(Detail_Blend(15.0f) == 0.0f, "Detail_Blend(15) == 0");
	Check(Detail_Blend(40.0f) == 0.0f, "Detail_Blend beyond the fade end is 0");
	Check(Detail_Blend(-1.0f) == 1.0f, "Detail_Blend of a negative distance is 1");
	Check(!std::isnan(Detail_Blend(NAN)) && Detail_Blend(NAN) == 0.0f, "Detail_Blend(NaN) is 0, not NaN");
	float previous = 2.0f;
	bool monotonic = true;
	for (float d = 0.0f; d <= 16.0f; d += 0.25f) {
		const float b = Detail_Blend(d);
		monotonic = monotonic && b <= previous && b >= 0.0f && b <= 1.0f;
		previous = b;
	}
	Check(monotonic, "Detail_Blend falls monotonically from 1 to 0");
	Check(Detail_Blend(0.1f) > 0.99f && Detail_Blend(14.9f) < 0.01f, "Detail_Blend is smooth at both ends");
	Check(Detail_Blend(5.0f) > 0.5f, "Detail_Blend still strong at 5 m (the ground in front of the player)");

	// Six tiles, each with a file name.
	Check(DETAIL_TILE_COUNT == 6, "six detail tiles");
	const char *names[] = { "gravel", "rock", "sand", "snow", "ice", "concrete" };
	for (int i = 0; i < DETAIL_TILE_COUNT; ++i) {
		Check(Detail_Tile_Name(i) != nullptr && std::strcmp(Detail_Tile_Name(i), names[i]) == 0, "Detail_Tile_Name in table order");
	}
	Check(Detail_Tile_Name(-1) == nullptr && Detail_Tile_Name(DETAIL_TILE_COUNT) == nullptr, "Detail_Tile_Name out of range is nullptr");

	// Surface types (w3d_file.h SURFACE_TYPE_*): ground and rock get a tile, metal, water, wood, glass and flesh none.
	Check(DETAIL_SURFACE_GRASS == 6 && DETAIL_SURFACE_SNOW == 11 && DETAIL_SURFACE_ICE == 12 && DETAIL_SURFACE_TIBERIUM_FIELD == 16,
		"surface type values follow w3d_file.h");
	Check(Detail_Tile_For(DETAIL_SURFACE_GRASS) == DETAIL_TILE_GRAVEL, "grass: the gravel and dirt tile");
	Check(Detail_Tile_For(DETAIL_SURFACE_DIRT) == DETAIL_TILE_GRAVEL, "dirt: gravel and dirt");
	Check(Detail_Tile_For(DETAIL_SURFACE_MUD) == DETAIL_TILE_GRAVEL, "mud: gravel and dirt");
	Check(Detail_Tile_For(DETAIL_SURFACE_TIBERIUM_FIELD) == DETAIL_TILE_GRAVEL, "tiberium field: gravel and dirt");
	Check(Detail_Tile_For(DETAIL_SURFACE_ROCK) == DETAIL_TILE_ROCK, "rock");
	Check(Detail_Tile_For(DETAIL_SURFACE_SAND) == DETAIL_TILE_SAND, "sand");
	Check(Detail_Tile_For(DETAIL_SURFACE_SNOW) == DETAIL_TILE_SNOW, "snow: the snow tile");
	Check(Detail_Tile_For(DETAIL_SURFACE_ICE) == DETAIL_TILE_ICE, "ice");
	Check(Detail_Tile_For(DETAIL_SURFACE_ICE_PERMEABLE) == DETAIL_TILE_ICE, "permeable ice");
	Check(Detail_Tile_For(DETAIL_SURFACE_CONCRETE) == DETAIL_TILE_CONCRETE, "concrete");
	Check(Detail_Tile_For(DETAIL_SURFACE_LIGHT_METAL) == -1 && Detail_Tile_For(DETAIL_SURFACE_HEAVY_METAL) == -1, "metal: none");
	Check(Detail_Tile_For(DETAIL_SURFACE_WATER) == -1, "water: none");
	Check(Detail_Tile_For(DETAIL_SURFACE_WOOD) == -1 && Detail_Tile_For(DETAIL_SURFACE_FLESH) == -1, "wood, flesh: none");
	Check(Detail_Tile_For(DETAIL_SURFACE_GLASS) == -1 && Detail_Tile_For(DETAIL_SURFACE_DEFAULT) == -1, "glass, default: none");
	Check(Detail_Tile_For(-1) == -1 && Detail_Tile_For(1000) == -1, "unknown surface type: none");

	// Texture names (lower case) stand in for the surface type: the draw knows its picture, not the polygons' types.
	Check(Detail_Surface_For_Name("l05_snow01.tga") == DETAIL_SURFACE_SNOW, "snow name");
	Check(Detail_Surface_For_Name("snw_ground.tga") == DETAIL_SURFACE_SNOW, "snw name");
	Check(Detail_Surface_For_Name("l12_ice01.tga") == DETAIL_SURFACE_ICE, "ice name");
	Check(Detail_Surface_For_Name("ice_sheet.tga") == DETAIL_SURFACE_ICE, "ice at the start");
	Check(Detail_Surface_For_Name("office_wall.tga") == -1, "office is no ice");
	Check(Detail_Surface_For_Name("device.tga") == -1, "device is no ice");
	Check(Detail_Surface_For_Name("bchsnd01.tga") == DETAIL_SURFACE_SAND, "beach sand");
	Check(Detail_Surface_For_Name("sand_dune.tga") == DETAIL_SURFACE_SAND, "sand");
	Check(Detail_Surface_For_Name("cliff_rock2.tga") == DETAIL_SURFACE_ROCK, "cliff rock");
	Check(Detail_Surface_For_Name("mtn_side.tga") == DETAIL_SURFACE_ROCK, "mountain");
	Check(Detail_Surface_For_Name("grass_drt01.tga") == DETAIL_SURFACE_DIRT, "grass and dirt: dirt");
	Check(Detail_Surface_For_Name("l01_grass.tga") == DETAIL_SURFACE_GRASS, "grass");
	Check(Detail_Surface_For_Name("gravel.tga") == DETAIL_SURFACE_DIRT, "gravel");
	Check(Detail_Surface_For_Name("mud_tracks.tga") == DETAIL_SURFACE_MUD, "mud");
	Check(Detail_Surface_For_Name("l03_tibgrnd.tga") == DETAIL_SURFACE_TIBERIUM_FIELD, "tiberium ground");
	Check(Detail_Surface_For_Name("cemnt_floor.tga") == DETAIL_SURFACE_CONCRETE, "cement");
	Check(Detail_Surface_For_Name("conc_wall.tga") == DETAIL_SURFACE_CONCRETE, "concrete");
	Check(Detail_Surface_For_Name("asphalt_road.tga") == DETAIL_SURFACE_CONCRETE, "asphalt");
	Check(Detail_Surface_For_Name("metal_plate.tga") == -1, "metal: none");
	Check(Detail_Surface_For_Name("water01.tga") == -1, "water: none");
	Check(Detail_Surface_For_Name("bckdr_mtn.tga") == -1, "backdrops seen from afar: none");
	Check(Detail_Surface_For_Name("loadscreen_cnc_4.tga") == -1, "load screens: none (scree in screen)");
	Check(Detail_Surface_For_Name("hud_main.tga") == -1 && Detail_Surface_For_Name("if_ground.tga") == -1, "interface pictures: none");
	Check(Detail_Surface_For_Name("scree_slope.tga") == DETAIL_SURFACE_DIRT, "scree");
	Check(Detail_Surface_For_Name("") == -1 && Detail_Surface_For_Name(nullptr) == -1, "no name: none");

	// A draw blends only with the option on, a tile for its picture and that tile read from disk (missing tiles: today's look).
	Check(Detail_Active(true, DETAIL_TILE_ROCK, true), "Detail_Active with option, tile and image");
	Check(!Detail_Active(false, DETAIL_TILE_ROCK, true), "Detail_Active off with the option off");
	Check(!Detail_Active(true, -1, true), "Detail_Active off without a tile");
	Check(!Detail_Active(true, DETAIL_TILE_ROCK, false), "Detail_Active off when the tile is missing");
	Check(DETAIL_STRENGTH > 0.0f && DETAIL_STRENGTH <= 1.0f, "DETAIL_STRENGTH in (0, 1]");
	Check(DETAIL_TILES_PER_METRE > 0.1f && DETAIL_TILES_PER_METRE < 2.0f, "a tile spans between half a metre and ten metres");

	if (Failures == 0) {
		std::cout << "DetailTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
