#pragma once

// Live graphics options (docs/specs/live-graphics-options.md): a snapshot of every renderer option that applies
// when the options screen closes, and the pure mapping from "what changed" to "which resource groups the device
// rebuilds". Portable, no Vulkan: the device (RhiDevice::ApplyOptions), the game side and the tests use it.

#include "rhi_enhancements.h"

#include <cstdint>
#include <cstdlib>
#include <cstring>

// How the world pass gets from the render resolution to the back buffer (Vulkan backend, Rhi_Set_Upscaler in rhi.h).
//   NONE: bilinear blit, no jitter. TAAU: built-in temporal upscaler (jitter + motion vectors).
//   DLSS: NVIDIA DLSS Super Resolution through Streamline. FSR: AMD FidelityFX Super Resolution.
//   Both fall back to TAAU where unavailable.
// Set from --upscaler none|taau|dlss|fsr; the environment variable OPENW3D_UPSCALER overrides it.
enum class RhiUpscaler
{
	NONE,
	TAAU,
	DLSS,
	FSR,
};

// Every option value the live apply compares.
struct RhiOptionState {
	bool enhancement[int(RhiEnhancement::COUNT)];
	int fog_quality;					// 1..3
	int ground_clutter_density;			// 1 low, 2 high (GroundClutterDensity)
	int rock_displacement_height;		// cm, 35..100 (RockDisplacementHeight); read per draw, never rebuilds
	int parallax_depth;					// percent, 50..200 (ParallaxDepth); read per draw, never rebuilds
	int surface_wear_strength;			// percent, 0..200 (SurfaceWearStrength); read per draw, never rebuilds
	bool rt_shadows, rt_ao, rt_reflections, rt_gi, rt_relight;
	bool rt_sun_contrast;				// RayTracedSunContrast: a specialization constant of the relight pipelines
	int rt_ao_strength;					// 0..100
	int upscaler;						// int(RhiUpscaler)
	float render_scale;					// effective, 1 with DLAA
	bool dlaa;
};

// Resource groups the device re-creates (Destroy_* / Create_* pairs) after an option change.
enum RhiRebuild : uint32_t {
	REBUILD_FLAGS = 1u << 0,				// cached flags and strengths, RtEnabled and friends
	REBUILD_HISTORY = 1u << 1,				// temporal histories, scene targets re-evaluated
	REBUILD_PARTICLE_LIGHTING = 1u << 2,
	REBUILD_TRACES_ROCKS = 1u << 3,
	REBUILD_RELIGHT_PIPELINES = 1u << 4,
	REBUILD_VOLUMETRIC = 1u << 5,
	REBUILD_DYNLIGHT = 1u << 6,
	REBUILD_SMOKE_FIRE = 1u << 7,
	REBUILD_WATER_WEATHER = 1u << 8,
	REBUILD_CLOUDS = 1u << 9,
	REBUILD_HDR = 1u << 10,
	REBUILD_GRASS_TREES = 1u << 11,
	REBUILD_TEXTURES = 1u << 12,			// WW3D::_Invalidate_Textures (game side)
	REBUILD_FSR = 1u << 13,
	REBUILD_SHADOW_MAPS = 1u << 14,			// sun shadow maps on/off (ShadowMapsActive, vk_shadowmap.cpp)
	REBUILD_SCATTER = 1u << 15,				// ground clutter re-planted (vk_scatter.cpp); no pipeline or grass resource made again
};

