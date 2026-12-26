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
** Live graphics options (docs/specs/live-graphics-options.md): when the options screen closes, the game calls
** RhiDevice::ApplyOptions between frames. The device compares the current option values with those its resources
** were made for (AppliedOptions), waits for the GPU and re-runs only the Destroy_* / Create_* pairs of the affected
** resource groups (Live_Rebuild_Set, rhi_live_options.h), then re-reads the cached flags.
*/

#include "vk_device.h"
#include "vk_clouds.h"

#include <chrono>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

namespace {

// Group rebuild functions: true on success. On false the group's feature is switched off (Rhi_Set_Enhancement or the
// upscaler TAAU), its resources destroyed, and the flags re-read. Groups without one are not live yet.
using GroupRebuild = bool (Device::*)(RhiApplyResult &result);

struct GroupEntry
{
	uint32_t group;
	GroupRebuild rebuild;
};

static_assert(int(RhiEnhancement::COUNT) <= 32, "Enhancement_Bit masks hold every RhiEnhancement");

// In dependency order: CLOUDS before WATER_WEATHER (the weather pass is made for the clouds, vk_weather.cpp), HDR before
// SMOKE_FIRE (the fire comes with HDR and the smoke pipeline reads FireOn, vk_smoke.cpp). REBUILD_FLAGS and REBUILD_HISTORY
// are done by Apply_Options itself; REBUILD_TEXTURES by the game (WW3D::_Invalidate_Textures).
const GroupEntry Groups[] = {
	{ REBUILD_PARTICLE_LIGHTING, nullptr },
	{ REBUILD_TRACES_ROCKS, nullptr },
	{ REBUILD_RELIGHT_PIPELINES, nullptr },
	{ REBUILD_VOLUMETRIC, &Device::Rebuild_Volumetric },
	{ REBUILD_DYNLIGHT, &Device::Rebuild_Dynlight },
	{ REBUILD_CLOUDS, &Device::Rebuild_Clouds },
	{ REBUILD_WATER_WEATHER, &Device::Rebuild_Water_Weather },
	{ REBUILD_HDR, &Device::Rebuild_Hdr },
	{ REBUILD_SMOKE_FIRE, &Device::Rebuild_Smoke_Fire },
	{ REBUILD_GRASS_TREES, nullptr },
	{ REBUILD_FSR, nullptr },
};

} // namespace

bool Device::Test_Fail_Group(const char *name)
{
	const char *group = getenv("OPENW3D_TEST_FAIL_GROUP");
	return group != nullptr && strcmp(group, name) == 0;
}

bool Device::Fail_Enhancements(RhiApplyResult &result, uint32_t failed)
{
	for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
		if (failed & Enhancement_Bit(info.which)) {
			Rhi_Set_Enhancement(info.which, false);		// the INI keeps the player's choice (game side)
			result.failed_enhancement[int(info.which)] = true;
			Log("options: %s could not be turned on; switched off%c", info.ini_key, 10);
		}
	}
	return failed == 0;
}

bool Device::Rebuild_Hdr(RhiApplyResult &result)
{
	// Pipelines, the haze, the bloom chain and HdrOutput (Hdr_Ensure makes the images again next frame). Create_Hdr_Resources
	// leaves HazeOn alone when HDR is off, so both start from off.
	Destroy_Hdr_Resources();
	HdrOn = HazeOn = false;
	Create_Hdr_Resources();
	uint32_t failed = 0;
	if (Enhancement_Wanted(RhiEnhancement::HDR) && !HdrOn) {
		failed |= Enhancement_Bit(RhiEnhancement::HDR);
	} else if (HdrOn && Enhancement_Wanted(RhiEnhancement::AERIAL_HAZE) && !HazeOn) {
		failed |= Enhancement_Bit(RhiEnhancement::AERIAL_HAZE);
	}
	return Fail_Enhancements(result, failed);
}

bool Device::Rebuild_Smoke_Fire(RhiApplyResult &result)
{
	if (RtLayout == VK_NULL_HANDLE) {
		return true;		// no ray queries: smoke and fire stay off, as at start
	}
	Destroy_Smoke_Pipeline();
	Destroy_Fire();
	return Fail_Enhancements(result, Create_Smoke_Fire());
}

bool Device::Rebuild_Volumetric(RhiApplyResult &result)
{
	Destroy_Volumetric_Pipeline();
	// Made again at the new quality by their Ensure checks; the fog history starts over.
	Destroy_Image_Deferred(RtFogHalf);
	Destroy_Image_Deferred(RtFogHistory[0]);
	Destroy_Image_Deferred(RtFogHistory[1]);
	RtFogHistoryValid = false;
	uint32_t failed = Create_Volumetric();
	if (VolumetricOn && Test_Fail_Group("volumetric")) {
		Destroy_Volumetric_Pipeline();
		VolumetricOn = false;
		failed |= Enhancement_Bit(RhiEnhancement::VOLUMETRIC_FOG);
	}
	return Fail_Enhancements(result, failed);
}

