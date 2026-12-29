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

/***********************************************************************************************
 ***              C O N F I D E N T I A L  ---  W E S T W O O D  S T U D I O S               ***
 ***********************************************************************************************
 *                                                                                             *
 *                 Project Name : commando                                                     *
 *                                                                                             *
 *                     $Archive:: /Commando/Code/Commando/dlgconfigvideotab.cpp               $*
 *                                                                                             *
 *                       Author:: Patrick Smith                                                *
 *                                                                                             *
 *                     $Modtime:: 1/07/02 6:29p                                               $*
 *                                                                                             *
 *                    $Revision:: 10                                                          $*
 *                                                                                             *
 *---------------------------------------------------------------------------------------------*
 * Functions:                                                                                  *
 * - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - - */

#include "renegadedialog.h"
#include "dlgconfigvideotab.h"
#include "ww3d.h"
#include "sliderctrl.h"
#include "dx8wrapper.h"
#include "cardinalspline.h"
#include "string_ids.h"
#include "comboboxctrl.h"
#include "useroptions.h"
#include "ccamera.h"
#include "phys.h"
#include "pscene.h"
#include "WWAudio.h"
#include "debrismgr.h"
#include "render2d.h"
#include "timemgr.h"
#include "_globals.h"
#include "resolutionchange.h"
#include "language.h"
#include "localtext.h"
#include "optionnotes.h"
#include "liveoptions.h"
#include "enhancementcheck.h"
#include "translatedb.h"
#include "rddesc.h"
#include "win.h"
#include "hdmesh.h"
#include "hdtexture.h"
#include "decalmsh.h"
#include "rhi/rhi.h"
#include "rhi/vulkan/vk_rt_defaults.h"
#include "rhi/vulkan/vk_sharpen.h"
#include "rhi/vulkan/vk_level_look.h"
#include "directinput.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include <cstdlib>


////////////////////////////////////////////////////////////////
//	Static member initialization
////////////////////////////////////////////////////////////////
// Render scale choices; the DLSS/FSR quality mode follows from the scale, and the names follow the
// upscaler: DLSS at 100% is DLAA, FSR at 100% is its native anti-aliasing.
static const struct { int Percent; const unichar_t *Name; const unichar_t *DlssName; const unichar_t *FsrName; } RenderScales[] = {
	{ 100, U_CHAR("100% (native)"), U_CHAR("100% (DLAA)"),         U_CHAR("100% (Native AA)") },
	{ 67,  U_CHAR("67%"),           U_CHAR("67% (Quality)"),       U_CHAR("67% (Quality)") },
	{ 58,  U_CHAR("58%"),           U_CHAR("58% (Balanced)"),      U_CHAR("58% (Balanced)") },
	{ 50,  U_CHAR("50%"),           U_CHAR("50% (Performance)"),   U_CHAR("50% (Performance)") },
	{ 33,  U_CHAR("33%"),           U_CHAR("33% (Ultra perf.)"),   U_CHAR("33% (Ultra perf.)") },
};

// A value set by hand in openw3d.ini that the list doesn't offer gets an entry of its own: without it, opening
// and closing the menu would change the setting.
static int Add_Own_Choice (ComboBoxCtrlClass *combo, const unichar_t *format, int value)
{
	WideStringClass name;
	name.Format (format, value);
	const int index = combo->Add_String (name);
	combo->Set_Item_Data (index, uintptr_t(value));
	return index;
}

// Fills the render scale list with the names for this upscaler (RhiUpscaler value), selecting 'percent'.
static void Fill_Render_Scale_Combo (ComboBoxCtrlClass *combo, int upscaler, int percent)
{
	if (combo == nullptr) {
		return;
	}
	combo->Reset_Content ();
	int selected = -1;
	for (int i = 0; i < int(ARRAYSIZE(RenderScales)); ++i) {
		const unichar_t *name = RenderScales[i].Name;
		if (upscaler == int(RhiUpscaler::DLSS)) {
			name = RenderScales[i].DlssName;
		} else if (upscaler == int(RhiUpscaler::FSR)) {
			name = RenderScales[i].FsrName;
		}
		combo->Add_String (Local_Text (name));
		combo->Set_Item_Data (i, uintptr_t(RenderScales[i].Percent));
		if (RenderScales[i].Percent == percent) {
			selected = i;
		}
	}
	combo->Set_Curr_Sel (selected >= 0 ? selected : Add_Own_Choice (combo, U_CHAR("%d%%"), percent));
}

// Options forced by the command line or the environment (cUserOptions::Is_Forced): their controls are greyed out,
// show the value this run uses, and closing the options neither saves nor changes them.

// The value an enhancement has this run: its environment variable wins over the option, as the device reads it.
static bool Effective_Enhancement (RhiEnhancement which)
{
	const RhiEnhancementInfo &info = Rhi_Enhancement_Info (which);
	return Env_Switch_On (info.env != nullptr ? getenv (info.env) : nullptr, Rhi_Get_Enhancement (which));
}

// Enhancement checkboxes of the Enhancements tab (the INI key comes from the table row).
static const struct { int Id; RhiEnhancement Which; } EnhancementChecks[] = {
	{ IDC_BUMP_MAPS_CHECK, RhiEnhancement::BUMP_MAPS },
	{ IDC_SMOOTH_SILHOUETTES_CHECK, RhiEnhancement::SMOOTH_SILHOUETTES },
	{ IDC_SOFT_PARTICLES_CHECK, RhiEnhancement::SOFT_PARTICLES },
	{ IDC_VOLUMETRIC_SMOKE_CHECK, RhiEnhancement::VOLUMETRIC_SMOKE },
	{ IDC_DYNAMIC_LIGHTS_CHECK, RhiEnhancement::DYNAMIC_LIGHTS },
	{ IDC_EMISSIVE_LIGHTS_CHECK, RhiEnhancement::EMISSIVE_LIGHTS },
	{ IDC_WATER_CHECK, RhiEnhancement::WATER },
	{ IDC_GRASS_CHECK, RhiEnhancement::GRASS },
	{ IDC_HDR_CHECK, RhiEnhancement::HDR },
	{ IDC_MOTION_BLUR_CHECK, RhiEnhancement::MOTION_BLUR },
	{ IDC_SHARP_HUD_TEXT_CHECK, RhiEnhancement::SHARP_HUD_TEXT },
};

// Ray tracing checkboxes: option, INI key, the environment variable the device reads, and the value set at start.
static const struct { int Id; cRegistryInt *Option; const char *IniKey; const char *Env; bool (*Get) (void); } RtChecks[] = {
	{ IDC_RT_SHADOWS_CHECK, &cUserOptions::RayTracedShadows, "RayTracedShadows", "OPENW3D_RT_SHADOWS", Rhi_Get_Ray_Traced_Shadows },
	{ IDC_RT_AO_CHECK, &cUserOptions::RayTracedAO, "RayTracedAO", "OPENW3D_RT_AO", Rhi_Get_Ray_Traced_AO },
	{ IDC_RT_REFLECTIONS_CHECK, &cUserOptions::RayTracedReflections, "RayTracedReflections", "OPENW3D_RT_REFLECTIONS", Rhi_Get_Ray_Traced_Reflections },
	{ IDC_RT_GI_CHECK, &cUserOptions::RayTracedGI, "RayTracedGI", "OPENW3D_RT_GI", Rhi_Get_Ray_Traced_GI },
	{ IDC_RT_RELIGHT_CHECK, &cUserOptions::RayTracedRelight, "RayTracedRelight", "OPENW3D_RT_RELIGHT", Rhi_Get_Ray_Traced_Relight },
};

// RT AO strength slider (RayTracedAOStrength): percent of the default strength, 0..100, never stronger.
static void Show_Rt_Ao_Strength (DialogBaseClass *dialog, int percent)
{
	WideStringClass text;
	text.Format (U_CHAR("%d%%"), percent);
	dialog->Set_Dlg_Item_Text (IDC_RT_AO_STRENGTH_SETTING, text);
}

static bool Rt_Ao_Strength_Forced (void)
{
	// OPENW3D_RT_AO sets the strength too (1 = the default, else the strength itself).
	return cUserOptions::Is_Forced ("RayTracedAOStrength") || cUserOptions::Is_Forced ("RayTracedAO");
}

// Sharpening strength sliders on the Visual upgrade tab (SharpenStrength = CAS, ClarityStrength): percent, 0..100,
// 0 turns that step off. The device reads both every frame, so they apply live without a rebuild.
static const struct { int SliderId; int SettingId; cRegistryInt *Option; const char *IniKey; const char *Env; int (*Applied) (void); }
	SharpenSliders[] = {
	{ IDC_SHARPEN_STRENGTH_SLIDER, IDC_SHARPEN_STRENGTH_SETTING, &cUserOptions::SharpenStrength, "SharpenStrength", "OPENW3D_SHARPEN_STRENGTH", Rhi_Get_Sharpen_Strength },
	{ IDC_CLARITY_STRENGTH_SLIDER, IDC_CLARITY_STRENGTH_SETTING, &cUserOptions::ClarityStrength, "ClarityStrength", "OPENW3D_CLARITY_STRENGTH", Rhi_Get_Clarity_Strength },
};

static void Show_Percent (DialogBaseClass *dialog, int setting_id, int percent)
{
	WideStringClass text;
	text.Format (U_CHAR("%d%%"), percent);
	dialog->Set_Dlg_Item_Text (setting_id, text);
}

static bool Fog_Forced (void)
{
	return cUserOptions::Is_Forced ("VolumetricFog") || cUserOptions::Is_Forced ("VolumetricFogQuality");
}