// Groups an enhancement rebuilds when it flips (REBUILD_FLAGS is added by Live_Rebuild_Set). 0: read every frame
// (motion blur) or not wired yet.
constexpr uint32_t Live_Enhancement_Rebuild(RhiEnhancement which)
{
	switch (which) {
		case RhiEnhancement::BUMP_MAPS:          return REBUILD_TRACES_ROCKS | REBUILD_RELIGHT_PIPELINES;
		case RhiEnhancement::SMOOTH_SILHOUETTES: return REBUILD_FLAGS;
		case RhiEnhancement::FILMIC:             return REBUILD_FLAGS;
		case RhiEnhancement::SOFT_PARTICLES:     return REBUILD_PARTICLE_LIGHTING;
		case RhiEnhancement::VOLUMETRIC_FOG:     return REBUILD_VOLUMETRIC;
		// The RT dynamic light pass, and without it the headlights' screen-space pass (vk_headlights.cpp, made with the HDR
		// resources, in place) lights the flashes and blasts.
		case RhiEnhancement::DYNAMIC_LIGHTS:     return REBUILD_DYNLIGHT | REBUILD_HDR | REBUILD_HISTORY;
		case RhiEnhancement::EMISSIVE_LIGHTS:    return REBUILD_DYNLIGHT;
		case RhiEnhancement::HDR:                return REBUILD_HDR | REBUILD_SMOKE_FIRE | REBUILD_HISTORY;
		case RhiEnhancement::WATER:              return REBUILD_WATER_WEATHER;
		case RhiEnhancement::VOLUMETRIC_SMOKE:   return REBUILD_SMOKE_FIRE;
		case RhiEnhancement::GRASS:              return REBUILD_GRASS_TREES | REBUILD_TEXTURES;
		case RhiEnhancement::CLOUDS:             return REBUILD_CLOUDS | REBUILD_WATER_WEATHER;
		// HazeOn and the haze pipeline are made with the HDR resources (vk_haze.cpp, from Create_Hdr_Resources);
		// the weather reads HazeOn for the horizon colour (vk_weather.cpp).
		case RhiEnhancement::AERIAL_HAZE:        return REBUILD_HDR | REBUILD_WATER_WEATHER;
		// SSAO is made with the HDR resources (vk_ssao.cpp, from Create_Hdr_Resources) and applies in place: SceneColor
		// needs storage usage, which the scene targets re-made with the histories pick up (Ensure_Scene_Targets).
		case RhiEnhancement::SCREEN_SPACE_AO:    return REBUILD_HDR | REBUILD_HISTORY;
		case RhiEnhancement::SHADOW_MAPS:        return REBUILD_SHADOW_MAPS;
		// The draws read MaterialsOn (pipelines are keyed by it, ffp.frag MATERIALS); the RT reflection class of a texture is
		// set when it is named (vk_raytrace.cpp Rt_Material_Surface), so the game names the textures again.
		case RhiEnhancement::MATERIALS:          return REBUILD_FLAGS | REBUILD_TEXTURES;
		// The draws read DetailOn (pipelines are keyed by it, ffp.frag DETAIL); a texture's tile is set when it is named,
		// whatever the option, and the tiles are read on first use.
		case RhiEnhancement::DETAIL_TEXTURES:    return REBUILD_FLAGS;
		// The scatter state is made again from the next draws (the grass is placed again with it, as for a new level).
		case RhiEnhancement::GROUND_CLUTTER:     return REBUILD_SCATTER;
		// Generated models the asset manager loads (hdmesh.h): nothing for the renderer; applies from the next map.
		case RhiEnhancement::SMOOTH_VEHICLES:    return 0;
		case RhiEnhancement::SMOOTH_CHARACTERS:  return 0;		// the same for the c_* models
		case RhiEnhancement::SMOOTH_BUILDINGS:   return 0;		// and for the mg*_ / mn*_ buildings
		// The draws read SkinOn (pipelines are keyed by FFP_MATERIALS, which it sets too); a texture's skin share is read when
		// it is named, whatever the option; the RT instances take it every frame.
		case RhiEnhancement::SKIN_SHADING:       return REBUILD_FLAGS;
		// Displaced rock draws pick their own pipelines (keyed by FFP_DISPLACE, made on first use, like Smooth
		// silhouettes' PN pipelines); the draws read the flag again. The tessellation modules exist whenever the GPU has
		// tessellation, so nothing else is made again.
		case RhiEnhancement::ROCK_DISPLACEMENT:  return REBUILD_FLAGS;
		// 2D text: Render2DTextClass picks the sharp atlas or the original font image per draw (font3d_sharp.h).
		case RhiEnhancement::SHARP_HUD_TEXT:     return 0;
		// Terrain draws use the rock shader's pipelines (keyed by FFP_ROCK, made on first use; its module exists from the
		// device's creation on, vk_terrain.cpp); the draws read the flag again.
		case RhiEnhancement::TERRAIN_MAPPING:    return REBUILD_FLAGS;
		// As SSAO: made with the HDR resources (vk_contact_shadows.cpp, from Create_Hdr_Resources), applies in place.
		case RhiEnhancement::CONTACT_SHADOWS:    return REBUILD_HDR | REBUILD_HISTORY;
		// Movies: the player picks the HD or the original file when a movie starts (hdmovie.h).
		case RhiEnhancement::HD_MOVIES:          return 0;
		// The same for the headlights' screen-space pass (vk_headlights.cpp); the dynamic light list reads the option per frame.
		case RhiEnhancement::HEADLIGHTS:         return REBUILD_HDR | REBUILD_HISTORY;
		// The game reads it at each blast (Combat/traces.cpp); craters already made stay.
		case RhiEnhancement::IMPACT_CRATERS:     return 0;
		// HD HUD pictures (hdtexture_hud.h): textures the game loads; liveoptions.cpp asks for REBUILD_TEXTURES itself, only
		// when the effective switch changed (no pictures generated: nothing to reload), like the HD textures option.
		case RhiEnhancement::HD_HUD:             return 0;
		// The game reads it every frame (Combat/ambientlife.cpp) and stops its emitters when it is off.
		case RhiEnhancement::AMBIENT_LIFE:       return 0;
		// The trace pass reads it every frame (vk_traces.cpp) into its frame uniform; no pipeline depends on it.
		case RhiEnhancement::METAL_GLINT:        return 0;
		// The game reads it at each lighting update of the first-person weapon (wwphys phys.cpp); nothing for the device.
		case RhiEnhancement::VIEWMODEL_SUN_FADE: return 0;
		// ShaftsOn and the shaft pipeline are made with the HDR resources (vk_sun_shafts.cpp, from Create_Hdr_Resources).
		case RhiEnhancement::SUN_SHAFTS:         return REBUILD_HDR;
		// The game's sun test and the device read it every frame (phys.cpp, vk_raytrace.cpp, vk_shadowmap.cpp).
		case RhiEnhancement::VIEWMODEL_SHADOWS:  return 0;
		// The HDR resolve reads it every frame (vk_hdr.cpp); its pipelines are made with the HDR resources either way.
		case RhiEnhancement::EYE_ADAPTATION:     return 0;
		// The HDR resolve reads it every frame (vk_hdr.cpp Update_Level_Look); no pipeline of its own.
		case RhiEnhancement::LEVEL_GRADES:       return 0;
		// The game reads it at each bullet hit (Combat/ambientlife.cpp) and drops its impact emitters when it is off.
		case RhiEnhancement::IMPACT_EFFECTS:     return 0;
		case RhiEnhancement::VEHICLE_DIRT:       return 0;
		// A specialization constant of the relight pipelines (vk_raytrace.cpp Create_Relight_Pipelines); the device reads the
		// flag, the level's blend and gain with the flags.
		case RhiEnhancement::RELIT_WORLD:        return REBUILD_RELIGHT_PIPELINES | REBUILD_FLAGS | REBUILD_DYNLIGHT;	// (glowing surfaces, Rt_Glowing_Lights_Wanted)
		// The device drops every texture's cached normal map when GeneratedNormalMapsOn changes (Read_Surface_Flags); the
		// next draws make them again from the other source. No pipeline depends on it.
		case RhiEnhancement::GENERATED_NORMAL_MAPS: return REBUILD_FLAGS;
		// The draws read ParallaxOn (pipelines are keyed by it, ffp.frag PARALLAX, made on first use like the detail tiles').
		case RhiEnhancement::PARALLAX_MAPPING:   return REBUILD_FLAGS;
		// The draws read SurfaceWearOn (pipelines are keyed by it, ffp.frag WEAR, made on first use).
		case RhiEnhancement::SURFACE_WEAR:       return REBUILD_FLAGS;
		default:                                 return 0;
	}
}

