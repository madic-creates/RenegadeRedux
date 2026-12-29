/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

//
// Filename:     useroptions.cpp
// Author:       Tom Spencer-Smith
// Date:         Dec 1999
// Description:
//

#include "useroptions.h"
#include "liveoptions.h"
#include "language.h"

#include "_globals.h"
#include "hdmesh.h"
#include "hdtexture.h"
#include "wwdebug.h"
#include "player.h"
#include "cnetwork.h"
#include "registry.h"
#include "player.h"
#include "playertype.h"
#include "bandwidth.h"
#include "bandwidthcheck.h"
#include <stdio.h>
#include <string.h>
#include "trim.h"
#include "singletoninstancekeeper.h"
#include "slavemaster.h"
#include "debug.h"
#include "rawfile.h"
#include "ServerSettings.h"
#include "AutoStart.h"
#include "ConsoleMode.h"
#include "GameSpy_QnR.h"
#include "gamespyadmin.h"
#include "specialbuilds.h"
#include "openw3d.h"
#include "useroptions.h"
#include "pathutil.h"
#include "rendercapture.h"
#include "rhi/rhi.h"
#include "ccamera.h"
#include "pscene.h"
#include "WWAudio.h"
#include "directinput.h"
#include "debrismgr.h"
#include "decalmsh.h"
#include "timemgr.h"
#include "render2d.h"

//
// Class statics
//
cRegistryString cUserOptions::GameDir(					APPLICATION_SUB_KEY_NAME_OPTIONS, "GameDir",           "");

cRegistryBool cUserOptions::ShowNamesOnSoldier(					APPLICATION_SUB_KEY_NAME_NETOPTIONS, "ShowNamesOnSoldier",           true);
cRegistryBool cUserOptions::SkipQuitConfirmDialog(				APPLICATION_SUB_KEY_NAME_OPTIONS,	"SkipQuitConfirmDialog",			false);
cRegistryBool cUserOptions::SkipIngameQuitConfirmDialog(		APPLICATION_SUB_KEY_NAME_OPTIONS,	"SkipIngameQuitConfirmDialog",	false);
cRegistryBool cUserOptions::CameraLockedToTurret(				APPLICATION_SUB_KEY_NAME_OPTIONS,	"CameraLockedToTurret",				false);
cRegistryBool cUserOptions::PermitDiagLogging(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"PermitDiagLogging",					true);

cRegistryInt cUserOptions::Sku(										APPLICATION_SUB_KEY_NAME,				 "SKU",									RENEGADE_BASE_SKU);

cRegistryInt cUserOptions::BandwidthType(							APPLICATION_SUB_KEY_NAME_NETOPTIONS, "BandwidthType",						BANDWIDTH_AUTO);
cRegistryInt cUserOptions::BandwidthBps(							APPLICATION_SUB_KEY_NAME_NETOPTIONS, "BandwidthBps",						33600);

cRegistryInt		cUserOptions::GameSpyBandwidthType(			APPLICATION_SUB_KEY_NAME_GAMESPY,	 "GameSpyBandwidthType",			BANDWIDTH_AUTO);
cRegistryInt		cUserOptions::PreferredGameSpyNic(			APPLICATION_SUB_KEY_NAME_GAMESPY,    "PreferredGameSpyNic",				0);
cRegistryString	cUserOptions::GameSpyNickname(				APPLICATION_SUB_KEY_NAME_GAMESPY,	 "GameSpyNickname",					"");
cRegistryInt		cUserOptions::GameSpyQueryPort(			APPLICATION_SUB_KEY_NAME_GAMESPY,    "GameSpyQueryPort",				25300);
cRegistryInt		cUserOptions::GameSpyGamePort(			APPLICATION_SUB_KEY_NAME_GAMESPY,    "GameSpyGamePort",				4848);
cRegistryInt		cUserOptions::SplashCount(			APPLICATION_SUB_KEY_NAME_GAMESPY,    "SplashCount",				0);
cRegistryBool		cUserOptions::DoneClientBandwidthTest(			APPLICATION_SUB_KEY_NAME_GAMESPY,    "DoneClientBandwidthTest",				false);


// Enhancement options: INI key and default from the table in rhi_enhancements.h.
#define ENHANCEMENT_OPTION(which) Rhi_Enhancement_Info(RhiEnhancement::which).ini_key, Rhi_Enhancement_Info(RhiEnhancement::which).default_on ? 1 : 0

// Code defaults of the options outside the enhancement table that --visual-defaults also resets.
static const int DEFAULT_RT_SHADOWS = 1;	// only acts with ray queries (RtEnabled stays false without them)
static const int DEFAULT_RT_AO_STRENGTH = 100;	// percent of the code's AO strength (vk_rt_defaults.h); lower for readability
static const int DEFAULT_RT_AO = 1;	// only acts with ray queries (RtEnabled stays false without them)
static const int DEFAULT_RT_REFLECTIONS = 0;
static const int DEFAULT_RT_GI = 1;	// only acts with ray queries (RtEnabled stays false without them)
static const int DEFAULT_RT_RELIGHT = 1;	// with GI (VU-06); only acts with ray queries
static const int DEFAULT_RT_SUN_CONTRAST = 1;	// sun-averted faces darker under relighting (user decision 2026-12-28)
static const int DEFAULT_DEBRIS = 1;	// VU-15: vehicle deaths and heavy explosions throw debris (debris_rules.h)
static const int DEFAULT_VOLUMETRIC_FOG_QUALITY = RHI_VOLUMETRIC_FOG_QUALITY_DEFAULT;
static const int DEFAULT_ROCK_DISPLACEMENT_HEIGHT = 70;	// cm (vk_displace.h DISPLACE_HEIGHT_DEFAULT_CM; 35..100)
static const int DEFAULT_PARALLAX_DEPTH = 100;	// percent of the setup's relief (vk_parallax.h PARALLAX_DEPTH_DEFAULT; 50..200)
static const int DEFAULT_SURFACE_WEAR_STRENGTH = 100;	// percent (vk_wear.h WEAR_STRENGTH_DEFAULT; 0..200)
static const int DEFAULT_GROUND_CLUTTER_DENSITY = 2;	// high: the probe's density (vk_scatter_place.h Scatter_Clutter_Density)
static const int DEFAULT_SHARPEN_STRENGTH = 45;	// CAS sharpness in percent (vk_sharpen.h SHARPEN_CAS_PERCENT_DEFAULT)
static const int DEFAULT_CLARITY_STRENGTH = 40;	// Clarity strength in percent (vk_sharpen.h SHARPEN_CLARITY_PERCENT_DEFAULT)
static const int DEFAULT_LEVEL_GRADES_STRENGTH = 100;	// level colour look in percent (vk_level_look.h LOOK_STRENGTH_DEFAULT; 0..200)

