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
** Volumetric fog without ray queries (RhiEnhancement::VOLUMETRIC_FOG, --volumetric-fog, default on; OPENW3D_VOLUMETRIC=0/1
** overrides it). Runs in frames where the RT fog (vk_volumetric.cpp) does not: GPUs without ray queries, RT off, or its
** pipeline failed (Shadow_Fog_Active, vk_shadow_fog.h). Only with HDR and a storage scene image (in place).
**
** shadow_fog.comp, the RT fog's march with the sun shadowed by the sun shadow-map cascades (this frame's map, drawn by
** Shadow_End_World just before; Shadow_Post_World_Descriptors) and up to SHADOW_FOG_MAX_LIGHTS local lights (the level's lamps
** with their halo medium, dynamic lights such as flashes and blasts without) picked on the CPU each frame, unshadowed. When the
** world pass ends, after the contact shadows and the headlights, before the haze and tone mapping; it sets VolumetricInFrame
** so the aerial haze (vk_haze.cpp) and the screen-space sun shafts (vk_sun_shafts.cpp) stay off this frame, as with the RT fog.
** Three runs of the one pipeline, as the RT fog: the march at half resolution (ShadowFogHalf), the resolve into a history
** reprojected from the last frame (ShadowFogHistory, dropped after a camera cut; OPENW3D_VOLUMETRIC_TEMPORAL=0 turns it off),
** the depth-aware upsample + composite into SceneColor (volumetric_composite.glsl, shared with rt_volumetric.comp).
** The medium comes from the level's fog as for the RT fog (Volumetric_Medium; the fog render state of this frame's world draws,
** Shadow_Fog_Record_Fog). Quality (VolumetricFogQuality) picks the march samples (Shadow_Fog_Steps). Overrides as the RT fog:
** OPENW3D_VOLUMETRIC_QUALITY, _STEPS, _STRENGTH, _DENSITY, _SCALE, _HEIGHT_FALLOFF, _NEAR_RAMP, _HAZE_SHARE, _LAMP_HALO,
** _SHAFT_BOOST.
** Push-descriptor layout of its own (the shadow map's sampler and uniform block next to the fog's bindings).
*/

#include "vk_device.h"
#include "vk_shadow_fog.h"
#include "vk_rt_exposure.h"
#include "shadow_fog_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp
bool Rt_Invert(const D3DMATRIX &in, D3DMATRIX &out);			// vk_upscale.cpp
D3DMATRIX Multiply(const D3DMATRIX &a, const D3DMATRIX &b);	// vk_upscale.cpp

namespace {

// shadow_fog.comp's FogBlock (std140, binding 1).
struct FogBlock
{
	D3DMATRIX world_to_view;
	float sun_color[4];								// rgb, w = shadow map valid
	float info[4];									// x = light count
	float position[SHADOW_FOG_MAX_LIGHTS][4];		// world, w = atten_start
	float color[SHADOW_FOG_MAX_LIGHTS][4];			// rgb, w = atten_end
	float spot[SHADOW_FOG_MAX_LIGHTS][4];			// direction, w = spot_cos (-2: point)
	float flags[SHADOW_FOG_MAX_LIGHTS][4];			// x = 1: a level lamp (halo medium)
};
static_assert(sizeof(FogBlock) == 64 + 32 + 64 * SHADOW_FOG_MAX_LIGHTS, "uniform block layout");

// A candidate light for Shadow_Fog_Select_Lights.
struct FogLight
{
	float position[3];
	float color[3];
	float atten_end;
	const void *source;
	bool lamp;
};

float Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

int Env_Int(const char *name, int value, int low, int high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(atoi(text), low), high) : value;
}

} // namespace

