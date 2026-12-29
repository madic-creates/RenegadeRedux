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
** Ray traced volumetric fog / light scattering (rt_volumetric.comp).
**
** Two runs of one compute pass over the world image, before the upscaler (the march at half resolution, then
** a depth-aware upsample that applies it): per pixel the view
** ray is marched through a thin medium derived from the level's fog; each sample gathers the sun (one
** shadow ray: light shafts) and one of the level's lights from the light grid (one shadow ray: halos
** around lamps), with a Henyey-Greenstein phase. The result (scene x transmittance + in-scatter) is
** written straight into SceneColor (Rt_In_Place), else to RtOutput and copied over it. Between the two a resolve run blends the march into a history
** reprojected from the last frame (RtFogHistory, vk_volumetric_quality.h Fog_History_Weight; dropped after a camera cut,
** Fog_History_Reusable): the one lamp picked per
** stretch made halos noisy. With the history (default) or a temporal upscaler the march offset and the shadow ray noise
** change every frame; with neither they stay fixed (OPENW3D_VOLUMETRIC_TEMPORAL=0 turns the history off).
**
** Uses the RT pass machinery of vk_raytrace.cpp: RtLayout (push descriptors, set 1 = materials /
** textures / lights / light grid), Rt_Constants, Rt_Dispatch.
*/

#include "vk_device.h"
#include "rt_volumetric_comp.h"
#include "vk_volumetric_quality.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp
D3DMATRIX Multiply(const D3DMATRIX &a, const D3DMATRIX &b);	// vk_upscale.cpp