cRegistryInt cUserOptions::PreferredLanNic(						APPLICATION_SUB_KEY_NAME_NETOPTIONS, "PreferredLanNic",					0);
cRegistryInt cUserOptions::Upscaler(								APPLICATION_SUB_KEY_NAME_OPTIONS,	"Upscaler",								0);
cRegistryInt cUserOptions::RayTracedShadows(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"RayTracedShadows",					DEFAULT_RT_SHADOWS);
cRegistryInt cUserOptions::RayTracedAO(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"RayTracedAO",						DEFAULT_RT_AO);
cRegistryInt cUserOptions::RayTracedAOStrength(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"RayTracedAOStrength",				DEFAULT_RT_AO_STRENGTH);
cRegistryInt cUserOptions::RayTracedReflections(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"RayTracedReflections",				DEFAULT_RT_REFLECTIONS);
cRegistryInt cUserOptions::RayTracedGI(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"RayTracedGI",						DEFAULT_RT_GI);
cRegistryInt cUserOptions::RayTracedRelight(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"RayTracedRelight",						DEFAULT_RT_RELIGHT);
cRegistryInt cUserOptions::RayTracedSunContrast(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"RayTracedSunContrast",				DEFAULT_RT_SUN_CONTRAST);
cRegistryInt cUserOptions::BumpMaps(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(BUMP_MAPS));
cRegistryInt cUserOptions::SmoothSilhouettes(					APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SMOOTH_SILHOUETTES));
cRegistryInt cUserOptions::SoftParticles(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SOFT_PARTICLES));
cRegistryInt cUserOptions::VolumetricFog(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(VOLUMETRIC_FOG));
cRegistryInt cUserOptions::VolumetricFogQuality(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"VolumetricFogQuality",				DEFAULT_VOLUMETRIC_FOG_QUALITY);
cRegistryInt cUserOptions::GroundClutterDensity(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"GroundClutterDensity",				DEFAULT_GROUND_CLUTTER_DENSITY);
cRegistryInt cUserOptions::VolumetricSmoke(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(VOLUMETRIC_SMOKE));
cRegistryInt cUserOptions::DynamicLights(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(DYNAMIC_LIGHTS));
cRegistryInt cUserOptions::EmissiveLights(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(EMISSIVE_LIGHTS));
cRegistryInt cUserOptions::Water(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(WATER));
cRegistryInt cUserOptions::Grass(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(GRASS));
cRegistryInt cUserOptions::Filmic(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(FILMIC));
cRegistryInt cUserOptions::Clouds(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(CLOUDS));
cRegistryInt cUserOptions::AerialHaze(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(AERIAL_HAZE));
cRegistryInt cUserOptions::ShadowMaps(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SHADOW_MAPS));
cRegistryInt cUserOptions::ScreenSpaceAO(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SCREEN_SPACE_AO));
cRegistryInt cUserOptions::Materials(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(MATERIALS));
cRegistryInt cUserOptions::DetailTextures(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(DETAIL_TEXTURES));
cRegistryInt cUserOptions::Lens(									APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(LENS));
cRegistryInt cUserOptions::Sharpen(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SHARPEN));
cRegistryInt cUserOptions::GroundClutter(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(GROUND_CLUTTER));
cRegistryInt cUserOptions::SmoothVehicles(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SMOOTH_VEHICLES));
cRegistryInt cUserOptions::RockDisplacement(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(ROCK_DISPLACEMENT));
cRegistryInt cUserOptions::SharpHudText(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SHARP_HUD_TEXT));
cRegistryInt cUserOptions::TerrainMapping(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(TERRAIN_MAPPING));
cRegistryInt cUserOptions::SmoothCharacters(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SMOOTH_CHARACTERS));
cRegistryInt cUserOptions::ContactShadows(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(CONTACT_SHADOWS));
cRegistryInt cUserOptions::HdMovies(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(HD_MOVIES));
cRegistryInt cUserOptions::SkinShading(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SKIN_SHADING));
cRegistryInt cUserOptions::Headlights(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(HEADLIGHTS));
cRegistryInt cUserOptions::ImpactCraters(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(IMPACT_CRATERS));
cRegistryInt cUserOptions::SmoothBuildings(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SMOOTH_BUILDINGS));
cRegistryInt cUserOptions::HdHud(									APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(HD_HUD));
cRegistryInt cUserOptions::AmbientLife(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(AMBIENT_LIFE));
cRegistryInt cUserOptions::MetalGlint(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(METAL_GLINT));
cRegistryInt cUserOptions::ViewModelSunFade(					APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(VIEWMODEL_SUN_FADE));
cRegistryInt cUserOptions::SunShafts(								APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SUN_SHAFTS));
cRegistryInt cUserOptions::ViewModelShadows(					APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(VIEWMODEL_SHADOWS));
cRegistryInt cUserOptions::EyeAdaptation(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(EYE_ADAPTATION));
cRegistryInt cUserOptions::LevelGrades(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(LEVEL_GRADES));
cRegistryInt cUserOptions::ImpactEffects(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(IMPACT_EFFECTS));
cRegistryInt cUserOptions::VehicleDirt(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(VEHICLE_DIRT));
cRegistryInt cUserOptions::RelitWorld(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(RELIT_WORLD));
cRegistryInt cUserOptions::GeneratedNormalMaps(					APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(GENERATED_NORMAL_MAPS));
cRegistryInt cUserOptions::ParallaxMapping(						APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(PARALLAX_MAPPING));
cRegistryInt cUserOptions::LevelGradesStrength(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"LevelGradesStrength",				DEFAULT_LEVEL_GRADES_STRENGTH);
cRegistryInt cUserOptions::ParallaxDepth(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"ParallaxDepth",					DEFAULT_PARALLAX_DEPTH);
cRegistryInt cUserOptions::SurfaceWear(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(SURFACE_WEAR));
cRegistryInt cUserOptions::SurfaceWearStrength(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"SurfaceWearStrength",				DEFAULT_SURFACE_WEAR_STRENGTH);
cRegistryInt cUserOptions::RockDisplacementHeight(				APPLICATION_SUB_KEY_NAME_OPTIONS,	"RockDisplacementHeight",			DEFAULT_ROCK_DISPLACEMENT_HEIGHT);
cRegistryInt cUserOptions::SharpenStrength(						APPLICATION_SUB_KEY_NAME_OPTIONS,	"SharpenStrength",					DEFAULT_SHARPEN_STRENGTH);
cRegistryInt cUserOptions::ClarityStrength(						APPLICATION_SUB_KEY_NAME_OPTIONS,	"ClarityStrength",					DEFAULT_CLARITY_STRENGTH);
cRegistryInt cUserOptions::FieldOfView(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"FieldOfView",							0);
cRegistryInt cUserOptions::HudScale(								APPLICATION_SUB_KEY_NAME_OPTIONS,	"HudScale",								0);		// automatic: 100% up to 720 lines, 200% at 1440
cRegistryInt cUserOptions::MotionBlur(							APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(MOTION_BLUR));
cRegistryInt cUserOptions::DrawDistance(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"DrawDistance",							100);
cRegistryInt cUserOptions::MaxLodDetail(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"MaxLodDetail",							0);
cRegistryInt cUserOptions::Reflex(									APPLICATION_SUB_KEY_NAME_OPTIONS,	"Reflex",								0);
cRegistryInt cUserOptions::RawMouse(								APPLICATION_SUB_KEY_NAME_OPTIONS,	"RawMouse",								0);
cRegistryInt cUserOptions::LockMouse(								APPLICATION_SUB_KEY_NAME_OPTIONS,	"LockMouse",							1);	// OpenW3D: lock mouse to window in menus
cRegistryInt cUserOptions::HeadphoneAudio(							APPLICATION_SUB_KEY_NAME_OPTIONS,	"HeadphoneAudio",						0);
cRegistryInt cUserOptions::Reverb(									APPLICATION_SUB_KEY_NAME_OPTIONS,	"Reverb",								0);
cRegistryInt cUserOptions::Debris(									APPLICATION_SUB_KEY_NAME_OPTIONS,	"Debris",								DEFAULT_DEBRIS);
cRegistryInt cUserOptions::LitDecals(								APPLICATION_SUB_KEY_NAME_OPTIONS,	"LitDecals",							0);
cRegistryInt cUserOptions::MaxFps(									APPLICATION_SUB_KEY_NAME_OPTIONS,	"MaxFps",								0);
cRegistryInt cUserOptions::Hdr(									APPLICATION_SUB_KEY_NAME_OPTIONS,	ENHANCEMENT_OPTION(HDR));
cRegistryInt cUserOptions::HDTexturesOption(						APPLICATION_SUB_KEY_NAME_OPTIONS,	"HDTextures",						1);
cRegistryInt cUserOptions::RenderScalePercent(					APPLICATION_SUB_KEY_NAME_OPTIONS,	"RenderScalePercent",				100);
cRegistryInt cUserOptions::NetUpdateRate(							APPLICATION_SUB_KEY_NAME_NETOPTIONS, "NetUpdateRate",						10);
cRegistryFloat cUserOptions::ClientHintFactor(					APPLICATION_SUB_KEY_NAME_NETOPTIONS, "ClientHintFactor",					10.0f);
cRegistryFloat cUserOptions::MaxFacingPenalty(					APPLICATION_SUB_KEY_NAME_NETOPTIONS, "MaxFacingPenalty",					0.3f);
cRegistryFloat cUserOptions::IrrelevancePenalty(				APPLICATION_SUB_KEY_NAME_NETOPTIONS, "IrrelevancePenalty",				0.2f);

