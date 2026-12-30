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
**   level look (RhiEnhancement::LEVEL_GRADES, vk_level_look.h): in the tone map after the grade, the map family's
**          hue-selective saturation and split toning, blended towards the overcast look by the rain.
**   aerial haze (RhiEnhancement::AERIAL_HAZE, vk_haze.cpp): before the bloom, distance and height haze over the scene.
**   sun shafts (RhiEnhancement::SUN_SHAFTS, vk_sun_shafts.cpp): after the haze, screen-space rays toward the sun.
**   eye adaptation (RhiEnhancement::EYE_ADAPTATION, vk_eye_adapt.h): after the haze and the shafts, a luminance histogram of the scene
**          and a one-group pass ease a GPU-side exposure gain that the tone map multiplies scene and bloom by.
** Compute passes on the upscaler's push-descriptor layout (ComputeLayout); no ray tracing needed.
*/

#include "vk_device.h"
#include "vk_filmic.h"
#include "vk_level_look.h"
#include "vk_rt_exposure.h"
#include "hdr_bloom_down_comp.h"
#include "hdr_bloom_up_comp.h"
#include "hdr_tonemap_comp.h"
#include "hdr_eye_histogram_comp.h"
#include "hdr_eye_adapt_comp.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp
bool Invert(const D3DMATRIX &in, D3DMATRIX &out);			// vk_upscale.cpp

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
	float balance[4];	// tone map: white balance rgb, eye adaptation on
	float look[16];		// tone map: level look (vk_level_look.h), look1.z = 0: off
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
	if (const char *strength = getenv("OPENW3D_LEVEL_GRADES_STRENGTH")) {
		LookStrengthEnvSet = true;
		LookStrengthEnv = strength;
	}
	LookStrength = -1.0f;
	LookLevel.assign(1, '\x01');
	LookWeather = -1.0f;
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
	Create_Eye_Resources();			// eye adaptation: its state is bound to the tone map either way
	Create_Haze_Resources();		// vk_haze.cpp: needs the HDR image
	Create_Shaft_Resources();		// vk_sun_shafts.cpp: needs the HDR image
	Create_Ssao_Resources();		// vk_ssao.cpp: works on the HDR image in place
	Create_Contact_Resources();		// vk_contact_shadows.cpp: in place too
	Create_Headlight_Resources();	// vk_headlights.cpp: in place too
	Create_Shadow_Fog_Resources();	// vk_shadow_fog.cpp: volumetric fog without the RT fog, in place too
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
	Destroy_Eye_Resources();
	Destroy_Haze_Resources();
	Destroy_Shaft_Resources();
	Destroy_Ssao_Resources();
	Destroy_Contact_Resources();
	Destroy_Headlight_Resources();
	Destroy_Shadow_Fog_Resources();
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
	const float size[4], const float params[4], const float grade[4], const float balance[4], GpuImage *depth, GpuImage *extra,
	const float look[16])
{
	Init_Layout(cmd, input);
	Init_Layout(cmd, output);
	const VkDescriptorImageInfo input_info = { sampler, input.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo output_info = { VK_NULL_HANDLE, output.View, VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorImageInfo second_info = {}, depth_info = {}, extra_info = {};
	VkWriteDescriptorSet writes[5] = {};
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
	if (extra != nullptr) {
		Init_Layout(cmd, *extra);
		extra_info = { PointClamp, extra->View, VK_IMAGE_LAYOUT_GENERAL };
		writes[count++] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 6, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &extra_info, nullptr, nullptr };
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
	std::fill(constants.look, constants.look + 16, 0.0f);
	if (look != nullptr) {
		std::copy(look, look + 16, constants.look);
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

// The level's colour look (vk_level_look.h): the map family's look, blended towards the overcast look by the rain, scaled by the strength (INI LevelGradesStrength, read every frame so the options slider applies live; OPENW3D_LEVEL_GRADES_STRENGTH
// wins). Logged when the level, the strength or the weather blend (in steps of 0.05) changes.
const float *Device::Update_Level_Look(void)
{
	const float strength = Look_Effective_Strength(Rhi_Get_Level_Grades_Strength(), LookStrengthEnvSet ? LookStrengthEnv.c_str() : nullptr);
	if (!Enhancement_Wanted(RhiEnhancement::LEVEL_GRADES) || strength <= 0.0f) {
		return nullptr;
	}
	const char *level = Rhi_Get_Level_Name();
	const float weather = WeatherValid ? std::round(Look_Weather_Blend(Weather.rain) * 20.0f) / 20.0f : 0.0f;
	if (LookLevel == level && LookWeather == weather && LookStrength == strength) {
		return LookConstants;
	}
	LookLevel = level;
	LookWeather = weather;
	LookStrength = strength;
	const Look look = Look_Mix(NEUTRAL_LOOK, Look_Mix(Level_Look(level), OVERCAST_LOOK, weather), LookStrength);
	float shadow[3], light[3];
	Look_Tint(look.shadow_tint, shadow);
	Look_Tint(look.highlight_tint, light);
	const float constants[16] = { look.hue_saturation[LOOK_RED], look.hue_saturation[LOOK_YELLOW], look.hue_saturation[LOOK_GREEN],
		look.hue_saturation[LOOK_CYAN], look.hue_saturation[LOOK_BLUE], look.hue_saturation[LOOK_MAGENTA], 1.0f, 0.0f,
		shadow[0], shadow[1], shadow[2], 0.0f, light[0], light[1], light[2], 0.0f };
	std::copy(constants, constants + 16, LookConstants);
	Log("Level look for '%s': weather %.2f, strength %.2f, saturation %.2f %.2f %.2f %.2f %.2f %.2f, shade %.3f %.3f %.3f, light %.3f %.3f %.3f%c",
		level, weather, LookStrength, constants[0], constants[1], constants[2], constants[3], constants[4], constants[5], shadow[0], shadow[1],
		shadow[2], light[0], light[1], light[2], 10);
	return LookConstants;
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
	const float base_exposure = Filmic_Active(HdrOn, FilmicOn) ? HdrExposure * FilmicExposure : HdrExposure;
	if (Filmic_Active(HdrOn, FilmicOn)) {
		Update_Filmic_Grade();		// the eye pass measures with the grade's exposure
	}
	// Eye adaptation: measured before the bloom, applied by the tone map (vk_eye_adapt.h).
	const bool adapt = Eye_Pass(cmd, scene, base_exposure);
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
	const float params[4] = { bloom != nullptr ? HdrBloomStrength / float(HDR_BLOOM_LEVELS) : 0.0f, HdrShoulder,
		base_exposure, filmic ? HDR_WHITE_BLEND : HDR_WHITE_BLEND_OLD };
	// balance.w: eye adaptation on (the grade's balance keeps w = 0, filmic off passes no balance).
	float balance[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	if (filmic) {
		std::copy(FilmicBalance, FilmicBalance + 3, balance);
	}
	balance[3] = adapt ? 1.0f : 0.0f;
	Hdr_Dispatch(cmd, TonemapPipeline, scene, PointClamp, bloom != nullptr ? bloom : &scene, HdrOutput, size, params,
		filmic ? FilmicGrade : nullptr, balance, nullptr, EyeState.Image != VK_NULL_HANDLE ? &EyeState : &scene,
		filmic ? Update_Level_Look() : nullptr);
	Copy_Image(cmd, HdrOutput, SceneColor);
	Barrier_All(cmd);
}

// Eye adaptation (vk_eye_adapt.h). The state image is made whenever HDR is on: the tone map names it either way.
bool Device::Create_Eye_Resources(void)
{
	EyeMaxFactor = Env_Float("OPENW3D_EYE_ADAPTATION_RANGE", EYE_MAX_FACTOR, 1.0f, 4.0f);
	EyeNightMaxFactor = Env_Float("OPENW3D_EYE_ADAPTATION_NIGHT_RANGE", EYE_NIGHT_MAX_FACTOR, 1.0f, 4.0f);
	EyeSpeed = Env_Float("OPENW3D_EYE_ADAPTATION_SPEED", 1.0f, 0.1f, 10.0f);
	EyeHaveTime = false;
	EyeCameraValid = false;
	EyeHistogramPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, hdr_eye_histogram_comp_spv, sizeof(hdr_eye_histogram_comp_spv));
	EyeAdaptPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, hdr_eye_adapt_comp_spv, sizeof(hdr_eye_adapt_comp_spv));
	// SAMPLED too: Create_Image makes the view only for sampled images.
	const bool images = Create_Image(EyeHistogram, VK_FORMAT_R32_UINT, EYE_BINS, 1, 1,
			VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT) &&
		Create_Image(EyeState, VK_FORMAT_R32G32B32A32_SFLOAT, 1, 1, 1,
			VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
	if (EyeHistogramPipeline == VK_NULL_HANDLE || EyeAdaptPipeline == VK_NULL_HANDLE || !images || EyeHistogram.View == VK_NULL_HANDLE ||
		EyeState.View == VK_NULL_HANDLE) {
		Log("Eye adaptation: not available (pipelines or images failed)%c", 10);
		Destroy_Eye_Resources();
		return false;
	}
	if (getenv("OPENW3D_EYE_ADAPTATION_LOG") != nullptr && atoi(getenv("OPENW3D_EYE_ADAPTATION_LOG")) != 0) {
		VkBufferCreateInfo info = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		info.size = 16;
		info.usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT;
		VmaAllocationCreateInfo alloc = {};
		alloc.usage = VMA_MEMORY_USAGE_AUTO;
		alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo result = {};
		if (vmaCreateBuffer(Allocator, &info, &alloc, &EyeLogBuffer, &EyeLogAllocation, &result) == VK_SUCCESS) {
			EyeLogMapped = result.pMappedData;
		}
	}
	Log("Eye adaptation: %s (range %.2fx..%.2fx, night up to %.2fx, key 2^%.2f, brighten %.2f s, darken %.2f s, speed x %.2f, window %.0f..%.0f %%)%c",
		Enhancement_Wanted(RhiEnhancement::EYE_ADAPTATION) ? "on" : "off", EYE_MIN_FACTOR, EyeMaxFactor, Eye_Max_Factor(EyeMaxFactor, true, EyeNightMaxFactor), EYE_KEY_LOG,
		EYE_BRIGHTEN_SECONDS, EYE_DARKEN_SECONDS, EyeSpeed, EYE_LOW_PERCENTILE * 100.0f, EYE_HIGH_PERCENTILE * 100.0f, 10);
	return true;
}

void Device::Destroy_Eye_Resources(void)
{
	for (VkPipeline *pipeline : { &EyeHistogramPipeline, &EyeAdaptPipeline }) {
		if (*pipeline != VK_NULL_HANDLE) {
			vkDestroyPipeline(Dev, *pipeline, nullptr);
			*pipeline = VK_NULL_HANDLE;
		}
	}
	Destroy_Image_Deferred(EyeHistogram);
	Destroy_Image_Deferred(EyeState);
	if (EyeLogBuffer != VK_NULL_HANDLE) {
		vmaDestroyBuffer(Allocator, EyeLogBuffer, EyeLogAllocation);
		EyeLogBuffer = VK_NULL_HANDLE;
		EyeLogAllocation = VK_NULL_HANDLE;
		EyeLogMapped = nullptr;
	}
}

// Histogram of the scene, then the exposure eased on the GPU. False: the tone map keeps the fixed exposure (option off, no
// world camera: menus and movies, or no resources).
bool Device::Eye_Pass(VkCommandBuffer cmd, GpuImage &scene, float exposure)
{
	const bool active = Eye_Adaptation_Active(Enhancement_Wanted(RhiEnhancement::EYE_ADAPTATION), HdrOn, HaveWorldCamera) &&
		EyeHistogramPipeline != VK_NULL_HANDLE && EyeAdaptPipeline != VK_NULL_HANDLE && EyeHistogram.Image != VK_NULL_HANDLE &&
		EyeState.Image != VK_NULL_HANDLE;
	if (!active) {
		EyeHaveTime = false;		// the next adapted frame starts at its target
		EyeCameraValid = false;
		return false;
	}
	if (!EyeHistogram.Initialized || !EyeState.Initialized) {
		Init_Layout(cmd, EyeHistogram);
		Init_Layout(cmd, EyeState);
		const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		const VkClearColorValue zero = {};
		vkCmdClearColorImage(cmd, EyeHistogram.Image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
		vkCmdClearColorImage(cmd, EyeState.Image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);	// valid = 0: take the target
		Barrier_All(cmd);
	}
	// Time step from game time (stops in a pause; the capture harness's fixed step), and camera cuts: take the target at once.
	bool cut = !EyeHaveTime;
	const float dt = EyeHaveTime ? Eye_Time_Step(EyeLastTime, FireTime, cut) : 0.0f;
	EyeLastTime = FireTime;
	EyeHaveTime = true;
	D3DMATRIX camera;
	if (Invert(WorldView, camera)) {
		const float eye[3] = { camera._41, camera._42, camera._43 }, forward[3] = { camera._31, camera._32, camera._33 };
		if (!EyeCameraValid || Eye_Take_Target(Camera_Cut(eye, forward, EyeCameraEye, EyeCameraForward), dt,
				Eye_Camera_Moved(eye, forward, EyeCameraEye, EyeCameraForward), GrassPlantAtOnce)) {
			cut = true;
		}
		std::copy(eye, eye + 3, EyeCameraEye);
		std::copy(forward, forward + 3, EyeCameraForward);
		EyeCameraValid = true;
	}
	const unsigned grid_w = (scene.Width + EYE_SAMPLE_STEP - 1) / EYE_SAMPLE_STEP, grid_h = (scene.Height + EYE_SAMPLE_STEP - 1) / EYE_SAMPLE_STEP;
	const VkDescriptorImageInfo scene_info = { PointClamp, scene.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo histogram_info = { VK_NULL_HANDLE, EyeHistogram.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo state_info = { VK_NULL_HANDLE, EyeState.View, VK_IMAGE_LAYOUT_GENERAL };
	{
		const VkWriteDescriptorSet writes[2] = {
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &scene_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &histogram_info, nullptr, nullptr },
		};
		const HdrConstants constants = {
			{ float(scene.Width), float(scene.Height), float(grid_w), float(grid_h) },
			{ exposure, EYE_LOG_MIN, EYE_LOG_MAX, float(EYE_SAMPLE_STEP) },
			{ float(EYE_CENTRE_WEIGHT), 0.0f, 0.0f, 0.0f },
			{ 0.0f, 0.0f, 0.0f, 0.0f },
		};
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, EyeHistogramPipeline);
		vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, 2, writes);
		vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
		vkCmdDispatch(cmd, (grid_w + 7) / 8, (grid_h + 7) / 8, 1);
		Barrier_All(cmd);
	}
	{
		const VkWriteDescriptorSet writes[2] = {
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &state_info, nullptr, nullptr },
			{ VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &histogram_info, nullptr, nullptr },
		};
		const HdrConstants constants = {
			{ EYE_LOG_MIN, EYE_LOG_MAX, 0.0f, 0.0f },
			{ dt, cut ? 1.0f : 0.0f, EyeSpeed, EYE_KEY_LOG },
			{ Eye_Factor_EV(EYE_MIN_FACTOR), Eye_Factor_EV(Eye_Max_Factor(EyeMaxFactor, WeatherValid && Weather.night, EyeNightMaxFactor)), EYE_BRIGHTEN_SECONDS, EYE_DARKEN_SECONDS },
			{ EYE_LOW_PERCENTILE, EYE_HIGH_PERCENTILE, 0.0f, 0.0f },
		};
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, EyeAdaptPipeline);
		vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, ComputeLayout, 0, 2, writes);
		vkCmdPushConstants(cmd, ComputeLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(constants), &constants);
		vkCmdDispatch(cmd, 1, 1, 1);
		EyeState.WrittenByGpu = true;
		Barrier_All(cmd);
	}
	// OPENW3D_EYE_ADAPTATION_LOG=1: the state of a frame or two ago (the copy below lands when this frame is done). Every 30
	// frames; in render captures every frame, as a view is only a few frames long.
	if (EyeLogMapped != nullptr) {
		if ((EyeLogFrame++ % (GrassPlantAtOnce ? 1 : 30)) == 0) {
			vmaInvalidateAllocation(Allocator, EyeLogAllocation, 0, VK_WHOLE_SIZE);
			float state[4];
			memcpy(state, EyeLogMapped, sizeof(state));
			Log("Eye adaptation: gain %.3f (EV %+.3f), target EV %+.3f, measured log2 mean %.3f (luminance %.4f), valid %.0f%c", std::exp2(state[0]),
				state[0], state[2], state[3], std::exp2(state[3]), state[1], 10);
		}
		VkBufferImageCopy region = {};
		region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
		region.imageExtent = { 1, 1, 1 };
		vkCmdCopyImageToBuffer(cmd, EyeState.Image, VK_IMAGE_LAYOUT_GENERAL, EyeLogBuffer, 1, &region);
		VkMemoryBarrier host = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &host, 0, nullptr, 0, nullptr);
		Barrier_All(cmd);
	}
	Invalidate_Bound_State();
	return true;
}

} // namespace vkrhi