// Called by Create_Hdr_Resources once HDR is known to work, and by the live rebuild of the volumetric group.
bool Device::Create_Shadow_Fog_Resources(void)
{
	ShadowFogOn = Enhancement_Wanted(RhiEnhancement::VOLUMETRIC_FOG);
	ShadowFogHistoryValid = false;
	if (!ShadowFogOn) {
		Log("Shadow-map fog: off (option off)%c", 10);
		return true;
	}
	const int quality = Env_Int("OPENW3D_VOLUMETRIC_QUALITY", Rhi_Get_Volumetric_Fog_Quality(), 1, 3);
	ShadowFogTemporal = Env_Int("OPENW3D_VOLUMETRIC_TEMPORAL", 1, 0, 1) != 0;
	ShadowFogStrength = Env_Float("OPENW3D_VOLUMETRIC_STRENGTH", 2.0f, 0.0f, 8.0f);
	struct
	{
		int32_t steps;
		float sun_g, light_g, height_falloff, near_ramp, haze_share, lamp_halo, shaft_boost, shaft_span, history_alpha, history_clip,
			halo_radius, shaft_cover_min, shaft_lit_max, shaft_eye_clear, lamp_eye_far, shaft_g, shaft_gain, cover_radius, lit_reach, young_frames;
	} data = {
		Env_Int("OPENW3D_VOLUMETRIC_STEPS", Shadow_Fog_Steps(quality), 4, 64),
		FOG_SUN_G,
		0.2f,
		Env_Float("OPENW3D_VOLUMETRIC_HEIGHT_FALLOFF", 0.015f, 0.0f, 1.0f),
		Env_Float("OPENW3D_VOLUMETRIC_NEAR_RAMP", FOG_NEAR_RAMP_M, 0.0f, 500.0f),
		Env_Float("OPENW3D_VOLUMETRIC_HAZE_SHARE", FOG_HAZE_SHARE, 0.0f, 1.0f),
		Env_Float("OPENW3D_VOLUMETRIC_LAMP_HALO", FOG_LAMP_HALO_DENSITY, 0.0f, 2.0f),
		Env_Float("OPENW3D_VOLUMETRIC_SHAFT_BOOST", FOG_SHAFT_BOOST, 1.0f, 200.0f),
		SHADOW_FOG_SHAFT_SPAN_M,
		FOG_HISTORY_ALPHA,
		FOG_HISTORY_CLIP,
		FOG_LAMP_HALO_RADIUS_M,
		FOG_SHAFT_COVER_MIN,
		FOG_SHAFT_LIT_MAX,
		FOG_SHAFT_EYE_CLEAR_M,
		FOG_LAMP_EYE_FAR,
		FOG_SHAFT_G,
		FOG_SHAFT_GAIN,
		SHADOW_FOG_COVER_RADIUS_M,
		SHADOW_FOG_LIT_REACH_M,
		Env_Float("OPENW3D_VOLUMETRIC_YOUNG_FRAMES", FOG_YOUNG_FRAMES, 0.0f, 1000.0f),
	};
	static_assert(sizeof(data) == 21 * 4, "specialization data");
	VkSpecializationMapEntry entries[21];
	for (uint32_t i = 0; i < 21; ++i) {
		entries[i] = { i, i * 4, 4 };
	}
	const VkSpecializationInfo spec = { 21, entries, sizeof(data), &data };

	// 0 depth, 1 fog block, 2 result (storage), 3 scene / last history, 4 half fog, 5 shadow map, 6 shadow state.
	const VkDescriptorType types[7] = {
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
		VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
	};
	VkDescriptorSetLayoutBinding bindings[7] = {};
	for (uint32_t i = 0; i < 7; ++i) {
		bindings[i] = { i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
	}
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 7;
	set_info.pBindings = bindings;
	const VkPushConstantRange range = { VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RtPassConstants) };
	VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	layout_info.setLayoutCount = 1;
	layout_info.pSetLayouts = &ShadowFogSetLayout;
	layout_info.pushConstantRangeCount = 1;
	layout_info.pPushConstantRanges = &range;
	if (vkCreateDescriptorSetLayout(Dev, &set_info, nullptr, &ShadowFogSetLayout) != VK_SUCCESS ||
		vkCreatePipelineLayout(Dev, &layout_info, nullptr, &ShadowFogLayout) != VK_SUCCESS) {
		Log("Shadow-map fog: pipeline layout failed; off%c", 10);
		Destroy_Shadow_Fog_Resources();
		return false;
	}
	ShadowFogPipeline = Rt_Compute_Pipeline(Dev, ShadowFogLayout, shadow_fog_comp_spv, sizeof(shadow_fog_comp_spv), &spec);
	if (ShadowFogPipeline == VK_NULL_HANDLE) {
		Log("Shadow-map fog: pipeline creation failed; off%c", 10);
		Destroy_Shadow_Fog_Resources();
		return false;
	}
	Log("Shadow-map fog: ready where the RT fog does not run (quality %d: %d steps, strength %.2f, near ramp %.0f m, haze share %.2f, "
		"lamp halo %.2f/m, shafts x %.0f to %.0f m under the roof layer, up to %d local lights, history %s, young %.0f frames)%c", quality, data.steps,
		ShadowFogStrength, data.near_ramp, data.haze_share, data.lamp_halo, data.shaft_boost, data.shaft_span, SHADOW_FOG_MAX_LIGHTS,
		ShadowFogTemporal ? "on" : "off", data.young_frames, 10);
	return true;
}