bool Device::Create_Volumetric_Pipeline(void)
{
	RtVolumetricPipeline = VK_NULL_HANDLE;
	if (RtLayout == VK_NULL_HANDLE) {
		return false;		// the RT pass layout is missing (no ray tracing)
	}
	auto env_float = [](const char *name, float value, float low, float high) {
		const char *text = getenv(name);
		return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
	};
	auto env_int = [](const char *name, int value, int low, int high) {
		const char *text = getenv(name);
		return text != nullptr ? std::min(std::max(atoi(text), low), high) : value;
	};
	// 1 low, 2 medium, 3 high (twice the shadow rays of medium), vk_volumetric_quality.h.
	const int quality = env_int("OPENW3D_VOLUMETRIC_QUALITY", VolumetricFogQuality, 1, 3);
	const VolumetricQuality level = Volumetric_Quality(quality);
	VolumetricTemporal = env_int("OPENW3D_VOLUMETRIC_TEMPORAL", 1, 0, 1) != 0;
	RtFogHistoryValid = false;
	// Fixed settings as specialization constants (rt_volumetric.comp ids 0..9 and 12..22).
	struct
	{
		int32_t steps;
		float sun_g;
		float light_g;
		float height_falloff;
		float sun_angle;
		int32_t rays;
		float near_ramp;
		float haze_share;
		float lamp_halo;
		float shaft_boost;
		float shaft_range;
		float history_alpha;
		float history_clip;
		float halo_radius;
		float shaft_cover_min;
		float shaft_lit_max;
		float shaft_eye_clear;
		float lamp_eye_far;
		float shaft_g;
		float shaft_gain;
		float shaft_enclosure;
	} data = {
		env_int("OPENW3D_VOLUMETRIC_STEPS", level.Steps, 4, 64),
		env_float("OPENW3D_VOLUMETRIC_SUN_G", FOG_SUN_G, -0.9f, 0.95f),
		env_float("OPENW3D_VOLUMETRIC_LIGHT_G", 0.2f, -0.9f, 0.95f),
		env_float("OPENW3D_VOLUMETRIC_HEIGHT_FALLOFF", 0.015f, 0.0f, 1.0f),
		RtSunAngle,
		env_int("OPENW3D_VOLUMETRIC_RAYS", level.Rays, 1, 64),
		env_float("OPENW3D_VOLUMETRIC_NEAR_RAMP", FOG_NEAR_RAMP_M, 0.0f, 500.0f),
		env_float("OPENW3D_VOLUMETRIC_HAZE_SHARE", FOG_HAZE_SHARE, 0.0f, 1.0f),
		env_float("OPENW3D_VOLUMETRIC_LAMP_HALO", FOG_LAMP_HALO_DENSITY, 0.0f, 2.0f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_BOOST", FOG_SHAFT_BOOST, 1.0f, 200.0f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_RANGE", FOG_SHAFT_RANGE_M, 1.0f, 500.0f),
		env_float("OPENW3D_VOLUMETRIC_HISTORY_ALPHA", FOG_HISTORY_ALPHA, 0.01f, 1.0f),
		env_float("OPENW3D_VOLUMETRIC_HISTORY_CLIP", FOG_HISTORY_CLIP, 0.5f, 100.0f),
		env_float("OPENW3D_VOLUMETRIC_HALO_RADIUS", FOG_LAMP_HALO_RADIUS_M, 0.5f, 100.0f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_COVER", FOG_SHAFT_COVER_MIN, 0.0f, 1.0f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_LIT", FOG_SHAFT_LIT_MAX, 0.0f, 1.0f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_CLEAR", FOG_SHAFT_EYE_CLEAR_M, 0.0f, 100.0f),
		env_float("OPENW3D_VOLUMETRIC_LAMP_EYE_FAR", FOG_LAMP_EYE_FAR, 0.0f, 20.0f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_G", FOG_SHAFT_G, -0.9f, 0.95f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_GAIN", FOG_SHAFT_GAIN, 0.0f, 20.0f),
		env_float("OPENW3D_VOLUMETRIC_SHAFT_ENCLOSURE", FOG_SHAFT_ENCLOSURE, 0.0f, 100.0f),
	};
	const VkSpecializationMapEntry entries[21] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 }, { 3, 12, 4 }, { 4, 16, 4 }, { 5, 20, 4 }, { 6, 24, 4 },
		{ 7, 28, 4 }, { 8, 32, 4 }, { 9, 36, 4 }, { 12, 40, 4 }, { 13, 44, 4 }, { 14, 48, 4 }, { 15, 52, 4 }, { 16, 56, 4 }, { 17, 60, 4 }, { 18, 64, 4 }, { 19, 68, 4 }, { 20, 72, 4 }, { 21, 76, 4 }, { 22, 80, 4 } };	// (10, 11: rt_tiles.glsl)
	const VkSpecializationInfo spec = { 21, entries, sizeof(data), &data };
	RtVolumetricPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_volumetric_comp_spv, sizeof(rt_volumetric_comp_spv), &spec);
	if (RtVolumetricPipeline == VK_NULL_HANDLE) {
		Log("RT: volumetric fog pipeline creation failed%c", 10);
		return false;
	}
	Log("RT: volumetric fog pipeline (quality %d: %d steps, %d x 2 rays, sun g %.2f, light g %.2f, height fall-off %.3f, near ramp %.0f m, "
		"haze share %.2f, lamp halo %.2f/m to %.1f m (seen from %.1f x out), shafts x %.0f to %.0f m under cover (sky %.2f, sunlit air <= %.2f, clear %.0f m at a sunlit eye, shaft g %.2f x %.1f, span %.1f x the enclosure), history %s alpha %.2f clip %.1f)%c", quality, data.steps,
		std::min(data.rays, data.steps), data.sun_g, data.light_g, data.height_falloff, data.near_ramp, data.haze_share, data.lamp_halo, data.halo_radius, data.lamp_eye_far,
		data.shaft_boost, data.shaft_range, data.shaft_cover_min, data.shaft_lit_max, data.shaft_eye_clear, data.shaft_g, data.shaft_gain, data.shaft_enclosure, VolumetricTemporal ? "on" : "off", data.history_alpha, data.history_clip, 10);
	return true;
}