// Sets a live option (liveoptions.h) the player changed: its INI value differs from the control's. An unchanged one is
// left alone, so closing the options without a change rebuilds nothing, also when the renderer runs with other values
// than the INI (--visual-defaults, capture runs).
static void Set_Live_Option_If_Changed (const char *ini_key, int value)
{
	int current = 0;
	if (!LiveOptions::Get_Option (ini_key, current) || current != value) {
		LiveOptions::Set_Option (ini_key, value);
	}
}

// Greys a forced control out; returns whether it was forced.
static bool Grey_If_Forced (DialogControlClass *ctrl, bool forced)
{
	if (ctrl != nullptr && forced) {
		ctrl->Enable (false);
	}
	return forced;
}

// The hint under the options: visible only when the tab has a forced control.
static void Show_Forced_Note (DialogControlClass *note, bool any_forced)
{
	if (note != nullptr) {
		note->Set_Text_Color (Vector3 (1.0F, 1.0F, 1.0F));
		note->Show (any_forced);
	}
}

// Visual upgrade checkboxes (IDD_CONFIG_VISUAL_UPGRADE, hidden until their effect exists) and their table rows.
static const struct { int Id; RhiEnhancement Which; } VisualUpgradeChecks[] = {
	{ IDC_FILMIC_CHECK, RhiEnhancement::FILMIC },
	{ IDC_CLOUDS_CHECK, RhiEnhancement::CLOUDS },
	{ IDC_AERIAL_HAZE_CHECK, RhiEnhancement::AERIAL_HAZE },
	{ IDC_SHADOW_MAPS_CHECK, RhiEnhancement::SHADOW_MAPS },
	{ IDC_SSAO_CHECK, RhiEnhancement::SCREEN_SPACE_AO },
	{ IDC_MATERIALS_CHECK, RhiEnhancement::MATERIALS },
	{ IDC_DETAIL_TEXTURES_CHECK, RhiEnhancement::DETAIL_TEXTURES },
	{ IDC_LENS_CHECK, RhiEnhancement::LENS },
	{ IDC_SHARPEN_CHECK, RhiEnhancement::SHARPEN },
	{ IDC_SMOOTH_VEHICLES_CHECK, RhiEnhancement::SMOOTH_VEHICLES },
	{ IDC_ROCK_DISPLACEMENT_CHECK, RhiEnhancement::ROCK_DISPLACEMENT },
	{ IDC_TERRAIN_MAPPING_CHECK, RhiEnhancement::TERRAIN_MAPPING },
	{ IDC_SMOOTH_CHARACTERS_CHECK, RhiEnhancement::SMOOTH_CHARACTERS },
	{ IDC_CONTACT_SHADOWS_CHECK, RhiEnhancement::CONTACT_SHADOWS },
	{ IDC_HD_MOVIES_CHECK, RhiEnhancement::HD_MOVIES },
	{ IDC_SKIN_SHADING_CHECK, RhiEnhancement::SKIN_SHADING },
	{ IDC_HEADLIGHTS_CHECK, RhiEnhancement::HEADLIGHTS },
	{ IDC_IMPACT_CRATERS_CHECK, RhiEnhancement::IMPACT_CRATERS },
	{ IDC_SMOOTH_BUILDINGS_CHECK, RhiEnhancement::SMOOTH_BUILDINGS },
	{ IDC_HD_HUD_CHECK, RhiEnhancement::HD_HUD },
	{ IDC_AMBIENT_LIFE_CHECK, RhiEnhancement::AMBIENT_LIFE },
	{ IDC_METAL_GLINT_CHECK, RhiEnhancement::METAL_GLINT },
	{ IDC_VIEWMODEL_SUN_FADE_CHECK, RhiEnhancement::VIEWMODEL_SUN_FADE },
	{ IDC_SUN_SHAFTS_CHECK, RhiEnhancement::SUN_SHAFTS },
	{ IDC_VIEWMODEL_SHADOWS_CHECK, RhiEnhancement::VIEWMODEL_SHADOWS },
	{ IDC_EYE_ADAPTATION_CHECK, RhiEnhancement::EYE_ADAPTATION },
	{ IDC_LEVEL_GRADES_CHECK, RhiEnhancement::LEVEL_GRADES },
	{ IDC_IMPACT_EFFECTS_CHECK, RhiEnhancement::IMPACT_EFFECTS },
	{ IDC_VEHICLE_DIRT_CHECK, RhiEnhancement::VEHICLE_DIRT },
	{ IDC_RELIT_WORLD_CHECK, RhiEnhancement::RELIT_WORLD },
	{ IDC_GENERATED_NORMAL_MAPS_CHECK, RhiEnhancement::GENERATED_NORMAL_MAPS },
	{ IDC_PARALLAX_CHECK, RhiEnhancement::PARALLAX_MAPPING },
	{ IDC_SURFACE_WEAR_CHECK, RhiEnhancement::SURFACE_WEAR },
};

// Rock displacement height slider (RockDisplacementHeight): cm, 35..100. The device reads it per draw, so it applies live
// without a rebuild.
static const int ROCK_HEIGHT_MIN_CM = 35, ROCK_HEIGHT_MAX_CM = 100;

static int Clamp_Rock_Height (int cm)
{
	return std::min (std::max (cm, ROCK_HEIGHT_MIN_CM), ROCK_HEIGHT_MAX_CM);
}

static void Show_Rock_Height (DialogBaseClass *dialog, int cm)
{
	WideStringClass text;
	text.Format (U_CHAR("%d cm"), cm);
	dialog->Set_Dlg_Item_Text (IDC_ROCK_HEIGHT_SETTING, text);
}

// Parallax depth slider (ParallaxDepth): percent of the setup's relief, 50..200. Read per draw by the device: applies live
// without a rebuild.
static const int PARALLAX_DEPTH_MIN = 50, PARALLAX_DEPTH_MAX = 200;

static int Clamp_Parallax_Depth (int percent)
{
	return std::min (std::max (percent, PARALLAX_DEPTH_MIN), PARALLAX_DEPTH_MAX);
}

// Level colour look strength slider (LevelGradesStrength): percent of the authored look, 0..200, 0 = neutral. Read every
// frame by the device (vk_hdr.cpp Update_Level_Look): applies live without a rebuild.

// Surface wear strength slider (SurfaceWearStrength): percent, 0..200. Read per draw by the device: applies live.
static const int SURFACE_WEAR_MIN = 0, SURFACE_WEAR_MAX = 200;

static int Clamp_Surface_Wear (int percent)
{
	return std::min (std::max (percent, SURFACE_WEAR_MIN), SURFACE_WEAR_MAX);
}

// FOV (0 = original in its right proportions, 1 = original stretched from 4:3), HUD scale (percent, 0 = automatic) and frame limit (0 = off) choices.
static const struct { int Value; const unichar_t *Name; } FovChoices[] = {
	{ 0, U_CHAR("Auto") }, { 1, U_CHAR("Original") }, { 75, U_CHAR("75") }, { 80, U_CHAR("80") }, { 85, U_CHAR("85") }, { 90, U_CHAR("90") },
	{ 95, U_CHAR("95") }, { 100, U_CHAR("100") }, { 110, U_CHAR("110") },
};
static const struct { int Value; const unichar_t *Name; } HudChoices[] = {
	{ 100, U_CHAR("100%") }, { 0, U_CHAR("Auto") }, { 125, U_CHAR("125%") }, { 150, U_CHAR("150%") }, { 175, U_CHAR("175%") }, { 200, U_CHAR("200%") },
};
static const struct { int Value; const unichar_t *Name; } DrawDistanceChoices[] = {
	{ 100, U_CHAR("Original") }, { 150, U_CHAR("150%") }, { 200, U_CHAR("200%") }, { 300, U_CHAR("300%") },
};

static const struct { int Value; const unichar_t *Name; } FogChoices[] = {
	{ 0, U_CHAR("Off") }, { 1, U_CHAR("Low") }, { 2, U_CHAR("Medium") }, { 3, U_CHAR("High") },
};

// Ground clutter: the switch (GroundClutter) and the density (GroundClutterDensity) in one combo, like the fog quality.
static const struct { int Value; const unichar_t *Name; } ClutterChoices[] = {
	{ 0, U_CHAR("Off") }, { 1, U_CHAR("Low") }, { 2, U_CHAR("High") },
};

static bool Clutter_Forced (void)
{
	return cUserOptions::Is_Forced ("GroundClutter") || cUserOptions::Is_Forced ("GroundClutterDensity");
}

static const struct { int Value; const unichar_t *Name; } FpsChoices[] = {
	{ 0, U_CHAR("Off") }, { 30, U_CHAR("30") }, { 60, U_CHAR("60") }, { 120, U_CHAR("120") }, { 144, U_CHAR("144") },
	{ 165, U_CHAR("165") }, { 240, U_CHAR("240") },
};

template <typename T, int N>
static void Fill_Choice_Combo (ComboBoxCtrlClass *combo, const T (&choices)[N], int current, const unichar_t *format = U_CHAR("%d"))
{
	if (combo == nullptr) {
		return;
	}
	int selected = -1;
	for (int i = 0; i < N; ++i) {
		combo->Add_String (Local_Text (choices[i].Name));
		combo->Set_Item_Data (i, uintptr_t(choices[i].Value));
		if (choices[i].Value == current) {
			selected = i;
		}
	}
	combo->Set_Curr_Sel (selected >= 0 ? selected : Add_Own_Choice (combo, format, current));
}