void Device::Destroy_Shadow_Fog_Resources(void)
{
	if (ShadowFogPipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, ShadowFogPipeline, nullptr);
		ShadowFogPipeline = VK_NULL_HANDLE;
	}
	if (ShadowFogLayout != VK_NULL_HANDLE) {
		vkDestroyPipelineLayout(Dev, ShadowFogLayout, nullptr);
		ShadowFogLayout = VK_NULL_HANDLE;
	}
	if (ShadowFogSetLayout != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(Dev, ShadowFogSetLayout, nullptr);
		ShadowFogSetLayout = VK_NULL_HANDLE;
	}
	Destroy_Image_Deferred(ShadowFogHalf);
	Destroy_Image_Deferred(ShadowFogHistory[0]);
	Destroy_Image_Deferred(ShadowFogHistory[1]);
	ShadowFogHistoryValid = false;
	ShadowFogOn = false;
}

// The world fog of this frame (vk_draw.cpp, per world draw with fog on): the medium comes from it.
void Device::Shadow_Fog_Record_Fog(void)
{
	if (!ShadowFogOn || RenderStates[D3DRS_FOGENABLE] == 0 || !HaveWorldCamera ||
		memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0) {
		return;
	}
	ShadowFogColor = RenderStates[D3DRS_FOGCOLOR];
	memcpy(&ShadowFogStart, &RenderStates[D3DRS_FOGSTART], 4);
	memcpy(&ShadowFogEnd, &RenderStates[D3DRS_FOGEND], 4);
	ShadowFogValid = true;
}