cRegistryInt cUserOptions::ResultsLogNumber(						APPLICATION_SUB_KEY_NAME_NETOPTIONS, "ResultsLogNumber",					1);

//-----------------------------------------------------------------------------
cRegistryInt &cUserOptions::Enhancement_Option(RhiEnhancement which)
{
	static cRegistryInt *const options[] = {
		&BumpMaps, &SmoothSilhouettes, &SoftParticles, &VolumetricFog, &DynamicLights, &Hdr, &EmissiveLights, &Water,
		&MotionBlur, &VolumetricSmoke, &Grass,
		&Filmic, &Clouds, &AerialHaze, &ShadowMaps, &ScreenSpaceAO, &Materials, &DetailTextures, &Lens,
		&Sharpen, &GroundClutter, &SmoothVehicles, &RockDisplacement, &SharpHudText, &TerrainMapping, &SmoothCharacters,
		&ContactShadows, &HdMovies, &SkinShading, &Headlights, &ImpactCraters,
		&SmoothBuildings, &HdHud, &AmbientLife, &MetalGlint, &ViewModelSunFade, &SunShafts, &ViewModelShadows, &EyeAdaptation, &LevelGrades, &ImpactEffects,
		&VehicleDirt, &RelitWorld, &GeneratedNormalMaps, &ParallaxMapping, &SurfaceWear,
	};
	static_assert(sizeof(options) / sizeof(options[0]) == size_t(RhiEnhancement::COUNT), "one option per enhancement");
	return *options[int(which)];
}

// Options a command-line flag set for this run (Parse_Command_Line); --hd-textures is consumed earlier
// (HDTextures::Consume_Arguments) and asked for separately.
static RhiForcedOptions ForcedByCommandLine;

// The environment variable that overrides an option (INI key), nullptr if none.
static const char *Forced_Option_Env(const char *ini_key)
{
	for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
		if (strcmp(info.ini_key, ini_key) == 0) {
			return info.env;
		}
	}
	static const struct { const char *IniKey; const char *Env; } others[] = {
		{ "RayTracedShadows",     "OPENW3D_RT_SHADOWS" },
		{ "RayTracedAO",          "OPENW3D_RT_AO" },
		{ "RayTracedAOStrength",  "OPENW3D_RT_AO_STRENGTH" },
		{ "SharpenStrength",      "OPENW3D_SHARPEN_STRENGTH" },
		{ "ClarityStrength",      "OPENW3D_CLARITY_STRENGTH" },
		{ "RayTracedReflections", "OPENW3D_RT_REFLECTIONS" },
		{ "RayTracedGI",          "OPENW3D_RT_GI" },
		{ "RayTracedRelight",     "OPENW3D_RT_RELIGHT" },
		{ "RayTracedSunContrast", "OPENW3D_RT_RELIGHT_AVERTED" },
		{ "VolumetricFogQuality", "OPENW3D_VOLUMETRIC_QUALITY" },
		{ "GroundClutterDensity", "OPENW3D_GROUND_CLUTTER_DENSITY" },
		{ "RockDisplacementHeight", "OPENW3D_ROCK_DISPLACEMENT_HEIGHT" },
		{ "ParallaxDepth",        "OPENW3D_PARALLAX_DEPTH" },
		{ "LevelGradesStrength",  "OPENW3D_LEVEL_GRADES_STRENGTH" },
		{ "SurfaceWearStrength",  "OPENW3D_SURFACE_WEAR_STRENGTH" },
		{ "Upscaler",             "OPENW3D_UPSCALER" },
		{ "RenderScalePercent",   "OPENW3D_RENDER_SCALE" },
		{ "HDTextures",           "OPENW3D_HD_TEXTURES" },
	};
	for (const auto &other : others) {
		if (strcmp(other.IniKey, ini_key) == 0) {
			return other.Env;
		}
	}
	return nullptr;
}

