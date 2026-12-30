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

	// Seven tiles, each with a file name.
	Check(DETAIL_TILE_COUNT == 7, "seven detail tiles");
	const char *names[] = { "gravel", "rock", "sand", "snow", "ice", "concrete", "polished" };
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
	Check(Detail_Surface_For_Name("office_wall.tga") != DETAIL_SURFACE_ICE, "office is no ice");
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
	// Building walls, plaster, stucco, floors and roof shingle seen at 1 to 4 m: the concrete tile (docs/hd-texture-audit.md
	// findings 12 and 13).
	for (const char *wall : { "hnd_wall01.tga", "ref_wall.tga", "wp_wall01.tga", "ob_wall01.tga", "wallbase.tga", "l07_stuc04.tga",
			 "l01-stucco.tga", "cht_plaster.tga", "l02_wall01.tga", "gd_wall.tga", "atr_floor.tga", "gd_flor.tga", "gdflor-gdi.tga",
			 "lv8_flr.tga", "l02_wareflr.tga", "helipad.tga", "l01-shingle.tga", "cht_rshingles.tga" }) {
		Check(Detail_Surface_For_Name(wall) == DETAIL_SURFACE_CONCRETE, wall);
	}
	Check(Detail_Surface_For_Name("l05_rckwall.tga") == DETAIL_SURFACE_ROCK, "a rock wall keeps the rock tile");
	Check(Detail_Surface_For_Name("grn2.tga") == DETAIL_SURFACE_GRASS, "grn: grass ground");
	Check(Detail_Surface_For_Name("grn_rck2.tga") == DETAIL_SURFACE_ROCK, "grn rock is rock");
	for (const char *green : { "19_grnglob1.tga", "grnshl_01.tga", "l11_grnrm.tga", "leaf_grn.tga" }) {
		Check(Detail_Surface_For_Name(green) == -1, green);
	}
	// Polished floors, metal plate floors, ship interiors and the floor-named flare get none (concrete grain looks wrong there).
	for (const char *none : { "cht_tile01.tga", "l05_bthtle01.tga", "hnd_tile002.tga", "cht_terraflr.tga", "l11_redflr.tga",
			 "l11_woodflr.tga", "l10_alienflr.tga", "cht_marblgrn.tga", "17_ramp_floor.tga", "cht_cplateflr.tga", "hpad_floor1.tga",
			 "hpad_bolt.tga", "shp_wall5.tga", "shp_floor3.tga", "qht-flr_lites.tga", "flrb0003.tga", "l05_creek.tga" }) {
		Check(Detail_Surface_For_Name(none) == -1, none);
	}
	// Polished floors (tiles, marble, terrazzo, the polished red, wood and alien floors) get their own faint tile; the plate
	// floors, ship interiors and the flare still get none. The surface type stays none (the scatter keeps off them).
	for (const char *polished : { "cht_tile01.tga", "cht_tile.tga", "l05_bthtle01.tga", "l05_bthtle02.tga", "hnd_tile002.tga",
			 "cht_terraflr.tga", "l11_redflr.tga", "l11_woodflr.tga", "l10_alienflr.tga", "cht_marblgrn.tga" }) {
		Check(Detail_Tile_For_Name(polished) == DETAIL_TILE_POLISHED, polished);
	}
	for (const char *none : { "17_ramp_floor.tga", "cht_cplateflr.tga", "hpad_floor1.tga", "shp_floor3.tga", "qht-flr_lites.tga",
			 "flrb0003.tga", "metal_plate.tga", "water01.tga", "w_crystle.tga", "v_tile.tga", "hud_tile.tga", "" }) {
		Check(Detail_Tile_For_Name(none) == -1, none);
	}
	Check(Detail_Tile_For_Name(nullptr) == -1, "no name: no tile");
	// Busy and dark polished floors (terrazzo, marble, the dark red halls) hide the faint tile: they get a stronger blend
	// (docs/hd-texture-audit.md item 3, under 1 % of pixels changed at the plain strength). Every other name keeps 1.
	for (const char *busy : { "cht_terraflr.tga", "l11_redflr.tga", "cht_marblgrn.tga", "cht_marbl01.tga" }) {
		Check(Detail_Strength_Scale_For_Name(busy) == DETAIL_BUSY_POLISHED_SCALE, busy);
	}
	for (const char *plain : { "cht_tile01.tga", "l05_bthtle01.tga", "l11_woodflr.tga", "l10_alienflr.tga", "hnd_wall01.tga",
			 "l01_grass.tga", "v_marble.tga", "metal_marbl.tga", "", "x" }) {
		Check(Detail_Strength_Scale_For_Name(plain) == 1.0f, plain);
	}
	Check(Detail_Strength_Scale_For_Name(nullptr) == 1.0f, "no name: scale 1");
	Check(DETAIL_BUSY_POLISHED_SCALE > 1.5f, "busy polished floors get a clearly stronger blend");
	// ffp.frag: factor = 1 + strength x (2 x tile - 1); the polished tile's darkest texel (75/255, setup/hd/build_detail.py)
	// must stay above black at the eye, or the veins turn into black holes.
	Check(1.0f + DETAIL_STRENGTH * DETAIL_BUSY_POLISHED_SCALE * (2.0f * DETAIL_POLISHED_TILE_MIN - 1.0f) > 0.15f,
		"busy polished factor stays above black at the darkest tile texel");
	// Dark polished floors (the l11_redflr halls) are dark from their light, not their picture: a factor on the tile moves
	// them by a few levels at most, so they get an additive sheen after the light (ffp.frag). Every other name gets none.
	Check(Detail_Sheen_For_Name("l11_redflr.tga") == DETAIL_DARK_POLISHED_SHEEN, "l11_redflr gets the sheen");
	for (const char *plain : { "cht_tile01.tga", "cht_terraflr.tga", "cht_marblgrn.tga", "l05_bthtle01.tga", "l11_woodflr.tga",
			 "hnd_wall01.tga", "l01_grass.tga", "v_redflr.tga", "", "x" }) {
		Check(Detail_Sheen_For_Name(plain) == 0.0f, plain);
	}
	Check(Detail_Sheen_For_Name(nullptr) == 0.0f, "no name: no sheen");
	// The RT relight's bump: snow gets none from its luminance (scale 0), but the setup's normal map holds a relief made for it.
	for (const char *snow : { "l02_snow.tga", "cht_cornsnow.tga", "d_tk_snow.tga" }) {
		Check(Generated_Bump_Scale(snow, 0.0f) == 1.0f, snow);
	}
	Check(Generated_Bump_Scale("l03_bchsnd.tga", 0.0f) == 0.0f, "sand stays flat");
	Check(Generated_Bump_Scale("gdi_wall.tga", 0.25f) == 0.25f, "other pictures keep their scale");
	Check(Generated_Bump_Scale("l05_snwmnt01.tga", 0.3f) == 0.3f, "snowy mountains keep their scale (photographs, rock relief)");
	Check(Generated_Bump_Scale(nullptr, 0.35f) == 0.35f, "no name: unchanged");
	// The sheen at the tile's 1st and 99th percentile (0.38 and 0.60, setup/hd/build_detail.py polished) moves the colour
	// clearly (over 6/255 on a full-light pixel) but stays a sheen (under 32/255), never a glow.
	Check(Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.60f, 1.0f, 1.0f) > 6.0f / 255.0f, "sheen visible at a bright tile texel");
	Check(Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.60f, 1.0f, 1.0f) < 32.0f / 255.0f, "sheen stays faint at a bright tile texel");
	Check(Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.38f, 1.0f, 1.0f) < -6.0f / 255.0f, "sheen darkens at a dark tile texel");
	Check(Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.5f, 1.0f, 1.0f) == 0.0f, "mean tile texel: no change");
	Check(Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.60f, 0.0f, 1.0f) == 0.0f, "faded out: no sheen");
	Check(Detail_Sheen(0.0f, 0.60f, 1.0f, 1.0f) == 0.0f, "no sheen amount: none");
	// Dark light keeps part of it (the halls' light is about a quarter), unlit pixels none (no glow in black corners).
	Check(Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.60f, 1.0f, 0.25f) > 0.5f * Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.60f, 1.0f, 1.0f),
		"dim light keeps most of the sheen");
	Check(Detail_Sheen(DETAIL_DARK_POLISHED_SHEEN, 0.60f, 1.0f, 0.0f) == 0.0f, "no light: no sheen");
	// Every other name: the tile of its surface type.
	for (const char *other : { "l01_grass.tga", "cliff_rock2.tga", "hnd_wall01.tga", "bchsnd01.tga", "l05_snow01.tga", "l12_ice01.tga",
			 "asphalt_road.tga" }) {
		Check(Detail_Tile_For_Name(other) == Detail_Tile_For(Detail_Surface_For_Name(other)), other);
	}

	// World-space tiles swim on moving objects: vehicles, characters and weapons get none, whatever their names say.
	for (const char *moving : { "v_gdi_wall.tga", "vdx_gdi_apc.tga", "18v_tailgun_conc.tga", "18_v_floor.tga", "c_nod_dirt.tga",
			 "f_gm_rock.tga", "f_hm_gdi_floor.tga", "w_rifl_wall.tga" }) {
		Check(Detail_Surface_For_Name(moving) == -1, moving);
	}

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
