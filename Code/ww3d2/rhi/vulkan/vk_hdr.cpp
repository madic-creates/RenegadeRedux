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
** HDR world image, tone mapping and bloom (--hdr / OPENW3D_HDR).
**
** With HDR on, the world pass renders into an RGBA16F image instead of one in the back buffer's 8-bit
** format, so light above 1 survives: additive effects stack (explosions, muzzle flashes, glows),
** modulate-2x textures over bright vertex colours and the ray traced passes (dynamic lights, relight)
** no longer clip. Before the upscaler, Hdr_Resolve runs:
**   bloom: a bright pass + 13-tap downsample chain (half size down to ~8 px, at most 6 levels), then a
**          tent-filter upsample chain adding each level back (hdr_bloom_down / hdr_bloom_up.comp);
**   tone map: scene x exposure + bloom x strength through a curve that is the identity below the
**          shoulder (0.9: the original image is unchanged there) and rolls off smoothly to 1
**          (hdr_tonemap.comp). The result is back in 0..1, so the upscalers see what they always did.
**   filmic (RhiEnhancement::FILMIC, default on, OPENW3D_FILMIC): the tone map uses an ACES-style curve over the
**          whole range instead of the shoulder, then the level's colour grade (vk_filmic.h Level_Grade by
**          Rhi_Get_Level_Name). Off: the old output bit for bit.
**   aerial haze (RhiEnhancement::AERIAL_HAZE, vk_haze.cpp): before the bloom, distance and height haze over the scene.
**   sun shafts (RhiEnhancement::SUN_SHAFTS, vk_sun_shafts.cpp): after the haze, screen-space rays toward the sun.
** Compute passes on the upscaler's push-descriptor layout (ComputeLayout); no ray tracing needed.
*/

#include "vk_device.h"
#include "vk_filmic.h"
#include "hdr_bloom_down_comp.h"
#include "hdr_bloom_up_comp.h"
#include "hdr_tonemap_comp.h"

#include <algorithm>
#include <cstdlib>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp

namespace {

float Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

struct HdrConstants
{
	float size[4];
	float params[4];
	float grade[4];		// tone map: contrast, saturation, black floor, filmic on (1) / off (0)
	float balance[4];	// tone map: white balance rgb, spare
};

} // namespace

void Device::Read_Filmic_Flag(void)
{
	FilmicOn = Rhi_Get_Enhancement(RhiEnhancement::FILMIC);
	if (const char *filmic = getenv("OPENW3D_FILMIC")) {
		FilmicOn = atoi(filmic) != 0;
	}
}

