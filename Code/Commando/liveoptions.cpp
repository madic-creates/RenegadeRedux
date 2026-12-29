#include "liveoptions.h"

#include "always.h"
#include "combat.h"
#include "datasafe.h"
#include "decalmsh.h"
#include "dx8wrapper.h"
#include "hdmesh.h"
#include "hdtexture.h"
#include "localtext.h"
#include "useroptions.h"
#include "widestring.h"
#include "ww3d.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace
{
	bool Requested = false;
	bool TexturesPending = false;		// the HD texture switch changed: the next apply reloads the textures
	bool FailurePending = false;		// the last apply switched something off: Take_Failure reports it once
	RhiApplyResult LastResult = {};

	struct RtOption
	{
		const char *IniKey;
		cRegistryInt *Option;
		void (*Set) (bool on);
	};
}

void LiveOptions::Request_Apply (void)
{
	Requested = true;
}

const RhiApplyResult &LiveOptions::Last_Result (void)
{
	return LastResult;
}

bool LiveOptions::Take_Failure (void)
{
	const bool failed = FailurePending;
	FailurePending = false;
	return failed;
}

void LiveOptions::Apply_Pending (void)
{
	if (!Requested) {
		return;
	}
	Requested = false;
	RhiDevice *device = DX8Wrapper::_Get_D3D_Device8 ();
	if (device == nullptr) {
		return;
	}
	if (TexturesPending) {
		device->RequestOptionsRebuild (REBUILD_TEXTURES);		// HD textures: not part of the renderer's option snapshot
		TexturesPending = false;
	}
	// The wait text only when there is something to rebuild (closing the options without a change shows nothing).
	if (device->PendingOptionsRebuild () != 0) {
		Draw_Wait_Message (WideStringClass (Local_Text (U_CHAR ("Applying graphics settings..."))));
	}
	GenericDataSafeClass::Debug_Verify ("apply: before");	// OPENW3D_DATASAFE_LOG only
	DX8Wrapper::Apply_Options (LastResult);
	GenericDataSafeClass::Debug_Verify ("apply: after rebuild");
	FailurePending = Apply_Failure_Shown (LastResult.failed_enhancement, LastResult.failed_upscaler);
	if (LastResult.rebuilt & REBUILD_TEXTURES) {
		WW3D::_Invalidate_Textures ();
		GenericDataSafeClass::Debug_Verify ("apply: after texture invalidation");
	}
}

namespace
{
	cRegistryInt *Find_Option (const char *ini_key)
	{
		for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
			if (_stricmp (info.ini_key, ini_key) == 0) {
				return &cUserOptions::Enhancement_Option (info.which);
			}
		}
		static const struct { const char *IniKey; cRegistryInt *Option; } others[] = {
			{ "RayTracedShadows",     &cUserOptions::RayTracedShadows },
			{ "RayTracedAO",          &cUserOptions::RayTracedAO },
			{ "RayTracedReflections", &cUserOptions::RayTracedReflections },
			{ "RayTracedGI",          &cUserOptions::RayTracedGI },
			{ "RayTracedRelight",     &cUserOptions::RayTracedRelight },
			{ "RayTracedSunContrast", &cUserOptions::RayTracedSunContrast },
			{ "RayTracedAOStrength",  &cUserOptions::RayTracedAOStrength },
			{ "SharpenStrength",      &cUserOptions::SharpenStrength },
			{ "ClarityStrength",      &cUserOptions::ClarityStrength },
			{ "VolumetricFogQuality", &cUserOptions::VolumetricFogQuality },
			{ "GroundClutterDensity", &cUserOptions::GroundClutterDensity },
			{ "RockDisplacementHeight", &cUserOptions::RockDisplacementHeight },
			{ "ParallaxDepth",        &cUserOptions::ParallaxDepth },
			{ "LevelGradesStrength",  &cUserOptions::LevelGradesStrength },
			{ "SurfaceWearStrength",  &cUserOptions::SurfaceWearStrength },
			{ "Upscaler",             &cUserOptions::Upscaler },
			{ "RenderScalePercent",   &cUserOptions::RenderScalePercent },
			{ "HDTextures",           &cUserOptions::HDTexturesOption },
			{ "HDTexturesOption",     &cUserOptions::HDTexturesOption },
			{ "LitDecals",            &cUserOptions::LitDecals },
		};
		for (const auto &other : others) {
			if (_stricmp (other.IniKey, ini_key) == 0) {
				return other.Option;
			}
		}
		return nullptr;
	}
}

