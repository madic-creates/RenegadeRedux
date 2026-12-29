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
** TLAS instance mask and custom index of a ray traced draw (vk_raytrace.cpp). Header-only so it is testable
** without the renderer (tests/ww3d2/RtInstanceMaskTests.cpp).
**
** The mask says which rays see the instance: RT_MASK_STATIC is level geometry (static occluders: their shadow
** is part of the level's look, prelit receivers have it baked, the fog's "under a roof" test looks for it),
** RT_MASK_DYNAMIC are units (vehicles, characters) whose shadows are added at run time. The custom index says
** how the surface is shaded: RT_CUSTOM_DYNAMIC for dynamically lit surfaces. The two are independent: level
** geometry lit at run time (Glacier's mountain and ice cave, not prelit) is a static occluder shaded dynamically.
*/

#pragma once

#include <cstdint>

namespace vkrhi {

const uint32_t RT_MASK_STATIC = 1;			// level geometry (rt_common.glsl / rt_lighting.comp MASK_STATIC)
const uint32_t RT_MASK_DYNAMIC = 2;			// units: dynamically lit objects that are not level geometry
const uint32_t RT_MASK_SHADOW_ONLY = 4;		// casts shadows, never seen (rt_common.glsl RT_SEEN leaves it out)
const uint32_t RT_MASK_VIEW_MODEL = 8;		// first-person weapon: seen, casts nothing (RT_CASTS leaves it out)
const uint32_t RT_CUSTOM_DYNAMIC = 1;		// dynamically lit surface

struct RtInstanceClass
{
	uint32_t Mask;
	uint32_t Custom;
};

// shadow_only / view_model: the draw's RhiTraceMode. dynamic_lit: lit at run time (or CPU-skinned).
// level: the draw belongs to static level geometry (RhiDevice::SetDrawLevel).
inline RtInstanceClass Rt_Instance_Class(bool shadow_only, bool view_model, bool dynamic_lit, bool level)
{
	RtInstanceClass out;
	out.Custom = dynamic_lit ? RT_CUSTOM_DYNAMIC : 0u;
	if (shadow_only) {
		out.Mask = RT_MASK_SHADOW_ONLY;
	} else if (view_model) {
		out.Mask = RT_MASK_VIEW_MODEL;
	} else {
		out.Mask = (dynamic_lit && !level) ? RT_MASK_DYNAMIC : RT_MASK_STATIC;
	}
	return out;
}

// Whether the instance stays in the TLAS for RT_PERSIST_FRAMES after it was last drawn, so level geometry outside the
// view (the roof overhead) still blocks the sun. Units and skins move; alpha-tested draws would need their texture
// in the instance key.
inline bool Rt_Instance_Persists(bool transient, bool alpha, bool baked, bool level)
{
	return !transient && !alpha && (baked || level);
}

// Whether a dynamic instance whose box holds the camera counts as the player's own body (RT_MATERIAL_CONTAINS_EYE): the RT
// lighting pass then leaves its pixels alone. The first-person weapon and its hands reach back to the eye as well; with view
// model shadows on (RhiEnhancement::VIEWMODEL_SHADOWS) they are shaded like any unit, so the sun's shadow sweeps across them.
inline bool Rt_Contains_Eye(bool inside, bool view_model, bool view_model_shadows)
{
	return inside && !(view_model && view_model_shadows);
}

// Whether a draw goes into the sun shadow map (vk_shadowmap.cpp Shadow_Record_Caster). The weapon in first person casts nothing
// in the RT scene; with view model shadows on it receives the map per pixel, so it must not cast onto itself there either.
inline bool Shadow_Map_Casts(bool view_model, bool view_model_shadows)
{
	return !(view_model && view_model_shadows);
}

} // namespace vkrhi