//-----------------------------------------------------------------------------
bool cUserOptions::Is_Forced(const char *ini_key)
{
	if (ini_key == nullptr) {
		return false;
	}
	if (ForcedByCommandLine.Has(ini_key)) {
		return true;
	}
	if (strcmp(ini_key, "HDTextures") == 0 && HDTextures::Is_Set_By_Command_Line()) {
		return true;
	}
	// OPENW3D_UPSCALER=dlaa also fixes the render scale at 100% (Rhi_Get_Render_Scale).
	if (strcmp(ini_key, "RenderScalePercent") == 0 && Rhi_Is_Dlaa_Name(getenv("OPENW3D_UPSCALER"))) {
		return true;
	}
	return Env_Forces(Forced_Option_Env(ini_key), [](const char *name) -> const char * { return getenv(name); });
}

// --visual-defaults: the code defaults instead of the INI values, so captures do not depend on the player's settings.
static bool Has_Visual_Defaults_Flag(int argc, char *argv[])
{
	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--visual-defaults") == 0) {
			return true;
		}
	}
	return false;
}

//-----------------------------------------------------------------------------
cUserOptions::ParseResult cUserOptions::Parse_Command_Line(int argc, char *argv[])
{
	ParseResult retcode = ParseResult::SUCCESS;

	if (!OpenW3D::Set_Config_File_Path_From_Command_Line(argc, argv)) {
		return ParseResult::FAILURE;
	}

	// Resolve the config file path before later arguments can change the working directory.
	OpenW3D::Get_Config_File_Path();

	// Upscaler settings from the video options; --upscaler / --render-scale below override them.
	{
		const int upscaler = Upscaler.Get();
		if (upscaler >= int(RhiUpscaler::NONE) && upscaler <= int(RhiUpscaler::FSR)) {
			Rhi_Set_Upscaler(RhiUpscaler(upscaler));
		} else if (upscaler == UPSCALER_OPTION_DLAA) {
			Rhi_Set_Upscaler(RhiUpscaler::DLSS);
			Rhi_Set_Dlaa(true);
		}
		Rhi_Set_Render_Scale(float(RenderScalePercent.Get()) / 100.0f);
		const bool visual_defaults = Has_Visual_Defaults_Flag(argc, argv);
		Rhi_Set_Ray_Traced_Shadows((visual_defaults ? DEFAULT_RT_SHADOWS : RayTracedShadows.Get()) != 0);
		Rhi_Set_Ray_Traced_AO((visual_defaults ? DEFAULT_RT_AO : RayTracedAO.Get()) != 0);
		Rhi_Set_Ray_Traced_AO_Strength(visual_defaults ? DEFAULT_RT_AO_STRENGTH : RayTracedAOStrength.Get());
		Rhi_Set_Ray_Traced_Reflections((visual_defaults ? DEFAULT_RT_REFLECTIONS : RayTracedReflections.Get()) != 0);
		Rhi_Set_Ray_Traced_GI((visual_defaults ? DEFAULT_RT_GI : RayTracedGI.Get()) != 0);
		Rhi_Set_Ray_Traced_Relight((visual_defaults ? DEFAULT_RT_RELIGHT : RayTracedRelight.Get()) != 0);
		Rhi_Set_Ray_Traced_Sun_Contrast((visual_defaults ? DEFAULT_RT_SUN_CONTRAST : RayTracedSunContrast.Get()) != 0);
		for (int e = 0; e < int(RhiEnhancement::COUNT); e++) {
			const RhiEnhancement which = RhiEnhancement(e);
			Rhi_Set_Enhancement(which, visual_defaults ? Rhi_Enhancement_Info(which).default_on : Enhancement_Option(which).Get() != 0);
		}
		Rhi_Set_Volumetric_Fog_Quality(visual_defaults ? DEFAULT_VOLUMETRIC_FOG_QUALITY : VolumetricFogQuality.Get());
		Rhi_Set_Ground_Clutter_Density(visual_defaults ? DEFAULT_GROUND_CLUTTER_DENSITY : GroundClutterDensity.Get());
		Rhi_Set_Rock_Displacement_Height(visual_defaults ? DEFAULT_ROCK_DISPLACEMENT_HEIGHT : RockDisplacementHeight.Get());
		Rhi_Set_Parallax_Depth(visual_defaults ? DEFAULT_PARALLAX_DEPTH : ParallaxDepth.Get());
		Rhi_Set_Surface_Wear_Strength(visual_defaults ? DEFAULT_SURFACE_WEAR_STRENGTH : SurfaceWearStrength.Get());
		Rhi_Set_Sharpen_Strength(visual_defaults ? DEFAULT_SHARPEN_STRENGTH : SharpenStrength.Get());
		Rhi_Set_Clarity_Strength(visual_defaults ? DEFAULT_CLARITY_STRENGTH : ClarityStrength.Get());
		Rhi_Set_Level_Grades_Strength(visual_defaults ? DEFAULT_LEVEL_GRADES_STRENGTH : LevelGradesStrength.Get());
		CCameraClass::Set_Field_Of_View(float(FieldOfView.Get()));
		Render2DClass::Set_UI_Scale(float(HudScale.Get()) / 100.0f);
		TimeManager::Set_Max_Fps(float(MaxFps.Get()));
		Rhi_Set_Reflex_Mode(Reflex.Get());
		// Only applied when set, so the audio and input defaults stay exactly as before.
		if (RawMouse.Get() != 0) DirectInput::Set_Raw_Mouse(true);
		if (LockMouse.Get() == 0) DirectInput::Set_Mouse_Lock(false);	// OpenW3D: lock mouse to window
		if (HeadphoneAudio.Get() != 0) WWAudioClass::Set_Headphone_Mode(true);
		if (Reverb.Get() != 0) WWAudioClass::Set_Reverb_Enabled(true);
		DebrisManager::Set_Enabled((visual_defaults ? DEFAULT_DEBRIS : Debris.Get()) != 0);
		PhysicsSceneClass::Set_Draw_Distance_Scale(float(DrawDistance.Get()) / 100.0f);
		PhysicsSceneClass::Set_Max_LOD_Detail(MaxLodDetail.Get() != 0);
		DecalMeshClass::Set_Lit_Decals(LitDecals.Get() != 0);
		HDTextures::Set_Default_Enabled(HDTexturesOption.Get() != 0);	// --hd-textures / OPENW3D_HD_TEXTURES win
		// Tests (rrtest.py live-check): start values as if the INI held them, "Key=value[,...]"; flags below still win.
		if (const char *init = getenv("OPENW3D_TEST_OPTION_INIT")) {
			LiveOptions::Set_Options_From_Text(init);
		}
	}

	//
	// Loop through all the command line arguments.
	//

	for (int i=1 ; i<argc ; i++) {
		const char *cmd = argv[i];

		const int capture_args = RenderCaptureClass::Parse_Argument(argc, argv, i);
		if (capture_args < 0) {
			retcode = FAILURE;
			break;
		}
		if (capture_args > 0) {
			i += capture_args - 1;
			continue;
		}

		if (strcmp(cmd, "--rhi") == 0) {
			// Vulkan is the only renderer; "--rhi vulkan" in older shortcuts still works.
			if (i + 1 >= argc || _stricmp(argv[i + 1], "vulkan") != 0) {
				fprintf(stderr, "--rhi: Vulkan is the only renderer; Direct3D 9 was removed.\n");
				retcode = FAILURE;
				break;
			}
			i++;
			continue;
		}

		if (strcmp(cmd, "--render-scale") == 0) {
			// World render resolution relative to the window (0.25..1), used by the upscalers.
			if (i + 1 >= argc) {
				retcode = FAILURE;
				break;
			}
			Rhi_Set_Render_Scale(float(atof(argv[i + 1])));
			ForcedByCommandLine.Mark("RenderScalePercent");
			i++;
			continue;
		}

		if (strcmp(cmd, "--rt-shadows") == 0 || strcmp(cmd, "--rt-ao") == 0 || strcmp(cmd, "--rt-reflections") == 0 ||
			strcmp(cmd, "--rt-gi") == 0 || strcmp(cmd, "--rt-relight") == 0) {
			// Ray traced sun shadows / ambient occlusion / reflections / indirect light (Vulkan): on or off.
			if (i + 1 >= argc || (_stricmp(argv[i + 1], "on") != 0 && _stricmp(argv[i + 1], "off") != 0)) {
				retcode = FAILURE;
				break;
			}
			const bool on = _stricmp(argv[i + 1], "on") == 0;
			if (strcmp(cmd, "--rt-shadows") == 0) {
				Rhi_Set_Ray_Traced_Shadows(on);
				ForcedByCommandLine.Mark("RayTracedShadows");
			} else if (strcmp(cmd, "--rt-ao") == 0) {
				Rhi_Set_Ray_Traced_AO(on);
				ForcedByCommandLine.Mark("RayTracedAO");
			} else if (strcmp(cmd, "--rt-reflections") == 0) {
				Rhi_Set_Ray_Traced_Reflections(on);
				ForcedByCommandLine.Mark("RayTracedReflections");
			} else if (strcmp(cmd, "--rt-relight") == 0) {
				Rhi_Set_Ray_Traced_Relight(on);
				ForcedByCommandLine.Mark("RayTracedRelight");
			} else {
				Rhi_Set_Ray_Traced_GI(on);
				ForcedByCommandLine.Mark("RayTracedGI");
			}
			i++;
			continue;
		}

		if (strcmp(cmd, "--visual-defaults") == 0) {
			// Read before the loop (code defaults instead of the INI); later flags still override.
			continue;
		}

		if (const RhiEnhancementInfo *enhancement = Rhi_Enhancement_By_Flag(cmd)) {
			// Vulkan enhancements (rhi_enhancements.h): <flag> on|off.
			if (i + 1 >= argc || (_stricmp(argv[i + 1], "on") != 0 && _stricmp(argv[i + 1], "off") != 0)) {
				retcode = FAILURE;
				break;
			}
			Rhi_Set_Enhancement(enhancement->which, _stricmp(argv[i + 1], "on") == 0);
			ForcedByCommandLine.Mark(enhancement->ini_key);
			i++;
			continue;
		}

		if (strcmp(cmd, "--lit-decals") == 0) {
			if (i + 1 >= argc) {
				retcode = FAILURE;
				break;
			}
			DecalMeshClass::Set_Lit_Decals(strcmp(argv[i + 1], "off") != 0 && strcmp(argv[i + 1], "0") != 0);
			ForcedByCommandLine.Mark("LitDecals");
			i++;
			continue;
		}

		if (strcmp(cmd, "--draw-distance") == 0) {
			// Draw distance: --draw-distance <percent, 100 = original, up to 300>
			if (i + 1 >= argc) {
				retcode = FAILURE;
				break;
			}
			PhysicsSceneClass::Set_Draw_Distance_Scale(float(atof(argv[i + 1])) / 100.0f);
			i++;
			continue;
		}

		if (strcmp(cmd, "--raw-mouse") == 0 || strcmp(cmd, "--headphone-audio") == 0 || strcmp(cmd, "--reverb") == 0 ||
			strcmp(cmd, "--debris") == 0 || strcmp(cmd, "--lock-mouse") == 0) {
			// Raw mouse input, headphone 3D audio (OpenAL HRTF), room reverb, lock mouse to window in menus: on|off
			if (i + 1 >= argc || (_stricmp(argv[i + 1], "on") != 0 && _stricmp(argv[i + 1], "off") != 0)) {
				retcode = FAILURE;
				break;
			}
			const bool on = _stricmp(argv[i + 1], "on") == 0;
			if (strcmp(cmd, "--raw-mouse") == 0) {
				DirectInput::Set_Raw_Mouse(on);
			} else if (strcmp(cmd, "--lock-mouse") == 0) {
				DirectInput::Set_Mouse_Lock(on);	// OpenW3D
			} else if (strcmp(cmd, "--debris") == 0) {
				DebrisManager::Set_Enabled(on);
			} else if (strcmp(cmd, "--headphone-audio") == 0) {
				WWAudioClass::Set_Headphone_Mode(on);
			} else {
				WWAudioClass::Set_Reverb_Enabled(on);
			}
			i++;
			continue;
		}

		if (strcmp(cmd, "--reflex") == 0) {
			// NVIDIA Reflex low latency: --reflex off|on|boost
			if (i + 1 >= argc) {
				retcode = FAILURE;
				break;
			}
			const char *mode = argv[i + 1];
			if (_stricmp(mode, "off") != 0 && _stricmp(mode, "on") != 0 && _stricmp(mode, "boost") != 0) {
				retcode = FAILURE;
				break;
			}
			Rhi_Set_Reflex_Mode(_stricmp(mode, "boost") == 0 ? 2 : _stricmp(mode, "on") == 0 ? 1 : 0);
			i++;
			continue;
		}

		if (strcmp(cmd, "--max-lod") == 0) {
			// Every object draws its most detailed LOD: --max-lod on|off
			if (i + 1 >= argc || (_stricmp(argv[i + 1], "on") != 0 && _stricmp(argv[i + 1], "off") != 0)) {
				retcode = FAILURE;
				break;
			}
			PhysicsSceneClass::Set_Max_LOD_Detail(_stricmp(argv[i + 1], "on") == 0);
			i++;
			continue;
		}

		if (strcmp(cmd, "--language") == 0) {
			// Language of the texts for this run: --language en|de|fr
			if (i + 1 >= argc) {
				retcode = FAILURE;
				break;
			}
			GameLanguage::Set_Override(argv[i + 1]);
			i++;
			continue;
		}

		if (strcmp(cmd, "--max-fps") == 0) {
			// Frame limiter: --max-fps <frames per second, 0 = off>
			if (i + 1 >= argc) {
				retcode = FAILURE;
				break;
			}
			TimeManager::Set_Max_Fps(float(atof(argv[i + 1])));
			i++;
			continue;
		}

		if (strcmp(cmd, "--fov") == 0 || strcmp(cmd, "--hud-scale") == 0) {
			// --fov <degrees, 0 = automatic, 1 = original stretched>; --hud-scale <percent, 100 = original> | auto
			if (i + 1 >= argc) {
				retcode = FAILURE;
				break;
			}
			if (strcmp(cmd, "--fov") == 0) {
				CCameraClass::Set_Field_Of_View(float(atof(argv[i + 1])));
			} else {
				Render2DClass::Set_UI_Scale(_stricmp(argv[i + 1], "auto") == 0 ? 0.0f : float(atof(argv[i + 1])) / 100.0f);
			}
			i++;
			continue;
		}

		if (strcmp(cmd, "--upscaler") == 0) {
			// World pass upscaler: none (bilinear), taau (built-in temporal), dlss, dlaa (DLSS at full
			// resolution) or fsr.
			RhiUpscaler upscaler;
			if (i + 1 >= argc || !Rhi_Parse_Upscaler(argv[i + 1], upscaler)) {
				retcode = FAILURE;
				break;
			}
			Rhi_Set_Upscaler(upscaler);
			Rhi_Set_Dlaa(Rhi_Is_Dlaa_Name(argv[i + 1]));
			ForcedByCommandLine.Mark("Upscaler");
			if (Rhi_Is_Dlaa_Name(argv[i + 1])) {
				ForcedByCommandLine.Mark("RenderScalePercent");	// DLAA runs at 100%
			}
			i++;
			continue;
		}

		if (strcmp(cmd, "--gamedir") == 0) {
			const char *argval = argv[i + 1];
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}
			Set_GameDir(argval);
			continue;
		}

		if (strcmp(cmd, "--ini") == 0) {
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}
			continue;
		}

		// Look for ip override.
		if (strcmp(cmd, "--ip") == 0) {
			const char *argval = argv[i + 1];
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}
			extern unsigned int g_ip_override;
			g_ip_override = ::inet_addr(argval);
			continue;
		}

		// See if multiple progrram instances are allowed.
		if (strcmp(cmd, "--multi") == 0) {
			SingletonInstanceKeeperClass::Allow_Multiple_Instances(true);
			continue;
		}

		if (strcmp(cmd, "--regmod") == 0) {
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}
			fprintf(stderr, "%s", "Registry modifiers (--regmod) have been deprecated, use --ini instead. \n");
			retcode = FAILURE;
			continue;
		}

		if (strcmp(cmd, "--slave") == 0) {
			SlaveMaster.Set_Slave_Mode(true);
			DebugManager::Set_Is_Slave(true);

			// Save out process ID so our master server can find us.
			RegistryClass reg(APPLICATION_SUB_KEY_NAME);
			if (reg.Is_Valid()) {
				reg.Set_Int("ProcessId", GetCurrentProcessId());
			}

			RegistryClass::Set_Read_Only(true);
			continue;
		}

		if (strcmp(cmd, "--startserver") == 0) {
            const char *argval = argv[i + 1];
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}
			Set_Server_INI_File(argval);
			continue;
		}

		if (strcmp(cmd, "--gamespyserver") == 0) {
            const char *argval = argv[i + 1];
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}
			char server_config_file[MAX_PATH];
			strcpy(server_config_file, argval);
			WWDEBUG_SAY(("Set to load gamespy server settings from config file %s\n", server_config_file));
			RawFileClass file(server_config_file);
			if (file.Is_Available()) {
				ServerSettingsClass::Set_Settings_File_Name(server_config_file);

				RegistryClass registry (APPLICATION_SUB_KEY_NAME_WOLSETTINGS);
				if (registry.Is_Valid ()) {
					registry.Set_Int(AutoRestartClass::REG_VALUE_AUTO_RESTART_FLAG, 1);
					registry.Set_Int(AutoRestartClass::REG_VALUE_AUTO_RESTART_TYPE, 0);
				}
				cGameSpyAdmin::Set_Is_Server_Gamespy_Listed(true);
				GameSpyQnR.Enable_Reporting(true);
			}
			continue;
		}

		if (strcmp(cmd, "--nodx") == 0) {
			ConsoleBox.Set_Exclusive(true);
			continue;
		}

