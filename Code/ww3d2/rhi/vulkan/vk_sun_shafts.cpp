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
** Screen-space sun shafts (RhiEnhancement::SUN_SHAFTS, --sun-shafts, default on; OPENW3D_SUN_SHAFTS=0/1 overrides it).
**
** Three compute dispatches of sun_shafts.comp in Hdr_Resolve, after the aerial haze and before bloom and tone mapping,
** on the HDR world image at render resolution: a half-resolution mask of the sky near the sun, its radial blur toward the
** sun's screen position (geometry in front of the sky blocks it, so rays stream past cliff edges, through gaps and
** between trees), then an add of the result tinted by the sun's colour. Same pass with and without ray tracing; only with HDR.
** Skipped (no cost, the image untouched) when the sun is behind the camera or far off screen, below the horizon, at
** night (vk_sun_shafts.h Sun_Shaft_Weight) and in frames where the volumetric fog ran (it draws the real shafts).
** Overrides: OPENW3D_SUN_SHAFT_STRENGTH (0..4, default SUN_SHAFT_STRENGTH), OPENW3D_SUN_SHAFT_DEBUG=1 (shafts only),
** OPENW3D_SUN_SHAFT_TUNE="glow_radius length decay threshold cap" (development).
** Compute pass on the upscaler's push-descriptor layout (ComputeLayout).
*/

#include "vk_device.h"
#include "vk_sun_shafts.h"
#include "sun_shafts_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp

namespace {

struct ShaftConstants
{
	float size[4];		// render size, output size of this dispatch
	float sun[4];		// sun uv, aspect, mode
	float tint[4];		// tint x strength x weight, max add
	float params[4];	// samples, length, decay, frame noise offset
	float mask[4];		// sky cap, glow radius, debug, sky threshold
};
static_assert(sizeof(ShaftConstants) == 80, "push constant layout");

} // namespace

// Called by Create_Hdr_Resources once HDR is known to work.
bool Device::Create_Shaft_Resources(void)
{
	ShaftsOn = Rhi_Get_Enhancement(RhiEnhancement::SUN_SHAFTS);
	if (const char *shafts = getenv("OPENW3D_SUN_SHAFTS")) {
		ShaftsOn = atoi(shafts) != 0;
	}
	if (!ShaftsOn) {
		Log("Sun shafts: off%c", 10);
		return true;
	}
	ShaftStrength = SUN_SHAFT_STRENGTH;
	if (const char *text = getenv("OPENW3D_SUN_SHAFT_STRENGTH")) {
		ShaftStrength = std::min(std::max(float(atof(text)), 0.0f), 4.0f);
	}
	ShaftPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, sun_shafts_comp_spv, sizeof(sun_shafts_comp_spv));
	if (ShaftPipeline == VK_NULL_HANDLE) {
		Log("Sun shafts: pipeline creation failed%c", 10);
		ShaftsOn = false;
		return true;
	}
	Log("Sun shafts: on (strength %.2f, %d samples at half resolution)%c", ShaftStrength, SUN_SHAFT_SAMPLES, 10);
	return true;
}

void Device::Destroy_Shaft_Resources(void)
{
	if (ShaftPipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, ShaftPipeline, nullptr);
		ShaftPipeline = VK_NULL_HANDLE;
	}
	Destroy_Image_Deferred(ShaftMask);
	Destroy_Image_Deferred(ShaftHalf);
	Destroy_Image_Deferred(ShaftOutput);
}

