/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

// How many debris chunks an explosion throws (DebrisManager::On_Explosion, docs/DEBRIS.md). Vehicle deaths throw 4 to 8
// as before (DEBRIS_VEHICLE_BASE plus a random 0 - DEBRIS_VEHICLE_EXTRA the caller draws, big tanks 2 more, at most
// DEBRIS_VEHICLE_MAX). Other explosions throw nothing below DEBRIS_HEAVY_RADIUS (bullets, grenades, small shells keep the
// screen clean) and 4 to 8 chunks above it, growing with the damage radius. No game headers: the tests use it
// (tests/Combat/DebrisRulesTests.cpp).

// Chunks alive at once; at the cap the oldest makes room (Spawn_Chunks).
constexpr int DEBRIS_MAX_LIVE = 32;

// Vehicle deaths: base count, random extra on top and the upper limit (with the big-tank bonus).
constexpr int DEBRIS_VEHICLE_BASE = 4;
constexpr int DEBRIS_VEHICLE_EXTRA = 4;
constexpr int DEBRIS_VEHICLE_MAX = 8;

// Other explosions: from this damage radius (metres) on, DEBRIS_HEAVY_MIN chunks, one more every DEBRIS_HEAVY_STEP
// metres, at most DEBRIS_HEAVY_MAX (4 m: 4, 7 m: 6, 10 m and up: 8). Fewer (2 - 4 was tried) do not read in a still.
constexpr float DEBRIS_HEAVY_RADIUS = 4.0f;
constexpr float DEBRIS_HEAVY_STEP = 1.5f;
constexpr int DEBRIS_HEAVY_MIN = 4;
constexpr int DEBRIS_HEAVY_MAX = 8;

// Other explosions throw no wreck of their own, so the chunks must be big and fast enough to read in a still: the rock
// pieces are drawn DEBRIS_GROUND_CHUNK_SCALE times larger (below), and the launch speed (outward 3 - 8 m/s, upward
// 5 - 10 m/s at 1.0) is multiplied by Debris_Heavy_Launch, so they leave the fireball, rise above it and land a few
// metres outside it, where they show against terrain and sky.
constexpr float DEBRIS_HEAVY_LAUNCH_MIN = 1.5f;		// up to 6 m
constexpr float DEBRIS_HEAVY_LAUNCH_MAX = 2.0f;		// from 8 m on
constexpr float DEBRIS_HEAVY_LAUNCH_PER_M = 0.25f;

// Launch speed multiplier for a non-vehicle explosion of this damage radius.
inline float Debris_Heavy_Launch(float damage_radius)
{
	float launch = damage_radius * DEBRIS_HEAVY_LAUNCH_PER_M;
	if (!(launch >= DEBRIS_HEAVY_LAUNCH_MIN)) {		// also NaN
		return DEBRIS_HEAVY_LAUNCH_MIN;
	}
	return launch < DEBRIS_HEAVY_LAUNCH_MAX ? launch : DEBRIS_HEAVY_LAUNCH_MAX;
}

// Chunks for an explosion. For a vehicle death this is the base the caller adds its random extra to.
inline int Debris_Count(bool vehicle_death, float damage_radius)
{
	if (vehicle_death) {
		return DEBRIS_VEHICLE_BASE;
	}
	if (!(damage_radius >= DEBRIS_HEAVY_RADIUS)) {		// also NaN
		return 0;
	}
	float steps = (damage_radius - DEBRIS_HEAVY_RADIUS) / DEBRIS_HEAVY_STEP;
	if (steps >= float(DEBRIS_HEAVY_MAX - DEBRIS_HEAVY_MIN)) {
		return DEBRIS_HEAVY_MAX;
	}
	return DEBRIS_HEAVY_MIN + int(steps);
}

/*
** Which pieces an explosion throws (W3D "container.mesh" names, all in always.dat). Vehicle deaths throw the small metal
** pieces of the vehicle death-explosion models. Every other explosion (grenades, rockets, shells, C4 hitting the ground
** or a building) throws rock pieces, never vehicle parts: the three rocks of the level 0 blockage, 0.5 - 1.2 m and
** chunky as modelled, drawn DEBRIS_GROUND_CHUNK_SCALE times larger, and retextured after the ground (Debris_Ground below).
** The tank shell explosions' own pieces (AG_TSHELL_EX*.TSHELL_DEBRIS*) are flat flakes 2 - 7 cm thick that vanish edge on.
*/
inline constexpr const char *DEBRIS_VEHICLE_PIECES[] =
{
	"AG_MAMMOTH_EXP1.MAM_DEBRIS09",
	"AG_MAMMOTH_EXP1.MAM_DEBRIS10",
	"AG_MAMMOTH_EXP1.MAM_DEBRIS11",
	"AG_MAMMOTH_EXP1.MAM_DEBRIS12",
	"AG_HUMVEE_EXP1.HUMV_DEBRIS01",
	"AG_HUMVEE_EXP1.HUMV_DEBRIS03",
	"AG_HUMVEE_EXP1.HUMV_DEBRIS05",
	"AG_HUMVEE_EXP1.HUMV_DEBRIS06",
	"AG_N_BUGGY_EXP1.BUG_DEBRIS1",
	"AG_N_BUGGY_EXP1.BUG_DEBRIS5",
	"AG_N_BUGGY_EXP1.BUG_DEBRIS7",
	"AG_ARTLRY_EXP1.ARTLRY_DEBRIS02",
	"AG_ARTLRY_EXP1.ARTLRY_DEBRIS04",
	"AG_GDI_MRLS.MRLS_DEBRIS07",
	"AG_GDI_MRLS.MRLS_DEBRIS09",
	"AG_GDI_MRLS.MRLS_DEBRIS10",
	"AG_STEALTH_EXP1.STELTH_DEBRIS04",
	"AG_STEALTH_EXP1.STELTH_DEBRIS06",
	"AG_FLAMTNK_EXP1.TREAD_DEBRIS01",
	"AG_FLAMTNK_EXP1.FLMTNK_DEBRIS40",
	"AG_LTANK_EXP1.NODTNK_DEBRIS02",
	"AG_N_HVSTR_EXP1.N_HVST_DEBRIS01",
	"AG_N_HVSTR_EXP1.N_HVST_DEBRIS02",
	"AG_G_HVSTR_EXP1.N_HVST_DEBRIS01",
	"AG_G_HVSTR_EXP1.N_HVST_DEBRIS02",
	"AG_N_TRUCK_EXP1.TRUCK_DEBRIS05",
};
inline constexpr int DEBRIS_NUM_VEHICLE_PIECES = int(sizeof(DEBRIS_VEHICLE_PIECES) / sizeof(DEBRIS_VEHICLE_PIECES[0]));