// Which groups to rebuild going from old_state to new_state; 0 when nothing that needs a rebuild changed. Any
// non-zero result contains REBUILD_FLAGS. Without ray queries, changes to ray-query-only rows and to the RT
// options do nothing (they are "effective off", as at start).
inline uint32_t Live_Rebuild_Set(const RhiOptionState &old_state, const RhiOptionState &new_state, bool has_ray_query)
{
	uint32_t set = 0;

	for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
		const int i = int(info.which);
		if (old_state.enhancement[i] == new_state.enhancement[i]) {
			continue;
		}
		if (info.needs_ray_query && !has_ray_query) {
			continue;
		}
		set |= Live_Enhancement_Rebuild(info.which);
	}

	// Fog quality matters only while the fog is (effectively) on.
	const RhiEnhancementInfo &fog = Rhi_Enhancement_Info(RhiEnhancement::VOLUMETRIC_FOG);
	if (old_state.fog_quality != new_state.fog_quality &&
		Enhancement_Effective(new_state.enhancement[int(RhiEnhancement::VOLUMETRIC_FOG)], fog.needs_ray_query, has_ray_query)) {
		set |= REBUILD_VOLUMETRIC;
	}

	// Ground clutter density matters only while the clutter is on.
	if (old_state.ground_clutter_density != new_state.ground_clutter_density && new_state.enhancement[int(RhiEnhancement::GROUND_CLUTTER)]) {
		set |= REBUILD_SCATTER;
	}

	if (has_ray_query &&
		(old_state.rt_shadows != new_state.rt_shadows || old_state.rt_ao != new_state.rt_ao ||
		 old_state.rt_reflections != new_state.rt_reflections || old_state.rt_gi != new_state.rt_gi ||
		 old_state.rt_relight != new_state.rt_relight || old_state.rt_ao_strength != new_state.rt_ao_strength)) {
		set |= REBUILD_FLAGS | REBUILD_HISTORY;
		// RT AO on/off also decides whether SSAO runs (made with the HDR resources, vk_ssao.cpp: RT AO wins).
		if (old_state.rt_ao != new_state.rt_ao) {
			set |= REBUILD_HDR;
		}
		// RT sun shadows on/off decides whether the shadow maps stand in for them (Shadow_Maps_Active, vk_shadowmap.h) and
		// whether the contact shadows run (Contact_Shadows_Active, made with the HDR resources).
		if (old_state.rt_shadows != new_state.rt_shadows) {
			set |= REBUILD_SHADOW_MAPS | REBUILD_HDR;
		}
		// With Relit world on, RT relighting decides whether the glowing-surface lights run (vk_ceiling_fixture.h
		// Rt_Glowing_Lights_Wanted): its dynamic-light group is made again.
		if (old_state.rt_relight != new_state.rt_relight && new_state.enhancement[int(RhiEnhancement::RELIT_WORLD)]) {
			set |= REBUILD_DYNLIGHT;
		}
	}

	// Sun-averted contrast is baked into the relight pipelines (vk_raytrace.cpp Create_Relight_Pipelines); they exist
	// whenever there are ray queries, so they are made again also while relighting is off.
	if (has_ray_query && old_state.rt_sun_contrast != new_state.rt_sun_contrast) {
		set |= REBUILD_RELIGHT_PIPELINES;
	}

	// Relight samples come from the upscaler (vk_raytrace.cpp), so its pipelines follow an upscaler change.
	if (old_state.upscaler != new_state.upscaler) {
		set |= REBUILD_HISTORY | REBUILD_RELIGHT_PIPELINES;
		if (new_state.upscaler == int(RhiUpscaler::FSR)) {
			set |= REBUILD_FSR;
		}
	}

	if (old_state.render_scale != new_state.render_scale || old_state.dlaa != new_state.dlaa) {
		set |= REBUILD_HISTORY;
	}

	if (set != 0) {
		set |= REBUILD_FLAGS;
	}
	return set;
}