bool Device::Create_Hdr_Resources(void)
{
	HdrOn = Rhi_Get_Enhancement(RhiEnhancement::HDR);
	if (const char *hdr = getenv("OPENW3D_HDR")) {
		HdrOn = atoi(hdr) != 0;
	}
	Read_Filmic_Flag();		// also with HDR off, so turning HDR on live later finds it
	if (!HdrOn) {
		return true;
	}
	HdrBloomStrength = Env_Float("OPENW3D_BLOOM", HdrBloomStrength, 0.0f, 4.0f);
	HdrBloomThreshold = Env_Float("OPENW3D_BLOOM_THRESHOLD", HdrBloomThreshold, 0.0f, 8.0f);
	HdrBloomGlowThreshold = Env_Float("OPENW3D_BLOOM_GLOW_THRESHOLD", HdrBloomGlowThreshold, 0.0f, 8.0f);
	HdrBloomGlowGain = Env_Float("OPENW3D_BLOOM_GLOW_GAIN", HdrBloomGlowGain, 1.0f, 16.0f);
	HdrSunDiscGain = Env_Float("OPENW3D_SUN_DISC_GAIN", HdrSunDiscGain, 1.0f, 8.0f);
	HdrShoulder = Env_Float("OPENW3D_HDR_SHOULDER", HdrShoulder, 0.0f, 0.99f);
	HdrExposure = Env_Float("OPENW3D_HDR_EXPOSURE", HdrExposure, 0.1f, 8.0f);
	FilmicSaturation = Env_Float("OPENW3D_GRADE_SATURATION", -1.0f, -1.0f, 2.0f);
	FilmicContrast = Env_Float("OPENW3D_GRADE_CONTRAST", -1.0f, -1.0f, 2.0f);
	FilmicLevel.assign(1, '\x01');		// no level matches: the first frame picks the grade
	VkFormatProperties props;
	vkGetPhysicalDeviceFormatProperties(Ctx->Physical, VK_FORMAT_R16G16B16A16_SFLOAT, &props);
	const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT | VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT |
		VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
	if (ComputeLayout == VK_NULL_HANDLE || (props.optimalTilingFeatures & needed) != needed) {
		Log("HDR: not supported (RGBA16F blending / storage / blit missing)%c", 10);
		HdrOn = false;
		return true;
	}
	BloomDownPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, hdr_bloom_down_comp_spv, sizeof(hdr_bloom_down_comp_spv));
	BloomUpPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, hdr_bloom_up_comp_spv, sizeof(hdr_bloom_up_comp_spv));
	TonemapPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, hdr_tonemap_comp_spv, sizeof(hdr_tonemap_comp_spv));
	if (BloomDownPipeline == VK_NULL_HANDLE || BloomUpPipeline == VK_NULL_HANDLE || TonemapPipeline == VK_NULL_HANDLE) {
		Log("HDR: pipeline creation failed%c", 10);
		Destroy_Hdr_Resources();
		HdrOn = false;
		return true;
	}
	Create_Haze_Resources();		// vk_haze.cpp: needs the HDR image
	Create_Shaft_Resources();		// vk_sun_shafts.cpp: needs the HDR image
	Create_Ssao_Resources();		// vk_ssao.cpp: works on the HDR image in place
	Create_Contact_Resources();		// vk_contact_shadows.cpp: in place too
	Create_Headlight_Resources();	// vk_headlights.cpp: in place too
	Log("HDR: on (bloom %.2f above %.2f + knee %.2f, lamps above %.2f x %.2f, sun disc x %.2f, shoulder %.2f, exposure %.2f, filmic %s)%c", HdrBloomStrength,
		HdrBloomThreshold, BLOOM_KNEE, HdrBloomGlowThreshold, HdrBloomGlowGain, HdrSunDiscGain, HdrShoulder,
		HdrExposure, Filmic_Active(HdrOn, FilmicOn) ? "on" : "off", 10);
	return true;
}

void Device::Destroy_Hdr_Resources(void)
{
	for (VkPipeline *pipeline : { &BloomDownPipeline, &BloomUpPipeline, &TonemapPipeline }) {
		if (*pipeline != VK_NULL_HANDLE) {
			vkDestroyPipeline(Dev, *pipeline, nullptr);
			*pipeline = VK_NULL_HANDLE;
		}
	}
	Destroy_Haze_Resources();
	Destroy_Shaft_Resources();
	Destroy_Ssao_Resources();
	Destroy_Contact_Resources();
	Destroy_Headlight_Resources();
	for (GpuImage &image : BloomDown) {
		Destroy_Image_Deferred(image);
	}
	for (GpuImage &image : BloomUp) {
		Destroy_Image_Deferred(image);
	}
	Destroy_Image_Deferred(HdrOutput);
}

