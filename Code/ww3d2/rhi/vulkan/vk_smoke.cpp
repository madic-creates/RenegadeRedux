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
** Volumetric smoke (rt_smoke.comp, RhiEnhancement::VOLUMETRIC_SMOKE / OPENW3D_SMOKE).
**
** The engine hands the alpha-blended particles of smoke and dust emitters of the world camera to
** AddVolumeParticles instead of drawing their sprites (pointgr.cpp asks WantsVolumeParticles first).
** At the end of the world pass (before the volumetric fog) they are written to this frame slot's
** particle buffer and rendered as a participating medium: a prepass lights each particle (sun shadow
** rays, plume self-shadowing, sky, lamps, flashes), then the main pass marches every pixel's view ray
** through the particles it meets and composites over the world image: into RtOutput, then back to SceneColor, only the
** 8 x 8 tiles it changed when the world image is a storage image (vk_smoke_tiles.h), else the whole image.
*/

#include "vk_device.h"
#include "rt_smoke_comp.h"
#include "vk_blue_noise.h"
#include "vk_smoke_flash.h"
#include "vk_smoke_half.h"
#include "vk_smoke_tiles.h"
#include "vk_smoke_sun.h"
#include "vk_smoke_time.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);	// vk_upscale.cpp

namespace {

const uint32_t SMOKE_MAX_PARTICLES = 1024;	// rt_smoke.comp MAX_PARTICLES
const size_t SMOKE_HEADER = 80 + BLUE_NOISE_WORDS * 4;	// info, ambient, shape, fire, flash, blue noise tile
const size_t SMOKE_PARTICLE = 80;		// rt_smoke.comp SmokeParticle

float Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

}

bool Device::Create_Smoke_Pipeline(void)
{
	RtSmokePipeline = VK_NULL_HANDLE;
	if (RtLayout == VK_NULL_HANDLE) {
		return false;
	}
	const char *steps_text = getenv("OPENW3D_SMOKE_STEPS");
	const int32_t steps = steps_text != nullptr ? std::min(std::max(atoi(steps_text), 4), 96) : 32;
	const char *debug_text = getenv("OPENW3D_SMOKE_DEBUG");
	// OPENW3D_SMOKE_TILE_CULL=0: every pixel tests every particle again (the march's result is the same either way).
	const char *cull_text = getenv("OPENW3D_SMOKE_TILE_CULL");
	// OPENW3D_SMOKE_JITTER=0: the old interleaved gradient noise march offset instead of the blue noise tile (comparison).
	const char *jitter_text = getenv("OPENW3D_SMOKE_JITTER");
	const int32_t data[5] = { steps, debug_text != nullptr ? atoi(debug_text) : 0, FireOn ? 1 : 0, cull_text != nullptr ? atoi(cull_text) : 1,
		jitter_text != nullptr && atoi(jitter_text) == 0 ? 0 : 1 };
	const VkSpecializationMapEntry entries[5] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 }, { 3, 12, 4 }, { 4, 16, 4 } };
	const VkSpecializationInfo spec = { 5, entries, sizeof(data), data };
	RtSmokePipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_smoke_comp_spv, sizeof(rt_smoke_comp_spv), &spec);
	if (RtSmokePipeline == VK_NULL_HANDLE) {
		Log("RT: volumetric smoke pipeline creation failed%c", 10);
		return false;
	}
	SmokeDensity = Env_Float("OPENW3D_SMOKE_DENSITY", SmokeDensity, 0.1f, 10.0f);
	SmokeAlbedo = Env_Float("OPENW3D_SMOKE_ALBEDO", SmokeAlbedo, 0.1f, 2.0f);
	SmokeSunG = Env_Float("OPENW3D_SMOKE_SUN_G", SmokeSunG, -0.9f, 0.95f);
	SmokeNoiseScale = Env_Float("OPENW3D_SMOKE_NOISE_SCALE", SmokeNoiseScale, 0.05f, 8.0f);
	SmokeCoverage = Env_Float("OPENW3D_SMOKE_COVERAGE", SmokeCoverage, 0.1f, 20.0f);
	SmokeErosion = Env_Float("OPENW3D_SMOKE_EROSION", SmokeErosion, 0.0f, 1.5f);
	SmokeContrast = Env_Float("OPENW3D_SMOKE_CONTRAST", SmokeContrast, 0.0f, 1.0f);
	SmokeFlashShadow = Smoke_Flash_Shadow(getenv("OPENW3D_SMOKE_FLASH_SHADOW"));
	SmokeFlashShadowDay = Smoke_Flash_Shadow_Day(getenv("OPENW3D_SMOKE_FLASH_SHADOW_DAY"));
	SmokeSunDepth = Smoke_Sun_Depth(getenv("OPENW3D_SMOKE_SUN_DEPTH"));
	SmokeSunSide = Smoke_Sun_Side_Strength(getenv("OPENW3D_SMOKE_SUN_SIDE"));
	Log("RT: volumetric smoke pipeline (%d steps, density %.2f, albedo %.2f, flash shadow %.2f, by day %.2f, sun depth %.2f, sun side %.2f)%c", steps, SmokeDensity,
		SmokeAlbedo, SmokeFlashShadow, SmokeFlashShadowDay, SmokeSunDepth, SmokeSunSide, 10);
	return true;
}