static bool Get_Choice (ComboBoxCtrlClass *combo, int &value)
{
	if (combo == nullptr || combo->Get_Curr_Sel () < 0) {
		return false;
	}
	value = int(combo->Get_Item_Data (combo->Get_Curr_Sel ()));
	return true;
}

//
// OpenW3D: resolutions offered on the Video tab: the display's reported modes plus common modern
// sizes (16:9, 16:10, 21:9, 32:9), and the current one. Which ones fit depends on the display mode:
//  - windowed: no larger than the monitor the game is on (a window can't be bigger);
//  - borderless (scaled to the monitor): with Vulkan any size, also above the monitor (renders more
//    pixels and scales down, i.e. supersampling) and other shapes (letterboxed); D3D9 stretches, so
//    only sizes of the monitor's shape up to its size;
//  - fullscreen switches the monitor to the resolution, so only the modes the display reports.
// Reported modes of odd shapes (TV modes, 1176x664, ...) and below 1280x720 are left out. Largest first. Item data is (width << 16) | height.
//
static const int ModernResolutions[][2] = {
	{ 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 }, { 3200, 1800 }, { 3840, 2160 },	// 16:9
	{ 1280, 800 }, { 1440, 900 }, { 1680, 1050 }, { 1920, 1200 }, { 2560, 1600 }, { 3840, 2400 },	// 16:10
	{ 2560, 1080 }, { 3440, 1440 }, { 3840, 1600 }, { 5120, 2160 },										// 21:9
	{ 3840, 1080 }, { 5120, 1440 },																				// 32:9
};

static const unichar_t *Aspect_Name (int width, int height)
{
	const float aspect = float(width) / float(height);
	struct { float Value; const unichar_t *Name; } names[] = {
		{ 4.0f / 3.0f, U_CHAR("4:3") }, { 5.0f / 4.0f, U_CHAR("5:4") }, { 16.0f / 10.0f, U_CHAR("16:10") },
		{ 16.0f / 9.0f, U_CHAR("16:9") }, { 64.0f / 27.0f, U_CHAR("21:9") }, { 43.0f / 18.0f, U_CHAR("21:9") },
		{ 12.0f / 5.0f, U_CHAR("21:9") }, { 32.0f / 9.0f, U_CHAR("32:9") },
	};
	for (const auto &entry : names) {
		if (fabsf (aspect - entry.Value) < 0.02f) {
			return entry.Name;
		}
	}
	return nullptr;
}

static void Fill_Resolution_Combo (ComboBoxCtrlClass *combo, int cur_width, int cur_height, int mode)
{
	if (combo == nullptr) {
		return;
	}
	combo->Reset_Content ();
	const bool windowed = (mode == DX8Wrapper::DISPLAY_MODE_WINDOWED);
	const bool borderless = (mode == DX8Wrapper::DISPLAY_MODE_BORDERLESS);

	// The monitor the game window is on.
	int monitor_w = ::GetSystemMetrics (SM_CXSCREEN);
	int monitor_h = ::GetSystemMetrics (SM_CYSCREEN);
	MONITORINFO info = { sizeof (MONITORINFO) };
	if (MainWindow != nullptr && ::GetMonitorInfo (::MonitorFromWindow (MainWindow, MONITOR_DEFAULTTOPRIMARY), &info)) {
		monitor_w = info.rcMonitor.right - info.rcMonitor.left;
		monitor_h = info.rcMonitor.bottom - info.rcMonitor.top;
	}
	const bool any_size = borderless;	// borderless scales whatever it renders (letterboxed)
	auto fits = [&] (int w, int h) {
		if (any_size) {
			return true;
		}
		return w <= monitor_w && h <= monitor_h;
	};

	std::vector<std::pair<int, int>> sizes;
	const DynamicVectorClass<ResolutionDescClass> &resos = WW3D::Get_Render_Device_Desc ().Enumerate_Resolutions ();
	for (int i = 0; i < resos.Count (); ++i) {
		if (resos[i].Width >= 1280 && resos[i].Height >= 720 && resos[i].Width <= monitor_w && resos[i].Height <= monitor_h &&
			Aspect_Name (resos[i].Width, resos[i].Height) != nullptr && fits (resos[i].Width, resos[i].Height)) {	// standard shapes only (no TV / odd modes)
			sizes.emplace_back (resos[i].Width, resos[i].Height);
		}
	}
	if (windowed || borderless) {
		for (const auto &size : ModernResolutions) {
			if (fits (size[0], size[1])) {
				sizes.emplace_back (size[0], size[1]);
			}
		}
	}
	if (sizes.empty ()) {
		sizes.emplace_back (monitor_w, monitor_h);
	}
	if (mode == DX8Wrapper::Get_Display_Mode ()) {
		sizes.emplace_back (cur_width, cur_height);	// the one in use, even if it isn't listed otherwise
	}
	std::sort (sizes.begin (), sizes.end (), [] (const std::pair<int, int> &a, const std::pair<int, int> &b) {
		return a.first != b.first ? a.first > b.first : a.second > b.second;	// largest (modern, native) first
	});
	sizes.erase (std::unique (sizes.begin (), sizes.end ()), sizes.end ());

	// Keep the size if this mode offers it, else the monitor's own size.
	int selected = -1, native = 0;
	for (size_t i = 0; i < sizes.size (); ++i) {
		WideStringClass text;
		const unichar_t *aspect = Aspect_Name (sizes[i].first, sizes[i].second);
		if (aspect != nullptr) {
			text.Format (U_CHAR("%d x %d  (%s)"), sizes[i].first, sizes[i].second, aspect);
		} else {
			text.Format (U_CHAR("%d x %d"), sizes[i].first, sizes[i].second);
		}
		if (sizes[i].first == monitor_w && sizes[i].second == monitor_h) {
			text += Local_Text (U_CHAR("  - native"));
			native = int(i);
		}
		combo->Add_String (text);
		combo->Set_Item_Data (int(i), (uintptr_t(sizes[i].first) << 16) | uintptr_t(sizes[i].second));
		if (sizes[i].first == cur_width && sizes[i].second == cur_height) {
			selected = int(i);
		}
	}
	combo->Set_Curr_Sel (selected >= 0 ? selected : native);
}

static void Fill_Display_Mode_Combo (ComboBoxCtrlClass *combo, int mode)
{
	if (combo == nullptr) {
		return;
	}
	const struct { const unichar_t *Name; int Mode; } modes[] = {
		{ U_CHAR("Fullscreen"), DX8Wrapper::DISPLAY_MODE_FULLSCREEN },
		{ U_CHAR("Borderless window"), DX8Wrapper::DISPLAY_MODE_BORDERLESS },
		{ U_CHAR("Windowed"), DX8Wrapper::DISPLAY_MODE_WINDOWED },
	};
	for (int i = 0; i < 3; ++i) {
		combo->Add_String (Local_Text (modes[i].Name));
		combo->Set_Item_Data (i, uintptr_t(modes[i].Mode));
		if (modes[i].Mode == mode) {
			combo->Set_Curr_Sel (i);
		}
	}
}

static int Selected_Display_Mode (ComboBoxCtrlClass *combo)
{
	if (combo == nullptr || combo->Get_Curr_Sel () < 0) {
		return DX8Wrapper::Get_Display_Mode ();
	}
	return int(combo->Get_Item_Data (combo->Get_Curr_Sel ()));
}

int DlgConfigVideoTabClass::GammaLevel		  = GAMMA_SLIDER_DEFAULT;
int DlgConfigVideoTabClass::BrightnessLevel = BRIGHTNESS_SLIDER_DEFAULT;
int DlgConfigVideoTabClass::ContrastLevel	  = CONTRAST_SLIDER_DEFAULT;
int DlgConfigVideoTabClass::PendingWidth	  = 0;
int DlgConfigVideoTabClass::PendingHeight  = 0;
int DlgConfigVideoTabClass::PendingMode	  = -1;
bool DlgConfigVideoTabClass::PendingConfirm = false;


////////////////////////////////////////////////////////////////
//
//	DlgConfigVideoTabClass
//
////////////////////////////////////////////////////////////////
DlgConfigVideoTabClass::DlgConfigVideoTabClass (void)	:
	ChildDialogClass (GetRenegadeDialog(RenegadeDialogID::IDD_CONFIG_VIDEO)),
	UpdateGamma (true)
{
	return ;
}


////////////////////////////////////////////////////////////////
//
//	~DlgConfigVideoTabClass
//
////////////////////////////////////////////////////////////////
DlgConfigVideoTabClass::~DlgConfigVideoTabClass (void)
{
	return ;
}