// Whether switching to this upscaler can happen live. False only for DLSS when Streamline was not loaded at start
// (its interposer must see vkCreateInstance); that switch keeps the restart note.
constexpr bool Live_Upscaler_Possible(int upscaler, bool streamline_loaded)
{
	return upscaler != int(RhiUpscaler::DLSS) || streamline_loaded;
}

// Whether Streamline (DLSS, Reflex) is loaded at start. Whenever its DLL is there, so DLSS can be chosen later without
// a restart; env (OPENW3D_STREAMLINE) "0" keeps the old rule: only when DLSS or Reflex is asked for at start.
inline bool Streamline_Load_Wanted(bool dlss_requested, bool reflex_requested, const char *env)
{
	if (env != nullptr && env[0] != 0 && std::atoi(env) == 0) {
		return dlss_requested || reflex_requested;
	}
	return true;
}

// What a live switch to an upscaler gives. RESTART: DLSS without Streamline loaded at start (TAAU runs until the next
// start, as it would at start). FAILED: the upscaler cannot run (DLSS unsupported, no FSR loader): the device switches
// to TAAU and reports it (RhiApplyResult::failed_upscaler).
enum class RhiUpscalerSwitch
{
	LIVE,
	RESTART,
	FAILED,
};

constexpr RhiUpscalerSwitch Upscaler_Switch(int upscaler, bool streamline_loaded, bool dlss_available, bool fsr_available)
{
	if (upscaler == int(RhiUpscaler::DLSS)) {
		return !streamline_loaded ? RhiUpscalerSwitch::RESTART : dlss_available ? RhiUpscalerSwitch::LIVE : RhiUpscalerSwitch::FAILED;
	}
	if (upscaler == int(RhiUpscaler::FSR)) {
		return fsr_available ? RhiUpscalerSwitch::LIVE : RhiUpscalerSwitch::FAILED;
	}
	return RhiUpscalerSwitch::LIVE;
}

