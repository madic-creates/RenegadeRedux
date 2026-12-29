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
// Filename:     useroptions.h
// Author:       Tom Spencer-Smith
// Date:         Dec 1999
// Description:
//
//-----------------------------------------------------------------------------
#if defined(_MSV_VER)
#pragma once
#endif

#ifndef USEROPTIONS_H
#define USEROPTIONS_H

#include "regbool.h"
#include "regint.h"
#include "regfloat.h"
#include "boolean.h"
#include "regstring.h"
#include "bandwidth.h"
#include "rhi/rhi_enhancements.h"


//-----------------------------------------------------------------------------
//
// Various options that the player chooses
//
// Upscaler value an older config may hold for DLAA (now DLSS at a 100% render scale); 0-3 are the
// RhiUpscaler values.
const int UPSCALER_OPTION_DLAA = 4;

class cUserOptions
{
	public:
		enum ParseResult {
			SUCCESS,
			FAILURE,
			PRINT_HELP,
		};

		static ParseResult Parse_Command_Line(int argc, char *argv[]);
		static void Print_Command_Line_Help(bool error);

		static void Set_GameDir(const char *gamedir);

		static void Set_Server_INI_File(const char *ini_file);

		static void Set_Bandwidth_Type(BANDWIDTH_TYPE_ENUM bandwidth_type);
		static BANDWIDTH_TYPE_ENUM Get_Bandwidth_Type(void);
		static void Set_Bandwidth_Bps(int bandwidth_bbs);;

		static cRegistryString GameDir;

		static cRegistryBool ShowNamesOnSoldier;
		static cRegistryBool SkipQuitConfirmDialog;
		static cRegistryBool SkipIngameQuitConfirmDialog;
		static cRegistryBool CameraLockedToTurret;
		static cRegistryBool PermitDiagLogging;

		static cRegistryInt Sku;

		static cRegistryInt BandwidthBps;
		static cRegistryInt BandwidthType;

		static cRegistryInt		GameSpyBandwidthType;
		static cRegistryInt		PreferredGameSpyNic;
		static cRegistryString	GameSpyNickname;
		static cRegistryInt		GameSpyGamePort;
		static cRegistryInt		GameSpyQueryPort;
		static cRegistryInt		SplashCount;
		static cRegistryBool	DoneClientBandwidthTest;

		static cRegistryInt PreferredLanNic;