////////////////////////////////////////////////////////////////
//
//	On_Init_Dialog
//
////////////////////////////////////////////////////////////////
void
DlgConfigVideoTabClass::On_Init_Dialog (void)
{
	//
	//	Get the name of the render device
	//
	int curr_device					= WW3D::Get_Render_Device ();
	StringClass ascii_device_name	= WW3D::Get_Render_Device_Name (curr_device);

	WideStringClass device_name;
	device_name.Convert_From (ascii_device_name);

	//
	//	Get the current resolution
	//
	int width			= 0;
	int height			= 0;
	int bits				= 0;
	bool is_windowed	= false;
	WW3D::Get_Device_Resolution (width, height, bits, is_windowed);


	//
	//	Put the data into the dialog
	//
	Set_Dlg_Item_Text (IDC_DISPLAY_DRIVER, device_name);
	ShownMode = DX8Wrapper::Get_Display_Mode ();
	Fill_Display_Mode_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_DISPLAY_MODE_COMBO), ShownMode);
	Fill_Resolution_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RESOLUTION), width, height, ShownMode);
	ShownWidth = width;
	ShownHeight = height;
	if (ComboBoxCtrlClass *languages = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_LANGUAGE_COMBO)) {
		for (int i = 0; i < GameLanguage::Get_Count (); ++i) {
			languages->Add_String (GameLanguage::Get_Name (i));
			languages->Set_Item_Data (i, uintptr_t(GameLanguage::Get_ID (i)));
			if (GameLanguage::Get_ID (i) == int(TranslateDBClass::Get_Current_Language ())) {
				languages->Set_Curr_Sel (i);
			}
		}
	}
	ShownLock = (cUserOptions::LockMouse.Get () != 0);
	Check_Dlg_Button (IDC_LOCK_MOUSE_CHECK, ShownLock);
	Enable_Dlg_Item (IDC_DISPLAY_DRIVER,	false);

	SliderCtrlClass *slider;

	// To avoid partial (and incorrect) gamma updates, disable it until all values have been correctly set.
	UpdateGamma = false;

	//
	//	Configure the gamma slider
	//
	slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_GAMMA_SLIDER);
	slider->Set_Range (GAMMA_SLIDER_MIN, GAMMA_SLIDER_MAX);
	slider->Set_Pos (GammaLevel);

	//
	//	Configure the brightness slider
	//
	slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_BRIGHTNESS_SLIDER);
	slider->Set_Range (BRIGHTNESS_SLIDER_MIN, BRIGHTNESS_SLIDER_MAX);
	slider->Set_Pos (BrightnessLevel);

	//
	//	Configure the contrast slider
	//
	slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_CONTRAST_SLIDER);
	slider->Set_Range (CONTRAST_SLIDER_MIN, CONTRAST_SLIDER_MAX);

	// Now the gamma can take effect.
	UpdateGamma = true;
	slider->Set_Pos (ContrastLevel);

	ChildDialogClass::On_Init_Dialog ();
	return ;
}


////////////////////////////////////////////////////////////////
//
//	On_End_Dialog
//
////////////////////////////////////////////////////////////////
void
DlgConfigVideoTabClass::On_Destroy (void)
{
	GammaLevel		 = ((SliderCtrlClass *)Get_Dlg_Item (IDC_GAMMA_SLIDER))->Get_Pos();
	BrightnessLevel = ((SliderCtrlClass *)Get_Dlg_Item (IDC_BRIGHTNESS_SLIDER))->Get_Pos();
	ContrastLevel	 = ((SliderCtrlClass *)Get_Dlg_Item (IDC_CONTRAST_SLIDER))->Get_Pos();

	// OpenW3D: mouse lock applies at once.
	const bool lock = Is_Dlg_Button_Checked (IDC_LOCK_MOUSE_CHECK);
	if (lock != ShownLock) {
		cUserOptions::LockMouse.Set (lock ? 1 : 0);
		DirectInput::Set_Mouse_Lock (lock);
	}

	// OpenW3D: a new language, resolution or display mode applies when the configuration screen closes.
	int language = 0;
	if (Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_LANGUAGE_COMBO), language)) {
		GameLanguage::Request (language);
	}
	const int mode = Selected_Display_Mode ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_DISPLAY_MODE_COMBO));
	ComboBoxCtrlClass *combo = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RESOLUTION);
	if (combo != nullptr && combo->Get_Curr_Sel () >= 0) {
		const uintptr_t data = combo->Get_Item_Data (combo->Get_Curr_Sel ());
		// Only a choice made here: if the resolution changed some other way while the tab was open
		// (console, test hook), the stale selection must not switch it back.
		const int w = int(data >> 16);
		const int h = int(data & 0xFFFF);
		if (w != ShownWidth || h != ShownHeight || mode != ShownMode) {
			PendingWidth = w;
			PendingHeight = h;
			PendingMode = (mode != ShownMode) ? mode : -1;
			PendingConfirm = true;
		}
	}
}


////////////////////////////////////////////////////////////////
//
//	On_ComboBoxCtrl_Sel_Change (OpenW3D): the display mode decides which resolutions are offered
//
////////////////////////////////////////////////////////////////
void
DlgConfigVideoTabClass::On_ComboBoxCtrl_Sel_Change (ComboBoxCtrlClass *combo_ctrl, int ctrl_id, int old_sel, int new_sel)
{
	if (ctrl_id == IDC_DISPLAY_MODE_COMBO) {
		ComboBoxCtrlClass *res = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RESOLUTION);
		int w = ShownWidth, h = ShownHeight;
		if (res != nullptr && res->Get_Curr_Sel () >= 0) {
			const uintptr_t data = res->Get_Item_Data (res->Get_Curr_Sel ());
			w = int(data >> 16);
			h = int(data & 0xFFFF);
		}
		Fill_Resolution_Combo (res, w, h, Selected_Display_Mode (combo_ctrl));
	}
	Update_Note ();
	ChildDialogClass::On_ComboBoxCtrl_Sel_Change (combo_ctrl, ctrl_id, old_sel, new_sel);
}


////////////////////////////////////////////////////////////////
//
//	Update_Note (OpenW3D): how to apply what was changed; empty until something was
//
////////////////////////////////////////////////////////////////
void
DlgConfigVideoTabClass::Update_Note (void)
{
	ComboBoxCtrlClass *res = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RESOLUTION);
	bool display = Selected_Display_Mode ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_DISPLAY_MODE_COMBO)) != ShownMode;
	if (res != nullptr && res->Get_Curr_Sel () >= 0) {
		const uintptr_t data = res->Get_Item_Data (res->Get_Curr_Sel ());
		display = display || int(data >> 16) != ShownWidth || int(data & 0xFFFF) != ShownHeight;
	}
	int id = int(TranslateDBClass::Get_Current_Language ());
	Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_LANGUAGE_COMBO), id);
	const bool language = id != int(TranslateDBClass::Get_Current_Language ());

	DialogControlClass *note = Get_Dlg_Item (IDC_VIDEO_NOTE);
	if (display || language) {
		note->Set_Text (Local_Text (display && language ? U_CHAR("Press Back to apply the changes.") :
			display ? U_CHAR("Press Back to apply the new resolution or display mode.") : U_CHAR("Press Back to change the language.")));
	}
	note->Show (display || language);
}


////////////////////////////////////////////////////////////////
//
//	Apply_Pending_Resolution (OpenW3D)
//
////////////////////////////////////////////////////////////////
void
DlgConfigVideoTabClass::Apply_Pending_Resolution (void)
{
	if (PendingWidth <= 0 || PendingHeight <= 0) {
		return;
	}
	const int width = PendingWidth;
	const int height = PendingHeight;
	const int cur_mode = DX8Wrapper::Get_Display_Mode ();
	const int mode = (PendingMode >= 0) ? PendingMode : cur_mode;
	PendingWidth = PendingHeight = 0;
	PendingMode = -1;
	const bool confirm = PendingConfirm;
	PendingConfirm = false;

	int cur_width = 0, cur_height = 0, bits = 0;
	bool windowed = false;
	WW3D::Get_Device_Resolution (cur_width, cur_height, bits, windowed);
	if (width == cur_width && height == cur_height && mode == cur_mode) {
		return;
	}

	static const char *mode_names[] = { "fullscreen", "windowed", "borderless" };
	if (mode != cur_mode) {
		if (!DX8Wrapper::Set_Display_Mode (mode, width, height)) {
			WWRELEASE_SAY (("Display mode change to %s %d x %d failed, back to %s %d x %d\n", mode_names[mode], width, height,
				mode_names[cur_mode], cur_width, cur_height));
			DX8Wrapper::Set_Display_Mode (cur_mode, cur_width, cur_height);
			return;
		}
	} else if (WW3D::Set_Device_Resolution (width, height, -1, -1, true) != WW3D_ERROR_OK) {
		WWRELEASE_SAY (("Resolution change to %d x %d failed, keeping %d x %d\n", width, height, cur_width, cur_height));
		WW3D::Set_Device_Resolution (cur_width, cur_height, -1, -1, true);
		return;
	}
	Render2DClass::Set_Screen_Resolution (RectClass (0, 0, float(width), float(height)));
	Screen_Resolution_Changed ();		// HUD, fonts, text windows, radar...
	Screen_Resolution_Reopen_Menus ();	// open menus are laid out in pixels: rebuild them
	WW3D::Registry_Save_Render_Device (APPLICATION_SUB_KEY_NAME_RENDER);
	WWRELEASE_SAY (("Resolution changed to %d x %d, %s\n", width, height, mode_names[mode]));
	if (confirm) {
		OptionNotes::Confirm_Resolution (cur_mode, cur_width, cur_height);
	}
}


////////////////////////////////////////////////////////////////
//
//	On_SliderCtrl_Pos_Changed
//
////////////////////////////////////////////////////////////////
void
DlgConfigVideoTabClass::On_SliderCtrl_Pos_Changed
(
	SliderCtrlClass *	slider_ctrl,
	int					ctrl_id,
	int					/* new_pos */
)
{
	const unichar_t *formatstring = U_CHAR("%.2f");

	WideStringClass settingstring;

	if (UpdateGamma) {

		int g, b, c;

	 	g = ((SliderCtrlClass *)Get_Dlg_Item (IDC_GAMMA_SLIDER))->Get_Pos();
		b = ((SliderCtrlClass *)Get_Dlg_Item (IDC_BRIGHTNESS_SLIDER))->Get_Pos();
		c = ((SliderCtrlClass *)Get_Dlg_Item (IDC_CONTRAST_SLIDER))->Get_Pos();
		Update_Gamma (g, b, c);
	}

	switch (ctrl_id) {

		case IDC_GAMMA_SLIDER:
			settingstring.Format (formatstring, Gamma_Scale (slider_ctrl->Get_Pos()));
			Set_Dlg_Item_Text (IDC_GAMMA_SETTING, settingstring);
			break;

		case IDC_BRIGHTNESS_SLIDER:
			settingstring.Format (formatstring, Gamma_Scale (slider_ctrl->Get_Pos()));
			Set_Dlg_Item_Text (IDC_BRIGHTNESS_SETTING, settingstring);
			break;

		case IDC_CONTRAST_SLIDER:
			settingstring.Format (formatstring, Gamma_Scale (slider_ctrl->Get_Pos()));
			Set_Dlg_Item_Text (IDC_CONTRAST_SETTING, settingstring);
			break;

		default:
			// Do nothing.
			break;
	}

	return ;
}




