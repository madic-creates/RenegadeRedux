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
** Screen-space contact shadows toward the sun (RhiEnhancement::CONTACT_SHADOWS, --contact-shadows, default on;
** OPENW3D_CONTACT_SHADOWS=0/1 overrides it). Only while RT sun shadows do not run (they give contact shadows themselves) and
** with HDR (Contact_Shadows_Active, vk_contact_shadows.h).
**
** Two compute passes when the world pass ends (after Shadow_End_World and SSAO, before the RT passes, the haze and tone
** mapping), on a push-descriptor layout of their own (the march reads the shadow map's uniform block):
**   contact_shadows.comp        per render pixel a 16-step march toward the sun through the depth -> ContactRaw
**   contact_shadows_apply.comp  depth-aware 3 x 3 filter, SceneColor x max(1 - strength x occlusion, RT_SHADOW_FLOOR)
** The shadow map of this frame (drawn by Shadow_End_World just before) gates the march: no contact shadow where the map
** already shades the pixel, none under a roof. Overrides: OPENW3D_CONTACT_STRENGTH, OPENW3D_CONTACT_LENGTH (metres),
** OPENW3D_CONTACT_DEBUG=1 (the factor as grey).
**
** Local lights: the non-RT path has no light list on the GPU, so each frame the CONTACT_MAX_LIGHTS strongest of the level's
** point and spot lights near the camera (SetSceneLights, Contact_Select_Lights) go to the march in a small uniform block
** (binding 5, ContactLightBlock); it marches toward each as toward the sun, weighted by the light's intensity, its fall-off
** at the pixel, its spot cone and the facing, not gated by the shadow map or the roof (interiors are where they matter);
** by day under open sky the lamps give way to the sun (Contact_Light_Daylight). The pass also runs without a sun (night,
** interiors of maps without one) when lights are picked. OPENW3D_CONTACT_LIGHTS=0..4 caps the count (0: the sun only).
*/

#include "vk_device.h"
#include "vk_contact_shadows.h"
#include "contact_shadows_comp.h"
#include "contact_shadows_apply_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp
bool Invert(const D3DMATRIX &in, D3DMATRIX &out);			// vk_upscale.cpp

namespace {

// contact_common.glsl's push constants.
struct ContactConstants
{
	D3DMATRIX inverse_proj;
	D3DMATRIX proj;
	float size[4];		// render size, shadow map valid, noise seed
	float sun[4];		// toward the sun in view space, sun height weight
	float up[4];		// world up in view space, reactive mask valid
	float apply[4];		// strength, floor, debug, filter depth tolerance
	float fade[4];		// near fade start / end, far fade start / end (m)
};
static_assert(sizeof(ContactConstants) == 208, "push constant layout");

// contact_shadows.comp's ContactLights block (std140, binding 5).
struct ContactLightBlock
{
	float info[4];									// x = light count, y = day damping (CONTACT_LIGHT_DAY_DAMP x Contact_Sun_Daylight), z, w = 0
	float position[CONTACT_MAX_LIGHTS][4];			// view space, w = atten_start
	float spot[CONTACT_MAX_LIGHTS][4];				// view-space direction the spot shines in, w = spot_cos (-2: point)
	float range[CONTACT_MAX_LIGHTS][4];				// x = atten_end, y = intensity (Contact_Light_Intensity), z, w = 0
};
static_assert(sizeof(ContactLightBlock) == 16 + 48 * CONTACT_MAX_LIGHTS, "uniform block layout");

// contact_shadows.comp's specialization constants.
struct ContactSpecialization
{
	int steps;
	float length, thickness, thickness_per_m, bias, bias_per_m;
};

float Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

} // namespace

// Called by Create_Hdr_Resources once HDR is known to work (the RT and shadow map resources exist by then).
bool Device::Create_Contact_Resources(void)
{
	bool option = Rhi_Get_Enhancement(RhiEnhancement::CONTACT_SHADOWS);
	if (const char *env = getenv("OPENW3D_CONTACT_SHADOWS")) {
		option = atoi(env) != 0;
	}
	const bool rt_shadows = RtEnabled && RtShadowMode != 0;
	ContactActive = Contact_Shadows_Active(option, rt_shadows, HdrOn);
	if (!ContactActive) {
		Log("Contact shadows: off (%s)%c", !option ? "option off" : rt_shadows ? "RT sun shadows run" : "no HDR", 10);
		return true;
	}
	ContactStrength = Env_Float("OPENW3D_CONTACT_STRENGTH", CONTACT_STRENGTH, 0.0f, 1.0f);
	ContactDebug = getenv("OPENW3D_CONTACT_DEBUG") != nullptr && atoi(getenv("OPENW3D_CONTACT_DEBUG")) != 0;
	ContactLightCap = int(Env_Float("OPENW3D_CONTACT_LIGHTS", float(CONTACT_MAX_LIGHTS), 0.0f, float(CONTACT_MAX_LIGHTS)));
	const ContactSpecialization spec = { CONTACT_STEPS, Env_Float("OPENW3D_CONTACT_LENGTH", CONTACT_LENGTH, 0.05f, 4.0f), CONTACT_THICKNESS,
		CONTACT_THICKNESS_PER_METRE, CONTACT_BIAS, CONTACT_BIAS_PER_METRE };
	const VkSpecializationMapEntry entries[6] = {
		{ 0, offsetof(ContactSpecialization, steps), sizeof(int) },
		{ 1, offsetof(ContactSpecialization, length), sizeof(float) },
		{ 2, offsetof(ContactSpecialization, thickness), sizeof(float) },
		{ 3, offsetof(ContactSpecialization, thickness_per_m), sizeof(float) },
		{ 4, offsetof(ContactSpecialization, bias), sizeof(float) },
		{ 5, offsetof(ContactSpecialization, bias_per_m), sizeof(float) },
	};
	const VkSpecializationInfo specialization = { 6, entries, sizeof(spec), &spec };

	// 0 depth / raw, 1 grass height / depth, 2 result / scene (storage), 3 shadow map / reactive, 4 shadow state, 5 lights.
	const VkDescriptorType types[6] = {
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
	};
	VkDescriptorSetLayoutBinding bindings[6] = {};
	for (uint32_t i = 0; i < 6; ++i) {
		bindings[i] = { i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
	}
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 6;
	set_info.pBindings = bindings;
	const VkPushConstantRange range = { VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(ContactConstants) };
	VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	layout_info.setLayoutCount = 1;
	layout_info.pSetLayouts = &ContactSetLayout;
	layout_info.pushConstantRangeCount = 1;
	layout_info.pPushConstantRanges = &range;
	if (vkCreateDescriptorSetLayout(Dev, &set_info, nullptr, &ContactSetLayout) != VK_SUCCESS ||
		vkCreatePipelineLayout(Dev, &layout_info, nullptr, &ContactLayout) != VK_SUCCESS) {
		Log("Contact shadows: pipeline layout failed; off%c", 10);
		Destroy_Contact_Resources();
		return true;
	}
	ContactPipeline = Rt_Compute_Pipeline(Dev, ContactLayout, contact_shadows_comp_spv, sizeof(contact_shadows_comp_spv), &specialization);
	ContactApplyPipeline = Rt_Compute_Pipeline(Dev, ContactLayout, contact_shadows_apply_comp_spv, sizeof(contact_shadows_apply_comp_spv));
	if (ContactPipeline == VK_NULL_HANDLE || ContactApplyPipeline == VK_NULL_HANDLE) {
		Log("Contact shadows: pipeline creation failed; off%c", 10);
		Destroy_Contact_Resources();
		return true;
	}
	Log("Contact shadows: on (strength %.2f, floor %.2f, %.2f m in %d steps at render resolution, shadow maps %s, up to %d local lights)%c",
		ContactStrength, RT_SHADOW_FLOOR, spec.length, spec.steps, ShadowMapsActive ? "gate it" : "off", ContactLightCap, 10);
	return true;
}

void Device::Destroy_Contact_Resources(void)
{
	for (VkPipeline *pipeline : { &ContactPipeline, &ContactApplyPipeline }) {
		if (*pipeline != VK_NULL_HANDLE) {
			vkDestroyPipeline(Dev, *pipeline, nullptr);
			*pipeline = VK_NULL_HANDLE;
		}
	}
	if (ContactLayout != VK_NULL_HANDLE) {
		vkDestroyPipelineLayout(Dev, ContactLayout, nullptr);
		ContactLayout = VK_NULL_HANDLE;
	}
	if (ContactSetLayout != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(Dev, ContactSetLayout, nullptr);
		ContactSetLayout = VK_NULL_HANDLE;
	}
	Destroy_Image_Deferred(ContactRaw);
	ContactActive = false;
}

/*
** SceneDepth (+ grass height, shadow map, local lights) -> ContactRaw -> SceneColor (in place). Does nothing when inactive,
** without a world camera, with neither a sun above the horizon nor a local light near the camera, or when the scene image
** cannot be written in place.
*/
void Device::Contact_Pass(VkCommandBuffer cmd)
{
	if (!ContactActive || ContactPipeline == VK_NULL_HANDLE || !HaveWorldCamera || !SceneStorage ||
		SceneColor.Format != VK_FORMAT_R16G16B16A16_SFLOAT || SceneDepth.Image == VK_NULL_HANDLE || SceneDepth.Width != SceneColor.Width ||
		SceneDepth.Height != SceneColor.Height) {
		return;
	}
	// The sun's height in the world (z up) and its direction in view space.
	const float sun_len = std::sqrt(SunDirection[0] * SunDirection[0] + SunDirection[1] * SunDirection[1] + SunDirection[2] * SunDirection[2]);
	float sun_weight = SunValid && sun_len > 1e-6f ? Contact_Sun_Weight(SunDirection[2] / sun_len) : 0.0f;
	float sun_view[3] = {};
	if (sun_weight > 0.0f && !Contact_View_Direction(&WorldView._11, SunDirection, sun_view)) {
		sun_weight = 0.0f;
	}
	// The strongest local lights near the camera, in view space.
	D3DMATRIX inverse_view;
	ContactLightBlock light_block = {};
	int light_count = 0;
	if (ContactLightCap > 0 && RtSceneLightsValid && !RtSceneLights.empty() && Invert(WorldView, inverse_view)) {
		const float eye[3] = { inverse_view._41, inverse_view._42, inverse_view._43 };
		int picked[CONTACT_MAX_LIGHTS] = {};
		light_count = Contact_Select_Lights(RtSceneLights.data(), RtSceneLights.size(), eye, ContactLightCap, picked);
		for (int i = 0; i < light_count; ++i) {
			const RtLight &light = RtSceneLights[size_t(picked[i])];
			Contact_View_Point(&WorldView._11, light.position, light_block.position[i]);
			light_block.position[i][3] = light.atten_start;
			if (light.spot_cos >= -1.0f && Contact_View_Direction(&WorldView._11, light.spot, light_block.spot[i])) {
				light_block.spot[i][3] = light.spot_cos;
			} else {
				light_block.spot[i][3] = -2.0f;
			}
			light_block.range[i][0] = light.atten_end;
			light_block.range[i][1] = Contact_Light_Intensity(light.color);
		}
	}
	if (sun_weight <= 0.0f && light_count == 0) {
		return;
	}
	light_block.info[0] = float(light_count);
	light_block.info[1] = CONTACT_LIGHT_DAY_DAMP * Contact_Sun_Daylight(sun_weight, Contact_Luminance(SunColor));
	D3DMATRIX inverse;
	if (!Invert(WorldProjection, inverse) || !Hdr_Ensure(ContactRaw, SceneColor.Width, SceneColor.Height)) {
		return;
	}
	VkDescriptorImageInfo map_info = {};
	VkDescriptorBufferInfo state_info = {};
	const bool shadow_valid = Shadow_Post_World_Descriptors(map_info, state_info);
	if (map_info.imageView == VK_NULL_HANDLE || state_info.buffer == VK_NULL_HANDLE) {
		return;		// no shadow map resources at all (or the ring is full): the march's bindings need them
	}
	VkDeviceSize lights_offset = 0;
	uint8_t *lights_ptr = Allocate_Ring(sizeof(ContactLightBlock), UniformAlignment, lights_offset);
	if (lights_ptr == nullptr) {
		return;
	}
	memcpy(lights_ptr, &light_block, sizeof(light_block));
	const VkDescriptorBufferInfo lights_info = { Frames[FrameIndex].Ring, lights_offset, sizeof(ContactLightBlock) };
	const bool temporal = Temporal_Active();
	const bool reactive = temporal && Reactive.View != VK_NULL_HANDLE && Reactive.WrittenByGpu;
	ContactConstants constants = {};
	constants.inverse_proj = inverse;
	constants.proj = WorldProjection;
	constants.size[0] = float(SceneColor.Width);
	constants.size[1] = float(SceneColor.Height);
	constants.size[2] = shadow_valid ? 1.0f : 0.0f;
	constants.size[3] = temporal ? float((ContactFrame++ & 1023) + 1) : 0.0f;
	constants.sun[0] = sun_view[0];
	constants.sun[1] = sun_view[1];
	constants.sun[2] = sun_view[2];
	constants.sun[3] = sun_weight;
	const float up_world[3] = { 0.0f, 0.0f, 1.0f };
	Contact_View_Direction(&WorldView._11, up_world, constants.up);
	constants.up[3] = reactive ? 1.0f : 0.0f;
	constants.apply[0] = ContactStrength;
	constants.apply[1] = RT_SHADOW_FLOOR;
	constants.apply[2] = ContactDebug ? 1.0f : 0.0f;
	constants.apply[3] = CONTACT_BLUR_DEPTH_TOLERANCE;
	constants.fade[0] = SSAO_NEAR_FADE_START;
	constants.fade[1] = SSAO_NEAR_FADE_END;
	constants.fade[2] = CONTACT_FADE_START;
	constants.fade[3] = CONTACT_FADE_END;
	const bool grass = GrassHeightFrame == FrameNumber && GrassHeight.View != VK_NULL_HANDLE && GrassHeight.Width == SceneColor.Width &&
		GrassHeight.Height == SceneColor.Height;

	Barrier_All(cmd);
	Init_Layout(cmd, SceneColor);
	Init_Layout(cmd, SceneDepth);
	Init_Layout(cmd, ContactRaw);
	if (reactive) {
		Init_Layout(cmd, Reactive);
	}
	if (grass) {
		Init_Layout(cmd, GrassHeight);
	}
	const VkDescriptorImageInfo depth_info = { PointClamp, SceneDepth.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo grass_info = { PointClamp, (grass ? GrassHeight : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo raw_write = { VK_NULL_HANDLE, ContactRaw.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo raw_read = { PointClamp, ContactRaw.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo scene_info = { VK_NULL_HANDLE, SceneColor.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo reactive_info = { PointClamp, (reactive ? Reactive : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	const auto sampled = [](uint32_t binding, const VkDescriptorImageInfo *info) {
		return VkWriteDescriptorSet{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, binding, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, info, nullptr, nullptr };
	};
	const auto storage = [](uint32_t binding, const VkDescriptorImageInfo *info) {
		return VkWriteDescriptorSet{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, binding, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, info, nullptr, nullptr };
	};
	const VkWriteDescriptorSet state_write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 4, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &state_info, nullptr };
	const VkWriteDescriptorSet lights_write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &lights_info, nullptr };
	const uint32_t groups_x = (SceneColor.Width + 7) / 8, groups_y = (SceneColor.Height + 7) / 8;

	// 1. March toward the sun and the local lights: depth (+ grass height, shadow map, lights) -> ContactRaw.
	const VkWriteDescriptorSet march_writes[6] = { sampled(0, &depth_info), sampled(1, &grass_info), storage(2, &raw_write), sampled(3, &map_info), state_write,
		lights_write };
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ContactPipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ContactLayout, 0, 6, march_writes);
	vkCmdPushConstants(cmd, ContactLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, groups_x, groups_y, 1);
	Barrier_All(cmd);

	// 2. Filter and apply: ContactRaw + depth (+ reactive) -> SceneColor in place.
	const VkWriteDescriptorSet apply_writes[4] = { sampled(0, &raw_read), sampled(1, &depth_info), storage(2, &scene_info), sampled(3, &reactive_info) };
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ContactApplyPipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ContactLayout, 0, 4, apply_writes);
	vkCmdPushConstants(cmd, ContactLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, groups_x, groups_y, 1);
	ContactRaw.WrittenByGpu = SceneColor.WrittenByGpu = true;
	Barrier_All(cmd);
	Invalidate_Bound_State();
	static unsigned logged = 0;
	static int logged_lights = -1;
	if (logged < 1 || (logged < 8 && light_count != logged_lights)) {
		++logged;
		logged_lights = light_count;
		Log("Contact shadows: %ux%u, sun in view (%.2f %.2f %.2f) weight %.2f, daylight %.2f, %d of %u local lights, shadow map %s, reactive mask %s%c",
			SceneColor.Width, SceneColor.Height, sun_view[0], sun_view[1], sun_view[2], sun_weight, light_block.info[1], light_count,
			unsigned(RtSceneLights.size()), shadow_valid ? "gates" : "not valid", reactive ? "on" : "off", 10);
	}
}

} // namespace vkrhi
