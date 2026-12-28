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
** Ambient life (AmbientLife, Combat/ambientlife.cpp): small render-only effects that make the world feel alive.
** Dust kicked up behind driving vehicles by the ground they drive on, sparks where bullets hit metal, leaves and dust
** blown along the ground by the wind around the camera, and now and then a flock of birds crossing the sky of an
** outdoor map. Ordinary W3D particle emitters with pictures made in code (no game data), so the Vulkan backend fades
** them against the world (soft particles) and lights the alpha-blended ones like every other particle; nothing is
** saved, sent or simulated. The rules are here, header only, so tests/ww3d2/AmbientLifeTests.cpp can check them.
*/

#pragma once

#include <algorithm>
#include <cmath>

// The W3D surface types the rules look at (w3d_file.h W3D_SURFACE_TYPES; ambientlife.cpp checks they agree).
enum AmbientSurface {
	AMBIENT_SURFACE_LIGHT_METAL = 0,
	AMBIENT_SURFACE_HEAVY_METAL = 1,
	AMBIENT_SURFACE_WATER = 2,
	AMBIENT_SURFACE_SAND = 3,
	AMBIENT_SURFACE_DIRT = 4,
	AMBIENT_SURFACE_MUD = 5,
	AMBIENT_SURFACE_GRASS = 6,
	AMBIENT_SURFACE_CONCRETE = 8,
	AMBIENT_SURFACE_ROCK = 10,
	AMBIENT_SURFACE_SNOW = 11,
	AMBIENT_SURFACE_TIBERIUM_FIELD = 16,
	AMBIENT_SURFACE_FOLIAGE_PERMEABLE = 17,
};

// What a vehicle throws up from the ground it drives on.
enum class AmbientDust {
	NONE,
	SAND,		// thick pale dust
	DIRT,		// brown dust
	GRAVEL,		// grey grit (the level designers' rock is also the gravel of roads and yards)
	SNOW,		// powder
	GRASS,		// a little dust off dry grass
};

inline AmbientDust Ambient_Dust_Ground(int surface)
{
	switch (surface) {
		case AMBIENT_SURFACE_SAND:            return AmbientDust::SAND;
		case AMBIENT_SURFACE_DIRT:            return AmbientDust::DIRT;
		case AMBIENT_SURFACE_TIBERIUM_FIELD:  return AmbientDust::DIRT;
		case AMBIENT_SURFACE_ROCK:            return AmbientDust::GRAVEL;
		case AMBIENT_SURFACE_SNOW:            return AmbientDust::SNOW;
		case AMBIENT_SURFACE_GRASS:           return AmbientDust::GRASS;
		default:                              return AmbientDust::NONE;		// metal, concrete, water, mud, wood ...
	}
}

// Colour of the dust (0..1), before the light: the backend lights the alpha-blended particles.
inline void Ambient_Dust_Color(AmbientDust dust, float rgb[3])
{
	float r = 0.0f, g = 0.0f, b = 0.0f;
	switch (dust) {
		case AmbientDust::SAND:   r = 0.86f; g = 0.77f; b = 0.60f; break;
		case AmbientDust::DIRT:   r = 0.70f; g = 0.59f; b = 0.45f; break;
		case AmbientDust::GRAVEL: r = 0.68f; g = 0.66f; b = 0.62f; break;
		case AmbientDust::SNOW:   r = 0.95f; g = 0.97f; b = 1.00f; break;
		case AmbientDust::GRASS:  r = 0.62f; g = 0.58f; b = 0.45f; break;
		default: break;
	}
	rgb[0] = r;
	rgb[1] = g;
	rgb[2] = b;
}

// How much of each ground a wheel throws up, relative to sand.
inline float Ambient_Dust_Amount(AmbientDust dust)
{
	switch (dust) {
		case AmbientDust::SAND:   return 1.0f;
		case AmbientDust::DIRT:   return 0.85f;
		case AmbientDust::SNOW:   return 0.75f;
		case AmbientDust::GRAVEL: return 0.55f;
		case AmbientDust::GRASS:  return 0.35f;
		default:                  return 0.0f;
	}
}

// Triangle sprites (pointgr.cpp): a cell is mapped onto the triangle (0.5, 0), (0, 0.866), (1, 0.866) of it, the corners
// at circumradius 2 x size. A picture drawn into that triangle's incircle (centre, radius in cell units) shows 2 x size across.
constexpr float AMBIENT_TRI_CENTRE_U = 0.5f;
constexpr float AMBIENT_TRI_CENTRE_V = 0.5773f;
constexpr float AMBIENT_TRI_INRADIUS = 0.2887f;
constexpr float AMBIENT_TRI_PICTURE_PER_SIZE = 2.0f;

constexpr float AMBIENT_DUST_MIN_SPEED = 2.0f;		// m/s: below it a vehicle kicks up nothing
constexpr float AMBIENT_DUST_FULL_SPEED = 14.0f;	// m/s: from here on the most
constexpr float AMBIENT_DUST_MAX_RATE = 26.0f;		// puffs per second of one vehicle at most
constexpr int AMBIENT_DUST_MAX_PARTICLES = 90;		// a vehicle's dust emitter: 26 / s for 3.2 s and a little more

// Puffs per second behind a vehicle at 'speed' (m/s) over 'dust' ground; 0: none.
inline float Ambient_Dust_Rate(AmbientDust dust, float speed)
{
	const float amount = Ambient_Dust_Amount(dust);
	if (amount <= 0.0f || !(speed > AMBIENT_DUST_MIN_SPEED)) {
		return 0.0f;
	}
	const float t = std::min((speed - AMBIENT_DUST_MIN_SPEED) / (AMBIENT_DUST_FULL_SPEED - AMBIENT_DUST_MIN_SPEED), 1.0f);
	return AMBIENT_DUST_MAX_RATE * amount * (0.25f + 0.75f * t);
}