////////////////////////////////////////////////////////////////
//
//	DlgConfigEnhancementsTabClass (OpenW3D): upscaler, view and
// renderer enhancement options.
//
////////////////////////////////////////////////////////////////
DlgConfigEnhancementsTabClass::DlgConfigEnhancementsTabClass (void)	:
	ChildDialogClass (GetRenegadeDialog(RenegadeDialogID::IDD_CONFIG_ENHANCEMENTS))
{
}

void
DlgConfigEnhancementsTabClass::On_Init_Dialog (void)
{
	//
	//	Upscaler options (saved to the config, applied live when the options close)
	//
	ComboBoxCtrlClass *combo = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_UPSCALER_COMBO);
	if (combo != nullptr) {
		combo->Add_String (Local_Text (U_CHAR("Off (bilinear)")));
		combo->Add_String (Local_Text (U_CHAR("TAAU (built-in)")));
		// Without Streamline loaded at start, DLSS takes effect only after a restart (Live_Upscaler_Possible).
		combo->Add_String (Rhi_Streamline_Loaded () ? U_CHAR("NVIDIA DLSS") : U_CHAR("NVIDIA DLSS *"));
		combo->Add_String (U_CHAR("AMD FSR"));
	}
	{
		// DLAA is DLSS at 100% (an older config may say UPSCALER_OPTION_DLAA).
		int upscaler = cUserOptions::Upscaler.Get ();
		int percent = cUserOptions::RenderScalePercent.Get ();
		if (upscaler == UPSCALER_OPTION_DLAA) {
			upscaler = int(RhiUpscaler::DLSS);
			percent = 100;
		}
		if (upscaler < 0 || upscaler > int(RhiUpscaler::FSR)) {
			upscaler = 0;
		}
		if (combo != nullptr) {
			combo->Set_Curr_Sel (upscaler);
		}
		Fill_Render_Scale_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RENDER_SCALE_COMBO), upscaler, percent);
	}
	Check_Dlg_Button (IDC_RT_SHADOWS_CHECK, cUserOptions::RayTracedShadows.Get () != 0);
	Check_Dlg_Button (IDC_RT_AO_CHECK, cUserOptions::RayTracedAO.Get () != 0);
	if (SliderCtrlClass *slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_RT_AO_STRENGTH_SLIDER)) {
		const int percent = std::min (std::max (cUserOptions::RayTracedAOStrength.Get (), 0), 100);
		slider->Set_Range (0, 100);
		slider->Set_Pos (percent);
		Show_Rt_Ao_Strength (this, percent);
	}
	Check_Dlg_Button (IDC_RT_REFLECTIONS_CHECK, cUserOptions::RayTracedReflections.Get () != 0);
	Check_Dlg_Button (IDC_RT_GI_CHECK, cUserOptions::RayTracedGI.Get () != 0);
	Check_Dlg_Button (IDC_RT_RELIGHT_CHECK, cUserOptions::RayTracedRelight.Get () != 0);
	// Every row of the table, like closing saves them (a row set by hand here was missed: Sharp HUD text opened off).
	for (const auto &check : EnhancementChecks) {
		Check_Dlg_Button (check.Id, Enhancement_Check_Shown (cUserOptions::Enhancement_Option (check.Which).Get (),
			cUserOptions::Is_Forced (Rhi_Enhancement_Info (check.Which).ini_key), Effective_Enhancement (check.Which)));
	}
	Fill_Choice_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_FOG_QUALITY_COMBO), FogChoices,
		cUserOptions::VolumetricFog.Get () != 0 ? std::min (std::max (cUserOptions::VolumetricFogQuality.Get (), 1), 3) : 0);
	Check_Dlg_Button (IDC_HD_TEXTURES_CHECK, cUserOptions::HDTexturesOption.Get () != 0);
	Check_Dlg_Button (IDC_LIT_DECALS_CHECK, cUserOptions::LitDecals.Get () != 0);
	Check_Dlg_Button (IDC_MAX_LOD_CHECK, cUserOptions::MaxLodDetail.Get () != 0);
	Check_Dlg_Button (IDC_REFLEX_CHECK, cUserOptions::Reflex.Get () != 0);
	Check_Dlg_Button (IDC_RAW_MOUSE_CHECK, cUserOptions::RawMouse.Get () != 0);
	Check_Dlg_Button (IDC_HEADPHONE_AUDIO_CHECK, cUserOptions::HeadphoneAudio.Get () != 0);
	Check_Dlg_Button (IDC_REVERB_CHECK, cUserOptions::Reverb.Get () != 0);
	Check_Dlg_Button (IDC_DEBRIS_CHECK, cUserOptions::Debris.Get () != 0);
	Get_Dlg_Item (IDC_RESTART_NOTE)->Set_Text_Color (Vector3 (1.0F, 1.0F, 1.0F));
	Fill_Choice_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_DRAW_DISTANCE_COMBO), DrawDistanceChoices, cUserOptions::DrawDistance.Get (), U_CHAR("%d%%"));
	Fill_Choice_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_FOV_COMBO), FovChoices, cUserOptions::FieldOfView.Get ());
	Fill_Choice_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_HUD_SCALE_COMBO), HudChoices, cUserOptions::HudScale.Get (), U_CHAR("%d%%"));
	Fill_Choice_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_MAX_FPS_COMBO), FpsChoices, cUserOptions::MaxFps.Get ());
	Init_Forced_Controls ();

	ChildDialogClass::On_Init_Dialog ();
}

void
DlgConfigEnhancementsTabClass::Init_Forced_Controls (void)
{
	bool any_forced = false;
	for (const auto &check : EnhancementChecks) {
		if (Grey_If_Forced (Get_Dlg_Item (check.Id), cUserOptions::Is_Forced (Rhi_Enhancement_Info (check.Which).ini_key))) {
			Check_Dlg_Button (check.Id, Effective_Enhancement (check.Which));
			any_forced = true;
		}
	}
	for (const auto &check : RtChecks) {
		if (Grey_If_Forced (Get_Dlg_Item (check.Id), cUserOptions::Is_Forced (check.IniKey))) {
			Check_Dlg_Button (check.Id, Env_Switch_On (getenv (check.Env), check.Get ()));
			any_forced = true;
		}
	}
	if (Grey_If_Forced (Get_Dlg_Item (IDC_RT_AO_STRENGTH_SLIDER), Rt_Ao_Strength_Forced ())) {
		// The strength this run uses, as the device reads it; an environment strength above the default reads above 100%.
		const int percent = vkrhi::Rt_Ao_Strength_Percent (vkrhi::Rt_Ao_Effective_Strength (Rhi_Get_Ray_Traced_AO (),
			Rhi_Get_Ray_Traced_AO_Strength (), getenv ("OPENW3D_RT_AO"), getenv ("OPENW3D_RT_AO_STRENGTH")));
		((SliderCtrlClass *)Get_Dlg_Item (IDC_RT_AO_STRENGTH_SLIDER))->Set_Pos (std::min (percent, 100));
		Show_Rt_Ao_Strength (this, percent);
		any_forced = true;
	}
	if (Grey_If_Forced (Get_Dlg_Item (IDC_HD_TEXTURES_CHECK), cUserOptions::Is_Forced ("HDTextures"))) {
		Check_Dlg_Button (IDC_HD_TEXTURES_CHECK, HDTextures::Is_Enabled ());
		any_forced = true;
	}
	if (Grey_If_Forced (Get_Dlg_Item (IDC_LIT_DECALS_CHECK), cUserOptions::Is_Forced ("LitDecals"))) {
		Check_Dlg_Button (IDC_LIT_DECALS_CHECK, DecalMeshClass::Are_Decals_Lit ());
		any_forced = true;
	}
	if (Grey_If_Forced (Get_Dlg_Item (IDC_FOG_QUALITY_COMBO), Fog_Forced ())) {
		int quality = Rhi_Get_Volumetric_Fog_Quality ();
		if (const char *env = getenv ("OPENW3D_VOLUMETRIC_QUALITY")) {
			quality = atoi (env);
		}
		quality = std::min (std::max (quality, 1), 3);
		Fill_Choice_Combo ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_FOG_QUALITY_COMBO), FogChoices,
			Effective_Enhancement (RhiEnhancement::VOLUMETRIC_FOG) ? quality : 0);
		any_forced = true;
	}
	// Upscaler and render scale: a forced one shows the value of this run, the other keeps the option.
	const bool upscaler_forced = Grey_If_Forced (Get_Dlg_Item (IDC_UPSCALER_COMBO), cUserOptions::Is_Forced ("Upscaler"));
	const bool scale_forced = Grey_If_Forced (Get_Dlg_Item (IDC_RENDER_SCALE_COMBO), cUserOptions::Is_Forced ("RenderScalePercent"));
	if (upscaler_forced || scale_forced) {
		ComboBoxCtrlClass *combo = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_UPSCALER_COMBO);
		ComboBoxCtrlClass *scale = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RENDER_SCALE_COMBO);
		int upscaler = combo != nullptr ? combo->Get_Curr_Sel () : 0;
		int percent = 100;
		if (scale != nullptr && scale->Get_Curr_Sel () >= 0) {
			percent = int(scale->Get_Item_Data (scale->Get_Curr_Sel ()));
		}
		if (upscaler_forced) {
			upscaler = int(Rhi_Get_Upscaler ());
			if (combo != nullptr) {
				combo->Set_Curr_Sel (upscaler);
			}
		}
		if (scale_forced) {
			percent = int(Rhi_Get_Render_Scale () * 100.0f + 0.5f);
		}
		Fill_Render_Scale_Combo (scale, upscaler, percent);
		any_forced = true;
	}
	Show_Forced_Note (Get_Dlg_Item (IDC_FORCED_NOTE), any_forced);
}

