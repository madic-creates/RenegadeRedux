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
*/

#include "vk_device.h"
#include "vk_contact_shadows.h"
#include "contact_shadows_comp.h"
#include "contact_shadows_apply_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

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

	// 0 depth / raw, 1 grass height / depth, 2 result / scene (storage), 3 shadow map / reactive, 4 shadow state.
	const VkDescriptorType types[5] = {
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
		VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
	};
	VkDescriptorSetLayoutBinding bindings[5] = {};
	for (uint32_t i = 0; i < 5; ++i) {
		bindings[i] = { i, types[i], 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr };
	}
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 5;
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
	Log("Contact shadows: on (strength %.2f, floor %.2f, %.2f m in %d steps at render resolution, shadow maps %s)%c", ContactStrength,
		RT_SHADOW_FLOOR, spec.length, spec.steps, ShadowMapsActive ? "gate it" : "off", 10);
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
** SceneDepth (+ grass height, shadow map) -> ContactRaw -> SceneColor (in place). Does nothing when inactive, without a
** world camera or a sun above the horizon, or when the scene image cannot be written in place.
*/
void Device::Contact_Pass(VkCommandBuffer cmd)
{
	if (!ContactActive || ContactPipeline == VK_NULL_HANDLE || !HaveWorldCamera || !SunValid || !SceneStorage ||
		SceneColor.Format != VK_FORMAT_R16G16B16A16_SFLOAT || SceneDepth.Image == VK_NULL_HANDLE || SceneDepth.Width != SceneColor.Width ||
		SceneDepth.Height != SceneColor.Height) {
		return;
	}
	// The sun's height in the world (z up) and its direction in view space.
	const float sun_len = std::sqrt(SunDirection[0] * SunDirection[0] + SunDirection[1] * SunDirection[1] + SunDirection[2] * SunDirection[2]);
	const float sun_weight = sun_len > 1e-6f ? Contact_Sun_Weight(SunDirection[2] / sun_len) : 0.0f;
	float sun_view[3] = {};
	if (sun_weight <= 0.0f || !Contact_View_Direction(&WorldView._11, SunDirection, sun_view)) {
		return;
	}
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
	const uint32_t groups_x = (SceneColor.Width + 7) / 8, groups_y = (SceneColor.Height + 7) / 8;

	// 1. March toward the sun: depth (+ grass height, shadow map) -> ContactRaw.
	const VkWriteDescriptorSet march_writes[5] = { sampled(0, &depth_info), sampled(1, &grass_info), storage(2, &raw_write), sampled(3, &map_info), state_write };
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ContactPipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ContactLayout, 0, 5, march_writes);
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
	if (logged < 1) {
		++logged;
		Log("Contact shadows: %ux%u, sun in view (%.2f %.2f %.2f) weight %.2f, shadow map %s, reactive mask %s%c", SceneColor.Width,
			SceneColor.Height, sun_view[0], sun_view[1], sun_view[2], sun_weight, shadow_valid ? "gates" : "not valid", reactive ? "on" : "off", 10);
	}
}

} // namespace vkrhi
