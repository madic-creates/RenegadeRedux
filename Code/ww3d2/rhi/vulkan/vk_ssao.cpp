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
** Screen-space ambient occlusion for GPUs without ray tracing (RhiEnhancement::SCREEN_SPACE_AO, --ssao, default on;
** OPENW3D_SSAO=0/1 overrides it). The RT AO wins where it runs; only with HDR (Ssao_Active, vk_ssao.h).
**
** Three compute passes when the world pass ends (after Shadow_End_World, before the RT passes, the haze and tone mapping),
** on the upscaler's push-descriptor layout (ComputeLayout):
**   ssao.comp        GTAO-style horizon search at half resolution from the world depth -> SsaoRaw (occlusion, distance)
**   ssao_blur.comp   depth-aware 5 x 5 blur -> SsaoBlur
**   ssao_apply.comp  depth-aware upsample, SceneColor x max(1 - strength x occlusion, RT_AO_FLOOR) in place
** As the RT AO (rt_composite.comp) it darkens the whole colour of what the depth shows; blended effects drawn over a
** darkened wall are spared by the upscaler's reactive mask where one runs. Grass blades and leaves (GrassHeight) never occlude
** and grass is shaded like its ground. The half-resolution images follow the render
** size (recreated on a resize or render scale change). Overrides: OPENW3D_SSAO_STRENGTH, OPENW3D_SSAO_RADIUS (metres),
** OPENW3D_SSAO_DEBUG=1 (the AO factor as grey).
*/

#include "vk_device.h"
#include "vk_ssao.h"
#include "ssao_comp.h"
#include "ssao_blur_comp.h"
#include "ssao_apply_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp
bool Invert(const D3DMATRIX &in, D3DMATRIX &out);			// vk_upscale.cpp

namespace {

// ssao_common.glsl's push constants.
struct SsaoConstants
{
	D3DMATRIX inverse_proj;
	float size[4];		// AO size, render size
	float params[4];	// radius (m), projection scale, max radius (AO pixels), noise seed
	float apply[4];		// strength, floor, debug, blur depth tolerance
	float fade[4];		// near fade start / end (m), reactive mask valid, occlusion dead zone
	float up[4];		// world up in view space
};
static_assert(sizeof(SsaoConstants) == 144, "push constant layout");

float Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

} // namespace

// Called by Create_Hdr_Resources once HDR is known to work (the RT resources exist by then: RT AO wins).
bool Device::Create_Ssao_Resources(void)
{
	bool option = Rhi_Get_Enhancement(RhiEnhancement::SCREEN_SPACE_AO);
	if (const char *env = getenv("OPENW3D_SSAO")) {
		option = atoi(env) != 0;
	}
	const bool rt_ao = RtEnabled && RtAoStrength > 0.0f;
	SsaoActive = Ssao_Active(option, rt_ao, HdrOn);
	if (!SsaoActive) {
		Log("Screen-space AO: off (%s)%c", !option ? "option off" : rt_ao ? "RT AO runs" : "no HDR", 10);
		return true;
	}
	SsaoStrength = Env_Float("OPENW3D_SSAO_STRENGTH", SSAO_STRENGTH, 0.0f, 4.0f);
	SsaoRadius = Env_Float("OPENW3D_SSAO_RADIUS", SSAO_RADIUS, 0.1f, 8.0f);
	SsaoDebug = getenv("OPENW3D_SSAO_DEBUG") != nullptr && atoi(getenv("OPENW3D_SSAO_DEBUG")) != 0;
	const int search[2] = { SSAO_DIRECTIONS, SSAO_STEPS };
	const VkSpecializationMapEntry entries[2] = { { 0, 0, sizeof(int) }, { 1, sizeof(int), sizeof(int) } };
	const VkSpecializationInfo specialization = { 2, entries, sizeof(search), search };
	SsaoPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, ssao_comp_spv, sizeof(ssao_comp_spv), &specialization);
	SsaoBlurPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, ssao_blur_comp_spv, sizeof(ssao_blur_comp_spv));
	SsaoApplyPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, ssao_apply_comp_spv, sizeof(ssao_apply_comp_spv));
	if (SsaoPipeline == VK_NULL_HANDLE || SsaoBlurPipeline == VK_NULL_HANDLE || SsaoApplyPipeline == VK_NULL_HANDLE) {
		Log("Screen-space AO: pipeline creation failed%c", 10);
		Destroy_Ssao_Resources();
		return true;
	}
	Log("Screen-space AO: on (strength %.2f, radius %.2f m, floor %.2f, %d x %d taps at half resolution)%c", SsaoStrength, SsaoRadius,
		RT_AO_FLOOR, SSAO_DIRECTIONS * 2, SSAO_STEPS, 10);
	return true;
}