#ifndef BETACLIENT
		if (strcmp(cmd, "--gamespy-connect") == 0) {
			const char *argval = argv[i + 1];
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}
			uint16_t port = 4848;
			uint32_t addr = 0;

            char *saddr_mem = nullptr;
            const char *saddr = argval;
            const char *tport = strchr(argval, ':');
			if (tport) {
                char *end_port = nullptr;
                int arg_port = strtol(tport + 1, &end_port, 10);
                if (end_port != nullptr && *end_port != '\0') {
                    return FAILURE;
                }
                if (arg_port != 0 || arg_port > 0) {
                    port = uint16_t(arg_port);
                }
                saddr = saddr_mem = new char[tport - argval + 1];
                memcpy(saddr_mem, argval, tport - argval);
                saddr_mem[tport - argval] = '\0';
			}

			addr = ::inet_addr(argval);

            delete[] saddr_mem;

			cGameSpyAdmin::Set_Game_Host_Ip(addr);
			cGameSpyAdmin::Set_Game_Host_Port(port);
			cGameSpyAdmin::Set_Is_Launch_From_Gamespy_Requested(true);
			continue;
		}

		if (strcmp(cmd, "--gamespy-netplayername") == 0) {
			const char *argval = argv[i + 1];
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}

			cUserOptions::GameSpyNickname.Set(argval);
			cGameSpyAdmin::Set_Is_Launch_From_Gamespy_Requested(true);
			continue;
		}

		if (strcmp(cmd, "--gamespy-password") == 0) {
			const char *argval = argv[i + 1];
			i++;
			if (i >= argc) {
				retcode = FAILURE;
				break;
			}

			WideStringClass wide_password;
			wide_password.Convert_From(argval);
			cGameSpyAdmin::Set_Password_Attempt(wide_password);
		}