void Device::Destroy_Smoke_Pipeline(void)
{
	if (RtSmokePipeline != VK_NULL_HANDLE) {
		vkDestroyPipeline(Dev, RtSmokePipeline, nullptr);
		RtSmokePipeline = VK_NULL_HANDLE;
	}
	RtSmokeParticles.clear();
}

bool Device::WantsVolumeParticles(const D3DMATRIX &view) const
{
	return SmokeOn && RtEnabled && RtSmokePipeline != VK_NULL_HANDLE && !RtWorldEnded && World_Redirect() && HaveWorldCamera &&
		SceneDepth.Image != VK_NULL_HANDLE && memcmp(&view, &WorldView, sizeof(D3DMATRIX)) == 0;
}

void Device::AddVolumeParticles(RhiBaseTexture * /*texture*/, UINT count, const RhiVolumeParticle *particles)
{
	// OPENW3D_SMOKE_MAX_PARTICLES: a lower cap per frame (measuring the pass against the particle count).
	static const size_t cap = getenv("OPENW3D_SMOKE_MAX_PARTICLES") != nullptr ?
		size_t(std::min(std::max(atoi(getenv("OPENW3D_SMOKE_MAX_PARTICLES")), 1), int(SMOKE_MAX_PARTICLES))) : SMOKE_MAX_PARTICLES;
	for (UINT i = 0; i < count && RtSmokeParticles.size() < cap; ++i) {
		RtSmokeParticles.push_back(particles[i]);
	}
}

/*
** Whether the march runs at half resolution (rt_smoke.comp modes 1/2): fire that fills the view, or smoke that covers
** much of the screen (vk_smoke_half.h). OPENW3D_FIRE_HALF=0 never, 1 always; OPENW3D_SMOKE_HALF_COVERAGE: the smoke
** threshold (summed screen share of the particles), 0 = only the fire trigger.
*/
bool Device::Smoke_Half_Resolution(const float *eye, float &fire, float &smoke)
{
	fire = smoke = 0.0f;
	static const char *half_text = getenv("OPENW3D_FIRE_HALF");
	if (half_text != nullptr) {
		return atoi(half_text) != 0;
	}
	static const SmokeHalfParams params = [] {
		SmokeHalfParams p;
		const char *text = getenv("OPENW3D_SMOKE_HALF_COVERAGE");
		if (text != nullptr) {
			p.smoke_on = std::min(std::max(float(atof(text)), 0.0f), 100.0f);
			p.smoke_off = 0.7f * p.smoke_on;
		}
		return p;
	}();
	const float scale = 0.785f * std::fabs(WorldProjection.m[0][0] * WorldProjection.m[1][1]);		// of the picture's area
	// View space (row vectors); the projection's w is the distance ahead (m34 = -1 here: the camera looks down -z).
	const D3DMATRIX &v = WorldView;
	const float forward = WorldProjection.m[2][3] < 0.0f ? -1.0f : 1.0f;
	for (const RhiVolumeParticle &p : RtSmokeParticles) {
		const float d[3] = { p.Position[0] - eye[0], p.Position[1] - eye[1], p.Position[2] - eye[2] };
		if (p.Fire > 0.5f && p.Fire < 3.5f) {
			fire += Smoke_Screen_Share(p.Radius, d[0] * d[0] + d[1] * d[1] + d[2] * d[2], scale);
		}
		const float *x = p.Position;
		const float view_x = x[0] * v.m[0][0] + x[1] * v.m[1][0] + x[2] * v.m[2][0] + v.m[3][0];
		const float view_y = x[0] * v.m[0][1] + x[1] * v.m[1][1] + x[2] * v.m[2][1] + v.m[3][1];
		const float view_z = x[0] * v.m[0][2] + x[1] * v.m[1][2] + x[2] * v.m[2][2] + v.m[3][2];
		smoke = Smoke_Union(smoke, Smoke_View_Share(view_x, view_y, forward * view_z, p.Radius, WorldProjection.m[0][0], WorldProjection.m[1][1]));
	}
	SmokeHalf = Smoke_Half_Decide(SmokeHalf, fire, smoke, params);
	return SmokeHalf;
}