bool Device::Shadow_Fog_Ensure(GpuImage &image, unsigned width, unsigned height)
{
	if (image.Image != VK_NULL_HANDLE && image.Width == width && image.Height == height) {
		return true;
	}
	Destroy_Image_Deferred(image);
	ShadowFogHistoryValid = false;
	return Create_Image(image, VK_FORMAT_R16G16B16A16_SFLOAT, width, height, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
}

/*
** SceneDepth + this frame's shadow map -> ShadowFogHalf (march) -> ShadowFogHistory (resolve) -> SceneColor (upsample +
** composite, in place). Constants as rt_volumetric.comp (RtPassConstants): sun.w = sun valid + 2 x run; params = extinction,
** strength, fog colour bits, max distance; in the resolve inverse_vp = this frame's clip -> last frame's clip and params =
** column 4 of this frame's inverse view-projection.
*/
void Device::Shadow_Fog_Pass(VkCommandBuffer cmd)
{
	const bool fog_valid = ShadowFogValid;
	ShadowFogValid = false;
	const bool rt_fog = VolumetricOn && RtVolumetricPipeline != VK_NULL_HANDLE;
	if (!Shadow_Fog_Active(ShadowFogOn, rt_fog, HdrOn, SceneStorage) || ShadowFogPipeline == VK_NULL_HANDLE || !HaveWorldCamera ||
		SceneColor.Format != VK_FORMAT_R16G16B16A16_SFLOAT || SceneDepth.Image == VK_NULL_HANDLE || SceneDepth.Width != SceneColor.Width ||
		SceneDepth.Height != SceneColor.Height) {
		ShadowFogHistoryValid = false;
		return;
	}
	static const float haze = Env_Float("OPENW3D_VOLUMETRIC_DENSITY", 0.003f, 0.0f, 1.0f);
	static const float scale = Env_Float("OPENW3D_VOLUMETRIC_SCALE", 2.0f, 0.0f, 100.0f);
	const VolumetricMedium medium = Volumetric_Medium(fog_valid, ShadowFogStart, ShadowFogEnd, haze, scale);
	if (medium.Density <= 0.0f || medium.MaxDistance <= 0.0f) {
		return;
	}
	RtPassConstants constants = {};
	D3DMATRIX inverse_view;
	if (!Rt_Invert(WorldViewProjection, constants.inverse_vp) || !Rt_Invert(WorldView, inverse_view)) {
		return;
	}
	const unsigned half_w = (SceneColor.Width + 1) / 2, half_h = (SceneColor.Height + 1) / 2;
	if (!Shadow_Fog_Ensure(ShadowFogHalf, half_w, half_h)) {
		return;
	}
	const bool history = ShadowFogTemporal && Shadow_Fog_Ensure(ShadowFogHistory[0], half_w * 2, half_h) &&
		Shadow_Fog_Ensure(ShadowFogHistory[1], half_w * 2, half_h);
	VkDescriptorImageInfo map_info = {};
	VkDescriptorBufferInfo state_info = {};
	const bool shadow_valid = Shadow_Post_World_Descriptors(map_info, state_info);
	if (map_info.imageView == VK_NULL_HANDLE || state_info.buffer == VK_NULL_HANDLE) {
		return;
	}

	// The lights: the level's lamps and this frame's dynamic lights near the eye (headlights left out: headlights.comp draws
	// their beams in the air in every mode).
	const float eye[3] = { inverse_view._41, inverse_view._42, inverse_view._43 };
	std::vector<FogLight> candidates;
	candidates.reserve(RtSceneLights.size() + RtDynamicLights.size());
	if (RtSceneLightsValid) {
		for (const RtLight &light : RtSceneLights) {
			candidates.push_back({ { light.position[0], light.position[1], light.position[2] }, { light.color[0], light.color[1], light.color[2] },
				light.atten_end, &light, true });
		}
	}
	for (const RtLight &light : RtDynamicLights) {
		if (light.spot_cos > -1.5f) {
			continue;
		}
		candidates.push_back({ { light.position[0], light.position[1], light.position[2] }, { light.color[0], light.color[1], light.color[2] },
			light.atten_end, &light, false });
	}
	int picked[SHADOW_FOG_MAX_LIGHTS] = {};
	const int light_count = Shadow_Fog_Select_Lights(candidates.data(), candidates.size(), eye, SHADOW_FOG_MAX_LIGHTS, picked);
	FogBlock block = {};
	block.world_to_view = WorldView;
	block.sun_color[0] = SunColor[0];
	block.sun_color[1] = SunColor[1];
	block.sun_color[2] = SunColor[2];
	block.sun_color[3] = shadow_valid ? 1.0f : 0.0f;
	block.info[0] = float(light_count);
	for (int i = 0; i < light_count; ++i) {
		const FogLight &candidate = candidates[size_t(picked[i])];
		const RtLight &light = *static_cast<const RtLight *>(candidate.source);
		for (int k = 0; k < 3; ++k) {
			block.position[i][k] = light.position[k];
			block.color[i][k] = light.color[k];
			block.spot[i][k] = light.spot[k];
		}
		block.position[i][3] = light.atten_start;
		block.color[i][3] = light.atten_end;
		block.spot[i][3] = light.spot_cos >= -1.0f ? light.spot_cos : -2.0f;
		block.flags[i][0] = candidate.lamp ? 1.0f : 0.0f;
	}
	VkDeviceSize block_offset = 0;
	uint8_t *block_ptr = Allocate_Ring(sizeof(FogBlock), UniformAlignment, block_offset);
	if (block_ptr == nullptr) {
		return;
	}
	memcpy(block_ptr, &block, sizeof(block));
	const VkDescriptorBufferInfo block_info = { Frames[FrameIndex].Ring, block_offset, sizeof(FogBlock) };

	const float length = std::sqrt(SunDirection[0] * SunDirection[0] + SunDirection[1] * SunDirection[1] + SunDirection[2] * SunDirection[2]);
	const bool sun = SunValid && length > 1e-6f;
	constants.eye[0] = eye[0];
	constants.eye[1] = eye[1];
	constants.eye[2] = eye[2];
	constants.eye[3] = history || Temporal_Active() ? float(ShadowFogFrame++ & 1023) : 0.0f;
	constants.render[0] = float(SceneColor.Width);
	constants.render[1] = float(SceneColor.Height);
	constants.render[2] = JitterX;
	constants.render[3] = JitterY;
	for (int k = 0; k < 3; ++k) {
		constants.sun[k] = sun ? SunDirection[k] / length : (k == 2 ? 1.0f : 0.0f);
	}
	constants.sun[3] = sun ? 1.0f : 0.0f;
	constants.params[0] = medium.Density;
	constants.params[1] = ShadowFogStrength;
	const uint32_t fog_color = medium.UseFogColor ? uint32_t(ShadowFogColor) : 0u;
	memcpy(&constants.params[2], &fog_color, 4);
	constants.params[3] = medium.MaxDistance;

	Barrier_All(cmd);
	Init_Layout(cmd, SceneColor);
	Init_Layout(cmd, SceneDepth);
	Init_Layout(cmd, ShadowFogHalf);
	if (history) {
		Init_Layout(cmd, ShadowFogHistory[0]);
		Init_Layout(cmd, ShadowFogHistory[1]);
	}
	const uint32_t groups_x = (SceneColor.Width + 7) / 8, groups_y = (SceneColor.Height + 7) / 8;
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ShadowFogPipeline);
	const auto dispatch = [&](const RtPassConstants &c, GpuImage &output, GpuImage &input_a, GpuImage &input_b) {
		const VkDescriptorImageInfo depth_info = { PointClamp, SceneDepth.View, VK_IMAGE_LAYOUT_GENERAL };
		const VkDescriptorImageInfo output_info = { VK_NULL_HANDLE, output.View, VK_IMAGE_LAYOUT_GENERAL };
		const VkDescriptorImageInfo a_info = { PointClamp, input_a.View, VK_IMAGE_LAYOUT_GENERAL };
		const VkDescriptorImageInfo b_info = { PointClamp, input_b.View, VK_IMAGE_LAYOUT_GENERAL };
		const VkWriteDescriptorSet writes[7] = {
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 1, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &block_info, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &output_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &a_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &b_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &map_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 6, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &state_info, nullptr },
		};
		vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ShadowFogLayout, 0, 7, writes);
		vkCmdPushConstants(cmd, ShadowFogLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c);
		vkCmdDispatch(cmd, groups_x, groups_y, 1);
		output.WrittenByGpu = true;
		Barrier_All(cmd);
	};

	// 1. The march at half resolution.
	dispatch(constants, ShadowFogHalf, SceneColor, SceneColor);
	GpuImage *fog = &ShadowFogHalf;
	// 2. The resolve into the history, reprojected from the last frame (none after a camera cut).
	bool cut = !ShadowFogCutValid;
	{
		const float forward[3] = { inverse_view._31, inverse_view._32, inverse_view._33 };
		if (ShadowFogCutValid && Camera_Cut(eye, forward, ShadowFogCutEye, ShadowFogCutForward)) {
			cut = true;
		}
		std::copy(eye, eye + 3, ShadowFogCutEye);
		std::copy(forward, forward + 3, ShadowFogCutForward);
		ShadowFogCutValid = true;
	}
	if (history) {
		const unsigned previous = ShadowFogHistoryIndex;
		ShadowFogHistoryIndex ^= 1;
		const bool reuse = ShadowFogHistoryValid && ShadowFogHistoryFrame + 1 == FrameNumber && !cut;
		RtPassConstants resolve = constants;
		const D3DMATRIX &inverse = constants.inverse_vp;
		resolve.inverse_vp = Multiply(inverse, reuse ? ShadowFogPreviousVp : WorldViewProjection);
		resolve.params[0] = inverse._14;
		resolve.params[1] = inverse._24;
		resolve.params[2] = inverse._34;
		resolve.params[3] = inverse._44;
		resolve.sun[3] += reuse ? 4.0f : 6.0f;
		dispatch(resolve, ShadowFogHistory[ShadowFogHistoryIndex], ShadowFogHistory[previous], ShadowFogHalf);
		fog = &ShadowFogHistory[ShadowFogHistoryIndex];
		ShadowFogHistoryValid = true;
		ShadowFogHistoryFrame = FrameNumber;
		ShadowFogPreviousVp = WorldViewProjection;
	} else {
		ShadowFogHistoryValid = false;
	}
	// 3. Upsample + composite into the world image (only the pixel written is read).
	constants.sun[3] += 2.0f;
	dispatch(constants, SceneColor, SceneColor, *fog);
	Invalidate_Bound_State();
	VolumetricInFrame = true;		// the aerial haze and the screen-space shafts stay off this frame
	static unsigned logged = 0;
	static int logged_lights = -1;
	if (logged < 1 || (logged < 8 && light_count != logged_lights)) {
		++logged;
		logged_lights = light_count;
		Log("Shadow-map fog: %ux%u, medium %.4f/m to %.0f m (%s), sun %s, shadow map %s, %d of %u lights, history %s%c", SceneColor.Width,
			SceneColor.Height, medium.Density, medium.MaxDistance, medium.UseFogColor ? "level fog" : "no fog: haze", sun ? "on" : "off",
			shadow_valid ? "shades it" : "not valid (unshadowed)", light_count, unsigned(candidates.size()), history ? "on" : "off", 10);
	}
}

} // namespace vkrhi