#endif // !BETACLIENT

		if (strcmp(cmd, "--help") == 0) {
			retcode = ParseResult::PRINT_HELP;
			break;
		}

		retcode = ParseResult::FAILURE;
		break;
	}

	// Smooth vehicle and character meshes (hdmesh.h) are read by the asset manager, not the device. A flag or
	// OPENW3D_SMOOTH_VEHICLES / _CHARACTERS / _BUILDINGS is an explicit value (the variable wins, as for the other
	// enhancements); the INI value or --visual-defaults is a default, which capture runs count as off.
	for (const auto &mesh_option : { std::make_pair(RhiEnhancement::SMOOTH_VEHICLES, HDMeshes::Group::VEHICLES),
			std::make_pair(RhiEnhancement::SMOOTH_CHARACTERS, HDMeshes::Group::CHARACTERS),
			std::make_pair(RhiEnhancement::SMOOTH_BUILDINGS, HDMeshes::Group::BUILDINGS) }) {
		const RhiEnhancementInfo &info = Rhi_Enhancement_Info(mesh_option.first);
		const char *env = getenv(info.env);
		const bool on = Env_Switch_On(env != nullptr && env[0] != 0 ? env : nullptr, Rhi_Get_Enhancement(mesh_option.first));
		if (Is_Forced(info.ini_key)) {
			HDMeshes::Set_Enabled(on, mesh_option.second);
		} else {
			HDMeshes::Set_Default_Enabled(on, mesh_option.second);
		}
	}
	// HD HUD pictures (hdtexture_hud.h): read by the texture loader, the same rules as the smooth meshes.
	{
		const RhiEnhancementInfo &info = Rhi_Enhancement_Info(RhiEnhancement::HD_HUD);
		const char *env = getenv(info.env);
		const bool on = Env_Switch_On(env != nullptr && env[0] != 0 ? env : nullptr, Rhi_Get_Enhancement(RhiEnhancement::HD_HUD));
		if (Is_Forced(info.ini_key)) {
			HDTextures::Set_Hud_Enabled(on);
		} else {
			HDTextures::Set_Hud_Default_Enabled(on);
		}
	}

	// Return true if command line options scanned OK.
	return retcode;
}