bool Device::Rebuild_Dynlight(RhiApplyResult &result)
{
	Destroy_Dynlight_Pipeline();
	return Fail_Enhancements(result, Create_Dynamic_Lights());
}

bool Device::Rebuild_Water_Weather(RhiApplyResult &result)
{
	Destroy_Water_Pipeline();
	Destroy_Weather_Pass();		// (made for the clouds and the water; the clouds in the sky are their own group)
	return Fail_Enhancements(result, Create_Water_Weather());
}

bool Device::Rebuild_Clouds(RhiApplyResult &result)
{
	Destroy_Clouds();		// the noise picture is made again by the next SetWeather
	const bool wanted = Clouds_On(Enhancement_Wanted(RhiEnhancement::CLOUDS), RayTracingSupported);
	Create_Clouds();
	return Fail_Enhancements(result, wanted && !CloudsOn ? Enhancement_Bit(RhiEnhancement::CLOUDS) : 0);
}

void Device::Read_Option_Flags(void)
{
	SmoothSilhouettes = Rhi_Get_Enhancement(RhiEnhancement::SMOOTH_SILHOUETTES);
	if (const char *pn = getenv("OPENW3D_PN")) {
		SmoothSilhouettes = atoi(pn) != 0;
	}
	Read_Filmic_Flag();
	// The RT part only once Create_Rt_Resources made its pipelines (never without ray queries: RtEnabled stays off).
	if (RayTracingSupported && RtLayout != VK_NULL_HANDLE) {
		Read_Rt_Option_Flags();
		RtEnabled = Rt_Enabled_Wanted();
	}
}

void Device::Invalidate_Histories(void)
{
	// As Reset does for a new back buffer: the world pass targets and the upscaler's histories are re-created by their
	// Ensure checks next frame, so SceneStorage (RtEnabled) and the motion targets (upscaler) follow the new options.
	Destroy_Image_Deferred(SceneColor);
	Destroy_Image_Deferred(SceneDepth);
	Destroy_Image_Deferred(ObjectMotion);
	Destroy_Image_Deferred(Reactive);
	Destroy_Image_Deferred(MotionVectors);
	Destroy_Image_Deferred(History[0]);
	Destroy_Image_Deferred(History[1]);
	HistoryValid = false;
	HavePreviousCamera = false;
	RtReservoirValid = false;
}

void Device::Apply_Options(RhiApplyResult &result)
{
	result = {};
	const RhiOptionState current = Rhi_Current_Option_State();
	const uint32_t set = Live_Rebuild_Set(AppliedOptions, current, RayTracingSupported);
	if (set == 0) {
		AppliedOptions = current;		// e.g. motion blur: read every frame, nothing to rebuild
		Log("options: apply skipped%c", 10);
		return;
	}
	const auto start = std::chrono::steady_clock::now();

	// Nothing of the old resources may still be in use: close the open frame, submit it, wait for everything.
	End_Rendering();
	Flush_And_Wait();
	vkDeviceWaitIdle(Dev);

	// The RT switches first: the HDR group's SSAO reads RtEnabled and RtAoStrength (RT AO wins, vk_ssao.cpp).
	const bool rt_was_enabled = RtEnabled;
	Read_Option_Flags();
	for (const GroupEntry &entry : Groups) {
		if ((set & entry.group) == 0) {
			continue;
		}
		if (entry.rebuild == nullptr) {
			Log("options: group 0x%x not live yet%c", entry.group, 10);
			continue;
		}
		if ((this->*entry.rebuild)(result)) {
			result.rebuilt |= entry.group;
		} else {
			result.failed |= entry.group;
		}
	}
	Read_Option_Flags();
	result.rebuilt |= set & REBUILD_FLAGS;
	// A group that switched the RT scene on or off (fog, smoke, lights, water): the world pass targets are re-made, so
	// SceneStorage follows RtEnabled as after a fresh start (vk_scene.cpp).
	if ((set & REBUILD_HISTORY) || RtEnabled != rt_was_enabled) {
		Invalidate_Histories();
		result.rebuilt |= REBUILD_HISTORY;
	}
	if (set & REBUILD_TEXTURES) {
		result.rebuilt |= REBUILD_TEXTURES;		// the game invalidates the textures
	}

	// Rhi_Current_Option_State again: a failed group switched its feature off.
	AppliedOptions = Rhi_Current_Option_State();
	result.ms = std::chrono::duration<float, std::milli>(std::chrono::steady_clock::now() - start).count();
	VmaTotalStatistics stats;
	vmaCalculateStatistics(Allocator, &stats);
	Log("options: applied groups 0x%x failed 0x%x in %.1f ms, gpu bytes %llu, images %d%c", result.rebuilt, result.failed,
		result.ms, (unsigned long long)stats.total.statistics.allocationBytes, LiveImages.load(), 10);
}

} // namespace vkrhi