void Device::Destroy_Ssao_Resources(void)
{
	for (VkPipeline *pipeline : { &SsaoPipeline, &SsaoBlurPipeline, &SsaoApplyPipeline }) {
		if (*pipeline != VK_NULL_HANDLE) {
			vkDestroyPipeline(Dev, *pipeline, nullptr);
			*pipeline = VK_NULL_HANDLE;
		}
	}
	Destroy_Image_Deferred(SsaoRaw);
	Destroy_Image_Deferred(SsaoBlur);
	SsaoActive = false;
}

/*
** SceneDepth -> SsaoRaw -> SsaoBlur -> SceneColor (in place). Does nothing when inactive, without a world camera, or when
** the scene image cannot be written in place (no storage usage: made before the option took effect).
*/
void Device::Ssao_Pass(VkCommandBuffer cmd)
{
	if (!SsaoActive || SsaoPipeline == VK_NULL_HANDLE || !HaveWorldCamera || !SceneStorage || SceneColor.Format != VK_FORMAT_R16G16B16A16_SFLOAT ||
		SceneDepth.Image == VK_NULL_HANDLE || SceneDepth.Width != SceneColor.Width || SceneDepth.Height != SceneColor.Height) {
		return;
	}
	int ao_w = 1, ao_h = 1;
	Ssao_Size(int(SceneColor.Width), int(SceneColor.Height), &ao_w, &ao_h);
	D3DMATRIX inverse;
	if (!Invert(WorldProjection, inverse) || !Hdr_Ensure(SsaoRaw, unsigned(ao_w), unsigned(ao_h)) || !Hdr_Ensure(SsaoBlur, unsigned(ao_w), unsigned(ao_h))) {
		return;
	}
	const bool temporal = Temporal_Active();
	const bool reactive = temporal && Reactive.View != VK_NULL_HANDLE && Reactive.WrittenByGpu;
	SsaoConstants constants = {};
	constants.inverse_proj = inverse;
	constants.size[0] = float(ao_w);
	constants.size[1] = float(ao_h);
	constants.size[2] = float(SceneColor.Width);
	constants.size[3] = float(SceneColor.Height);
	constants.params[0] = SsaoRadius;
	// AO pixels covered by one metre at one metre's distance (vk_ssao.h Ssao_Radius_Pixels): projection _22 x AO height / 2.
	constants.params[1] = std::abs(WorldProjection._22) * float(ao_h) * 0.5f;
	constants.params[2] = SSAO_MAX_RADIUS_PIXELS;
	constants.params[3] = temporal ? float(SsaoFrame++ & 1023) : 0.0f;
	constants.apply[0] = SsaoStrength;
	constants.apply[1] = RT_AO_FLOOR;
	constants.apply[2] = SsaoDebug ? 1.0f : 0.0f;
	constants.apply[3] = SSAO_BLUR_DEPTH_TOLERANCE;
	constants.fade[0] = SSAO_NEAR_FADE_START;
	constants.fade[1] = SSAO_NEAR_FADE_END;
	constants.fade[2] = reactive ? 1.0f : 0.0f;
	constants.fade[3] = SSAO_OCCLUSION_DEAD_ZONE;
	// World up (z) in view space: the third row of the view matrix (D3D row vectors), normalised.
	const float up_len = std::sqrt(WorldView._31 * WorldView._31 + WorldView._32 * WorldView._32 + WorldView._33 * WorldView._33);
	if (up_len > 1e-6f) {
		constants.up[0] = WorldView._31 / up_len;
		constants.up[1] = WorldView._32 / up_len;
		constants.up[2] = WorldView._33 / up_len;
	}
	const bool grass = GrassHeightFrame == FrameNumber && GrassHeight.View != VK_NULL_HANDLE && GrassHeight.Width == SceneColor.Width &&
		GrassHeight.Height == SceneColor.Height;

	Init_Layout(cmd, SceneColor);
	Init_Layout(cmd, SceneDepth);
	Init_Layout(cmd, SsaoRaw);
	Init_Layout(cmd, SsaoBlur);
	if (reactive) {
		Init_Layout(cmd, Reactive);
	}
	if (grass) {
		Init_Layout(cmd, GrassHeight);
	}
	const VkDescriptorImageInfo depth_info = { PointClamp, SceneDepth.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo raw_read = { PointClamp, SsaoRaw.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo raw_write = { VK_NULL_HANDLE, SsaoRaw.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo blur_read = { PointClamp, SsaoBlur.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo blur_write = { VK_NULL_HANDLE, SsaoBlur.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo scene_info = { VK_NULL_HANDLE, SceneColor.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo grass_info = { PointClamp, (grass ? GrassHeight : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo reactive_info = { PointClamp, (reactive ? Reactive : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	const auto sampled = [](uint32_t binding, const VkDescriptorImageInfo *info) {
		return VkWriteDescriptorSet{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, binding, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, info, nullptr, nullptr };
	};
	const auto storage = [](uint32_t binding, const VkDescriptorImageInfo *info) {
		return VkWriteDescriptorSet{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, binding, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, info, nullptr, nullptr };
	};
	const uint32_t groups_x = uint32_t(ao_w + 7) / 8, groups_y = uint32_t(ao_h + 7) / 8;

	// 1. Horizon search: depth (+ grass height) -> SsaoRaw.
	const VkWriteDescriptorSet search_writes[3] = { sampled(1, &depth_info), storage(2, &raw_write), sampled(3, &grass_info) };
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, SsaoPipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, 3, search_writes);
	vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, groups_x, groups_y, 1);
	Barrier_All(cmd);

	// 2. Depth-aware blur: SsaoRaw -> SsaoBlur.
	const VkWriteDescriptorSet blur_writes[2] = { sampled(0, &raw_read), storage(2, &blur_write) };
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, SsaoBlurPipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, 2, blur_writes);
	vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, groups_x, groups_y, 1);
	Barrier_All(cmd);

	// 3. Upsample and apply: SsaoBlur + depth (+ reactive) -> SceneColor in place.
	const VkWriteDescriptorSet apply_writes[4] = { sampled(0, &blur_read), sampled(1, &depth_info), storage(5, &scene_info), sampled(6, &reactive_info) };
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, SsaoApplyPipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, 4, apply_writes);
	vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, (SceneColor.Width + 7) / 8, (SceneColor.Height + 7) / 8, 1);
	SsaoRaw.WrittenByGpu = SsaoBlur.WrittenByGpu = SceneColor.WrittenByGpu = true;
	Barrier_All(cmd);
	Invalidate_Bound_State();
	static unsigned logged = 0;
	if (logged < 1) {
		++logged;
		Log("Screen-space AO: %dx%d (render %ux%u), projection scale %.1f, reactive mask %s%c", ao_w, ao_h, SceneColor.Width, SceneColor.Height,
			constants.params[1], reactive ? "on" : "off", 10);
	}
}

} // namespace vkrhi