void cUserOptions::Print_Command_Line_Help(bool error)
{
	FILE *file = error ? stderr : stdout;

	auto exe_file = cPathUtil::GetExecutableFile().filename();
	
	fprintf(file, "usage: %s [--ip IP] [--multi] [--regmod MOD] [--slave] [--startserver INI]\n", exe_file.string().c_str());
	fprintf(file, "    [--gamedir PATH]\n");
	fprintf(file, "    [--ini PATH]\n");
	fprintf(file, "    [--gamespyserver ADDRESS] [--nodx]\n");
#ifndef BETACLIENT
	fprintf(file, "    [--gamespy-connect IP[:PORT]]\n");
	fprintf(file, "    [--gamespy-netplayername NAME]\n");
	fprintf(file, "    [--gamespy-password PASSWORD]\n");
#endif
	fprintf(file, "    [--help]\n");
	fprintf(file, "renderer (OpenW3D):\n");
	fprintf(file, "    [--upscaler none|taau|dlss|fsr] [--render-scale 0.25..1]\n");
	fprintf(file, "    [--rt-shadows|--rt-ao|--rt-reflections|--rt-gi|--rt-relight on|off]\n");
	fprintf(file, "    [--bump-maps|--smooth-silhouettes|--soft-particles|--volumetric-fog on|off]\n");
	fprintf(file, "    [--dynamic-lights|--emissive-lights|--water|--hdr|--lit-decals on|off]\n");
	fprintf(file, "    [--motion-blur|--volumetric-smoke|--grass on|off]\n");
	fprintf(file, "    [--filmic|--clouds|--aerial-haze|--shadow-maps|--ssao|--contact-shadows|--headlights|--materials|--detail-textures|--lens|--impact-craters|--ambient-life|--metal-glint|--viewmodel-sun-fade|--sun-shafts|--viewmodel-shadows|--eye-adaptation|--level-grades|--vehicle-dirt|--relit-world|--generated-normal-maps on|off]\n");
	fprintf(file, "    [--visual-defaults (code defaults instead of the saved video options)]\n");
	fprintf(file, "    [--draw-distance PERCENT (100..300)] [--max-lod on|off] [--reflex off|on|boost]\n");
	fprintf(file, "    [--raw-mouse|--headphone-audio|--reverb|--debris|--lock-mouse on|off]\n");
	fprintf(file, "    [--fov DEGREES (0 = automatic, 1 = original stretched)] [--hud-scale PERCENT|auto] [--max-fps FPS (0 = off)] [--language en|de|fr]\n");
}



//-----------------------------------------------------------------------------
void cUserOptions::Set_GameDir(const char *gamedir)
{
	GameDir.Set(gamedir);
}

//-----------------------------------------------------------------------------
void cUserOptions::Set_Server_INI_File(const char *ini_file)
{
	char server_config_file[MAX_PATH];
	strcpy(server_config_file, ini_file);
	WWDEBUG_SAY(("Set to load server settings from config file %s\n", server_config_file));
	RawFileClass file(server_config_file);
	if (file.Is_Available()) {
		ServerSettingsClass::Set_Settings_File_Name(server_config_file);

		RegistryClass registry (APPLICATION_SUB_KEY_NAME_WOLSETTINGS);
		if (registry.Is_Valid ()) {
			registry.Set_Int(AutoRestartClass::REG_VALUE_AUTO_RESTART_FLAG, 1);
			registry.Set_Int(AutoRestartClass::REG_VALUE_AUTO_RESTART_TYPE, 1);
		}
	}
}

