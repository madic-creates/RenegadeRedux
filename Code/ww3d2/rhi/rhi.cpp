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

#include "rhi.h"
#include "rhi_env_once.h"

#include <cstdlib>
#include <cstring>

namespace {

float RenderScale = 1.0f;
bool Dlaa = false;
RhiUpscaler Upscaler = RhiUpscaler::NONE;

// OPENW3D_UPSCALER and OPENW3D_RENDER_SCALE, read once: Temporal_Active asks for the upscaler several times per draw.
const char *Env_Upscaler(void)
{
	static const RhiEnvOnce env("OPENW3D_UPSCALER");
	return env.Get();
}

const char *Env_Render_Scale(void)
{
	static const RhiEnvOnce env("OPENW3D_RENDER_SCALE");
	return env.Get();
}

}

void Rhi_Set_Render_Scale(float scale)
{
	RenderScale = scale < 0.25f ? 0.25f : scale > 1.0f ? 1.0f : scale;
}

void Rhi_Set_Dlaa(bool dlaa)
{
	Dlaa = dlaa;
}

bool Rhi_Is_Dlaa_Name(const char *name)
{
	return name != nullptr && _stricmp(name, "dlaa") == 0;
}

bool Rhi_Get_Dlaa(void)
{
	return Dlaa || Rhi_Is_Dlaa_Name(Env_Upscaler());
}

float Rhi_Get_Render_Scale(void)
{
	if (Rhi_Get_Dlaa()) {
		return 1.0f;	// DLSS at full resolution runs as DLAA
	}
	const char *env = Env_Render_Scale();
	if (env != nullptr && env[0] != 0) {
		const float scale = float(atof(env));
		if (scale > 0.0f) {
			return scale < 0.25f ? 0.25f : scale > 1.0f ? 1.0f : scale;
		}
	}
	return RenderScale;
}

bool Rhi_Parse_Upscaler(const char *name, RhiUpscaler &upscaler)
{
	if (name == nullptr) {
		return false;
	}
	if (_stricmp(name, "none") == 0 || _stricmp(name, "bilinear") == 0) {
		upscaler = RhiUpscaler::NONE;
		return true;
	}
	if (_stricmp(name, "taau") == 0 || _stricmp(name, "taa") == 0) {
		upscaler = RhiUpscaler::TAAU;
		return true;
	}
	if (_stricmp(name, "dlss") == 0 || Rhi_Is_Dlaa_Name(name)) {
		upscaler = RhiUpscaler::DLSS;
		return true;
	}
	if (_stricmp(name, "fsr") == 0) {
		upscaler = RhiUpscaler::FSR;
		return true;
	}
	return false;
}

static bool RayTracedShadows = false;
static bool RayTracedAO = false;
static bool RayTracedReflections = false;
static bool RayTracedGI = false;