void Device::Destroy_Volumetric_Pipeline(void)
{
	if (RtVolumetricPipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, RtVolumetricPipeline, nullptr);
		RtVolumetricPipeline = VK_NULL_HANDLE;
	}
}

// A fog history: one texel per half-resolution cell on the left, its view depth on the right (rt_volumetric.comp resolve_fog).
bool Device::Rt_Ensure_Fog_History(GpuImage &image)
{
	const unsigned width = (SceneColor.Width + 1) / 2 * 2, height = (SceneColor.Height + 1) / 2;
	if (image.Image != VK_NULL_HANDLE && image.Width == width && image.Height == height) {
		return true;
	}
	Destroy_Image_Deferred(image);
	RtFogHistoryValid = false;
	return Create_Image(image, VK_FORMAT_R16G16B16A16_SFLOAT, width, height, 1, VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
}

/*
** rt_volumetric   runs (sun.w = sun valid + 2 x run): 0 march -> RtFogHalf; 2 / 3 resolve with / without a history ->
**                 RtFogHistory; 1 upsample + composite -> the world image (in place, else RtOutput and a copy).
** params: x = extinction per metre, y = in-scatter strength, z = fog colour (raw D3DCOLOR bits),
**         w = max march distance (sky pixels march this far; surfaces beyond it are clamped).
** Resolve: inverse_vp = this frame's clip -> last frame's clip, params = column 4 of this frame's inverse view-projection
**          (1 / view depth from a clip position).
*/
void Device::Rt_Volumetric_Pass(VkCommandBuffer cmd)
{
	if (!VolumetricOn || RtVolumetricPipeline == VK_NULL_HANDLE || VolumetricDensity <= 0.0f || VolumetricMaxDistance <= 0.0f) {
		return;
	}
	RtPassConstants constants;
	if (!Rt_Ensure_Image(RtOutput) || !Rt_Ensure_Half_Image(RtFogHalf) || !Rt_Constants(constants)) {
		return;
	}
	Init_Layout(cmd, RtOutput);
	Init_Layout(cmd, RtFogHalf);
	const bool history = VolumetricTemporal && Rt_Ensure_Fog_History(RtFogHistory[0]) && Rt_Ensure_Fog_History(RtFogHistory[1]);
	if (history) {
		Init_Layout(cmd, RtFogHistory[0]);
		Init_Layout(cmd, RtFogHistory[1]);
	}
	// March offset / shadow ray noise: a new pattern each frame for the history or the upscaler to average.
	constants.eye[3] = history || Temporal_Active() ? float(RtFrameCounter & 1023) : 0.0f;
	constants.sun[3] = SunValid ? 1.0f : 0.0f;
	constants.params[0] = VolumetricDensity;
	constants.params[1] = VolumetricStrength;
	memcpy(&constants.params[2], &VolumetricFogColor, 4);		// raw D3DCOLOR bits
	constants.params[3] = VolumetricMaxDistance;
	// The march at half resolution each way, then the upsample onto the world image.
	Rt_Dispatch(cmd, RtVolumetricPipeline, &constants, RtFogHalf, SceneColor, SceneColor);
	Rt_Mark(cmd, "fog march", true);		// profile level 2: the rest of "fog" is the resolve, the upsample and the copy
	GpuImage *fog = &RtFogHalf;
	if (history) {
		const unsigned previous = RtFogHistoryIndex;
		RtFogHistoryIndex ^= 1;
		const bool reuse = Fog_History_Reusable(RtFogHistoryValid, RtFogHistoryFrame, RtFrameCounter, RtFogHistoryCuts, RtCameraCuts);
		RtPassConstants resolve = constants;
		const D3DMATRIX &inverse = constants.inverse_vp;
		resolve.inverse_vp = Multiply(inverse, reuse ? RtFogPreviousVp : WorldViewProjection);
		resolve.params[0] = inverse._14;
		resolve.params[1] = inverse._24;
		resolve.params[2] = inverse._34;
		resolve.params[3] = inverse._44;
		resolve.sun[3] += reuse ? 4.0f : 6.0f;
		Rt_Dispatch(cmd, RtVolumetricPipeline, &resolve, RtFogHistory[RtFogHistoryIndex], RtFogHistory[previous], RtFogHalf);
		fog = &RtFogHistory[RtFogHistoryIndex];
		RtFogHistoryValid = true;
		RtFogHistoryFrame = RtFrameCounter;
		RtFogHistoryCuts = RtCameraCuts;
		RtFogPreviousVp = WorldViewProjection;
		Rt_Mark(cmd, "fog resolve", true);
	} else {
		RtFogHistoryValid = false;
	}
	constants.sun[3] += 2.0f;
	// The upsample reads the world image only at the pixel it writes: straight into it where it is a storage image.
	if (Rt_In_Place()) {
		Rt_Dispatch(cmd, RtVolumetricPipeline, &constants, SceneColor, SceneColor, *fog);
	} else {
		Rt_Dispatch(cmd, RtVolumetricPipeline, &constants, RtOutput, SceneColor, *fog);
		Copy_Image(cmd, RtOutput, SceneColor);
		Barrier_All(cmd);
	}
	VolumetricInFrame = true;		// the aerial haze stays off this frame (vk_haze.cpp)
}

/*
** The medium from this frame's world fog (Renegade uses linear fog: start / end in metres). Thin: about
** 26% extinction at the fog's end, so the FFP fog still does most of the fading and the pass mostly adds
** light (shafts, lamp halos). Without fog: a faint untinted haze.
*/
void Device::Update_Volumetric_Medium(void)
{
	static const float haze = getenv("OPENW3D_VOLUMETRIC_DENSITY") ? float(atof(getenv("OPENW3D_VOLUMETRIC_DENSITY"))) : 0.003f;
	static const float scale = getenv("OPENW3D_VOLUMETRIC_SCALE") ? std::max(float(atof(getenv("OPENW3D_VOLUMETRIC_SCALE"))), 0.0f) : 2.0f;
	if (RtFogValid && RtFogEnd > RtFogStart && RtFogEnd > 1.0f) {
		VolumetricDensity = std::min(std::max(0.3f * scale / RtFogEnd, 0.0005f), 0.2f);
		VolumetricMaxDistance = std::min(RtFogEnd, 500.0f);
		VolumetricFogColor = RtFogColor;
	} else {
		VolumetricDensity = haze * scale;
		VolumetricMaxDistance = 250.0f;
		VolumetricFogColor = 0;
	}
	// OPENW3D_RT_LIGHTS_DUMP (vk_raytrace.cpp): the medium and the sun each time they change, a few times.
	static const bool dump = getenv("OPENW3D_RT_LIGHTS_DUMP") != nullptr;
	static float last[3] = { -1.0f, -1.0f, -1.0f };
	static unsigned dumps = 0;
	if (dump && dumps < 8 && (last[0] != VolumetricDensity || last[1] != VolumetricMaxDistance || last[2] != SunDirection[2])) {
		++dumps;
		last[0] = VolumetricDensity;
		last[1] = VolumetricMaxDistance;
		last[2] = SunDirection[2];
		Log("RT fog medium: fog %d %.0f..%.0f m colour %08x, density %.4f/m to %.0f m, strength %.2f, sun %d %.2f %.2f %.2f colour %.2f %.2f %.2f%c",
			int(RtFogValid), RtFogStart, RtFogEnd, unsigned(RtFogColor), VolumetricDensity, VolumetricMaxDistance, VolumetricStrength, int(SunValid),
			SunDirection[0], SunDirection[1], SunDirection[2], SunColor[0], SunColor[1], SunColor[2], 10);
	}
}

} // namespace vkrhi
