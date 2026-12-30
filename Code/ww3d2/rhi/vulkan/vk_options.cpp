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
#include "vk_dlss.h"
#include "vk_fsr.h"
#include "vk_shadowmap.h"
#include "vk_tessellation.h"
#include "vk_parallax.h"
#include "vk_wear.h"

#include <algorithm>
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

static_assert(int(RhiEnhancement::COUNT) <= 64, "Enhancement_Bit masks hold every RhiEnhancement");

// In dependency order: CLOUDS before WATER_WEATHER (the weather pass is made for the clouds, vk_weather.cpp), HDR before
// SMOKE_FIRE (the fire comes with HDR and the smoke pipeline reads FireOn, vk_smoke.cpp). REBUILD_FLAGS and REBUILD_HISTORY
// are done by Apply_Options itself, as REBUILD_SHADOW_MAPS (after the final flag read); REBUILD_TEXTURES by the game
// (WW3D::_Invalidate_Textures).
const GroupEntry Groups[] = {
	{ REBUILD_FSR, &Device::Rebuild_Fsr },		// first: a failed FSR switches to TAAU before the relight pipelines read it
	{ REBUILD_PARTICLE_LIGHTING, &Device::Rebuild_Particle_Lighting },
	{ REBUILD_TRACES_ROCKS, &Device::Rebuild_Traces_Rocks },
	{ REBUILD_RELIGHT_PIPELINES, &Device::Rebuild_Relight_Pipelines },
	{ REBUILD_VOLUMETRIC, &Device::Rebuild_Volumetric },
	{ REBUILD_DYNLIGHT, &Device::Rebuild_Dynlight },
	{ REBUILD_CLOUDS, &Device::Rebuild_Clouds },
	{ REBUILD_WATER_WEATHER, &Device::Rebuild_Water_Weather },
	{ REBUILD_HDR, &Device::Rebuild_Hdr },
	{ REBUILD_SMOKE_FIRE, &Device::Rebuild_Smoke_Fire },
	{ REBUILD_GRASS_TREES, &Device::Rebuild_Grass_Trees },
	{ REBUILD_SCATTER, &Device::Rebuild_Scatter },		// after GRASS_TREES: made with the grass resources
};

} // namespace

bool Device::Test_Fail_Group(const char *name)
{
	const char *group = getenv("OPENW3D_TEST_FAIL_GROUP");
	return group != nullptr && strcmp(group, name) == 0;
}