// The failure message after a live apply (RhiApplyResult): shown when an enhancement was switched off because its
// rebuild failed, or the upscaler fell back to TAAU. A failed upscaler sets no group bit, so failed != 0 is not enough.
constexpr bool Apply_Failure_Shown(const bool (&failed_enhancement)[int(RhiEnhancement::COUNT)], bool failed_upscaler)
{
	for (bool failed : failed_enhancement) {
		if (failed) {
			return true;
		}
	}
	return failed_upscaler;
}

// For_Each_Apply_Failure passes this for the upscaler.
constexpr int APPLY_FAILURE_UPSCALER = -1;

// Calls name(index) for what the failure message names: each failed enhancement in table order, then
// APPLY_FAILURE_UPSCALER.
template <class Name>
void For_Each_Apply_Failure(const bool (&failed_enhancement)[int(RhiEnhancement::COUNT)], bool failed_upscaler, Name name)
{
	for (int i = 0; i < int(RhiEnhancement::COUNT); ++i) {
		if (failed_enhancement[i]) {
			name(i);
		}
	}
	if (failed_upscaler) {
		name(APPLY_FAILURE_UPSCALER);
	}
}

// DLAA is DLSS at the full resolution (the options screen's 100 % with DLSS).
constexpr bool Dlaa_For(int upscaler, int render_scale_percent)
{
	return upscaler == int(RhiUpscaler::DLSS) && render_scale_percent >= 100;
}

// Options a command-line flag forced for this run (keyed by INI key, cUserOptions). Their dialog controls are greyed
// out and closing the options neither writes them to the INI nor changes them. Keys must outlive the set (string
// literals or RhiEnhancementTable entries); they are compared by text.
class RhiForcedOptions
{
public:
	void Mark(const char *ini_key)
	{
		if (ini_key == nullptr || Has(ini_key) || KeyCount >= MAX_KEYS) {
			return;
		}
		Keys[KeyCount++] = ini_key;
	}

	bool Has(const char *ini_key) const
	{
		if (ini_key == nullptr) {
			return false;
		}
		for (int i = 0; i < KeyCount; ++i) {
			if (std::strcmp(Keys[i], ini_key) == 0) {
				return true;
			}
		}
		return false;
	}

	int Count() const { return KeyCount; }

private:
	static constexpr int MAX_KEYS = 64;
	const char *Keys[MAX_KEYS] = {};
	int KeyCount = 0;
};

// Whether an environment variable forces its option: set and not empty (any value, "0" included).
inline bool Env_Forces(const char *env_name, const char *(*get_env)(const char *))
{
	if (env_name == nullptr || get_env == nullptr) {
		return false;
	}
	const char *value = get_env(env_name);
	return value != nullptr && value[0] != 0;
}

// The on/off value of an environment switch as the device reads it (a number; above 0 is on, so a strength such as
// OPENW3D_BUMP=1.5 counts as on); fallback when the variable is not set.
inline bool Env_Switch_On(const char *text, bool fallback)
{
	return text != nullptr ? std::atof(text) > 0.0 : fallback;
}