WideStringClass
DlgConfigEnhancementsTabClass::Option_Name (RhiEnhancement which)
{
	// Volumetric fog and ground clutter are combo boxes; their labels are statics without an id.
	if (which == RhiEnhancement::VOLUMETRIC_FOG) {
		return WideStringClass (Local_Text (U_CHAR("Volumetric fog")));
	}
	if (which == RhiEnhancement::GROUND_CLUTTER) {
		return WideStringClass (Local_Text (U_CHAR("Ground clutter")));
	}
	int id = -1;
	RenegadeDialogID dialog = RenegadeDialogID::IDD_CONFIG_ENHANCEMENTS;
	for (const auto &check : EnhancementChecks) {
		if (check.Which == which) {
			id = check.Id;
		}
	}
	for (const auto &check : VisualUpgradeChecks) {
		if (check.Which == which) {
			id = check.Id;
			dialog = RenegadeDialogID::IDD_CONFIG_VISUAL_UPGRADE;
		}
	}
	const DialogResource *res = GetRenegadeDialog (dialog);
	for (size_t i = 0; id != -1 && res != nullptr && i < res->count_controls; ++i) {
		if (res->controls[i].id == id && res->controls[i].text != nullptr) {
			return WideStringClass (Local_Text (res->controls[i].text));
		}
	}
	WideStringClass name;
	name.Convert_From (Rhi_Enhancement_Info (which).ini_key);
	return name;
}

void
DlgConfigEnhancementsTabClass::On_ComboBoxCtrl_Sel_Change (ComboBoxCtrlClass *combo_ctrl, int ctrl_id, int old_sel, int new_sel)
{
	if (ctrl_id == IDC_UPSCALER_COMBO) {
		// The quality names follow the upscaler (100% is DLAA with DLSS); the chosen scale stays.
		ComboBoxCtrlClass *scale = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RENDER_SCALE_COMBO);
		int percent = 100;
		if (scale != nullptr && scale->Get_Curr_Sel () >= 0) {
			percent = int(scale->Get_Item_Data (scale->Get_Curr_Sel ()));
		}
		Fill_Render_Scale_Combo (scale, new_sel, percent);
	}
	ChildDialogClass::On_ComboBoxCtrl_Sel_Change (combo_ctrl, ctrl_id, old_sel, new_sel);
}

void
DlgConfigEnhancementsTabClass::On_SliderCtrl_Pos_Changed (SliderCtrlClass *slider_ctrl, int ctrl_id, int new_pos)
{
	if (ctrl_id == IDC_RT_AO_STRENGTH_SLIDER && !Rt_Ao_Strength_Forced ()) {
		Show_Rt_Ao_Strength (this, slider_ctrl->Get_Pos ());
	}
	ChildDialogClass::On_SliderCtrl_Pos_Changed (slider_ctrl, ctrl_id, new_pos);
}

void
DlgConfigEnhancementsTabClass::On_Destroy (void)
{
	// Graphics options apply live (liveoptions.h): each sets its INI value and the renderer value here, and the main
	// loop rebuilds what changed once the options are closed. A forced control (Init_Forced_Controls) writes nothing:
	// the INI keeps the player's value and the forced one stays in effect.
	auto save_check = [this] (const char *ini_key, int id) {
		if (!cUserOptions::Is_Forced (ini_key)) {
			Set_Live_Option_If_Changed (ini_key, Is_Dlg_Button_Checked (id) ? 1 : 0);
		}
	};
	ComboBoxCtrlClass *combo = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_UPSCALER_COMBO);
	if (combo != nullptr && combo->Get_Curr_Sel () >= 0 && !cUserOptions::Is_Forced ("Upscaler")) {
		const int upscaler = combo->Get_Curr_Sel ();
		// DLSS needs Streamline, which loads only at start: without it TAAU runs until the next start.
		if (!Live_Upscaler_Possible (upscaler, Rhi_Streamline_Loaded ())) {
			OptionNotes::Restart_Option_Changed ("Upscaler", cUserOptions::Upscaler.Get (), upscaler);
		}
		Set_Live_Option_If_Changed ("Upscaler", upscaler);
	}
	combo = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_RENDER_SCALE_COMBO);
	if (combo != nullptr && combo->Get_Curr_Sel () >= 0 && !cUserOptions::Is_Forced ("RenderScalePercent")) {
		// After the upscaler: DLAA follows the upscaler that runs and this scale (Dlaa_For).
		Set_Live_Option_If_Changed ("RenderScalePercent", int(combo->Get_Item_Data (combo->Get_Curr_Sel ())));
	}
	for (const auto &check : RtChecks) {
		save_check (check.IniKey, check.Id);
	}
	// The AO strength applies live like the switch (the RT lighting rebuilds, rhi_live_options.h).
	if (SliderCtrlClass *slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_RT_AO_STRENGTH_SLIDER)) {
		if (!Rt_Ao_Strength_Forced ()) {
			Set_Live_Option_If_Changed ("RayTracedAOStrength", slider->Get_Pos ());
		}
	}
	for (const auto &check : EnhancementChecks) {
		const char *ini_key = Rhi_Enhancement_Info (check.Which).ini_key;
		int value = 0;
		if (Enhancement_Check_Written (Is_Dlg_Button_Checked (check.Id), cUserOptions::Is_Forced (ini_key), value)) {
			Set_Live_Option_If_Changed (ini_key, value);
		}
	}
	{
		int fog = 0;		// the switch and the quality are separate settings
		if (!Fog_Forced () && Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_FOG_QUALITY_COMBO), fog)) {
			Set_Live_Option_If_Changed (Rhi_Enhancement_Info (RhiEnhancement::VOLUMETRIC_FOG).ini_key, fog != 0 ? 1 : 0);
			if (fog != 0) {
				Set_Live_Option_If_Changed ("VolumetricFogQuality", fog);
			}
		}
	}
	save_check ("HDTextures", IDC_HD_TEXTURES_CHECK);
	save_check ("LitDecals", IDC_LIT_DECALS_CHECK);
	LiveOptions::Request_Apply ();
	// Draw distance and LOD detail apply at once too (camera and weather pick them up next frame).
	cUserOptions::MaxLodDetail.Set (Is_Dlg_Button_Checked (IDC_MAX_LOD_CHECK) ? 1 : 0);
	cUserOptions::Debris.Set (Is_Dlg_Button_Checked (IDC_DEBRIS_CHECK) ? 1 : 0);
	DebrisManager::Set_Enabled (cUserOptions::Debris.Get () != 0);
	// Raw mouse applies after a restart; headphone audio and reverb switch live.
	OptionNotes::Set_Restart_Option (cUserOptions::RawMouse, "RawMouse", Is_Dlg_Button_Checked (IDC_RAW_MOUSE_CHECK) ? 1 : 0);
	{
		const bool headphones = Is_Dlg_Button_Checked (IDC_HEADPHONE_AUDIO_CHECK);
		if (headphones != (cUserOptions::HeadphoneAudio.Get () != 0)) {
			cUserOptions::HeadphoneAudio.Set (headphones ? 1 : 0);
			WWAudioClass::Set_Headphone_Mode (headphones);
		}
		const bool reverb = Is_Dlg_Button_Checked (IDC_REVERB_CHECK);
		if (reverb != (cUserOptions::Reverb.Get () != 0)) {
			cUserOptions::Reverb.Set (reverb ? 1 : 0);
			WWAudioClass::Set_Reverb_Enabled (reverb);
		}
	}
	// Reflex: the checkbox is on/off (boost only from the command line); on takes effect after a restart.
	{
		const bool reflex = Is_Dlg_Button_Checked (IDC_REFLEX_CHECK);
		if (reflex != (cUserOptions::Reflex.Get () != 0)) {
			OptionNotes::Set_Restart_Option (cUserOptions::Reflex, "Reflex", reflex ? 1 : 0);
		}
	}
	PhysicsSceneClass::Set_Max_LOD_Detail (cUserOptions::MaxLodDetail.Get () != 0);
	{
		int distance = 0;
		if (Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_DRAW_DISTANCE_COMBO), distance)) {
			cUserOptions::DrawDistance.Set (distance);
			PhysicsSceneClass::Set_Draw_Distance_Scale (float(distance) / 100.0f);
		}
	}
	// These three take effect at once.
	int value = 0;
	if (Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_FOV_COMBO), value)) {
		cUserOptions::FieldOfView.Set (value);
		CCameraClass::Set_Field_Of_View (float(value));
	}
	if (Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_HUD_SCALE_COMBO), value)) {
		cUserOptions::HudScale.Set (value);
		Render2DClass::Set_UI_Scale (float(value) / 100.0f);
		HUD_Scale_Changed ();
	}
	if (Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_MAX_FPS_COMBO), value)) {
		cUserOptions::MaxFps.Set (value);
		TimeManager::Set_Max_Fps (float(value));
	}
}