void Rhi_Set_Ray_Traced_Shadows(bool on) { RayTracedShadows = on; }
bool Rhi_Get_Ray_Traced_Shadows(void) { return RayTracedShadows; }
void Rhi_Set_Ray_Traced_AO(bool on) { RayTracedAO = on; }
bool Rhi_Get_Ray_Traced_AO(void) { return RayTracedAO; }
static int RayTracedAOStrength = 100;
void Rhi_Set_Ray_Traced_AO_Strength(int percent) { RayTracedAOStrength = percent; }
int Rhi_Get_Ray_Traced_AO_Strength(void) { return RayTracedAOStrength; }
static int SharpenStrength = 45;	// vk_sharpen.h SHARPEN_CAS_PERCENT_DEFAULT
static int ClarityStrength = 40;	// vk_sharpen.h SHARPEN_CLARITY_PERCENT_DEFAULT
void Rhi_Set_Sharpen_Strength(int percent) { SharpenStrength = percent; }
int Rhi_Get_Sharpen_Strength(void) { return SharpenStrength; }
void Rhi_Set_Clarity_Strength(int percent) { ClarityStrength = percent; }
int Rhi_Get_Clarity_Strength(void) { return ClarityStrength; }
void Rhi_Set_Ray_Traced_Reflections(bool on) { RayTracedReflections = on; }
bool Rhi_Get_Ray_Traced_Reflections(void) { return RayTracedReflections; }
void Rhi_Set_Ray_Traced_GI(bool on) { RayTracedGI = on; }
bool Rhi_Get_Ray_Traced_GI(void) { return RayTracedGI; }
static bool RayTracedRelight = false;
void Rhi_Set_Ray_Traced_Relight(bool on) { RayTracedRelight = on; }
bool Rhi_Get_Ray_Traced_Relight(void) { return RayTracedRelight; }
static bool RayTracedSunContrast = true;
void Rhi_Set_Ray_Traced_Sun_Contrast(bool on) { RayTracedSunContrast = on; }
bool Rhi_Get_Ray_Traced_Sun_Contrast(void) { return RayTracedSunContrast; }
static bool Enhancements[int(RhiEnhancement::COUNT)] = {};
void Rhi_Set_Enhancement(RhiEnhancement which, bool on) { Enhancements[int(which)] = on; }
bool Rhi_Get_Enhancement(RhiEnhancement which) { return Enhancements[int(which)]; }
static int FogQuality = RHI_VOLUMETRIC_FOG_QUALITY_DEFAULT;
void Rhi_Set_Volumetric_Fog_Quality(int quality) { FogQuality = quality < 1 ? 1 : quality > 3 ? 3 : quality; }
int Rhi_Get_Volumetric_Fog_Quality(void) { return FogQuality; }
static int GroundClutterDensity = 2;
void Rhi_Set_Ground_Clutter_Density(int level) { GroundClutterDensity = level <= 1 ? 1 : 2; }
int Rhi_Get_Ground_Clutter_Density(void) { return GroundClutterDensity; }
static int RockDisplacementHeight = 70;	// vk_displace.h DISPLACE_HEIGHT_DEFAULT_CM
void Rhi_Set_Rock_Displacement_Height(int cm) { RockDisplacementHeight = cm < 35 ? 35 : cm > 100 ? 100 : cm; }
int Rhi_Get_Rock_Displacement_Height(void) { return RockDisplacementHeight; }
static int ParallaxDepth = 100;	// vk_parallax.h PARALLAX_DEPTH_DEFAULT
void Rhi_Set_Parallax_Depth(int percent) { ParallaxDepth = percent < 50 ? 50 : percent > 200 ? 200 : percent; }
int Rhi_Get_Parallax_Depth(void) { return ParallaxDepth; }
static int LevelGradesStrength = 100;	// vk_level_look.h LOOK_STRENGTH_DEFAULT
void Rhi_Set_Level_Grades_Strength(int percent) { LevelGradesStrength = percent < 0 ? 0 : percent > 200 ? 200 : percent; }
int Rhi_Get_Level_Grades_Strength(void) { return LevelGradesStrength; }
static int SurfaceWearStrength = 100;	// vk_wear.h WEAR_STRENGTH_DEFAULT
void Rhi_Set_Surface_Wear_Strength(int percent) { SurfaceWearStrength = percent < 0 ? 0 : percent > 200 ? 200 : percent; }
int Rhi_Get_Surface_Wear_Strength(void) { return SurfaceWearStrength; }
static char LevelName[260] = "";
void Rhi_Set_Level_Name(const char *map_name)
{
	strncpy(LevelName, map_name != nullptr ? map_name : "", sizeof(LevelName) - 1);
	LevelName[sizeof(LevelName) - 1] = '\0';
}
const char *Rhi_Get_Level_Name(void) { return LevelName; }

void Rhi_Set_Upscaler(RhiUpscaler upscaler)
{
	Upscaler = upscaler;
}

RhiUpscaler Rhi_Get_Upscaler(void)
{
	RhiUpscaler upscaler;
	if (Rhi_Parse_Upscaler(Env_Upscaler(), upscaler)) {
		return upscaler;
	}
	return Upscaler;
}

RhiOptionState Rhi_Current_Option_State(void)
{
	RhiOptionState state = {};
	for (int e = 0; e < int(RhiEnhancement::COUNT); e++) {
		state.enhancement[e] = Rhi_Get_Enhancement(RhiEnhancement(e));
	}
	state.fog_quality = Rhi_Get_Volumetric_Fog_Quality();
	state.ground_clutter_density = Rhi_Get_Ground_Clutter_Density();
	state.rock_displacement_height = Rhi_Get_Rock_Displacement_Height();
	state.parallax_depth = Rhi_Get_Parallax_Depth();
	state.surface_wear_strength = Rhi_Get_Surface_Wear_Strength();
	state.rt_shadows = Rhi_Get_Ray_Traced_Shadows();
	state.rt_ao = Rhi_Get_Ray_Traced_AO();
	state.rt_reflections = Rhi_Get_Ray_Traced_Reflections();
	state.rt_gi = Rhi_Get_Ray_Traced_GI();
	state.rt_relight = Rhi_Get_Ray_Traced_Relight();
	state.rt_sun_contrast = Rhi_Get_Ray_Traced_Sun_Contrast();
	state.rt_ao_strength = Rhi_Get_Ray_Traced_AO_Strength();
	state.upscaler = int(Rhi_Get_Upscaler());
	state.render_scale = Rhi_Get_Render_Scale();
	state.dlaa = Rhi_Get_Dlaa();
	return state;
}

#include "vulkan/vk_dlss.h"
#include "vulkan/vk_reflex.h"
bool Rhi_Streamline_Loaded(void) { return vkrhi::Dlss_Streamline_Loaded(); }
void Rhi_Set_Reflex_Mode(int mode)
{
	vkrhi::Reflex_Set_Mode(mode >= 2 ? vkrhi::ReflexMode::Boost : mode == 1 ? vkrhi::ReflexMode::On : vkrhi::ReflexMode::Off);
}
void Rhi_Reflex_Simulation_Start(void) { vkrhi::Reflex_Simulation_Start(); }
void Rhi_Reflex_Simulation_End(void)
{
	vkrhi::Reflex_Simulation_End();
	vkrhi::Reflex_Render_Submit_Start();
}