bool Device::Hdr_Ensure(GpuImage &image, unsigned width, unsigned height)
{
	if (image.Image != VK_NULL_HANDLE && image.Width == width && image.Height == height) {
		return true;
	}
	Destroy_Image_Deferred(image);
	return Create_Image(image, VK_FORMAT_R16G16B16A16_SFLOAT, width, height, 1,
		VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
}

void Device::Hdr_Dispatch(VkCommandBuffer cmd, VkPipeline pipeline, GpuImage &input, VkSampler sampler, GpuImage *second, GpuImage &output,
	const float size[4], const float params[4], const float grade[4], const float balance[4], GpuImage *depth)
{
	Init_Layout(cmd, input);
	Init_Layout(cmd, output);
	const VkDescriptorImageInfo input_info = { sampler, input.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo output_info = { VK_NULL_HANDLE, output.View, VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorImageInfo second_info = {}, depth_info = {};
	VkWriteDescriptorSet writes[4] = {};
	writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &input_info, nullptr, nullptr };
	writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &output_info, nullptr, nullptr };
	uint32_t count = 2;
	if (second != nullptr) {
		Init_Layout(cmd, *second);
		second_info = { LinearClamp, second->View, VK_IMAGE_LAYOUT_GENERAL };
		writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &second_info, nullptr, nullptr };
		count = 3;
	}
	if (depth != nullptr) {
		Init_Layout(cmd, *depth);
		depth_info = { PointClamp, depth->View, VK_IMAGE_LAYOUT_GENERAL };
		writes[count++] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth_info, nullptr, nullptr };
	}
	HdrConstants constants;
	std::copy(size, size + 4, constants.size);
	std::copy(params, params + 4, constants.params);
	std::fill(constants.grade, constants.grade + 4, 0.0f);
	std::fill(constants.balance, constants.balance + 4, 0.0f);
	if (grade != nullptr) {
		std::copy(grade, grade + 4, constants.grade);
	}
	if (balance != nullptr) {
		std::copy(balance, balance + 4, constants.balance);
	}
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, count, writes);
	vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
	vkCmdDispatch(cmd, (unsigned(size[0]) + 7) / 8, (unsigned(size[1]) + 7) / 8, 1);
	output.WrittenByGpu = true;
	Barrier_All(cmd);
	Invalidate_Bound_State();
}

// The grade of the level being played, picked again when the level changes (vk_filmic.h).
void Device::Update_Filmic_Grade(void)
{
	const char *level = Rhi_Get_Level_Name();
	if (FilmicLevel == level) {
		return;
	}
	FilmicLevel = level;
	const Grade grade = Level_Grade(level);
	const float contrast = FilmicContrast >= 0.0f ? FilmicContrast : grade.contrast;
	const float saturation = FilmicSaturation >= 0.0f ? FilmicSaturation : grade.saturation;
	FilmicExposure = grade.exposure;
	FilmicGrade[0] = std::max(contrast, 0.05f);
	FilmicGrade[1] = saturation;
	FilmicGrade[2] = grade.black_floor;
	FilmicGrade[3] = 1.0f;
	std::copy(grade.white_balance, grade.white_balance + 3, FilmicBalance);
	FilmicBalance[3] = 0.0f;
	Log("Filmic: grade for '%s': exposure %.2f, contrast %.2f, saturation %.2f, balance %.2f %.2f %.2f, black floor %.3f%c", level,
		FilmicExposure, FilmicGrade[0], FilmicGrade[1], FilmicBalance[0], FilmicBalance[1], FilmicBalance[2], FilmicGrade[2], 10);
}