inline constexpr const char *DEBRIS_GROUND_PIECES[] =
{
	"AG_L0_BLOCKAGE1.LEV_0_ROCK01",
	"AG_L0_BLOCKAGE1.LEV_0_ROCK02",
	"AG_L0_BLOCKAGE1.LEV_0_ROCK03",
};
inline constexpr int DEBRIS_NUM_GROUND_PIECES = int(sizeof(DEBRIS_GROUND_PIECES) / sizeof(DEBRIS_GROUND_PIECES[0]));

constexpr float DEBRIS_GROUND_CHUNK_SCALE = 1.5f;		// 0.8 - 1.9 m drawn

struct DebrisPieceSet
{
	const char * const *Names;
	int Count;
};

inline DebrisPieceSet Debris_Pieces(bool vehicle_death)
{
	if (vehicle_death) {
		return { DEBRIS_VEHICLE_PIECES, DEBRIS_NUM_VEHICLE_PIECES };
	}
	return { DEBRIS_GROUND_PIECES, DEBRIS_NUM_GROUND_PIECES };
}

/*
** Surface-matched pieces for explosions that kill no vehicle: the same rock pieces, retextured after the ground the blast
** hit (DebrisManager::On_Explosion casts a short ray down, then sideways for blasts against a wall). Natural ground
** (dirt, grass, sand, mud, Tiberium field) throws brown earth clods, buildings (concrete, metal) throw grey concrete
** slabs, rock and every other surface (snow, ice, the default surface, nothing found) keep the rock pieces' own texture.
** The textures come from always.dat (lv8_dirt2, lv8_conc: the same 128 x 128 family as the rocks' lv8_rock, so the
** rocks' mapping fits them).
**
** The surface numbers are W3D_SURFACE_TYPES of ww3d2/w3d_file.h (no game headers here: the tests use this file);
** debrismgr.cpp checks them against the enum with static_assert.
*/
enum : int
{
	DEBRIS_SURFACE_NONE = -1,		// the ray hit nothing
	DEBRIS_SURFACE_LIGHT_METAL = 0,
	DEBRIS_SURFACE_HEAVY_METAL = 1,
	DEBRIS_SURFACE_SAND = 3,
	DEBRIS_SURFACE_DIRT = 4,
	DEBRIS_SURFACE_MUD = 5,
	DEBRIS_SURFACE_GRASS = 6,
	DEBRIS_SURFACE_CONCRETE = 8,
	DEBRIS_SURFACE_ROCK = 10,
	DEBRIS_SURFACE_SNOW = 11,
	DEBRIS_SURFACE_DEFAULT = 13,
	DEBRIS_SURFACE_TIBERIUM_FIELD = 16,
	DEBRIS_SURFACE_FOLIAGE_PERMEABLE = 17,
	DEBRIS_SURFACE_UNDERWATER_DIRT = 30,
	DEBRIS_SURFACE_UNDERWATER_TIBERIUM_DIRT = 31,
};

enum DebrisGround : int
{
	DEBRIS_GROUND_ROCK = 0,
	DEBRIS_GROUND_DIRT,
	DEBRIS_GROUND_CONCRETE,
	DEBRIS_GROUND_COUNT
};

inline DebrisGround Debris_Ground(int surface_type)
{
	switch (surface_type) {
		case DEBRIS_SURFACE_SAND:
		case DEBRIS_SURFACE_DIRT:
		case DEBRIS_SURFACE_MUD:
		case DEBRIS_SURFACE_GRASS:
		case DEBRIS_SURFACE_TIBERIUM_FIELD:
		case DEBRIS_SURFACE_FOLIAGE_PERMEABLE:
		case DEBRIS_SURFACE_UNDERWATER_DIRT:
		case DEBRIS_SURFACE_UNDERWATER_TIBERIUM_DIRT:
			return DEBRIS_GROUND_DIRT;
		case DEBRIS_SURFACE_CONCRETE:
		case DEBRIS_SURFACE_LIGHT_METAL:
		case DEBRIS_SURFACE_HEAVY_METAL:
			return DEBRIS_GROUND_CONCRETE;
		default:
			return DEBRIS_GROUND_ROCK;
	}
}

// The texture the ground pieces get for this ground; nullptr: their own (lv8_rock).
inline const char *Debris_Ground_Texture(DebrisGround ground)
{
	switch (ground) {
		case DEBRIS_GROUND_DIRT:		return "lv8_dirt2.tga";
		case DEBRIS_GROUND_CONCRETE:	return "lv8_conc.tga";
		default:							return nullptr;
	}
}
