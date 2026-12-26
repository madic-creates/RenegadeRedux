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
** Sharpening (RhiEnhancement::SHARPEN, --sharpen, default on; OPENW3D_SHARPEN=0/1 overrides it). vk_sharpen.h has the
** CPU reference and the defaults, docs/RHI_DESIGN.md "Sharpening: Clarity and CAS" the design.
**
** The last step of Post_Process: on the finished world image at the output resolution, after the HDR tone map
** (the image is display-referred 0..1 with HDR on or off), after the upscaler (TAAU / DLSS / FSR) and after depth of
** field / motion blur, before the HUD, so text and HUD are not sharpened. Without a temporal upscaler and with a
** render scale below 100 % it runs at the render resolution before the bilinear blit to the back buffer.
**   1. sharpen_blur.comp twice: half-resolution luma, wide Gaussian, horizontal then vertical.
**   2. sharpen.comp: Clarity (Hard Light local contrast) and CAS in one full-resolution pass.
** Strengths in percent (SharpenStrength = CAS, ClarityStrength; OPENW3D_SHARPEN_STRENGTH / OPENW3D_CLARITY_STRENGTH)
** are read every frame, like the on/off switch: options apply at once, nothing is rebuilt. Under FSR with
** OPENW3D_FSR_SHARPNESS set, FSR's RCAS already sharpens and CAS is skipped (Clarity still runs).
** OPENW3D_SHARPEN_SPLIT=<0..1>: the part of the image left of that fraction of the width stays unsharpened (a side by
** side in one frame).
*/

#include "vk_device.h"
#include "vk_fsr.h"
#include "vk_sharpen.h"

#include "sharpen_blur_comp.h"
#include "sharpen_comp.h"

#include <algorithm>
#include <cstdlib>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp

namespace {

// Percent setting, or the environment variable when set (0..100).
int Percent_Setting(int option, const char *env)
{
	if (const char *text = getenv(env)) {
		return std::min(std::max(atoi(text), 0), 100);
	}
	return std::min(std::max(option, 0), 100);
}

bool Sharpen_On(void)
{
	static const char *forced = getenv("OPENW3D_SHARPEN");
	if (forced != nullptr) {
		return atoi(forced) != 0;
	}
	return Rhi_Get_Enhancement(RhiEnhancement::SHARPEN);
}

} // namespace

// Called by Create_Post_Resources (RGBA16F storage checked there).
void Device::Create_Sharpen_Resources(void)
{
	SharpenBlurPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, sharpen_blur_comp_spv, sizeof(sharpen_blur_comp_spv));
	SharpenPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, sharpen_comp_spv, sizeof(sharpen_comp_spv));
	if (SharpenBlurPipeline == VK_NULL_HANDLE || SharpenPipeline == VK_NULL_HANDLE) {
		Log("Sharpening: pipeline creation failed%c", 10);
		Destroy_Sharpen_Resources();
	}
}

void Device::Destroy_Sharpen_Resources(void)
{
	for (VkPipeline *pipeline : { &SharpenBlurPipeline, &SharpenPipeline }) {
		if (*pipeline != VK_NULL_HANDLE) {
			vkDestroyPipeline(Dev, *pipeline, nullptr);
			*pipeline = VK_NULL_HANDLE;
		}
	}
	for (GpuImage *image : { &SharpenBlur[0], &SharpenBlur[1], &SharpenOutput }) {
		Destroy_Image_Deferred(*image);
	}
}

GpuImage &Device::Sharpen_Pass(VkCommandBuffer cmd, GpuImage &input, bool temporal)
{
	if (SharpenPipeline == VK_NULL_HANDLE || input.Image == VK_NULL_HANDLE || !Sharpen_On()) {
		return input;
	}
	const float clarity = Sharpen_Percent(Percent_Setting(Rhi_Get_Clarity_Strength(), "OPENW3D_CLARITY_STRENGTH"));
	const int cas_percent = Percent_Setting(Rhi_Get_Sharpen_Strength(), "OPENW3D_SHARPEN_STRENGTH");
	static const bool fsr_sharpening = getenv("OPENW3D_FSR_SHARPNESS") != nullptr;
	const bool fsr = temporal && Rhi_Get_Upscaler() == RhiUpscaler::FSR && Fsr_Available();
	const bool cas = Sharpen_Cas_Runs(cas_percent > 0, fsr, fsr_sharpening);
	if (clarity <= 0.0f && !cas) {
		return input;
	}
	const unsigned width = input.Width, height = input.Height;
	const unsigned half_w = std::max(1u, (width + 1) / 2), half_h = std::max(1u, (height + 1) / 2);
	if (!Hdr_Ensure(SharpenOutput, width, height) || (clarity > 0.0f &&
		(!Hdr_Ensure(SharpenBlur[0], half_w, half_h) || !Hdr_Ensure(SharpenBlur[1], half_w, half_h)))) {
		return input;
	}
	Barrier_All(cmd);
	Rt_Mark(cmd, "resolve+upscale");	// OPENW3D_RT_PROFILE: everything since the last mark, so "sharpen" is this pass alone

	if (clarity > 0.0f) {
		const float size[4] = { float(half_w), float(half_h), 0.0f, 0.0f };
		const float horizontal[4] = { 0.0f, CLARITY_OFFSET, 0.0f, 0.0f };
		const float vertical[4] = { 1.0f, CLARITY_OFFSET, 0.0f, 0.0f };
		Hdr_Dispatch(cmd, SharpenBlurPipeline, input, LinearClamp, nullptr, SharpenBlur[0], size, horizontal, nullptr, nullptr);
		Hdr_Dispatch(cmd, SharpenBlurPipeline, SharpenBlur[0], LinearClamp, nullptr, SharpenBlur[1], size, vertical, nullptr, nullptr);
	}
	static const float split = getenv("OPENW3D_SHARPEN_SPLIT") != nullptr ?
		std::min(std::max(float(atof(getenv("OPENW3D_SHARPEN_SPLIT"))), 0.0f), 1.0f) : 0.0f;
	const float size[4] = { float(width), float(height), 0.0f, 0.0f };
	const float params[4] = { clarity, Sharpen_Percent(cas_percent), cas ? 1.0f : 0.0f, split * float(width) };
	// Without Clarity the blur binding still needs a valid image: the input (never read, strength 0).
	GpuImage &blurred = clarity > 0.0f ? SharpenBlur[1] : input;
	Hdr_Dispatch(cmd, SharpenPipeline, input, PointClamp, &blurred, SharpenOutput, size, params, nullptr, nullptr);
	Rt_Mark(cmd, "sharpen");

	static unsigned logged = 0;
	if (logged < 2) {	// first frames only: which path runs
		++logged;
		Log("sharpen: clarity %.2f cas %d%% (%s) %ux%u%s%c", clarity, cas_percent, cas ? "on" : "off", width, height,
			fsr && fsr_sharpening ? ", FSR sharpens" : "", 10);
	}
	return SharpenOutput;
}

} // namespace vkrhi
