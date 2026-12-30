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

/*
** Impact effects (ImpactEffects, Combat/ambientlife.cpp): a bullet hit on the world gets an impact package of its
** surface next to the game's own small surfaceeffects.ini emitter: a dust burst with flying chips on concrete and rock,
** a dirt kick on soft ground, splinters off wood, powder off snow, a spray column with droplets and an expanding ring on
** water. Metal keeps the ambient life sparks. Plain W3D particle emitters (and a flat line loop for the ring) with
** pictures made in code, lit like every particle, RT and raster alike. The rules are here, header only, so
** tests/ww3d2/ImpactEffectsTests.cpp can check them.
*/

#pragma once

#include <algorithm>
#include <cmath>

// The W3D surface types the rules look at (w3d_file.h W3D_SURFACE_TYPES; ambientlife.cpp checks they agree).
enum ImpactSurface {
	IMPACT_SURFACE_LIGHT_METAL = 0,
	IMPACT_SURFACE_HEAVY_METAL = 1,
	IMPACT_SURFACE_WATER = 2,
	IMPACT_SURFACE_SAND = 3,
	IMPACT_SURFACE_DIRT = 4,
	IMPACT_SURFACE_MUD = 5,
	IMPACT_SURFACE_GRASS = 6,
	IMPACT_SURFACE_WOOD = 7,
	IMPACT_SURFACE_CONCRETE = 8,
	IMPACT_SURFACE_FLESH = 9,
	IMPACT_SURFACE_ROCK = 10,
	IMPACT_SURFACE_SNOW = 11,
	IMPACT_SURFACE_ICE = 12,
	IMPACT_SURFACE_DEFAULT = 13,
	IMPACT_SURFACE_GLASS = 14,
	IMPACT_SURFACE_CLOTH = 15,
	IMPACT_SURFACE_TIBERIUM_FIELD = 16,
	IMPACT_SURFACE_FOLIAGE_PERMEABLE = 17,
	IMPACT_SURFACE_WATER_PERMEABLE = 27,				// water bullets pass through (the C&C_Islands sea): the splash, then the floor
	IMPACT_SURFACE_TIBERIUM_WATER = 28,
	IMPACT_SURFACE_TIBERIUM_WATER_PERMEABLE = 29,
	IMPACT_SURFACE_UNDERWATER_DIRT = 30,
	IMPACT_SURFACE_UNDERWATER_TIBERIUM_DIRT = 31,
};

// What a surface throws back at a bullet.
enum class ImpactPackage {
	NONE,		// metal (sparks of ambient life), flesh, glass, cloth, foliage ...: the game's own effect alone
	STONE,		// concrete, rock, the level's default surface: a grey dust burst and dark chips
	GROUND,		// sand, dirt, mud, grass, Tiberium fields: a kick of earth thrown up and a little dust
	WOOD,		// splinters and a light dust
	SNOW,		// a puff of powder, a few lumps
	WATER,		// a spray column, droplets and a ring on the surface
};

inline ImpactPackage Impact_Package(int surface)
{
	switch (surface) {
		case IMPACT_SURFACE_CONCRETE:
		case IMPACT_SURFACE_ROCK:
		case IMPACT_SURFACE_DEFAULT:         return ImpactPackage::STONE;
		case IMPACT_SURFACE_SAND:
		case IMPACT_SURFACE_DIRT:
		case IMPACT_SURFACE_MUD:
		case IMPACT_SURFACE_GRASS:
		case IMPACT_SURFACE_TIBERIUM_FIELD:  return ImpactPackage::GROUND;
		case IMPACT_SURFACE_WOOD:            return ImpactPackage::WOOD;
		case IMPACT_SURFACE_SNOW:
		case IMPACT_SURFACE_ICE:             return ImpactPackage::SNOW;
		case IMPACT_SURFACE_WATER:
		case IMPACT_SURFACE_WATER_PERMEABLE:
		case IMPACT_SURFACE_TIBERIUM_WATER:
		case IMPACT_SURFACE_TIBERIUM_WATER_PERMEABLE: return ImpactPackage::WATER;
		default:                             return ImpactPackage::NONE;		// (also the sea floor under water: the splash was on the surface)
	}
}

// The hitter types of SurfaceEffectsManager (surfaceeffects.h) the rules look at; ambientlife.cpp checks they agree.
enum ImpactHitter {
	IMPACT_HITTER_BULLET = 7,
	IMPACT_HITTER_BULLET_SHOTGUN = 16,
	IMPACT_HITTER_BULLET_SILENCED = 17,
	IMPACT_HITTER_BULLET_SNIPER = 18,
};

