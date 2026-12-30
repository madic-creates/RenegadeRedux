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
** Glowing surfaces that are lamp panels in a ceiling (docs/RHI_DESIGN.md "Ceiling fixtures light the room"). Their light
** at the panel's centre lies in the ceiling's own plane: the ceiling next to the lamp gets none and the floor a fraction.
** Such a light is moved under the panel, reaches the floor and shines down (vk_raytrace.cpp, rt_dynlight.comp spot.w -4).
** Header-only so the choice is testable without the renderer (tests/ww3d2/CeilingFixtureTests.cpp).
*/

#pragma once

#include <algorithm>
#include <cmath>
#include <limits>

#include "vk_relit_world.h"

namespace vkrhi {

const float RT_CEILING_FIXTURE_DROP = 0.5f;		// m under the panel: the ceiling round it gets light at a slant
const float RT_CEILING_FIXTURE_RANGE = 9.0f;	// m: a room's height and some floor around the pool
const float RT_CEILING_FIXTURE_GAIN = 8.0f;		// over a glowing surface of its size (a lamp, not a screen); measured
												// 3 (invisible), 8, 14 (washes the floor out) on C&C_Field interiors

// flat: the surface's shortest axis is well under the other two; normal: that axis (unit, either sign); position: the
// panel's centre; eye: the camera. A ceiling lamp is a flat panel lying within 35 degrees of horizontal, more than 0.5 m
// above the eye (its lit face, the one the camera sees, looks down). Screens on walls and floor markers are left alone.
inline bool Rt_Ceiling_Fixture(bool flat, const float normal[3], const float position[3], const float eye[3])
{
	return flat && std::fabs(normal[2]) > 0.82f && position[2] > eye[2] + 0.5f;
}

// Relit world (docs/specs/relit-world.md decision 2, vk_relit_world.h RELIT_EMISSIVE_GAIN): with the bake gone, the glowing
// surfaces and ceiling fixtures are, with the level's lights, all the light a room gets, so their colour is scaled by
// relit_gain there (RELIT_EMISSIVE_GAIN or OPENW3D_RELIT_EMISSIVE_GAIN). With Relit world off they keep today's light (1).
// Limited to 0..RT_EMISSIVE_GAIN_MAX; a NaN or infinite gain gives 1.
const float RT_EMISSIVE_GAIN_MAX = 16.0f;

// Whether the glowing-surface lights run: with their own option (EmissiveLights), or with Relit world while RT relighting
// runs (Relit world needs them: with the bake gone they are, with the level's lights, a room's light; many rooms, such as the
// Hourglass power plants, have no level light at all).
inline bool Rt_Glowing_Lights_Wanted(bool emissive_option, bool relit_world, bool relight)
{
	return emissive_option || (relit_world && relight);
}

// Whether Relit world actually lights the rooms: the option on and RT relighting running (relight_strength, the device's
// RtRelightStrength with OPENW3D_RT_RELIGHT). Without relighting the world keeps the bake, so the glowing lights (on with
// their own option) keep today's gain and ray mode. Keys Rt_Emissive_Gain and Select_Light_Ray_Mode (vk_light_rays.h).
inline bool Relit_Rooms_Lit(bool relit_world, float relight_strength)
{
	return relit_world && relight_strength > 0.0f;
}

inline float Rt_Emissive_Gain(bool relit_world, float relit_gain)
{
	if (!relit_world || !std::isfinite(relit_gain)) {
		return 1.0f;
	}
	return std::min(std::max(relit_gain, 0.0f), RT_EMISSIVE_GAIN_MAX);
}

// Relit world: the roll-off of a pixel's summed glowing-surface light (rt_dynlight.comp glow_roll_off mirrors it). At
// RELIT_EMISSIVE_GAIN the panels of a console (stacked a few decimetres apart, each its own light) and a room's many screens
// add up on the walls next to them and wash them out (C&C_Field refinery 2.2x today's frame mean), while the dim lamps of
// the power plants need the whole gain. 'glow' is the summed light's luminance with the gain applied: up to half of 'cap'
// it is kept, above that it eases towards 'cap' (continuous, rising), and it never falls below today's light (glow / gain).
// cap <= 0: no roll-off. A NaN light gives 0.
inline float Relit_Glow_Roll_Off(float glow, float gain, float cap)
{
	if (!(glow > 0.0f)) {
		return 0.0f;
	}
	if (!(cap > 0.0f)) {
		return glow;
	}
	const float knee = 0.5f * cap, span = cap - knee;
	const float eased = glow <= knee ? glow : knee + span * (1.0f - std::exp(-(glow - knee) / span));
	return std::max(eased, glow / std::max(gain, 1.0f));
}

// Relit world: the glowing-surface light of a relit pixel, after Relit_Glow_Roll_Off, eases towards 'bound' x the pixel's
// bake (luminance, at least RELIT_GLOW_BAKE_MIN) with the same curve; here it may fall below today's light (rt_dynlight.comp
// glow_bake_bound mirrors it). Where W3D level lights and glowing surfaces light the same room (C&C_Field refinery) the bake
// already holds both. bound <= 0 or a NaN bake: no bound. A NaN light gives 0. A lightmapped pixel gets
// RELIT_GLOW_LIGHTMAP_SHARE of the bound: the lightmap fill (vk_relit_world.h) already gives it the painted light of its lamps.
inline float Relit_Glow_Bake_Bound(float glow, float bake_luma, float bound, bool lightmapped = false)
{
	if (!(bound > 0.0f) || !std::isfinite(bake_luma)) {
		return glow > 0.0f ? glow : 0.0f;
	}
	if (lightmapped) {
		return Relit_Glow_Roll_Off(glow, std::numeric_limits<float>::infinity(), bound * RELIT_GLOW_LIGHTMAP_SHARE * std::max(bake_luma, RELIT_BAKE_FLOOR));
	}
	return Relit_Glow_Roll_Off(glow, std::numeric_limits<float>::infinity(), bound * std::max(bake_luma, RELIT_GLOW_BAKE_MIN));
}

} // namespace vkrhi