bool Device::Fail_Enhancements(RhiApplyResult &result, uint64_t failed)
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
	HdrOn = HazeOn = ShaftsOn = false;
	Create_Hdr_Resources();
	uint64_t failed = 0;
	if (Enhancement_Wanted(RhiEnhancement::HDR) && !HdrOn) {
		failed |= Enhancement_Bit(RhiEnhancement::HDR);
	} else if (HdrOn && Enhancement_Wanted(RhiEnhancement::AERIAL_HAZE) && !HazeOn) {
		failed |= Enhancement_Bit(RhiEnhancement::AERIAL_HAZE);
	}
	if (HdrOn && Enhancement_Wanted(RhiEnhancement::SUN_SHAFTS) && !ShaftsOn) {
		failed |= Enhancement_Bit(RhiEnhancement::SUN_SHAFTS);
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
	uint64_t failed = Create_Volumetric();
	if (VolumetricOn && Test_Fail_Group("volumetric")) {
		Destroy_Volumetric_Pipeline();
		VolumetricOn = false;
		failed |= Enhancement_Bit(RhiEnhancement::VOLUMETRIC_FOG);
	}
	// The shadow-map fog (vk_shadow_fog.cpp) at the new option and quality, where HDR runs.
	Destroy_Shadow_Fog_Resources();
	if (HdrOn && !Create_Shadow_Fog_Resources()) {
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

bool Device::Rebuild_Traces_Rocks(RhiApplyResult &result)
{
	// BumpStrength and GroundDetail were re-read (Read_Surface_Flags). Traces (tracks, trampled grass) start over: the
	// ones already on the ground are dropped. Pipelines of the main cache made with the old rock shader stay valid.
	Destroy_Traces();
	Destroy_Rock_Resources();
	Create_Traces();
	Create_Rock_Resources();
	const char *traces = getenv("OPENW3D_TRACES");
	const bool traces_wanted = traces != nullptr ? atoi(traces) != 0 : BumpStrength > 0.0f;
	// (a rock shader that cannot be made leaves the cliffs plain, as at start)
	if ((traces_wanted && !TracesOn) || (BumpStrength > 0.0f && Test_Fail_Group("traces"))) {
		Destroy_Traces();
		Destroy_Rock_Resources();
		Fail_Enhancements(result, Enhancement_Bit(RhiEnhancement::BUMP_MAPS));
		Read_Surface_Flags();		// (the relight pipelines after this group follow the bump maps)
		return false;
	}
	return true;
}

bool Device::Rebuild_Relight_Pipelines(RhiApplyResult &result)
{
	// Relit world needs RT relighting, or (non-RT, vk_light_probes.cpp) the sun shadow maps for the probe path; the probes
	// follow from the game's bake, the world keeps the bake until they arrive. Wanted with neither: "could not turn on", the
	// world keeps the bake (the INI keeps the player's choice).
	if (Enhancement_Wanted(RhiEnhancement::RELIT_WORLD) && (RtLayout == VK_NULL_HANDLE || !Rhi_Get_Ray_Traced_Relight()) && !ShadowMapsActive) {
		Fail_Enhancements(result, Enhancement_Bit(RhiEnhancement::RELIT_WORLD));
	}
	if (RtLayout == VK_NULL_HANDLE) {
		return true;		// no ray queries: no relighting, as at start
	}
	// Ray counts follow the upscaler, the surface detail the bump map option (BumpStrength, re-read before the groups), the
	// sun-averted contrast RayTracedSunContrast (Create_Relight_Pipelines reads it).
	Destroy_Relight_Pipelines();
	if (Create_Relight_Pipelines() && !Test_Fail_Group("relight")) {
		return true;
	}
	// Without them neither indirect light nor relighting can run: both off, and the bump maps (the surface detail).
	Destroy_Relight_Pipelines();
	Rhi_Set_Ray_Traced_GI(false);
	Rhi_Set_Ray_Traced_Relight(false);
	RtGiStrength = RtRelightStrength = RtRelightBump = 0.0f;
	RelitRoomsLit = false;
	Log("options: ray traced indirect light and relighting could not be made; switched off%c", 10);
	Fail_Enhancements(result, BumpStrength > 0.0f ? Enhancement_Bit(RhiEnhancement::BUMP_MAPS) : 0);
	return false;
}

bool Device::Rebuild_Particle_Lighting(RhiApplyResult &result)
{
	// SoftParticles was re-read (Read_Surface_Flags). The lit particle pipelines of the main cache were made with the
	// old layout and shader: dropped, made again on their next draw.
	Destroy_Particle_Lighting();
	for (uint64_t key : ParticleLitPipelineKeys) {
		const auto found = Pipelines.find(key);
		if (found != Pipelines.end()) {
			vkDestroyPipeline(Dev, found->second, nullptr);
			Pipelines.erase(found);
		}
	}
	ParticleLitPipelineKeys.clear();
	Create_Particle_Lighting();
	const char *light = getenv("OPENW3D_PARTICLE_LIGHT");
	const bool lit_wanted = SoftParticles && RtLayout != VK_NULL_HANDLE && (light == nullptr || atoi(light) != 0);
	if ((lit_wanted && !LitParticles) || (SoftParticles && Test_Fail_Group("particles"))) {
		Destroy_Particle_Lighting();
		Fail_Enhancements(result, Enhancement_Bit(RhiEnhancement::SOFT_PARTICLES));
		Read_Surface_Flags();
		return false;
	}
	return true;
}

bool Device::Rebuild_Grass_Trees(RhiApplyResult &result)
{
	// As for a new level (LevelChanged): the scatter state goes with the resources, so the tufts, tiberium crystals and
	// trees are placed again from the next draws. The textures' BumpScale and Cracked follow GrassOn after the game
	// reloads them (REBUILD_TEXTURES).
	Destroy_Tree_Resources();
	Destroy_Grass_Resources();
	const bool grass_made = Create_Grass_Resources();
	const bool trees_made = Create_Tree_Resources();
	if (!grass_made || !trees_made || (GrassOn && Test_Fail_Group("grass"))) {
		Destroy_Tree_Resources();
		Destroy_Grass_Resources();
		return Fail_Enhancements(result, Enhancement_Bit(RhiEnhancement::GRASS));
	}
	return true;
}

bool Device::Rebuild_Scatter(RhiApplyResult &)
{
	// Re-planted from the next draws (walls from the static draws the grass system took, GrassStatic; ground surfaces
	// planted again as they are drawn); grass and trees stay as they are. No pipeline is made again; without grass
	// there is nothing to plant (Create_Grass_Resources makes it when grass comes back).
	Scatter_Unshorten_Grass();		// the grass at wall feet grows back; walls taken again cut it again
	Destroy_Scatter();
	if (GrassLayout != VK_NULL_HANDLE) {
		Create_Scatter();
	}
	return true;
}

bool Device::Rebuild_Fsr(RhiApplyResult &result)
{
	if (Rhi_Get_Upscaler() != RhiUpscaler::FSR) {
		return true;
	}
	// Loaded at start only when FSR was chosen then; the context is made by the first Fsr_Evaluate.
	const bool loaded = !Test_Fail_Group("fsr") && Fsr_Initialize(Dev, Ctx->Physical);
	if (Upscaler_Switch(int(RhiUpscaler::FSR), Rhi_Streamline_Loaded(), Dlss_Available(), loaded) == RhiUpscalerSwitch::LIVE) {
		return true;
	}
	Rhi_Set_Upscaler(RhiUpscaler::TAAU);		// the INI keeps the player's choice (game side)
	result.failed_upscaler = true;
	Log("options: FSR could not be loaded; upscaler TAAU%c", 10);
	return false;
}

void Device::Switch_Upscaler(RhiApplyResult &result, int old_upscaler)
{
	// The GPU is idle. What the old upscaler held goes; switching back makes it again (Dlss_Render_Size, Fsr_Evaluate).
	if (old_upscaler == int(RhiUpscaler::DLSS)) {
		Dlss_Free_Feature();
	} else if (old_upscaler == int(RhiUpscaler::FSR)) {
		Fsr_Release_Context();
	}
	if (Rhi_Get_Upscaler() != RhiUpscaler::DLSS) {
		return;
	}
	const bool dlss = Dlss_Available() && !Test_Fail_Group("dlss");
	switch (Upscaler_Switch(int(RhiUpscaler::DLSS), Rhi_Streamline_Loaded(), dlss, Fsr_Available())) {
		case RhiUpscalerSwitch::LIVE:
			break;
		case RhiUpscalerSwitch::RESTART:
			// As at start without Streamline: the frame falls back to TAAU (vk_upscale.cpp), the choice stays DLSS.
			result.restart_upscaler = true;
			Log("options: DLSS needs Streamline, which loads only at start (OPENW3D_STREAMLINE=0 or no sl.interposer.dll); "
				"TAAU runs until the next start%c", 10);
			break;
		case RhiUpscalerSwitch::FAILED:
			Rhi_Set_Upscaler(RhiUpscaler::TAAU);
			result.failed_upscaler = true;
			Log("options: DLSS is not supported here; upscaler TAAU%c", 10);
			break;
	}
}

bool Device::Rebuild_Shadow_Maps(RhiApplyResult &result)
{
	// Sampler, layouts, shaders and caster pipelines are made at start whatever the option says; only the decision
	// changes. The world pipelines carry it in their key (bit 1024) and specialization (SHADOW_MAPS, vk_draw.cpp), so
	// the next draws get matching ones. Going on: the map grows to its real size at the next Shadow_End_World and is
	// sampled from the frame after. Going off: back to the 1 x 1 dummy the descriptors need, freeing the full map.
	Read_Shadow_Map_Option();
	const bool was_active = ShadowMapsActive;
	const bool wanted = Shadow_Maps_Active(ShadowMapsOption, RtEnabled && RtShadowMode != 0);
	const bool made = ShadowLayout != VK_NULL_HANDLE && ShadowVertexShader != VK_NULL_HANDLE && ShadowFragmentShader != VK_NULL_HANDLE;
	const bool failed = wanted && (!made || Test_Fail_Group("shadowmaps"));
	ShadowMapsActive = wanted && !failed;
	if (ShadowMapsActive != was_active || failed) {
		ShadowMapValid = false;
		ShadowCasters.clear();
		Shadow_Clear_Static(false);		// the device is idle here
		if (!ShadowMapsActive && !Shadow_Ensure_Map(1)) {
			Log("options: shadow map dummy could not be made%c", 10);
		}
	}
	if (ShadowMapsActive != was_active) {
		Log("options: sun shadow maps %s%c", ShadowMapsActive ? "on" : (ShadowMapsOption ? "off (ray traced sun shadows run)" : "off"), 10);
	}
	return Fail_Enhancements(result, failed ? Enhancement_Bit(RhiEnhancement::SHADOW_MAPS) : 0);
}

void Device::Read_Surface_Flags(void)
{
	MaterialsOn = Rhi_Get_Enhancement(RhiEnhancement::MATERIALS);
	if (const char *materials = getenv("OPENW3D_MATERIALS")) {
		MaterialsOn = atoi(materials) != 0;
	}
	SkinOn = Enhancement_Wanted(RhiEnhancement::SKIN_SHADING);		// (vk_skin.h; reads the material maps whatever MaterialsOn)
	// Water: the ray traced pass reads it again with its pipelines (Create_Water_Weather); the raster water (vk_water_raster.h)
	// takes over where that is not running, with the same wave and clarity settings.
	WaterWanted = Enhancement_Wanted(RhiEnhancement::WATER);
	if (const char *waves = getenv("OPENW3D_WATER_WAVES")) {
		WaterWaves = std::min(std::max(float(atof(waves)), 0.0f), 4.0f);
	}
	if (const char *clarity = getenv("OPENW3D_WATER_CLARITY")) {
		WaterClarity = std::min(std::max(float(atof(clarity)), 0.0f), 50.0f);
	}
	ShoreStrength = 1.0f;		// (vk_shore.h: wet sand along shores, part of the Water option)
	if (const char *shore = getenv("OPENW3D_SHORE_WET")) {
		ShoreStrength = std::min(std::max(float(atof(shore)), 0.0f), 2.0f);
	}
	DetailOn = Rhi_Get_Enhancement(RhiEnhancement::DETAIL_TEXTURES);
	if (const char *detail = getenv("OPENW3D_DETAIL_TEXTURES")) {
		DetailOn = atoi(detail) != 0;
	}
	BumpStrength = Rhi_Get_Enhancement(RhiEnhancement::BUMP_MAPS) ? 1.0f : 0.0f;
	if (const char *bump = getenv("OPENW3D_BUMP")) {
		BumpStrength = std::min(std::max(float(atof(bump)), 0.0f), 4.0f);
	}
	{
		bool generated = Rhi_Get_Enhancement(RhiEnhancement::GENERATED_NORMAL_MAPS);
		if (const char *env = getenv("OPENW3D_GENERATED_NORMAL_MAPS")) {
			generated = atoi(env) != 0;
		}
		if (GeneratedNormalMapsRead && generated != GeneratedNormalMapsOn) {
			GeneratedNormalMapsOn = generated;
			Drop_Normal_Maps();
			Log("Generated normal maps: %s, normal maps made again%c", generated ? "on" : "off", 10);
		}
		GeneratedNormalMapsOn = generated;
		GeneratedNormalMapsRead = true;
	}
	// Parallax mapping (vk_parallax.h): pipelines keyed by FFP_PARALLAX; it reads the height of the setup's maps, so it
	// needs Generated normal maps on (not Bump maps).
	ParallaxOn = Rhi_Get_Enhancement(RhiEnhancement::PARALLAX_MAPPING);
	if (const char *env = getenv("OPENW3D_PARALLAX_MAPPING")) {
		ParallaxOn = atoi(env) != 0;
	}
	ParallaxOn = ParallaxOn && GeneratedNormalMapsOn;
	// OPENW3D_BUMP_LIGHTMAPPED=1: Bump maps on lightmapped draws as before, for before/after captures on one exe: the parallax
	// leaves their relief's light to the RT relight even with Relit world off, where it does not take them (vk_parallax.h
	// Relight_Shades_Relief), and the few with lighting normals take the lightmap's bump map (Raster_Bumped).
	BumpLightmappedOn = getenv("OPENW3D_BUMP_LIGHTMAPPED") != nullptr && atoi(getenv("OPENW3D_BUMP_LIGHTMAPPED")) != 0;
	// OPENW3D_PARALLAX_LIGHTMAPPED=0: lightmapped draws keep their picture in place (raster and RT relight), for before/after
	// captures on one exe.
	ParallaxLightmappedOn = getenv("OPENW3D_PARALLAX_LIGHTMAPPED") == nullptr || atoi(getenv("OPENW3D_PARALLAX_LIGHTMAPPED")) != 0;
	// Surface wear (vk_wear.h): pipelines keyed by FFP_WEAR. The grime reads the height of the setup's maps where Generated
	// normal maps is on (Prepare_Textures) and the material maps' AO where Surface materials is.
	SurfaceWearOn = Rhi_Get_Enhancement(RhiEnhancement::SURFACE_WEAR);
	if (const char *env = getenv("OPENW3D_SURFACE_WEAR")) {
		SurfaceWearOn = atoi(env) != 0;
	}
	GroundDetail = BumpStrength > 0.0f ? 1.0f : 0.0f;		// part of the "Bump maps" option
	if (const char *detail = getenv("OPENW3D_GROUND_DETAIL")) {
		GroundDetail = float(atof(detail));
	}
	SoftParticles = Rhi_Get_Enhancement(RhiEnhancement::SOFT_PARTICLES);
	if (const char *soft = getenv("OPENW3D_SOFT_PARTICLES")) {
		SoftParticles = atoi(soft) != 0;
	}
}

// The share of its distance from the camera a place of rock may move at most (vk_displace.h Displace_View_Reach;
// OPENW3D_ROCK_DISPLACEMENT_NEAR for experiments, 100 = no limit). The rock draws and the ground clutter on them read it.
float Device::Displace_Near_Share(void)
{
	static const float share = getenv("OPENW3D_ROCK_DISPLACEMENT_NEAR") ? std::max(float(atof(getenv("OPENW3D_ROCK_DISPLACEMENT_NEAR"))), 0.0f) :
		vkrhi::DISPLACE_NEAR_SHARE;
	return share;
}

int Device::Displace_Height_Now(void)
{
	// Read per draw: the slider applies on Apply without a rebuild (Live_Rebuild_Set ignores the height).
	static const char *env = getenv("OPENW3D_ROCK_DISPLACEMENT_HEIGHT");
	if (env != nullptr && env[0] != 0) {
		return vkrhi::Displace_Height_Cm(atoi(env));
	}
	return vkrhi::Displace_Height_Cm(Rhi_Get_Rock_Displacement_Height());
}

float Device::Parallax_Depth_Scale(void)
{
	// Read per draw: the slider applies on Apply without a rebuild (Live_Rebuild_Set ignores the depth). Metres per cm of the
	// setup's relief (vk_parallax.h Parallax_Depth_Metres).
	static const char *env = getenv("OPENW3D_PARALLAX_DEPTH");
	static const float gain = getenv("OPENW3D_PARALLAX_GAIN") ? float(atof(getenv("OPENW3D_PARALLAX_GAIN"))) : vkrhi::PARALLAX_RELIEF_GAIN;
	const int percent = env != nullptr && env[0] != 0 ? atoi(env) : Rhi_Get_Parallax_Depth();
	return vkrhi::Parallax_Depth_Metres(1.0f, gain, percent);
}

float Device::Surface_Wear_Strength(void)
{
	// Read per draw: the slider applies on Apply without a rebuild (Live_Rebuild_Set ignores the strength).
	static const char *env = getenv("OPENW3D_SURFACE_WEAR_STRENGTH");
	return vkrhi::Wear_Strength(env != nullptr && env[0] != 0 ? atoi(env) : Rhi_Get_Surface_Wear_Strength());
}

void Device::Read_Option_Flags(void)
{
	SmoothSilhouettes = Rhi_Get_Enhancement(RhiEnhancement::SMOOTH_SILHOUETTES);
	if (const char *pn = getenv("OPENW3D_PN")) {
		SmoothSilhouettes = atoi(pn) != 0;
	}
	SmoothSilhouettes = SmoothSilhouettes && TessellationOn;		// PN triangles need tessellation shaders (vk_tessellation.h)
	Displace.On = Enhancement_Wanted(RhiEnhancement::ROCK_DISPLACEMENT) && DispControlShader != VK_NULL_HANDLE;
	TerrainOn = Enhancement_Wanted(RhiEnhancement::TERRAIN_MAPPING) && Terrain_Shader() != VK_NULL_HANDLE;
	Read_Filmic_Flag();
	Read_Surface_Flags();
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
	const uint32_t set = Live_Rebuild_Set(AppliedOptions, current, RayTracingSupported) | RequestedRebuild;
	RequestedRebuild = 0;
	if (set == 0) {
		AppliedOptions = current;		// e.g. motion blur: read every frame, nothing to rebuild
		Log("options: apply skipped%c", 10);
		return;
	}
	const auto start = std::chrono::steady_clock::now();

	// Nothing of the old resources may still be in use: close the open frame, submit it, wait for everything
	// (also the pipeline prebuild, which reads the shader modules and layouts a rebuild replaces).
	Finish_Pipeline_Prebuild(true);
	End_Rendering();
	Flush_And_Wait();
	vkDeviceWaitIdle(Dev);

	// The upscaler before the groups: a DLSS that cannot run turns into TAAU, and the relight pipelines follow it.
	if (AppliedOptions.upscaler != current.upscaler) {
		Switch_Upscaler(result, AppliedOptions.upscaler);
	}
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
	// Smooth silhouettes turned on without tessellation shaders: reported like a group that failed, and switched off.
	const int smooth = int(RhiEnhancement::SMOOTH_SILHOUETTES);
	if (current.enhancement[smooth] && !AppliedOptions.enhancement[smooth] &&
		vkrhi::Smooth_Silhouettes_Failed(Enhancement_Wanted(RhiEnhancement::SMOOTH_SILHOUETTES), TessellationOn)) {
		Fail_Enhancements(result, Enhancement_Bit(RhiEnhancement::SMOOTH_SILHOUETTES));
	}
	// Rock displacement turned on without tessellation shaders: the same ("Could not turn on").
	const int displace = int(RhiEnhancement::ROCK_DISPLACEMENT);
	if (current.enhancement[displace] && !AppliedOptions.enhancement[displace] &&
		vkrhi::Displace_Failed(Enhancement_Wanted(RhiEnhancement::ROCK_DISPLACEMENT), DispControlShader != VK_NULL_HANDLE)) {
		Fail_Enhancements(result, Enhancement_Bit(RhiEnhancement::ROCK_DISPLACEMENT));
	}
	// Shadow maps stand in for RT sun shadows, so they follow the option, the RT shadow switch and RtEnabled, which any
	// group above may have switched (fog, smoke, lights, water).
	if ((set & REBUILD_SHADOW_MAPS) || RtEnabled != rt_was_enabled) {
		if (Rebuild_Shadow_Maps(result)) {
			result.rebuilt |= REBUILD_SHADOW_MAPS;
		} else {
			result.failed |= REBUILD_SHADOW_MAPS;
		}
	}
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