// Size of the package by the weapon (1 = a rifle or chaingun round); 0: no package (lasers, chemicals, fire, Tiberium,
// water guns: their own effects say enough; shells and grenades are blasts, RhiBlast).
inline float Impact_Weapon_Scale(int hitter)
{
	switch (hitter) {
		case IMPACT_HITTER_BULLET:          return 1.0f;
		case IMPACT_HITTER_BULLET_SILENCED: return 0.85f;
		case IMPACT_HITTER_BULLET_SHOTGUN:  return 0.6f;		// one pellet of many
		case IMPACT_HITTER_BULLET_SNIPER:   return 1.7f;
		default:                            return 0.0f;
	}
}

// Light of the water parts (droplets, mist, ring, and the game's own e_water2 splash). The particle light is relative to the
// look a sprite was authored for (vk_particle_light.h), and a moon as bright as C&C_Field's counts as a full sun there, so
// near-white foam stayed near white over black water; the ring and the splash (a screen blend) get no light at all. So at
// night (the level's light source is the moon) their colour is scaled to foam in moonlight, a little cooler; by day it stays.
const float IMPACT_WATER_NIGHT_LEVEL = 0.4f;

// level: IMPACT_WATER_NIGHT_LEVEL or OPENW3D_IMPACT_WATER_NIGHT (0.05..1, 1 = as by day).
inline void Impact_Water_Light(bool night, float level, float rgb[3])
{
	const float l = !night ? 1.0f : (level == level ? std::min(std::max(level, 0.05f), 1.0f) : IMPACT_WATER_NIGHT_LEVEL);
	const float cool = 0.12f * (1.0f - l);		// (no tint left at level 1)
	rgb[0] = l * (1.0f - cool);
	rgb[1] = l;
	rgb[2] = std::min(l * (1.0f + cool), 1.0f);
}

// The game's own emitter of this hit takes that light too: bullets on water at night.
inline bool Impact_Dims_Game_Splash(bool night, int surface, int hitter)
{
	return night && Impact_Package(surface) == ImpactPackage::WATER && Impact_Weapon_Scale(hitter) > 0.0f;
}

// Colour of the dust and spray (0..1), before the light. Chips are a darker shade of it (Impact_Chip_Color).
inline void Impact_Dust_Color(int surface, float rgb[3])
{
	float r = 0.72f, g = 0.70f, b = 0.66f;		// concrete, default
	switch (surface) {
		case IMPACT_SURFACE_ROCK:           r = 0.70f; g = 0.66f; b = 0.60f; break;
		case IMPACT_SURFACE_SAND:           r = 0.86f; g = 0.77f; b = 0.60f; break;
		case IMPACT_SURFACE_DIRT:
		case IMPACT_SURFACE_TIBERIUM_FIELD: r = 0.62f; g = 0.50f; b = 0.37f; break;
		case IMPACT_SURFACE_MUD:            r = 0.42f; g = 0.34f; b = 0.25f; break;
		case IMPACT_SURFACE_GRASS:          r = 0.55f; g = 0.50f; b = 0.38f; break;
		case IMPACT_SURFACE_WOOD:           r = 0.74f; g = 0.62f; b = 0.46f; break;
		case IMPACT_SURFACE_SNOW:
		case IMPACT_SURFACE_ICE:            r = 0.95f; g = 0.97f; b = 1.00f; break;
		case IMPACT_SURFACE_WATER:
		case IMPACT_SURFACE_WATER_PERMEABLE: r = 0.92f; g = 0.95f; b = 0.97f; break;
		case IMPACT_SURFACE_TIBERIUM_WATER:
		case IMPACT_SURFACE_TIBERIUM_WATER_PERMEABLE: r = 0.80f; g = 0.95f; b = 0.78f; break;
		default: break;
	}
	rgb[0] = r;
	rgb[1] = g;
	rgb[2] = b;
}

inline void Impact_Chip_Color(int surface, float rgb[3])
{
	Impact_Dust_Color(surface, rgb);
	const float shade = surface == IMPACT_SURFACE_WOOD ? 0.85f : (surface == IMPACT_SURFACE_SNOW || surface == IMPACT_SURFACE_ICE ? 0.95f : 0.3f);
	// (a touch warmer than the dust: dark grey lit by an orange sun and a blue sky came out lavender)
	rgb[0] *= shade;
	rgb[1] *= shade * 0.97f;
	rgb[2] *= shade * 0.85f;
}

// How many particles one hit of scale 1 throws, by package.
struct ImpactCounts {
	int Dust;		// soft puffs (the burst and the haze that lingers)
	int Chips;		// small pieces on ballistic paths
	int Spray;		// water: droplets of the column
	int Mist;		// water: soft white puffs of the column
	bool Ring;		// water: a ring on the surface
};