/*
** input (the hazed or plain world image) + SceneDepth -> ShaftMask -> ShaftHalf -> ShaftOutput. Returns the image bloom and tone
** mapping read: ShaftOutput when the pass ran, otherwise input.
*/
GpuImage &Device::Shaft_Pass(VkCommandBuffer cmd, GpuImage &input, bool fog_ran)
{
	if (!Sun_Shafts_Active(ShaftsOn, fog_ran) || ShaftPipeline == VK_NULL_HANDLE || ShaftStrength <= 0.0f || !HaveWorldCamera ||
		!SunValid || SceneDepth.Image == VK_NULL_HANDLE || SceneDepth.Width != input.Width || SceneDepth.Height != input.Height) {
		return input;
	}
	const float length = std::sqrt(SunDirection[0] * SunDirection[0] + SunDirection[1] * SunDirection[1] + SunDirection[2] * SunDirection[2]);
	if (!(length > 1e-6f)) {
		return input;
	}
	const float toward[3] = { SunDirection[0] / length, SunDirection[1] / length, SunDirection[2] / length };
	const bool night = WeatherValid && Weather.night;
	float uv[2];
	const float weight = Sun_Shaft_Weight(WorldViewProjection.m, toward, night, uv);
	if (!(weight > 0.0f)) {
		return input;
	}
	const unsigned half_w = std::max(1u, (input.Width + 1) / 2), half_h = std::max(1u, (input.Height + 1) / 2);
	if (!Hdr_Ensure(ShaftMask, half_w, half_h) || !Hdr_Ensure(ShaftHalf, half_w, half_h) || !Hdr_Ensure(ShaftOutput, input.Width, input.Height)) {
		return input;
	}
	float tint[3];
	Sun_Shaft_Tint(SunColor, toward[2], tint);
	static const bool debug = getenv("OPENW3D_SUN_SHAFT_DEBUG") != nullptr && atoi(getenv("OPENW3D_SUN_SHAFT_DEBUG")) != 0;
	ShaftConstants constants = {};
	constants.size[0] = float(input.Width);
	constants.size[1] = float(input.Height);
	constants.sun[0] = uv[0];
	constants.sun[1] = uv[1];
	constants.sun[2] = float(input.Width) / float(input.Height);
	for (int k = 0; k < 3; ++k) {
		constants.tint[k] = tint[k] * ShaftStrength * weight;
	}
	constants.tint[3] = SUN_SHAFT_MAX_ADD;
	constants.params[0] = float(SUN_SHAFT_SAMPLES);
	constants.params[1] = SUN_SHAFT_LENGTH;
	constants.params[2] = SUN_SHAFT_DECAY;
	constants.params[3] = std::fmod(float(JitterIndex) * 0.618034f, 1.0f);
	constants.mask[0] = SUN_SHAFT_SKY_CAP;
	constants.mask[1] = SUN_SHAFT_GLOW_RADIUS;
	constants.mask[2] = debug ? 1.0f : 0.0f;
	constants.mask[3] = SUN_SHAFT_SKY_THRESHOLD;
	// Tuning (not for players): OPENW3D_SUN_SHAFT_TUNE="glow_radius length decay threshold cap".
	static const char *tune = getenv("OPENW3D_SUN_SHAFT_TUNE");
	if (tune != nullptr) {
		float v[5] = { constants.mask[1], constants.params[1], constants.params[2], constants.mask[3], constants.mask[0] };
		sscanf(tune, "%f %f %f %f %f", &v[0], &v[1], &v[2], &v[3], &v[4]);
		constants.mask[1] = std::max(v[0], 0.01f);
		constants.params[1] = v[1];
		constants.params[2] = v[2];
		constants.mask[3] = v[3];
		constants.mask[0] = v[4];
	}
	static unsigned logged = 0;
	if (logged < 1) {
		++logged;
		Log("Sun shafts: first pass, sun at %.2f %.2f, weight %.2f, tint %.2f %.2f %.2f, elevation %.2f%c", uv[0], uv[1], weight,
			tint[0], tint[1], tint[2], toward[2], 10);
	}

	Init_Layout(cmd, input);
	Init_Layout(cmd, SceneDepth);
	Init_Layout(cmd, ShaftMask);
	Init_Layout(cmd, ShaftHalf);
	Init_Layout(cmd, ShaftOutput);
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ShaftPipeline);
	// Mode 0: input + depth -> ShaftMask (half). Mode 1: ShaftMask -> ShaftHalf (half). Mode 2: input + ShaftHalf ->
	// ShaftOutput (render size). Binding 3 must hold a valid image in mode 0 too: ShaftHalf (not read there).
	GpuImage *const outputs[3] = { &ShaftMask, &ShaftHalf, &ShaftOutput };
	GpuImage *const reads[3] = { &ShaftHalf, &ShaftMask, &ShaftHalf };
	for (int mode = 0; mode < 3; ++mode) {
		GpuImage &output = *outputs[mode];
		const VkDescriptorImageInfo scene_info = { PointClamp, input.View, VK_IMAGE_LAYOUT_GENERAL };
		const VkDescriptorImageInfo depth_info = { PointClamp, SceneDepth.View, VK_IMAGE_LAYOUT_GENERAL };
		const VkDescriptorImageInfo output_info = { VK_NULL_HANDLE, output.View, VK_IMAGE_LAYOUT_GENERAL };
		const VkDescriptorImageInfo read_info = { LinearClamp, reads[mode]->View, VK_IMAGE_LAYOUT_GENERAL };
		const VkWriteDescriptorSet writes[4] = {
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &scene_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &output_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &read_info, nullptr, nullptr },
		};
		constants.size[2] = float(output.Width);
		constants.size[3] = float(output.Height);
		constants.sun[3] = float(mode);
		vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, 4, writes);
		vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
		vkCmdDispatch(cmd, (output.Width + 7) / 8, (output.Height + 7) / 8, 1);
		output.WrittenByGpu = true;
		Barrier_All(cmd);
	}
	Invalidate_Bound_State();
	Rt_Mark(cmd, "shafts");		// OPENW3D_RT_PROFILE (only frames with the RT scene have a mark list)
	return ShaftOutput;
}

} // namespace vkrhi
