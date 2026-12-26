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
** Aerial perspective (RhiEnhancement::AERIAL_HAZE, --aerial-haze, default on; OPENW3D_HAZE=0/1 overrides it).
**
** One full-screen compute pass (aerial_haze.comp) on the HDR world image at render resolution, at the start of
** Hdr_Resolve: after the world lighting and every ray traced pass, before bloom and tone mapping. Distance and height
** from depth; colour from the sky's horizon colour (RhiWeather, so the device asks for the weather while the haze is on)
** plus sunlight scattered forward, warmer toward a low sun (vk_haze.h). Same pass with and without ray tracing. Only
** with HDR (the LDR path has no float image to work on: no haze there). Skipped in frames where the volumetric fog ran
** (it has its own haze share). Overrides: OPENW3D_HAZE_DENSITY (per metre), OPENW3D_HAZE_FALLOFF (per metre),
** OPENW3D_HAZE_DEBUG=1 (shows the haze amount as grey).
** Compute pass on the upscaler's push-descriptor layout (ComputeLayout).
*/

#include "vk_device.h"
#include "vk_haze.h"
#include "aerial_haze_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp
bool Invert(const D3DMATRIX &in, D3DMATRIX &out);			// vk_upscale.cpp

namespace {

struct HazeConstants
{
	D3DMATRIX inverse_vp;
	float size[4];
	float eye[4];		// camera position, ground reference height
	float sun[4];		// toward the sun, density
	float horizon[4];	// horizon colour, height falloff
	float sun_term[4];	// forward-scattered sunlight, debug
};
static_assert(sizeof(HazeConstants) == 144, "push constant layout");

float Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

} // namespace

// Called by Create_Hdr_Resources once HDR is known to work.
bool Device::Create_Haze_Resources(void)
{
	HazeOn = Rhi_Get_Enhancement(RhiEnhancement::AERIAL_HAZE);
	if (const char *haze = getenv("OPENW3D_HAZE")) {
		HazeOn = atoi(haze) != 0;
	}
	if (!HazeOn) {
		Log("Aerial haze: off%c", 10);
		return true;
	}
	HazeDensity = Env_Float("OPENW3D_HAZE_DENSITY", HAZE_DENSITY, 0.0f, 0.1f);
	HazeFalloff = Env_Float("OPENW3D_HAZE_FALLOFF", HAZE_HEIGHT_FALLOFF, 0.0f, 1.0f);
	HazePipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, aerial_haze_comp_spv, sizeof(aerial_haze_comp_spv));
	if (HazePipeline == VK_NULL_HANDLE) {
		Log("Aerial haze: pipeline creation failed%c", 10);
		HazeOn = false;
		return true;
	}
	Log("Aerial haze: on (density %.4f per m, height falloff %.4f per m)%c", HazeDensity, HazeFalloff, 10);
	return true;
}

void Device::Destroy_Haze_Resources(void)
{
	if (HazePipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, HazePipeline, nullptr);
		HazePipeline = VK_NULL_HANDLE;
	}
	Destroy_Image_Deferred(HazeOutput);
}

/*
** SceneColor + SceneDepth -> HazeOutput. Returns the image bloom and tone mapping read: HazeOutput when the pass ran,
** otherwise SceneColor.
*/
GpuImage &Device::Haze_Pass(VkCommandBuffer cmd)
{
	const bool fog_ran = VolumetricInFrame;
	VolumetricInFrame = false;
	if (!Aerial_Haze_Active(HazeOn, fog_ran) || HazePipeline == VK_NULL_HANDLE || HazeDensity <= 0.0f || !HaveWorldCamera ||
		SceneDepth.Image == VK_NULL_HANDLE || SceneDepth.Width != SceneColor.Width || SceneDepth.Height != SceneColor.Height) {
		return SceneColor;
	}
	D3DMATRIX inverse, camera;
	if (!Invert(WorldViewProjection, inverse) || !Invert(WorldView, camera) || !Hdr_Ensure(HazeOutput, SceneColor.Width, SceneColor.Height)) {
		return SceneColor;
	}
	HazeConstants constants = {};
	constants.inverse_vp = inverse;
	constants.size[0] = float(SceneColor.Width);
	constants.size[1] = float(SceneColor.Height);
	constants.eye[0] = camera._41;
	constants.eye[1] = camera._42;
	constants.eye[2] = camera._43;
	constants.eye[3] = camera._43 - HAZE_EYE_HEIGHT;
	// Horizon colour: the sky's, when the game sends the weather; otherwise a neutral pale grey-blue.
	const float fallback[3] = { 0.55f, 0.60f, 0.68f };
	const float *horizon = WeatherValid ? Weather.horizon : fallback;
	const bool night = WeatherValid && Weather.night;
	float toward[3] = { 0.0f, 0.0f, 1.0f };
	float elevation = 1.0f;
	float sun_term[3] = { 0.0f, 0.0f, 0.0f };
	if (SunValid) {
		const float length = std::sqrt(SunDirection[0] * SunDirection[0] + SunDirection[1] * SunDirection[1] + SunDirection[2] * SunDirection[2]);
		if (length > 1e-6f) {
			for (int k = 0; k < 3; ++k) {
				toward[k] = SunDirection[k] / length;
			}
			elevation = toward[2];
			Haze_Sun_Term(SunColor, elevation, night, sun_term);
		}
	}
	for (int k = 0; k < 3; ++k) {
		constants.sun[k] = toward[k];
		constants.horizon[k] = std::max(horizon[k], 0.0f);
		constants.sun_term[k] = sun_term[k];
	}
	constants.sun[3] = HazeDensity;
	constants.horizon[3] = HazeFalloff;
	static const bool debug = getenv("OPENW3D_HAZE_DEBUG") != nullptr && atoi(getenv("OPENW3D_HAZE_DEBUG")) != 0;
	constants.sun_term[3] = debug ? 1.0f : 0.0f;
	static unsigned logged = 0;
	if (logged < 1) {
		++logged;
		Log("Aerial haze: horizon %.2f %.2f %.2f (%s), sun term %.2f %.2f %.2f, sun elevation %.2f%s%c", constants.horizon[0], constants.horizon[1],
			constants.horizon[2], WeatherValid ? "sky" : "fallback", sun_term[0], sun_term[1], sun_term[2], elevation, night ? ", night" : "", 10);
	}

	Init_Layout(cmd, SceneColor);
	Init_Layout(cmd, SceneDepth);
	Init_Layout(cmd, HazeOutput);
	const VkDescriptorImageInfo scene_info = { PointClamp, SceneColor.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo depth_info = { PointClamp, SceneDepth.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo output_info = { VK_NULL_HANDLE, HazeOutput.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkWriteDescriptorSet writes[3] = {
		{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &scene_info, nullptr, nullptr },
		{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth_info, nullptr, nullptr },
		{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &output_info, nullptr, nullptr },
	};
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, HazePipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, 3, writes);
	vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, (SceneColor.Width + 7) / 8, (SceneColor.Height + 7) / 8, 1);
	HazeOutput.WrittenByGpu = true;
	Barrier_All(cmd);
	Invalidate_Bound_State();
	Rt_Mark(cmd, "haze");		// OPENW3D_RT_PROFILE (only frames with the RT scene have a mark list)
	return HazeOutput;
}

} // namespace vkrhi
