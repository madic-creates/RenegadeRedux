#pragma once

// Close-range detail textures (RhiEnhancement::DETAIL_TEXTURES, docs/RHI_DESIGN.md "Close-range detail textures"). Ground
// and rock pictures are stretched over many metres: up close one texel is as big as a hand. Seven tileable detail pictures,
// generated procedurally on the player's PC (setup/hd/build_detail.py into Data\HD\detail\<name>.png), are mapped in world
// space and multiplied in under DETAIL_FADE_END metres by the surface type the texture's name stands for (ffp.frag
// Detail_Tile). This is the CPU side: fade, tables and constants. No Vulkan: the tests use it. Keep in step with ffp.frag.

#include <cmath>
#include <cstring>

namespace vkrhi {

// Distance (metres, the game's units) where the detail is gone. Beyond it the picture's own texels are small on screen.
constexpr float DETAIL_FADE_END = 15.0f;
// How much of the tile's contrast reaches the picture (ffp.frag: colour x mix(1, 2 x tile, blend x strength)).
constexpr float DETAIL_STRENGTH = 0.85f;
// Tiles per metre of the coarse layer: one 256 px tile spans 2 m (about 8 mm per texel). A second layer at
// DETAIL_FINE_SCALE times this, turned, breaks up the repetition.
constexpr float DETAIL_TILES_PER_METRE = 0.5f;
constexpr float DETAIL_FINE_SCALE = 3.7f;
// Strength factor for busy and dark polished floors (terrazzo, marble, the dark red halls; Detail_Strength_Scale_For_Name):
// at DETAIL_STRENGTH the faint polished tile changes under 1 % of their pixels (docs/hd-texture-audit.md item 3). Above 1
// the blend runs past 2 x tile (ffp.frag mix), so the tile's contrast grows by this factor.
constexpr float DETAIL_BUSY_POLISHED_SCALE = 2.25f;
// The polished tile's darkest texel (setup/hd/build_detail.py polished, 75/255): with the busy scale the factor must stay
// above black there.
constexpr float DETAIL_POLISHED_TILE_MIN = 75.0f / 255.0f;
// Additive sheen on dark polished floors (the l11_redflr halls; Detail_Sheen_For_Name, ffp.frag): their picture is a mid red
// but their light is about a quarter, so a factor on the tile moves them by a few levels at most (td-7c1ed7: 0.04 % of pixels
// over 8/255 at DETAIL_BUSY_POLISHED_SCALE). The sheen is added to the lit colour: amount x (2 x tile - 1), so the tile's
// 99th percentile (0.60) adds 0.06, its 1st (0.38) takes 0.07 away, its mean leaves the colour as it was.
constexpr float DETAIL_DARK_POLISHED_SHEEN = 0.3f;
// Light (lit colour over picture) from which the sheen is whole; below it fades to none at black (no glow in unlit corners).
constexpr float DETAIL_SHEEN_FULL_LIGHT = 0.3f;

enum DetailTile {
	DETAIL_TILE_GRAVEL = 0,		// gravel and dirt (dirt, mud, grass ground, tiberium fields)
	DETAIL_TILE_ROCK,
	DETAIL_TILE_SAND,
	DETAIL_TILE_SNOW,			// with sparkle and a slight blue (finding 11 of docs/visual-audit.md)
	DETAIL_TILE_ICE,
	DETAIL_TILE_CONCRETE,		// concrete and asphalt
	DETAIL_TILE_POLISHED,		// polished floors (tiles, marble, terrazzo): faint clouding, no pores (no surface type of its own)
	DETAIL_TILE_COUNT
};

// File stem in Data\HD\detail\ (setup/hd/build_detail.py TILES, same order); nullptr out of range.
inline const char *Detail_Tile_Name(int tile)
{
	static const char *const names[DETAIL_TILE_COUNT] = { "gravel", "rock", "sand", "snow", "ice", "concrete", "polished" };
	return tile >= 0 && tile < DETAIL_TILE_COUNT ? names[tile] : nullptr;
}

// Surface types, values of w3d_file.h SURFACE_TYPE_* (kept here so the header stays portable).
enum DetailSurface {
	DETAIL_SURFACE_LIGHT_METAL = 0,
	DETAIL_SURFACE_HEAVY_METAL,
	DETAIL_SURFACE_WATER,
	DETAIL_SURFACE_SAND,
	DETAIL_SURFACE_DIRT,
	DETAIL_SURFACE_MUD,
	DETAIL_SURFACE_GRASS,
	DETAIL_SURFACE_WOOD,
	DETAIL_SURFACE_CONCRETE,
	DETAIL_SURFACE_FLESH,
	DETAIL_SURFACE_ROCK,
	DETAIL_SURFACE_SNOW,
	DETAIL_SURFACE_ICE,
	DETAIL_SURFACE_DEFAULT,
	DETAIL_SURFACE_GLASS,
	DETAIL_SURFACE_CLOTH,
	DETAIL_SURFACE_TIBERIUM_FIELD,
	DETAIL_SURFACE_FOLIAGE_PERMEABLE,
	DETAIL_SURFACE_GLASS_PERMEABLE,
	DETAIL_SURFACE_ICE_PERMEABLE,
};

// 1 at the eye, 0 from DETAIL_FADE_END on, smooth (smoothstep) and falling in between. NaN: 0.
inline float Detail_Blend(float distance_m)
{
	if (!(distance_m < DETAIL_FADE_END)) {
		return 0.0f;
	}
	if (distance_m <= 0.0f) {
		return 1.0f;
	}
	const float t = distance_m / DETAIL_FADE_END;
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// The tile of a surface type; -1 for none (metal, water, wood, glass, flesh, cloth, foliage, default).
inline int Detail_Tile_For(int surface_type)
{
	switch (surface_type) {
		case DETAIL_SURFACE_SAND: return DETAIL_TILE_SAND;
		case DETAIL_SURFACE_DIRT:
		case DETAIL_SURFACE_MUD:
		case DETAIL_SURFACE_GRASS:
		case DETAIL_SURFACE_TIBERIUM_FIELD: return DETAIL_TILE_GRAVEL;
		case DETAIL_SURFACE_CONCRETE: return DETAIL_TILE_CONCRETE;
		case DETAIL_SURFACE_ROCK: return DETAIL_TILE_ROCK;
		case DETAIL_SURFACE_SNOW: return DETAIL_TILE_SNOW;
		case DETAIL_SURFACE_ICE:
		case DETAIL_SURFACE_ICE_PERMEABLE: return DETAIL_TILE_ICE;
		default: return -1;
	}
}

namespace detail_names {

inline bool Has(const char *name, const char *word)
{
	return std::strstr(name, word) != nullptr;
}

template <size_t N>
inline bool Has_Any(const char *name, const char *const (&words)[N])
{
	for (const char *word : words) {
		if (Has(name, word)) {
			return true;
		}
	}
	return false;
}

// 'word' where no letter comes before it ("l12_ice01", "ice_sheet"; not "office", "device").
inline bool Has_Word_Start(const char *name, const char *word)
{
	for (const char *p = std::strstr(name, word); p != nullptr; p = std::strstr(p + 1, word)) {
		if (p == name || !((p[-1] >= 'a' && p[-1] <= 'z') || (p[-1] >= 'A' && p[-1] <= 'Z'))) {
			return true;
		}
	}
	return false;
}

// 'word' at a word start and followed by a digit ("grn2"; not "grnshl", "leaf_grn").
inline bool Has_Word_Start_Digit(const char *name, const char *word)
{
	const size_t n = std::strlen(word);
	for (const char *p = std::strstr(name, word); p != nullptr; p = std::strstr(p + 1, word)) {
		const bool start = p == name || !((p[-1] >= 'a' && p[-1] <= 'z') || (p[-1] >= 'A' && p[-1] <= 'Z'));
		if (start && p[n] >= '0' && p[n] <= '9') {
			return true;
		}
	}
	return false;
}

} // namespace detail_names

// Detail_Name_Class for a polished floor: no surface type, its own tile (DETAIL_TILE_POLISHED).
constexpr int DETAIL_NAME_POLISHED = -2;

// The surface type a texture's (lower case) file name stands for, DETAIL_NAME_POLISHED for a polished floor, -1 if none:
// the draw knows its picture, not the surface types of its polygons. Same words as the ground detail and materials
// heuristics (vk_raytrace.cpp SetTextureName, setup/hd/hd_materials.py). Building walls, plaster, stucco, floors and roof
// shingle get the concrete tile; polished floors (tiles, marble, terrazzo) a fainter tile of their own. Backdrops seen only
// from afar, metal, water, sandbags, metal plate floors and ship interiors get none, and so do moving objects (vehicles,
// characters, weapons): the tiles are mapped in world space and would swim over them.
inline int Detail_Name_Class(const char *name)
{
	using namespace detail_names;
	if (name == nullptr || name[0] == '\0') {
		return -1;
	}
	// Interface pictures (load screens, HUD, menus; prefixes as setup/hd/hd_materials.py UI_PREFIXES) are never ground.
	static const char *const ui[] = { "hud_", "hd_", "if_", "pog_", "loadscreen", "map_", "mapicons", "cursor", "mul_", "i_", "font",
		"button", "dialog", "x00_", "ren_", "mp_", "menu", "scr_", "title" };
	// Moving objects (prefixes as setup/hd/hd_materials.py 'character' and 'painted'): vehicles, characters, weapons.
	static const char *const moving[] = { "v_", "vdx_", "18v_", "18_v_", "c_", "f_", "w_" };
	for (const char *prefix : ui) {
		if (std::strncmp(name, prefix, std::strlen(prefix)) == 0) {
			return -1;
		}
	}
	for (const char *prefix : moving) {
		if (std::strncmp(name, prefix, std::strlen(prefix)) == 0) {
			return -1;
		}
	}
	static const char *const none[] = { "bckdr", "djam", "cht_mount", "cc_bldg", "metal", "metl", "mtl", "steel", "pipe", "hull",
		"water", "wtr", "ocean", "wave", "sandbag", "screen", "creek",
		// metal plate floors, ship interiors and the floor-named flare
		"plate", "hpad", "ramp_floor", "shp_", "flr_lites", "flrb" };
	// Polished floors (tiles, marble, terrazzo, the polished red, wood and alien floors): concrete grain looks wrong there.
	static const char *const polished[] = { "tile", "tle", "marbl", "terraflr", "redflr", "woodflr", "alienflr" };
	static const char *const snow[] = { "snow", "snw" };
	static const char *const sand[] = { "sand", "snd", "beach", "bch" };
	static const char *const concrete[] = { "cemnt", "cement", "cmnt", "conc", "asphalt", "tarma" };
	static const char *const dirt[] = { "drt", "dirt", "gravel", "scree", "grnd", "road", "ground" };
	static const char *const rock[] = { "rock", "rck", "cliff", "mtn", "mnt", "mountn", "cave", "cbble", "boulder" };
	static const char *const grass[] = { "grass", "gras", "grs" };
	// Building walls, plaster, stucco, floors, roof shingle and pads: concrete (after the ground words, before dirt: a dirty
	// wall is a wall; a rock wall keeps the rock tile).
	static const char *const wall[] = { "wall", "plaster", "stuc", "floor", "flor", "flr", "shingle", "helipad", "sidewalk", "pave" };
	if (Has_Any(name, none)) return -1;
	if (Has_Any(name, polished)) return DETAIL_NAME_POLISHED;
	if (Has_Any(name, snow)) return DETAIL_SURFACE_SNOW;
	if (Has_Word_Start(name, "ice")) return DETAIL_SURFACE_ICE;
	if (Has_Any(name, sand)) return DETAIL_SURFACE_SAND;
	if (Has_Any(name, concrete)) return DETAIL_SURFACE_CONCRETE;
	if (Has(name, "tibgrnd")) return DETAIL_SURFACE_TIBERIUM_FIELD;
	if (Has(name, "mud")) return DETAIL_SURFACE_MUD;
	if (Has_Any(name, wall)) return Has_Any(name, rock) ? DETAIL_SURFACE_ROCK : DETAIL_SURFACE_CONCRETE;
	if (Has_Any(name, dirt)) return DETAIL_SURFACE_DIRT;
	if (Has_Any(name, rock)) return DETAIL_SURFACE_ROCK;
	if (Has_Any(name, grass)) return DETAIL_SURFACE_GRASS;
	if (Has_Word_Start_Digit(name, "grn")) return DETAIL_SURFACE_GRASS;		// "grn2"; not "grnglob", "leaf_grn", "grn_rck2"
	return -1;
}

// The surface type a texture's (lower case) file name stands for, -1 if none (polished floors too: no surface type; the
// scatter keeps off them).
inline int Detail_Surface_For_Name(const char *name)
{
	const int c = Detail_Name_Class(name);
	return c < 0 ? -1 : c;
}

// The detail tile for a texture's (lower case) file name, -1 for none: the polished tile for polished floors, else the tile
// of its surface type.
inline int Detail_Tile_For_Name(const char *name)
{
	const int c = Detail_Name_Class(name);
	return c == DETAIL_NAME_POLISHED ? DETAIL_TILE_POLISHED : Detail_Tile_For(c);
}

// The factor on DETAIL_STRENGTH for a texture's (lower case) file name: DETAIL_BUSY_POLISHED_SCALE for the busy and dark
// polished floors (terrazzo, marble, the polished red floor), where the plain strength hides the tile behind the floor's
// own pattern or darkness; 1 for every other name (the plain tiles and bathroom tiles already show it clearly).
inline float Detail_Strength_Scale_For_Name(const char *name)
{
	static const char *const busy[] = { "terraflr", "marbl", "redflr" };
	return Detail_Name_Class(name) == DETAIL_NAME_POLISHED && detail_names::Has_Any(name, busy) ? DETAIL_BUSY_POLISHED_SCALE : 1.0f;
}

// The additive sheen for a texture's (lower case) file name: DETAIL_DARK_POLISHED_SHEEN for the dark polished red floor
// (l11_redflr), 0 for every other name.
inline float Detail_Sheen_For_Name(const char *name)
{
	static const char *const dark[] = { "redflr" };
	return Detail_Name_Class(name) == DETAIL_NAME_POLISHED && detail_names::Has_Any(name, dark) ? DETAIL_DARK_POLISHED_SHEEN : 0.0f;
}

// What the sheen adds to the lit colour (ffp.frag Detail_Sheen, keep in step): amount x (2 x tile - 1) x blend (Detail_Blend)
// x a smoothstep of the light from 0 to DETAIL_SHEEN_FULL_LIGHT.
inline float Detail_Sheen(float amount, float tile, float blend, float light)
{
	float t = light / DETAIL_SHEEN_FULL_LIGHT;
	t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
	return amount * (2.0f * tile - 1.0f) * blend * (t * t * (3.0f - 2.0f * t));
}

// The RT relight's bump scale (Texture::BumpScale) of a picture (lower case file name) whose normals come from the setup's
// map: the scales were made for the luminance as height, which turns the faint clouds of snow into noise, so snow has 0;
// the setup's snow maps have a relief of their own (hd_height.py LIFT_RELIEF) and show it in full.
inline float Generated_Bump_Scale(const char *name, float luminance_scale)
{
	return luminance_scale <= 0.0f && name != nullptr && std::strstr(name, "snow") != nullptr ? 1.0f : luminance_scale;
}

// A draw blends its tile in only with the option on, a tile for its picture and that tile read from disk (no tiles: the
// look of before).
inline bool Detail_Active(bool option_on, int tile, bool tile_loaded)
{
	return option_on && tile >= 0 && tile < DETAIL_TILE_COUNT && tile_loaded;
}

} // namespace vkrhi