inline ImpactCounts Impact_Counts(ImpactPackage package, float scale)
{
	ImpactCounts c = { 0, 0, 0, 0, false };
	if (!(scale > 0.0f)) {
		return c;
	}
	const auto n = [scale](float base, int least) { return std::max(int(base * std::min(scale, 2.0f) + 0.5f), least); };
	switch (package) {
		case ImpactPackage::STONE:  c.Dust = n(4.0f, 2); c.Chips = n(7.0f, 3); break;
		case ImpactPackage::GROUND: c.Dust = n(4.0f, 2); c.Chips = n(9.0f, 4); break;
		case ImpactPackage::WOOD:   c.Dust = n(2.0f, 1); c.Chips = n(6.0f, 3); break;
		case ImpactPackage::SNOW:   c.Dust = n(4.0f, 2); c.Chips = n(3.0f, 1); break;
		case ImpactPackage::WATER:  c.Spray = n(16.0f, 8); c.Mist = n(4.0f, 2); c.Ring = true; break;
		default: break;
	}
	return c;
}

// Sizes (m) and lives (s) at scale 1. Every part ends by IMPACT_MAX_LIFE (the option's rule: a burst lasts at most 1.2 s).
constexpr float IMPACT_DUST_SIZE_START = 0.30f;		// the burst's puffs when born ...
constexpr float IMPACT_DUST_SIZE_END = 1.1f;		// ... and when they fade
constexpr float IMPACT_DUST_LIFE = 1.0f;
constexpr float IMPACT_DUST_SPEED = 1.6f;			// m/s off the surface
constexpr float IMPACT_CHIP_SIZE = 0.10f;
constexpr float IMPACT_CHIP_LIFE = 0.8f;
constexpr float IMPACT_CHIP_SPEED = 4.5f;
constexpr float IMPACT_SPRAY_SPEED = 5.0f;			// m/s up: the column's top at v^2 / 2g ~ 1.3 m
constexpr float IMPACT_SPRAY_SIZE = 0.09f;
constexpr float IMPACT_SPRAY_LIFE = 0.9f;
constexpr float IMPACT_MIST_SIZE_START = 0.25f;
constexpr float IMPACT_MIST_SIZE_END = 0.8f;
constexpr float IMPACT_MIST_LIFE = 0.9f;
constexpr float IMPACT_RING_LIFE = 1.1f;
constexpr float IMPACT_RING_RADIUS_START = 0.08f;
constexpr float IMPACT_RING_RADIUS_END = 0.9f;
constexpr float IMPACT_RING_WIDTH = 0.09f;
constexpr float IMPACT_MAX_LIFE = 1.2f;

// Limits: big fights do not fill the screen with dust.
constexpr int IMPACT_MAX_BURSTS = 48;				// packages alive at once: past it a new hit gets none
constexpr int IMPACT_MAX_NEW_PER_FRAME = 6;			// packages started in one frame (a shotgun blast, a chaingun at a low frame rate)
constexpr float IMPACT_MAX_DISTANCE = 80.0f;		// m from the camera (the game culls its effects at 50 m anyway)
constexpr float IMPACT_MIN_PIXELS = 6.0f;			// a far hit's burst is grown until it covers this many pixels ...
constexpr float IMPACT_MAX_DISTANCE_GROWTH = 2.5f;	// ... but no more than this

// Growth of a package seen at 'distance' (m) so its burst of 'width' (m) still covers IMPACT_MIN_PIXELS:
// pixels_per_metre_at_1m = screen height / (2 tan(vertical fov / 2)).
inline float Impact_Distance_Growth(float distance, float width, float pixels_per_metre_at_1m)
{
	if (!(distance > 0.0f) || !(width > 0.0f) || !(pixels_per_metre_at_1m > 0.0f)) {
		return 1.0f;
	}
	const float pixels = width * pixels_per_metre_at_1m / distance;
	return std::min(std::max(IMPACT_MIN_PIXELS / pixels, 1.0f), IMPACT_MAX_DISTANCE_GROWTH);
}

// Whether a new package may start: the option on, a package for the surface and weapon, in range, under the limits.
inline bool Impact_Wanted(bool option, ImpactPackage package, float weapon_scale, float distance, int alive, int started_this_frame)
{
	return option && package != ImpactPackage::NONE && weapon_scale > 0.0f && distance <= IMPACT_MAX_DISTANCE &&
		alive < IMPACT_MAX_BURSTS && started_this_frame < IMPACT_MAX_NEW_PER_FRAME;
}

// The ring on water at 'age' seconds: radius (m, at scale 1) eases out, opacity fades; 0 once it is done.
inline float Impact_Ring_Radius(float age)
{
	const float t = std::min(std::max(age / IMPACT_RING_LIFE, 0.0f), 1.0f);
	const float ease = 1.0f - (1.0f - t) * (1.0f - t);
	return IMPACT_RING_RADIUS_START + (IMPACT_RING_RADIUS_END - IMPACT_RING_RADIUS_START) * ease;
}

inline float Impact_Ring_Opacity(float age)
{
	if (!(age >= 0.0f) || age >= IMPACT_RING_LIFE) {
		return 0.0f;
	}
	const float t = age / IMPACT_RING_LIFE;
	const float rise = std::min(t / 0.08f, 1.0f);
	return 0.85f * rise * (1.0f - t) * (1.0f - t);
}
