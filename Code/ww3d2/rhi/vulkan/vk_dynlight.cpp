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
** Dynamic lights (rt_dynlight.comp): muzzle flashes and explosions light the view.
**
** The game reports this frame's short-lived lights with SetDynamicLights; they are written after the
** level's lights in the RT light buffer (header: previous_eye.w = their count) and stay out of the
** light grid. One compute pass at render resolution, after the other lighting passes and before the
** volumetric fog: per pixel the primary ray's surface (texture albedo, vertex normal) and one shadow ray
** per light (one to four per glowing surface, vk_light_rays.h). Runs only on frames with dynamic lights.
*/

#include "vk_device.h"
#include "vk_light_rays.h"
#include "rt_dynlight_comp.h"

#include <cstdlib>
#include <cstring>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp

bool Device::Create_Dynlight_Pipeline(void)
{
	RtDynLightPipeline = VK_NULL_HANDLE;
	if (RtLayout == VK_NULL_HANDLE) {
		return false;
	}
	RtDynLightPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_dynlight_comp_spv, sizeof(rt_dynlight_comp_spv));
	if (RtDynLightPipeline == VK_NULL_HANDLE) {
		Log("RT: dynamic light pipeline creation failed%c", 10);
		return false;
	}
	Log("RT: dynamic lights (strength %.2f)%c", DynamicLightStrength, 10);
	return true;
}

void Device::Destroy_Dynlight_Pipeline(void)
{
	if (RtDynLightPipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, RtDynLightPipeline, nullptr);
		RtDynLightPipeline = VK_NULL_HANDLE;
	}
}

void Device::Rt_Dynamic_Light_Pass(VkCommandBuffer cmd)
{
	if (RtDynLightPipeline == VK_NULL_HANDLE || DynamicLightStrength <= 0.0f) {
		return;
	}
	RtPassConstants constants;
	if (!Rt_Ensure_Image(RtOutput) || !Rt_Constants(constants)) {
		return;
	}
	Init_Layout(cmd, RtOutput);
	constants.params[0] = DynamicLightStrength;
	// Shadow rays per glowing surface (vk_light_rays.h): one when a temporal upscaler averages the frames, adaptive
	// otherwise and while Relit world lights the rooms (RelitRoomsLit); OPENW3D_RT_LIGHT_RAYS=1|2|4 forces a mode for comparison.
	static const char *const forced_rays = getenv("OPENW3D_RT_LIGHT_RAYS");
	const bool temporal = Temporal_Active();
	constants.params[1] = float(int(Select_Light_Ray_Mode(forced_rays, temporal, RelitRoomsLit)));
	constants.eye[3] = temporal ? float(RtFrameCounter & 1023) : 0.0f;
	// OPENW3D_RT_DYNLIGHT_SHADOWS=0: no shadow rays for the dynamic lights (is a light lost to an occluder?).
	static const char *const shadows = getenv("OPENW3D_RT_DYNLIGHT_SHADOWS");
	constants.params[2] = shadows != nullptr && atoi(shadows) == 0 ? 1.0f : 0.0f;
	static const char *const weak = getenv("OPENW3D_RT_GLOW_WEAK");
	constants.params[3] = weak != nullptr ? float(atof(weak)) : GLOW_WEAK_LUMA;
	// Relit world: the glowing surfaces' gain and the cap their summed light eases towards per pixel (Relit_Glow_Roll_Off).
	constants.sun[0] = Rt_Emissive_Gain(RelitRoomsLit, RelitEmissiveGain);
	constants.sun[1] = RelitRoomsLit ? RelitEmissiveCap : 0.0f;
	// ... and its bound against the relit pixel's bake (Relit_Glow_Bake_Bound).
	constants.sun[3] = RelitRoomsLit ? RelitGlowBake : 0.0f;
	// The relight's debug views stay readable on relit pixels (Relit_Debug_Glow).
	constants.sun[2] = float(int(Relit_Debug_Glow(RelitRoomsLit, RelitDebug, Rt_Relight_On() ? RtRelightDebug : 0)));
	GpuImage &relief = Rocks != nullptr && Object_Motion_Attached() ? ObjectMotion : DummyTexture;
	if (Rt_In_Place()) {
		Rt_Dispatch(cmd, RtDynLightInPlace, &constants, SceneColor, SceneColor, relief);
		return;
	}
	Rt_Dispatch(cmd, RtDynLightPipeline, &constants, RtOutput, SceneColor, relief);
	Copy_Image(cmd, RtOutput, SceneColor);
	Barrier_All(cmd);
}

} // namespace vkrhi