bool LiveOptions::Get_Option (const char *ini_key, int &value)
{
	cRegistryInt *option = ini_key != nullptr ? Find_Option (ini_key) : nullptr;
	if (option == nullptr) {
		return false;
	}
	value = option->Get ();
	return true;
}

bool LiveOptions::Set_Option (const char *ini_key, int value)
{
	if (ini_key == nullptr) {
		return false;
	}
	for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
		if (_stricmp (info.ini_key, ini_key) == 0) {
			cUserOptions::Enhancement_Option (info.which).Set (value != 0 ? 1 : 0);
			Rhi_Set_Enhancement (info.which, value != 0);
			if (info.which == RhiEnhancement::SMOOTH_VEHICLES) {
				HDMeshes::Set_Enabled (value != 0);		// models loaded from now on, i.e. fully from the next map
			} else if (info.which == RhiEnhancement::SMOOTH_CHARACTERS) {
				HDMeshes::Set_Enabled (value != 0, HDMeshes::Group::CHARACTERS);
			} else if (info.which == RhiEnhancement::SMOOTH_BUILDINGS) {
				HDMeshes::Set_Enabled (value != 0, HDMeshes::Group::BUILDINGS);
			} else if (info.which == RhiEnhancement::HD_HUD) {
				// The loaded HUD textures are reloaded by the next apply, only when the effective switch changed (like HD
				// textures); the HUD's coordinates follow the original's size (TextureClass::Get_Original_Width).
				const bool was_enabled = HDTextures::Is_Hud_Enabled ();
				HDTextures::Set_Hud_Enabled (value != 0);
				if (HDTextures::Is_Hud_Enabled () != was_enabled) {
					TexturesPending = true;
				}
			}
			return true;
		}
	}
	static const RtOption rt_options[] = {
		{ "RayTracedShadows",     &cUserOptions::RayTracedShadows,     Rhi_Set_Ray_Traced_Shadows },
		{ "RayTracedAO",          &cUserOptions::RayTracedAO,          Rhi_Set_Ray_Traced_AO },
		{ "RayTracedReflections", &cUserOptions::RayTracedReflections, Rhi_Set_Ray_Traced_Reflections },
		{ "RayTracedGI",          &cUserOptions::RayTracedGI,          Rhi_Set_Ray_Traced_GI },
		{ "RayTracedRelight",     &cUserOptions::RayTracedRelight,     Rhi_Set_Ray_Traced_Relight },
		{ "RayTracedSunContrast", &cUserOptions::RayTracedSunContrast, Rhi_Set_Ray_Traced_Sun_Contrast },
	};
	for (const RtOption &rt : rt_options) {
		if (_stricmp (rt.IniKey, ini_key) == 0) {
			rt.Option->Set (value != 0 ? 1 : 0);
			rt.Set (value != 0);
			return true;
		}
	}
	if (_stricmp (ini_key, "RayTracedAOStrength") == 0) {
		cUserOptions::RayTracedAOStrength.Set (value);
		Rhi_Set_Ray_Traced_AO_Strength (value);
		return true;
	}
	// Sharpening strengths: read every frame by the device (vk_post.cpp), no rebuild.
	if (_stricmp (ini_key, "SharpenStrength") == 0) {
		cUserOptions::SharpenStrength.Set (value);
		Rhi_Set_Sharpen_Strength (value);
		return true;
	}
	if (_stricmp (ini_key, "ClarityStrength") == 0) {
		cUserOptions::ClarityStrength.Set (value);
		Rhi_Set_Clarity_Strength (value);
		return true;
	}
	// Rock displacement height: read per draw by the device (vk_draw.cpp, fall[2].x), no rebuild.
	if (_stricmp (ini_key, "RockDisplacementHeight") == 0) {
		const int cm = value < 35 ? 35 : value > 100 ? 100 : value;
		cUserOptions::RockDisplacementHeight.Set (cm);
		Rhi_Set_Rock_Displacement_Height (cm);
		return true;
	}
	// Parallax depth: read per draw by the device (vk_draw.cpp, the parallax uniform), no rebuild.
	if (_stricmp (ini_key, "ParallaxDepth") == 0) {
		const int percent = value < 50 ? 50 : value > 200 ? 200 : value;
		cUserOptions::ParallaxDepth.Set (percent);
		Rhi_Set_Parallax_Depth (percent);
		return true;
	}
	// Level colour look strength: read every frame by the device (vk_hdr.cpp Update_Level_Look), no rebuild.
	if (_stricmp (ini_key, "LevelGradesStrength") == 0) {
		const int percent = value < 0 ? 0 : value > 200 ? 200 : value;
		cUserOptions::LevelGradesStrength.Set (percent);
		Rhi_Set_Level_Grades_Strength (percent);
		return true;
	}
	// Surface wear strength: read per draw by the device (vk_draw.cpp, the wear uniform), no rebuild.
	if (_stricmp (ini_key, "SurfaceWearStrength") == 0) {
		const int percent = value < 0 ? 0 : value > 200 ? 200 : value;
		cUserOptions::SurfaceWearStrength.Set (percent);
		Rhi_Set_Surface_Wear_Strength (percent);
		return true;
	}
	if (_stricmp (ini_key, "VolumetricFogQuality") == 0) {
		cUserOptions::VolumetricFogQuality.Set (value);
		Rhi_Set_Volumetric_Fog_Quality (value);
		return true;
	}
	// Ground clutter density: re-plants while the clutter is on (REBUILD_SCATTER).
	if (_stricmp (ini_key, "GroundClutterDensity") == 0) {
		cUserOptions::GroundClutterDensity.Set (value <= 1 ? 1 : 2);
		Rhi_Set_Ground_Clutter_Density (value);
		return true;
	}
	if (_stricmp (ini_key, "Upscaler") == 0) {
		// 0-3 the RhiUpscaler values, UPSCALER_OPTION_DLAA DLSS at the full resolution (as Parse_Command_Line reads it).
		// DLSS at a render scale of 100 % is DLAA too, as the options screen shows it.
		if (value >= int(RhiUpscaler::NONE) && value <= int(RhiUpscaler::FSR)) {
			Rhi_Set_Upscaler (RhiUpscaler(value));
			Rhi_Set_Dlaa (Dlaa_For (value, cUserOptions::RenderScalePercent.Get ()));
		} else if (value == UPSCALER_OPTION_DLAA) {
			Rhi_Set_Upscaler (RhiUpscaler::DLSS);
			Rhi_Set_Dlaa (true);
		} else {
			return false;
		}
		cUserOptions::Upscaler.Set (value);
		return true;
	}
	if (_stricmp (ini_key, "RenderScalePercent") == 0) {
		cUserOptions::RenderScalePercent.Set (value);
		Rhi_Set_Render_Scale (float(value) / 100.0f);
		// DLSS at 100 % is DLAA, below it DLSS again; the upscaler that runs (a command-line or environment one included).
		Rhi_Set_Dlaa (Dlaa_For (int(Rhi_Get_Upscaler ()), value));
		return true;
	}
	// HD textures: the loaded textures are reloaded by the next apply (REBUILD_TEXTURES), only when the effective switch
	// changed (no pack installed: nothing to reload).
	if (_stricmp (ini_key, "HDTextures") == 0 || _stricmp (ini_key, "HDTexturesOption") == 0) {
		cUserOptions::HDTexturesOption.Set (value != 0 ? 1 : 0);
		const bool was_enabled = HDTextures::Is_Enabled ();
		HDTextures::Set_Enabled (value != 0);
		if (HDTextures::Is_Enabled () != was_enabled) {
			TexturesPending = true;
		}
		return true;
	}
	// Lit decals: at once, for the marks made from now on (existing ones keep their kind, as at start).
	if (_stricmp (ini_key, "LitDecals") == 0) {
		cUserOptions::LitDecals.Set (value != 0 ? 1 : 0);
		DecalMeshClass::Set_Lit_Decals (value != 0);
		return true;
	}
	return false;
}

int LiveOptions::Set_Options_From_Text (const char *text)
{
	int count = 0;
	std::string list (text != nullptr ? text : "");
	size_t start = 0;
	while (start <= list.size ()) {
		size_t end = list.find (',', start);
		if (end == std::string::npos) {
			end = list.size ();
		}
		const std::string item = list.substr (start, end - start);
		const size_t equals = item.find ('=');
		if (equals != std::string::npos && equals > 0) {
			const std::string key = item.substr (0, equals);
			if (Set_Option (key.c_str (), atoi (item.c_str () + equals + 1))) {
				++count;
			} else {
				fprintf (stderr, "live options: unknown option %s\n", key.c_str ());
			}
		}
		start = end + 1;
	}
	return count;
}