		static cRegistryInt NetUpdateRate;
		// Video options tab: world upscaler (RhiUpscaler, or UPSCALER_OPTION_DLAA) and render scale in
		// percent; applied at start-up.
		static cRegistryInt Upscaler;
		static cRegistryInt RenderScalePercent;
		// Video options tab: ray traced sun shadows and ambient occlusion (Vulkan); applied at start-up.
		static cRegistryInt RayTracedShadows;
		static cRegistryInt RayTracedAO;
		static cRegistryInt RayTracedAOStrength;
		static cRegistryInt RayTracedReflections;
		static cRegistryInt RayTracedGI;
		static cRegistryInt RayTracedRelight;
		static cRegistryInt RayTracedSunContrast;
		static cRegistryInt BumpMaps;
		static cRegistryInt SmoothSilhouettes;
		static cRegistryInt SoftParticles;
		static cRegistryInt VolumetricFog;
		static cRegistryInt VolumetricFogQuality;	// 1 low, 2 medium, 3 high
		static cRegistryInt GroundClutterDensity;	// 1 low, 2 high (RhiEnhancement::GROUND_CLUTTER)
		static cRegistryInt VolumetricSmoke;
		static cRegistryInt DynamicLights;
		static cRegistryInt Hdr;
		static cRegistryInt EmissiveLights;
		static cRegistryInt Water;
		static cRegistryInt Grass;
		// Visual upgrade toggles (rhi_enhancements.h rows FILMIC .. LENS).
		static cRegistryInt Filmic;
		static cRegistryInt Clouds;
		static cRegistryInt AerialHaze;
		static cRegistryInt ShadowMaps;
		static cRegistryInt ScreenSpaceAO;
		static cRegistryInt Materials;
		static cRegistryInt DetailTextures;
		static cRegistryInt Lens;
		static cRegistryInt Sharpen;
		static cRegistryInt GroundClutter;			// phase 3 (rhi_enhancements.h GROUND_CLUTTER)
		static cRegistryInt SmoothVehicles;			// phase 3 (rhi_enhancements.h SMOOTH_VEHICLES, hdmesh.h)
		static cRegistryInt RockDisplacement;		// phase 3 (rhi_enhancements.h ROCK_DISPLACEMENT, vk_displace.h)
		static cRegistryInt SharpHudText;			// HUD counters from a TrueType font (rhi_enhancements.h SHARP_HUD_TEXT, font3d_sharp.h)
		static cRegistryInt TerrainMapping;			// rhi_enhancements.h TERRAIN_MAPPING (vk_terrain.h)
		static cRegistryInt SmoothCharacters;		// rhi_enhancements.h SMOOTH_CHARACTERS, hdmesh.h
		static cRegistryInt HdMovies;				// rhi_enhancements.h HD_MOVIES (BinkMovie/hdmovie.h)
		static cRegistryInt SkinShading;			// rhi_enhancements.h SKIN_SHADING (vk_skin.h)
		static cRegistryInt ImpactCraters;			// rhi_enhancements.h IMPACT_CRATERS (rhi_crater.h, Combat/traces.cpp)
		static cRegistryInt SmoothBuildings;		// rhi_enhancements.h SMOOTH_BUILDINGS, hdmesh.h
		static cRegistryInt HdHud;					// rhi_enhancements.h HD_HUD (hdtexture_hud.h)
		static cRegistryInt AmbientLife;			// rhi_enhancements.h AMBIENT_LIFE (rhi_ambient_life.h, Combat/ambientlife.cpp)
		static cRegistryInt MetalGlint;				// rhi_enhancements.h METAL_GLINT (rhi_metal_glint.h, vk_traces.cpp)
		static cRegistryInt ViewModelSunFade;		// rhi_enhancements.h VIEWMODEL_SUN_FADE (wwphys sun_test.h)
		static cRegistryInt SunShafts;				// rhi_enhancements.h SUN_SHAFTS (vk_sun_shafts.h)
		static cRegistryInt ViewModelShadows;		// rhi_enhancements.h VIEWMODEL_SHADOWS (wwphys sun_test.h, vk_rt_instance.h)
		static cRegistryInt VehicleDirt;				// rhi_enhancements.h VEHICLE_DIRT (rhi_vehicle_dirt.h)
		static cRegistryInt RelitWorld;				// rhi_enhancements.h RELIT_WORLD (vk_relit_world.h)
		static cRegistryInt GeneratedNormalMaps;	// rhi_enhancements.h GENERATED_NORMAL_MAPS (hdnormal_line.h, Texture::Get_Normal_Map)
		static cRegistryInt EyeAdaptation;			// rhi_enhancements.h EYE_ADAPTATION (vk_eye_adapt.h)
		static cRegistryInt LevelGrades;			// rhi_enhancements.h LEVEL_GRADES (vk_level_look.h)
		static cRegistryInt ImpactEffects;			// rhi_enhancements.h IMPACT_EFFECTS (rhi_impact_effects.h, Combat/ambientlife.cpp)
		static cRegistryInt RockDisplacementHeight;	// cm, 35..100 (default 70)
		static cRegistryInt ParallaxMapping;		// rhi_enhancements.h PARALLAX_MAPPING (vk_parallax.h)
		static cRegistryInt LevelGradesStrength;	// percent of the level colour look, 0..200 (default 100, 0 = neutral)
		static cRegistryInt ParallaxDepth;			// percent of the setup's relief, 50..200 (default 100)
		static cRegistryInt SurfaceWear;			// rhi_enhancements.h SURFACE_WEAR (vk_wear.h)
		static cRegistryInt SurfaceWearStrength;	// percent, 0..200 (default 100)
		static cRegistryInt ContactShadows;			// rhi_enhancements.h CONTACT_SHADOWS, vk_contact_shadows.h
		static cRegistryInt Headlights;				// rhi_enhancements.h HEADLIGHTS, vk_headlights.h
		static cRegistryInt SharpenStrength;		// percent, CAS sharpness (0 = CAS off)
		static cRegistryInt ClarityStrength;		// percent, Clarity local contrast (0 = off)
		// The registry option of an enhancement table row (key and default from rhi_enhancements.h).
		static cRegistryInt &Enhancement_Option(RhiEnhancement which);
		// True when a command-line flag or an environment variable forces the option with this INI key for this
		// run: the options screen greys its control out, shows the forced value and does not save it.
		static bool Is_Forced(const char *ini_key);
		static cRegistryInt FieldOfView;
		static cRegistryInt HudScale;
		static cRegistryInt MaxFps;
		static cRegistryInt LitDecals;
		static cRegistryInt Reflex;
		static cRegistryInt RawMouse;
		static cRegistryInt LockMouse;		// OpenW3D: lock mouse to window in menus (1 = original)
		static cRegistryInt HeadphoneAudio;
		static cRegistryInt Reverb;
		static cRegistryInt Debris;
		static cRegistryInt DrawDistance;
		static cRegistryInt MaxLodDetail;
		static cRegistryInt MotionBlur;
		static cRegistryInt HDTexturesOption;
		static cRegistryFloat ClientHintFactor;
		static cRegistryFloat MaxFacingPenalty;
		static cRegistryFloat IrrelevancePenalty;

		static cRegistryInt ResultsLogNumber;

	private:
};

//-----------------------------------------------------------------------------
#endif // USEROPTIONS_H










/*
		static cRegistryInt	GameListFilterMaxPing;
		static cRegistryInt	GameListFilterMinPlayersPresent;
		static cRegistryInt	GameListFilterMaxPlayersPresent;
		static cRegistryInt	GameListFilterMaxPlayersPermitted;
		static cRegistryBool	GameListFilterShowPrivateGames;
		static cRegistryBool	GameListFilterShowOnlyDedicatedGames;
		static cRegistryBool	GameListFilterShowOnlyGamesIRankFor;
*/