// Sparks of a bullet hit: on metal only, and only from bullets that are hot lead (not lasers, chemicals, Tiberium,
// fire or water). heavy: heavy metal (tanks, bunkers) throws more than sheet metal.
inline int Ambient_Spark_Count(bool option, int surface, bool lead_bullet)
{
	if (!option || !lead_bullet) {
		return 0;
	}
	if (surface == AMBIENT_SURFACE_HEAVY_METAL) {
		return 24;
	}
	return surface == AMBIENT_SURFACE_LIGHT_METAL ? 16 : 0;
}

constexpr int AMBIENT_MAX_SPARK_BURSTS = 24;		// bursts alive at once; the oldest is not cut, a new one is skipped
constexpr float AMBIENT_SPARK_LIFE = 0.6f;		// s
constexpr float AMBIENT_SPARK_SPEED = 6.5f;		// m/s off the surface
constexpr float AMBIENT_SPARK_MAX_DISTANCE = 80.0f;	// m from the camera

// The wind the leaves and dust drift on (m/s): the map's (WeatherMgr), with a light breeze where the map has none.
inline float Ambient_Wind_Speed(float map_wind)
{
	return std::min(std::max(map_wind, 2.2f), 12.0f);
}

// What the wind picks up around the camera, by the ground under it.
enum class AmbientDrift {
	NONE,
	LEAVES,		// grass and foliage: leaves and bits of grass
	DUST,		// sand and dirt: wisps of dust low over the ground
	SNOW,		// snow: powder
};

inline AmbientDrift Ambient_Drift_Ground(int surface)
{
	switch (surface) {
		case AMBIENT_SURFACE_GRASS:
		case AMBIENT_SURFACE_FOLIAGE_PERMEABLE: return AmbientDrift::LEAVES;
		case AMBIENT_SURFACE_SAND:
		case AMBIENT_SURFACE_DIRT:
		case AMBIENT_SURFACE_TIBERIUM_FIELD:   return AmbientDrift::DUST;
		case AMBIENT_SURFACE_SNOW:             return AmbientDrift::SNOW;
		default:                               return AmbientDrift::NONE;
	}
}

constexpr float AMBIENT_DRIFT_RADIUS = 14.0f;		// m: half size of the box around the camera they are born in
constexpr float AMBIENT_DRIFT_AHEAD = 0.5f;			// the box's centre lies this share of the radius ahead of the camera
constexpr int AMBIENT_LEAF_MAX_PARTICLES = 180;
constexpr int AMBIENT_DRIFT_DUST_MAX_PARTICLES = 40;
constexpr float AMBIENT_LEAF_LIFE = 5.0f;			// s
constexpr float AMBIENT_DRIFT_DUST_LIFE = 5.0f;	// s

// Births per second around the camera: more in a stronger wind; none indoors (a roof over the camera).
inline float Ambient_Drift_Rate(AmbientDrift drift, bool outdoors, float wind)
{
	if (!outdoors || drift == AmbientDrift::NONE) {
		return 0.0f;
	}
	const float gust = std::min(std::max((wind - 2.0f) / 8.0f, 0.0f), 1.0f);
	switch (drift) {
		case AmbientDrift::LEAVES: return 22.0f + 14.0f * gust;
		case AmbientDrift::DUST:   return 4.0f + 4.0f * gust;
		case AmbientDrift::SNOW:   return 4.0f + 3.0f * gust;
		default:                   return 0.0f;
	}
}

// Birds: a flock now and then over an outdoor map. r: a random number 0..1.
constexpr float AMBIENT_FLOCK_MIN_DELAY = 18.0f;	// s between flocks
constexpr float AMBIENT_FLOCK_MAX_DELAY = 55.0f;
constexpr float AMBIENT_FLOCK_FIRST_DELAY = 4.0f;	// s after the map starts (or the option is turned on)
constexpr float AMBIENT_FLOCK_LIFE = 22.0f;			// s a flock takes to cross
constexpr float AMBIENT_FLOCK_SPEED = 10.0f;			// m/s
constexpr int AMBIENT_FLOCK_MAX = 2;					// flocks in the sky at once
constexpr float AMBIENT_FLOCK_FLAPS = 3.2f;			// wing beats a second (4 pictures each)

inline float Ambient_Flock_Delay(float r)
{
	r = std::min(std::max(r, 0.0f), 1.0f);
	return AMBIENT_FLOCK_MIN_DELAY + (AMBIENT_FLOCK_MAX_DELAY - AMBIENT_FLOCK_MIN_DELAY) * r;
}

inline int Ambient_Flock_Size(float r)
{
	r = std::min(std::max(r, 0.0f), 1.0f);
	return 4 + int(r * 6.0f) - (r >= 1.0f ? 1 : 0);		// 4..9
}

// Height of the flock over the ground under the camera (m).
inline float Ambient_Flock_Height(float r)
{
	r = std::min(std::max(r, 0.0f), 1.0f);
	return 28.0f + 22.0f * r;
}

// A flock is only sent where there is open sky: the camera outdoors and no ceiling up to the flock's height.
inline bool Ambient_Flock_Wanted(bool option, bool outdoors, int flocks_alive, float time_since_last, float delay)
{
	return option && outdoors && flocks_alive < AMBIENT_FLOCK_MAX && time_since_last >= delay;
}

// The picture frame value a bird's sprite reaches at the end of its life (the particle buffer takes it modulo the 4
// frames of the 2x2 picture, so one straight key makes the wings beat for the whole flight).
inline float Ambient_Flock_Frame_End(float life)
{
	return 4.0f * AMBIENT_FLOCK_FLAPS * life;
}
