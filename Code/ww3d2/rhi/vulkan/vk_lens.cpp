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
** Lens: vignette and film grain (RhiEnhancement::LENS, --lens, default off; OPENW3D_LENS=0/1 overrides it). vk_filmic.h
** has the CPU reference and the constants, docs/RHI_DESIGN.md "Vignette and film grain" the design.
**
** The very last step of Post_Process, after the sharpening: on the finished world image at the output resolution
** (with a temporal upscaler; without one and a render scale below 100 % at the render resolution before the blit),
** before the HUD, so HUD and text get neither. Grain new every frame would be averaged away by DLSS / FSR / TAAU if it
** were added before them, and CAS would sharpen it, which is why this is not part of the tone map pass. Only with HDR
** on (Lens_Active): the LDR picture stays exactly as before. Read every frame: the option applies at once.
** OPENW3D_LENS_STRENGTH=<0..2> scales vignette and grain together (1 = the constants of vk_filmic.h).
*/

#include "vk_device.h"
#include "vk_filmic.h"

#include "lens_comp.h"

#include <algorithm>
#include <cstdlib>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp

namespace {

bool Lens_On(void)
{
	static const char *forced = getenv("OPENW3D_LENS");
	if (forced != nullptr) {
		return atoi(forced) != 0;
	}
	return Rhi_Get_Enhancement(RhiEnhancement::LENS);
}

float Lens_Strength(void)
{
	static const float strength = getenv("OPENW3D_LENS_STRENGTH") != nullptr ?
		std::min(std::max(float(atof(getenv("OPENW3D_LENS_STRENGTH"))), 0.0f), 2.0f) : 1.0f;
	return strength;
}

} // namespace

// Called by Create_Post_Resources (RGBA16F storage checked there).
void Device::Create_Lens_Resources(void)
{
	LensPipeline = Rt_Compute_Pipeline(Dev, ComputeLayout, lens_comp_spv, sizeof(lens_comp_spv));
	if (LensPipeline == VK_NULL_HANDLE) {
		Log("Lens: pipeline creation failed%c", 10);
	}
}

void Device::Destroy_Lens_Resources(void)
{
	if (LensPipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, LensPipeline, nullptr);
		LensPipeline = VK_NULL_HANDLE;
	}
	Destroy_Image_Deferred(LensOutput);
}

GpuImage &Device::Lens_Pass(VkCommandBuffer cmd, GpuImage &input)
{
	if (LensPipeline == VK_NULL_HANDLE || input.Image == VK_NULL_HANDLE || !Lens_Active(HdrOn, Lens_On())) {
		return input;
	}
	const float strength = Lens_Strength();
	if (strength <= 0.0f || !Hdr_Ensure(LensOutput, input.Width, input.Height)) {
		return input;
	}
	Barrier_All(cmd);
	Rt_Mark(cmd, "resolve+upscale");	// OPENW3D_RT_PROFILE: as vk_sharpen.cpp (after it, about nothing), so "lens" is this pass alone
	const float size[4] = { float(input.Width), float(input.Height), float(FrameNumber % 65536u), 0.0f };
	const float params[4] = { strength, GRAIN_AMPLITUDE * strength, 0.0f, 0.0f };
	Hdr_Dispatch(cmd, LensPipeline, input, PointClamp, nullptr, LensOutput, size, params, nullptr, nullptr);
	Rt_Mark(cmd, "lens");

	static unsigned logged = 0;
	if (logged < 2) {	// first frames only
		++logged;
		Log("lens: vignette to %.2f at the corners, grain %.3f, %ux%u%c", 1.0f - (1.0f - VIGNETTE_CORNER) * strength,
			GRAIN_AMPLITUDE * strength, input.Width, input.Height, 10);
	}
	return LensOutput;
}

} // namespace vkrhi