void Device::Hdr_Resolve(VkCommandBuffer cmd)
{
	if (!HdrOn || TonemapPipeline == VK_NULL_HANDLE || SceneColor.Image == VK_NULL_HANDLE || SceneColor.Format != VK_FORMAT_R16G16B16A16_SFLOAT) {
		return;
	}
	Barrier_All(cmd);
	// Aerial haze first: it is part of the scene that blooms and is tone mapped (vk_haze.cpp). Then the sun shafts over
	// it (vk_sun_shafts.cpp); both skip frames where the volumetric fog ran (Haze_Pass clears the flag).
	const bool fog_ran = VolumetricInFrame;
	GpuImage &scene = Shaft_Pass(cmd, Haze_Pass(cmd), fog_ran);
	// Bloom chain.
	GpuImage *bloom = nullptr;
	if (HdrBloomStrength > 0.0f) {
		unsigned widths[HDR_BLOOM_LEVELS], heights[HDR_BLOOM_LEVELS];
		int levels = 0;
		unsigned w = SceneColor.Width, h = SceneColor.Height;
		while (levels < HDR_BLOOM_LEVELS && w >= 16 && h >= 16) {
			w = (w + 1) / 2;
			h = (h + 1) / 2;
			widths[levels] = w;
			heights[levels] = h;
			if (!Hdr_Ensure(BloomDown[levels], w, h) || (levels > 0 && !Hdr_Ensure(BloomUp[levels - 1], widths[levels - 1], heights[levels - 1]))) {
				break;
			}
			++levels;
		}
		const bool glow_depth = SceneDepth.Image != VK_NULL_HANDLE && SceneDepth.Width == SceneColor.Width && SceneDepth.Height == SceneColor.Height;
		for (int i = 0; i < levels; ++i) {
			GpuImage &source = i == 0 ? scene : BloomDown[i - 1];
			const float size[4] = { float(widths[i]), float(heights[i]), 1.0f / float(source.Width), 1.0f / float(source.Height) };
			// The shader's knee is centred on params.y: centred BLOOM_KNEE above the threshold, nothing below it blooms.
			// Self-lit surfaces: their own threshold (w) and gain (x of the first step), vk_filmic.h; they need the depth to
			// tell them from the sky (without it the first step reads the scene there and the glow is off: w = y, gain 1).
			const float centre = Bloom_Knee_Centre(HdrBloomThreshold, BLOOM_KNEE);
			const float params[4] = { i == 0 ? (glow_depth ? HdrBloomGlowGain : 1.0f) : 0.0f, centre, BLOOM_KNEE,
				glow_depth ? Bloom_Knee_Centre(HdrBloomGlowThreshold, BLOOM_KNEE) : centre };
			Hdr_Dispatch(cmd, BloomDownPipeline, source, LinearClamp, nullptr, BloomDown[i], size, params, nullptr, nullptr,
				i == 0 ? (glow_depth ? &SceneDepth : &source) : &source);
		}
		for (int i = levels - 2; i >= 0; --i) {
			GpuImage &smaller = i == levels - 2 ? BloomDown[levels - 1] : BloomUp[i + 1];
			const float size[4] = { float(widths[i]), float(heights[i]), 1.0f / float(smaller.Width), 1.0f / float(smaller.Height) };
			const float params[4] = { 1.0f, 0.0f, 0.0f, 0.0f };
			Hdr_Dispatch(cmd, BloomUpPipeline, smaller, LinearClamp, &BloomDown[i], BloomUp[i], size, params);
		}
		if (levels >= 2) {
			bloom = &BloomUp[0];
		} else if (levels == 1) {
			bloom = &BloomDown[0];
		}
	}
	if (!Hdr_Ensure(HdrOutput, SceneColor.Width, SceneColor.Height)) {
		return;
	}
	const float size[4] = { float(SceneColor.Width), float(SceneColor.Height), 0.0f, 0.0f };
	// Bloom is a sum over the chain's levels (about one level's worth per level): normalized here.
	const bool filmic = Filmic_Active(HdrOn, FilmicOn);
	if (filmic) {
		Update_Filmic_Grade();
	}
	const float params[4] = { bloom != nullptr ? HdrBloomStrength / float(HDR_BLOOM_LEVELS) : 0.0f, HdrShoulder,
		filmic ? HdrExposure * FilmicExposure : HdrExposure, filmic ? HDR_WHITE_BLEND : HDR_WHITE_BLEND_OLD };
	Hdr_Dispatch(cmd, TonemapPipeline, scene, PointClamp, bloom != nullptr ? bloom : &scene, HdrOutput, size, params,
		filmic ? FilmicGrade : nullptr, filmic ? FilmicBalance : nullptr);
	Copy_Image(cmd, HdrOutput, SceneColor);
	Barrier_All(cmd);
}

} // namespace vkrhi