////////////////////////////////////////////////////////////////
//
//	DlgConfigVisualUpgradeTabClass (OpenW3D): the visual upgrade
// options (rhi_enhancements.h FILMIC .. SHARPEN), applied live when the options close.
//
////////////////////////////////////////////////////////////////
DlgConfigVisualUpgradeTabClass::DlgConfigVisualUpgradeTabClass (void)	:
	ChildDialogClass (GetRenegadeDialog(RenegadeDialogID::IDD_CONFIG_VISUAL_UPGRADE))
{
}

bool
DlgConfigVisualUpgradeTabClass::Has_Visible_Options (void)
{
	const DialogResource *res = GetRenegadeDialog (RenegadeDialogID::IDD_CONFIG_VISUAL_UPGRADE);
	for (size_t i = 0; res != nullptr && i < res->count_controls; ++i) {
		const DialogResourceControl &ctrl = res->controls[i];
		// The checkboxes decide; the sharpening strength sliders belong to the Sharpening checkbox.
		if (ctrl.type == CONTROL_BUTTON && (ctrl.style & WS_VISIBLE) != 0) {
			return true;
		}
	}
	return false;
}

void
DlgConfigVisualUpgradeTabClass::On_Init_Dialog (void)
{
	bool any_forced = false;
	for (const auto &check : VisualUpgradeChecks) {
		// wwui shows every control; honour a resource without WS_VISIBLE (effect not built yet).
		DialogControlClass *ctrl = Get_Dlg_Item (check.Id);
		if (ctrl != nullptr) {
			ctrl->Show ((ctrl->Get_Style () & WS_VISIBLE) != 0);
		}
		Check_Dlg_Button (check.Id, Enhancement_Check_Shown (cUserOptions::Enhancement_Option (check.Which).Get (), false, false));
		if (ctrl != nullptr && ctrl->Is_Visible () &&
			Grey_If_Forced (ctrl, cUserOptions::Is_Forced (Rhi_Enhancement_Info (check.Which).ini_key))) {
			Check_Dlg_Button (check.Id, Effective_Enhancement (check.Which));
			any_forced = true;
		}
	}
	for (const auto &strength : SharpenSliders) {
		SliderCtrlClass *slider = (SliderCtrlClass *)Get_Dlg_Item (strength.SliderId);
		if (slider == nullptr) {
			continue;
		}
		int percent = std::min (std::max (strength.Option->Get (), 0), 100);
		if (Grey_If_Forced (slider, cUserOptions::Is_Forced (strength.IniKey))) {
			// The strength this run uses, as the device reads it (the environment variable or --visual-defaults).
			percent = vkrhi::Sharpen_Effective_Percent (strength.Applied (), getenv (strength.Env));
			any_forced = true;
		}
		slider->Set_Range (0, 100);
		slider->Set_Pos (percent);
		Show_Percent (this, strength.SettingId, percent);
	}
	if (ComboBoxCtrlClass *clutter = (ComboBoxCtrlClass *)Get_Dlg_Item (IDC_GROUND_CLUTTER_COMBO)) {
		int level = cUserOptions::GroundClutter.Get () != 0 ? std::min (std::max (cUserOptions::GroundClutterDensity.Get (), 1), 2) : 0;
		if (Grey_If_Forced (clutter, Clutter_Forced ())) {
			// The value this run uses, as the device reads it (vk_scatter.cpp Create_Scatter).
			level = Rhi_Get_Ground_Clutter_Density ();
			if (const char *env = getenv ("OPENW3D_GROUND_CLUTTER_DENSITY")) {
				if (env[0] != 0) {
					level = atoi (env) <= 1 ? 1 : 2;
				}
			}
			level = Effective_Enhancement (RhiEnhancement::GROUND_CLUTTER) ? level : 0;
			any_forced = true;
		}
		Fill_Choice_Combo (clutter, ClutterChoices, level);
	}
	// Rock displacement: its height slider; both greyed with the note while Bump maps is off (the rock relief it pushes
	// the rock out by comes with them). Inactive then, not failed: the option keeps its value. Bump maps is on another
	// tab, so this follows its value when the options were opened.
	if (SliderCtrlClass *slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_ROCK_HEIGHT_SLIDER)) {
		int cm = Clamp_Rock_Height (cUserOptions::RockDisplacementHeight.Get ());
		if (Grey_If_Forced (slider, cUserOptions::Is_Forced ("RockDisplacementHeight"))) {
			cm = Rhi_Get_Rock_Displacement_Height ();		// as the device reads it (vk_options.cpp Displace_Height_Now)
			if (const char *env = getenv ("OPENW3D_ROCK_DISPLACEMENT_HEIGHT")) {
				if (env[0] != 0) {
					cm = Clamp_Rock_Height (atoi (env));
				}
			}
			any_forced = true;
		}
		slider->Set_Range (ROCK_HEIGHT_MIN_CM, ROCK_HEIGHT_MAX_CM);
		slider->Set_Pos (cm);
		Show_Rock_Height (this, cm);
	}
	// Rock displacement and Generated normal maps (the note beside the latter, under the rock height): both need Bump maps.
	// With Bump maps on, the note says when the setup made no normal maps (greyed, the box keeps the INI value).
	if (DialogControlClass *note = Get_Dlg_Item (IDC_ROCK_DISPLACEMENT_NOTE)) {
		const bool bump_maps = Effective_Enhancement (RhiEnhancement::BUMP_MAPS);
		const bool normals_made = HDTextures::Get_Normal_Map_Count () > 0;
		note->Set_Text_Color (Vector3 (1.0F, 1.0F, 1.0F));
		note->Show (!bump_maps || !normals_made);
		if (!bump_maps) {
			for (int id : { IDC_ROCK_DISPLACEMENT_CHECK, IDC_ROCK_HEIGHT_SLIDER, IDC_GENERATED_NORMAL_MAPS_CHECK }) {
				if (DialogControlClass *ctrl = Get_Dlg_Item (id)) {
					ctrl->Enable (false);
				}
			}
		} else if (!normals_made) {
			if (DialogControlClass *check = Get_Dlg_Item (IDC_GENERATED_NORMAL_MAPS_CHECK)) {
				check->Enable (false);
			}
			note->Set_Text (Local_Text (U_CHAR("Not generated (setup)")));	// (one column wide)
		}
	}
	// Smooth vehicles and characters: nothing to switch until the setup generated the models (the box keeps the INI
	// value, unchanged on close); otherwise the note says that models loaded after a change get it, i.e. from the next
	// map. An older setup run made only the vehicles: Smooth characters is greyed until the setup runs again.
	static const struct { int Check; int Note; HDMeshes::Group Group; } SmoothMeshChecks[] = {
		{ IDC_SMOOTH_VEHICLES_CHECK, IDC_SMOOTH_VEHICLES_NOTE, HDMeshes::Group::VEHICLES },
		{ IDC_SMOOTH_CHARACTERS_CHECK, IDC_SMOOTH_CHARACTERS_NOTE, HDMeshes::Group::CHARACTERS },
		{ IDC_SMOOTH_BUILDINGS_CHECK, IDC_SMOOTH_BUILDINGS_NOTE, HDMeshes::Group::BUILDINGS },
	};
	for (const auto &mesh_check : SmoothMeshChecks) {
		if (DialogControlClass *note = Get_Dlg_Item (mesh_check.Note)) {
			note->Set_Text_Color (Vector3 (1.0F, 1.0F, 1.0F));
			if (!HDMeshes::Is_Generated (mesh_check.Group)) {
				if (DialogControlClass *check = Get_Dlg_Item (mesh_check.Check)) {
					check->Enable (false);
				}
				note->Set_Text (Local_Text (U_CHAR("Not generated (setup)")));	// (one column wide)
			}
		}
	}
	// Sun-averted contrast of RT level lighting (RayTracedSunContrast). A forced one shows what the relight pipelines use:
	// OPENW3D_RT_RELIGHT_AVERTED is a strength, above 0 counts as on.
	Check_Dlg_Button (IDC_RT_SUN_CONTRAST_CHECK, cUserOptions::RayTracedSunContrast.Get () != 0);
	if (Grey_If_Forced (Get_Dlg_Item (IDC_RT_SUN_CONTRAST_CHECK), cUserOptions::Is_Forced ("RayTracedSunContrast"))) {
		Check_Dlg_Button (IDC_RT_SUN_CONTRAST_CHECK,
			Env_Switch_On (getenv ("OPENW3D_RT_RELIGHT_AVERTED"), Rhi_Get_Ray_Traced_Sun_Contrast ()));
		any_forced = true;
	}
	// HD HUD: nothing to switch until the setup made the pictures (the box keeps the INI value, unchanged on close).
	if (HDTextures::Get_Hud_Count () == 0) {
		if (DialogControlClass *check = Get_Dlg_Item (IDC_HD_HUD_CHECK)) {
			check->Enable (false);
		}
	}
	// Parallax mapping and its depth: they read the height of the setup's normal maps, so they are greyed (keeping the INI
	// values) without them, or with Generated normal maps off (on the same tab: its value when the options were opened).
	if (SliderCtrlClass *slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_PARALLAX_DEPTH_SLIDER)) {
		int percent = Clamp_Parallax_Depth (cUserOptions::ParallaxDepth.Get ());
		if (Grey_If_Forced (slider, cUserOptions::Is_Forced ("ParallaxDepth"))) {
			percent = Rhi_Get_Parallax_Depth ();		// as the device reads it (vk_options.cpp Parallax_Depth_Scale)
			if (const char *env = getenv ("OPENW3D_PARALLAX_DEPTH")) {
				if (env[0] != 0) {
					percent = Clamp_Parallax_Depth (atoi (env));
				}
			}
			any_forced = true;
		}
		slider->Set_Range (PARALLAX_DEPTH_MIN, PARALLAX_DEPTH_MAX);
		slider->Set_Pos (percent);
		Show_Percent (this, IDC_PARALLAX_DEPTH_SETTING, percent);
	}
	if (SliderCtrlClass *slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_LEVEL_GRADES_STRENGTH_SLIDER)) {
		int percent = vkrhi::Look_Strength_Percent (cUserOptions::LevelGradesStrength.Get ());
		if (Grey_If_Forced (slider, cUserOptions::Is_Forced ("LevelGradesStrength"))) {
			// as the device reads it (vk_hdr.cpp Update_Level_Look)
			percent = vkrhi::Look_Effective_Percent (Rhi_Get_Level_Grades_Strength (), getenv ("OPENW3D_LEVEL_GRADES_STRENGTH"));
			any_forced = true;
		}
		slider->Set_Range (vkrhi::LOOK_STRENGTH_MIN, vkrhi::LOOK_STRENGTH_MAX);
		slider->Set_Pos (percent);
		Show_Percent (this, IDC_LEVEL_GRADES_STRENGTH_SETTING, percent);
	}
	if (DialogControlClass *note = Get_Dlg_Item (IDC_PARALLAX_NOTE)) {
		const bool normals_made = HDTextures::Get_Normal_Map_Count () > 0;
		const bool generated = Effective_Enhancement (RhiEnhancement::GENERATED_NORMAL_MAPS);
		note->Set_Text_Color (Vector3 (1.0F, 1.0F, 1.0F));
		note->Show (!normals_made || !generated);
		if (!normals_made || !generated) {
			if (normals_made) {
				note->Set_Text (Local_Text (U_CHAR("Needs normal maps.")));		// (Generated normal maps off)
			}
			if (DialogControlClass *ctrl = Get_Dlg_Item (IDC_PARALLAX_CHECK)) {
				ctrl->Enable (false);
			}
			// (the note stands in the depth slider's row: the slider and its value step aside, keeping the INI value)
			for (int id : { IDC_PARALLAX_DEPTH_SLIDER, IDC_PARALLAX_DEPTH_SETTING }) {
				if (DialogControlClass *ctrl = Get_Dlg_Item (id)) {
					ctrl->Enable (false);
					ctrl->Show (false);
				}
			}
		}
	}
	// Surface wear strength. (The grime reads the setup's height and material maps where they exist; no note of its own: no
	// room left on the tab.)
	if (SliderCtrlClass *slider = (SliderCtrlClass *)Get_Dlg_Item (IDC_SURFACE_WEAR_SLIDER)) {
		int percent = Clamp_Surface_Wear (cUserOptions::SurfaceWearStrength.Get ());
		if (Grey_If_Forced (slider, cUserOptions::Is_Forced ("SurfaceWearStrength"))) {
			percent = Rhi_Get_Surface_Wear_Strength ();		// as the device reads it (vk_options.cpp Surface_Wear_Strength)
			if (const char *env = getenv ("OPENW3D_SURFACE_WEAR_STRENGTH")) {
				if (env[0] != 0) {
					percent = Clamp_Surface_Wear (atoi (env));
				}
			}
			any_forced = true;
		}
		slider->Set_Range (SURFACE_WEAR_MIN, SURFACE_WEAR_MAX);
		slider->Set_Pos (percent);
		Show_Percent (this, IDC_SURFACE_WEAR_SETTING, percent);
	}
	Show_Forced_Note (Get_Dlg_Item (IDC_FORCED_NOTE), any_forced);
	ChildDialogClass::On_Init_Dialog ();
}