//-----------------------------------------------------------------------------
void cUserOptions::Set_Bandwidth_Type(BANDWIDTH_TYPE_ENUM bandwidth_type)
{
	if (cGameSpyAdmin::Is_Gamespy_Game()) {
		GameSpyBandwidthType.Set(bandwidth_type);
	} else {
		BandwidthType.Set(bandwidth_type);
	}

	if (bandwidth_type != BANDWIDTH_CUSTOM) {
		if (bandwidth_type == BANDWIDTH_AUTO && BandwidthCheckerClass::Got_Bandwidth()) {
			unsigned int bps = BandwidthCheckerClass::Get_Upstream_Bandwidth();
			WWASSERT(bps > 0);
			BandwidthBps.Set(bps);
		} else {
			unsigned int bps = cBandwidth::Get_Bandwidth_Bps_From_Type(bandwidth_type);
			WWASSERT(bps > 0);
			BandwidthBps.Set(bps);
		}
	}
}

//-----------------------------------------------------------------------------
BANDWIDTH_TYPE_ENUM cUserOptions::Get_Bandwidth_Type(void)
{
	if (cGameSpyAdmin::Is_Gamespy_Game()) {
		return (BANDWIDTH_TYPE_ENUM) GameSpyBandwidthType.Get();
	} else {
		return (BANDWIDTH_TYPE_ENUM) BandwidthType.Get();
	}
}

//-----------------------------------------------------------------------------
void cUserOptions::Set_Bandwidth_Bps(int bandwidth_bps)
{
	WWASSERT(bandwidth_bps > 0);

	if (cGameSpyAdmin::Is_Gamespy_Game()) {
		GameSpyBandwidthType.Set(BANDWIDTH_CUSTOM);
	} else {
		BandwidthType.Set(BANDWIDTH_CUSTOM);
	}

	BandwidthBps.Set(bandwidth_bps);
}

/*
cRegistryInt cUserOptions::GameListFilterMaxPing(				APPLICATION_SUB_KEY_NAME_NETOPTIONS, "GameListFilterMaxPing",								9999);
cRegistryInt cUserOptions::GameListFilterMinPlayersPresent(	APPLICATION_SUB_KEY_NAME_NETOPTIONS, "GameListFilterMinPlayersPresent",					0);
cRegistryInt cUserOptions::GameListFilterMaxPlayersPresent(	APPLICATION_SUB_KEY_NAME_NETOPTIONS, "GameListFilterMaxPlayersPresent",					99);
cRegistryInt cUserOptions::GameListFilterMaxPlayersPermitted( APPLICATION_SUB_KEY_NAME_NETOPTIONS, "GameListFilterMaxPlayersPermitted",			99);
cRegistryBool cUserOptions::GameListFilterShowPrivateGames(	APPLICATION_SUB_KEY_NAME_NETOPTIONS, "GameListFilterShowPrivateGames",					true);
cRegistryBool cUserOptions::GameListFilterShowOnlyDedicatedGames(	APPLICATION_SUB_KEY_NAME_NETOPTIONS, "GameListFilterShowOnlyDedicatedGames",	false);
cRegistryBool cUserOptions::GameListFilterShowOnlyGamesIRankFor(	APPLICATION_SUB_KEY_NAME_NETOPTIONS, "GameListFilterShowOnlyGamesIRankFor",	false);
*/

		/*
		//
		// Gamespy client launch params.
		// All 3 must be specified.
		// Example: Renegade.exe GAMESPY_IPADDR=192.168.10.100 GAMESPY_PORT=3333 GAMESPY_NICKNAME="Bob 1234"
		//
		const char * param = nullptr;
		char * value = nullptr;

		param = "GAMESPY_IPADDR=";
		value = ::strstr(cmd, param);
		if (value != nullptr) {
			value += ::strlen(param);
			uint32_t ip = ::inet_addr(value);
			cGameSpyAdmin::Set_Game_Host_Ip(ip);
			cGameSpyAdmin::Set_Is_Launch_From_Gamespy_Requested(true);
			continue;
		}

		param = "GAMESPY_PORT=";
		value = ::strstr(cmd, param);
		if (value != nullptr) {
			value += ::strlen(param);
			uint16_t port = (uint16_t)::atol(value);
			cGameSpyAdmin::Set_Game_Host_Port(port);
			cGameSpyAdmin::Set_Is_Launch_From_Gamespy_Requested(true);
			continue;
		}

		param = "GAMESPY_NICKNAME=";
		value = ::strstr(cmd, param);
		if (value != nullptr) {
			value += ::strlen(param);
			WideStringClass nickname;
			char temp[200] = "";
			char seps[]   = "\"";
			char * start_token = ::strtok(value, seps);
			if (start_token != nullptr) {
				start_token++;
			}
			char * end_token = ::strtok(nullptr, seps);
			if (end_token != nullptr && end_token > start_token) {
				::strncpy(temp, start_token, end_token - start_token);
				temp[end_token - start_token] = 0;
			}

			nickname.Convert_From(temp);
			cGameSpyAdmin::Set_Player_Nickname(nickname);
			cGameSpyAdmin::Set_Is_Launch_From_Gamespy_Requested(true);
			continue;
		}
		*/

		/*
		char nickname[300] = "";
		::sscanf(nickname_param, "%s", nickname);
		nickname[::strlen(nickname) - 1] = ' ';
		nickname[0] = ' ';

		char nickname2[300] = "";
		::sscanf(nickname, "%s", nickname2);
		*/

		/*
		char seps[]   = "\"";
		char * start_token = ::strtok(nickname_param, seps);
		if (start_token != nullptr) {
			start_token++;
		}
		char * end_token = ::strtok(nullptr, seps);
		char nickname2[300] = "";
		if (end_token != nullptr && end_token > start_token) {
			char nickname2[300] = "";
			::strncpy(nickname2, start_token, end_token - start_token);
			nickname2[end_token - start_token] = 0;
		}
		*/

		/*
		WideStringClass wide_nickname;
		wide_nickname.Convert_From(nickname2);
		cGameSpyAdmin::Set_Player_Nickname(wide_nickname);
		*/