/*
** prepass (params.x = -count), then the march (params.x = count); params.zw = the buffer's address.
*/
void Device::Rt_Smoke_Pass(VkCommandBuffer cmd)
{
	if (RtSmokeParticles.empty() || RtSmokePipeline == VK_NULL_HANDLE) {
		RtSmokeParticles.clear();
		SmokeHalf = false;
		return;
	}
	RtFrameData &frame = RtFrames[FrameIndex];
	const size_t bytes = SMOKE_HEADER + SMOKE_MAX_PARTICLES * SMOKE_PARTICLE;
	if (frame.Smoke.Buffer == VK_NULL_HANDLE) {
		Rt_Create_Buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, 16, frame.Smoke);
		if (frame.Smoke.Mapped != nullptr) {
			// The march offset's blue noise tile after the header's five vec4 (rt_smoke.comp SmokeRef blue[]); it never changes.
			Blue_Noise_Pack(Blue_Noise_Tile(), reinterpret_cast<uint32_t *>(frame.Smoke.Mapped + 80));
		}
	}
	RtPassConstants constants;
	if (frame.Smoke.Mapped == nullptr || !Rt_Ensure_Image(RtOutput) || !Rt_Constants(constants)) {
		RtSmokeParticles.clear();
		return;
	}
	const uint32_t count = uint32_t(RtSmokeParticles.size());
	float *header = reinterpret_cast<float *>(frame.Smoke.Mapped);
	header[0] = Smoke_Noise_Time(FireTime);		// game time: repeatable, stops in a pause (vk_smoke_time.h)
	header[1] = SmokeDensity;
	header[2] = SmokeAlbedo;
	header[3] = SmokeSunG;
	const DWORD ambient = RtGlobalAmbient;
	header[4] = float((ambient >> 16) & 0xFF) / 255.0f;
	header[5] = float((ambient >> 8) & 0xFF) / 255.0f;
	header[6] = float(ambient & 0xFF) / 255.0f;
	header[7] = SmokeFlashShadow;		// rt_smoke.comp ambient.w: occlusion of blast light by the plume
	header[8] = SmokeNoiseScale;
	header[9] = SmokeCoverage;
	header[10] = SmokeErosion;
	header[11] = SmokeContrast;
	header[12] = FireTime;
	header[13] = FireShimmer;
	const uint32_t noise[2] = { uint32_t(FireNoise.Address), uint32_t(FireNoise.Address >> 32) };
	memcpy(header + 14, noise, sizeof(noise));
	header[16] = SmokeFlashShadowDay;	// rt_smoke.comp flash.x: share of the blast light's occlusion by day
	header[17] = SMOKE_FLASH_DAY_RIM;	// rt_smoke.comp flash.y: the share a cloud's rim keeps by day (0.3 at night)
	header[18] = SmokeSunDepth;		// rt_smoke.comp flash.z: falloff of the sun into a deep cloud
	header[19] = SmokeSunSide;		// rt_smoke.comp flash.w: light and dark side of the billows by day
	float *out = reinterpret_cast<float *>(frame.Smoke.Mapped + SMOKE_HEADER);
	for (const RhiVolumeParticle &p : RtSmokeParticles) {
		memcpy(out + 0, p.Position, 12);
		out[3] = p.Radius;
		memcpy(out + 4, p.Color, 16);
		memset(out + 8, 0, 32);		// written by the prepass
		out[15] = p.Glow;			// kept by the prepass (shaded near a blast: rt_smoke.comp)
		if (p.Fire > 0.5f && p.Fire < 3.5f) {
			FireParticles = count;
		}
		out[16] = p.Fire;
		out[17] = p.Seed;
		out[18] = p.Scale;
		out[19] = p.Clean;
		out += SMOKE_PARTICLE / sizeof(float);
	}
	vmaFlushAllocation(Allocator, frame.Smoke.Allocation, 0, VK_WHOLE_SIZE);
	float fire_share = 0.0f, smoke_share = 0.0f;
	const bool half = Smoke_Half_Resolution(constants.eye, fire_share, smoke_share);
	static const bool log_smoke = getenv("OPENW3D_RT_LOG") != nullptr;
	if (log_smoke && (SmokeFrames % 30) == 0) {
		float alpha = 0.0f, radius = 0.0f, luma = 0.0f;
		for (const RhiVolumeParticle &p : RtSmokeParticles) {
			alpha += p.Color[3];
			radius += p.Radius;
			luma += 0.3f * p.Color[0] + 0.59f * p.Color[1] + 0.11f * p.Color[2];
		}
		const float n = float(count);
		Log("RT: volumetric smoke, %u particles (mean opacity %.2f, radius %.2f m, colour %.2f) at %.1f %.1f %.1f, screen share %.2f (fire %.2f), %s resolution%c",
			count, alpha / n, radius / n, luma / n, RtSmokeParticles[0].Position[0], RtSmokeParticles[0].Position[1], RtSmokeParticles[0].Position[2],
			smoke_share, fire_share, half ? "half" : "full", 10);
	}
	RtSmokeParticles.clear();

	// OPENW3D_SMOKE_TILE_COPY=0: the march writes every pixel and the whole image is copied back (comparison).
	static const char *tile_copy_text = getenv("OPENW3D_SMOKE_TILE_COPY");
	const bool tile_copy = Smoke_Tile_Copy(Rt_In_Place(), RtTiles.Buffer != VK_NULL_HANDLE && RtCopySmokeTiles != VK_NULL_HANDLE, tile_copy_text);
	if (tile_copy) {
		// The list's indirect dispatch (empty) and the room per list (rt_pixel reads it from the first list; the surface
		// pass, which also writes it, does not run every frame).
		const uint32_t args[4] = { 0, 1, 1, RtTilesRoom };
		vkCmdUpdateBuffer(cmd, RtTiles.Buffer, 12, 4, &RtTilesRoom);
		vkCmdUpdateBuffer(cmd, RtTiles.Buffer, VkDeviceSize(RT_TILES_SMOKE) * 16, sizeof(args), args);
		Barrier_All(cmd);
	}
	Init_Layout(cmd, RtOutput);
	constants.eye[3] = Temporal_Active() ? float(RtFrameCounter & 1023) : 0.0f;
	constants.sun[3] = SunValid ? 1.0f : 0.0f;
	const uint32_t address[2] = { uint32_t(frame.Smoke.Address), uint32_t(frame.Smoke.Address >> 32) };
	memcpy(&constants.params[2], address, 8);
	constants.params[0] = -float(count);
	constants.params[1] = 0.0f;
	Rt_Dispatch(cmd, RtSmokePipeline, &constants, RtOutput, SceneColor, SceneColor);
	Rt_Mark(cmd, "smoke prepass", true);		// profile level 2 steps; the rest of "smoke+fire" is the sparks
	constants.params[0] = float(count);
	if (half && Rt_Ensure_Half_Image(RtFogHalf)) {
		Init_Layout(cmd, RtFogHalf);
		constants.params[1] = 1.0f;
		Rt_Dispatch(cmd, RtSmokePipeline, &constants, RtFogHalf, SceneColor, SceneColor);
		constants.params[1] = Smoke_March_Mode(2, tile_copy);
		Rt_Dispatch(cmd, RtSmokePipeline, &constants, RtOutput, SceneColor, RtFogHalf);
	} else {
		constants.params[1] = Smoke_March_Mode(0, tile_copy);
		Rt_Dispatch(cmd, RtSmokePipeline, &constants, RtOutput, SceneColor, SceneColor);
	}
	Rt_Mark(cmd, "smoke march", true);
	if (tile_copy) {
		Rt_Dispatch(cmd, RtCopySmokeTiles, &constants, SceneColor, RtOutput, RtOutput, nullptr, RT_TILES_SMOKE);
	} else {
		Copy_Image(cmd, RtOutput, SceneColor);
		Barrier_All(cmd);
	}
	Rt_Mark(cmd, "smoke copy", true);
	++SmokeFrames;
}

} // namespace vkrhi