void
DlgConfigVisualUpgradeTabClass::On_SliderCtrl_Pos_Changed (SliderCtrlClass *slider_ctrl, int ctrl_id, int new_pos)
{
	for (const auto &strength : SharpenSliders) {
		if (ctrl_id == strength.SliderId && !cUserOptions::Is_Forced (strength.IniKey)) {
			Show_Percent (this, strength.SettingId, slider_ctrl->Get_Pos ());
		}
	}
	if (ctrl_id == IDC_ROCK_HEIGHT_SLIDER && !cUserOptions::Is_Forced ("RockDisplacementHeight")) {
		Show_Rock_Height (this, slider_ctrl->Get_Pos ());
	}
	if (ctrl_id == IDC_PARALLAX_DEPTH_SLIDER && !cUserOptions::Is_Forced ("ParallaxDepth")) {
		Show_Percent (this, IDC_PARALLAX_DEPTH_SETTING, slider_ctrl->Get_Pos ());
	}
	if (ctrl_id == IDC_LEVEL_GRADES_STRENGTH_SLIDER && !cUserOptions::Is_Forced ("LevelGradesStrength")) {
		Show_Percent (this, IDC_LEVEL_GRADES_STRENGTH_SETTING, slider_ctrl->Get_Pos ());
	}
	if (ctrl_id == IDC_SURFACE_WEAR_SLIDER && !cUserOptions::Is_Forced ("SurfaceWearStrength")) {
		Show_Percent (this, IDC_SURFACE_WEAR_SETTING, slider_ctrl->Get_Pos ());
	}
	ChildDialogClass::On_SliderCtrl_Pos_Changed (slider_ctrl, ctrl_id, new_pos);
}

void
DlgConfigVisualUpgradeTabClass::On_Destroy (void)
{
	for (const auto &check : VisualUpgradeChecks) {
		const DialogControlClass *ctrl = Get_Dlg_Item (check.Id);
		if (ctrl == nullptr || !ctrl->Is_Visible ()) {
			continue;		// a hidden option keeps its code default and writes nothing to the INI
		}
		const RhiEnhancementInfo &info = Rhi_Enhancement_Info (check.Which);
		int value = 0;		// forced by the command line or the environment: the INI keeps the player's value
		if (Enhancement_Check_Written (Is_Dlg_Button_Checked (check.Id), cUserOptions::Is_Forced (info.ini_key), value)) {
			Set_Live_Option_If_Changed (info.ini_key, value);
		}
	}
	for (const auto &strength : SharpenSliders) {
		const SliderCtrlClass *slider = (const SliderCtrlClass *)Get_Dlg_Item (strength.SliderId);
		if (slider != nullptr && !cUserOptions::Is_Forced (strength.IniKey)) {
			Set_Live_Option_If_Changed (strength.IniKey, slider->Get_Pos ());
		}
	}
	{
		// (greyed with Bump maps off: the slider still holds the INI value, so nothing changes)
		const SliderCtrlClass *slider = (const SliderCtrlClass *)Get_Dlg_Item (IDC_ROCK_HEIGHT_SLIDER);
		if (slider != nullptr && !cUserOptions::Is_Forced ("RockDisplacementHeight")) {
			Set_Live_Option_If_Changed ("RockDisplacementHeight", Clamp_Rock_Height (slider->Get_Pos ()));
		}
	}
	{
		// (greyed without the setup's normal maps: the slider still holds the INI value, so nothing changes)
		const SliderCtrlClass *slider = (const SliderCtrlClass *)Get_Dlg_Item (IDC_PARALLAX_DEPTH_SLIDER);
		if (slider != nullptr && !cUserOptions::Is_Forced ("ParallaxDepth")) {
			Set_Live_Option_If_Changed ("ParallaxDepth", Clamp_Parallax_Depth (slider->Get_Pos ()));
		}
	}
	{
		const SliderCtrlClass *slider = (const SliderCtrlClass *)Get_Dlg_Item (IDC_LEVEL_GRADES_STRENGTH_SLIDER);
		if (slider != nullptr && !cUserOptions::Is_Forced ("LevelGradesStrength")) {
			Set_Live_Option_If_Changed ("LevelGradesStrength", vkrhi::Look_Strength_Percent (slider->Get_Pos ()));
		}
	}
	{
		const SliderCtrlClass *slider = (const SliderCtrlClass *)Get_Dlg_Item (IDC_SURFACE_WEAR_SLIDER);
		if (slider != nullptr && !cUserOptions::Is_Forced ("SurfaceWearStrength")) {
			Set_Live_Option_If_Changed ("SurfaceWearStrength", Clamp_Surface_Wear (slider->Get_Pos ()));
		}
	}
	if (!cUserOptions::Is_Forced ("RayTracedSunContrast")) {
		Set_Live_Option_If_Changed ("RayTracedSunContrast", Is_Dlg_Button_Checked (IDC_RT_SUN_CONTRAST_CHECK) ? 1 : 0);
	}
	{
		int clutter = 0;		// the switch and the density are separate settings
		if (!Clutter_Forced () && Get_Choice ((ComboBoxCtrlClass *)Get_Dlg_Item (IDC_GROUND_CLUTTER_COMBO), clutter)) {
			Set_Live_Option_If_Changed (Rhi_Enhancement_Info (RhiEnhancement::GROUND_CLUTTER).ini_key, clutter != 0 ? 1 : 0);
			if (clutter != 0) {
				Set_Live_Option_If_Changed ("GroundClutterDensity", clutter);
			}
		}
	}
	LiveOptions::Request_Apply ();		// applied live by the main loop once the options are closed
}
