#pragma once

// Vulkan rendering enhancements: one table row per option with its INI key (Options registry), command-line
// flag (followed by on|off), environment variable, code default and whether it needs ray queries or a restart. A new toggle is one
// enum value plus one row. Portable, no Vulkan: the option loading (useroptions.cpp) and the tests use it.

#include <cstring>

// Every value applies live when the options screen closes (docs/specs/live-graphics-options.md).
enum class RhiEnhancement {
	BUMP_MAPS, SMOOTH_SILHOUETTES, SOFT_PARTICLES, VOLUMETRIC_FOG, DYNAMIC_LIGHTS, HDR, EMISSIVE_LIGHTS, WATER,
	MOTION_BLUR, VOLUMETRIC_SMOKE, GRASS,
	// Visual upgrade phase 2 (docs/plans/2026-12-25-visual-upgrade-phase2.md); each task wires its own value.
	FILMIC, CLOUDS, AERIAL_HAZE, SHADOW_MAPS, SCREEN_SPACE_AO, MATERIALS, DETAIL_TEXTURES, LENS,
	// Clarity + CAS on the world image after the upscaler (vk_sharpen.h, vk_post.cpp).
	SHARPEN,
	// Visual upgrade phase 3 (docs/plans/2026-12-27-visual-geometry-improvements.md): rubble and small rocks at wall and
	// cliff feet (vk_scatter.cpp); effective only with GRASS on (planting rides on the grass system's recorded draws).
	GROUND_CLUTTER,
	// Smooth vehicle and prop shapes (hdmesh.h): subdivided models the setup generated (setup/hd/hd_meshes.py), loaded in
	// place of the archive's; nothing to do for the renderer. Applies to models loaded after a change, i.e. from the next
	// map (models are freed at every level end).
	SMOOTH_VEHICLES,
	// Rock displaced by its relief (vk_displace.h, ffp_disp.tesc / .tese): effective only with BUMP_MAPS on and GPU
	// tessellation; height RockDisplacementHeight (35..100 cm, default 70).
	ROCK_DISPLACEMENT,
	// HUD counters (ammunition, health, armour, score) drawn from a TrueType font rasterized at screen resolution instead
	// of the small bitmap fonts scaled up (font3d_sharp.h, Render2DTextClass); nothing for the device.
	SHARP_HUD_TEXT,
	// Ground pictures laid on from the sides on steep slopes (triplanar) and layer edges that follow the pictures
	// (vk_terrain.h, terrain.glsl); no other option needed.
	TERRAIN_MAPPING,
	// Smooth character shapes (hdmesh.h): the subdivided c_* models (bodies, heads, their LODs) of the same generator as
	// SMOOTH_VEHICLES, with a switch of their own; applies from the next map like it.
	SMOOTH_CHARACTERS,
	// Screen-space contact shadows toward the sun (vk_contact_shadows.h): every GPU, only while RT sun shadows do not run.
	CONTACT_SHADOWS,
	// Cutscene movies the setup upscaled from the player's own Bink files (BinkMovie/hdmovie.h, setup/hd/make_movies.py);
	// the movie player picks the file when a movie starts, nothing for the device. Does nothing without the files.
	HD_MOVIES,
	// Subsurface scattering on the bare skin of characters (vk_skin.h, skin.glsl): skin found by the alpha channel of the
	// generated material maps (HD version 12); raster and RT. Without the maps nothing changes.
	SKIN_SHADING,
	// Vehicle headlights as spot lights (vk_headlights.h): the RT dynamic light pass lights the surfaces with shadow rays
	// when it runs, a screen-space pass otherwise; the beam in the air in every mode.
	HEADLIGHTS,
	// Lasting impact craters under heavy blasts (rhi_crater.h): a trace like the scorch marks, so effective only while traces
	// are (Bump maps); the game reads the switch at each blast, only new marks follow a change.
	IMPACT_CRATERS,
	// Bevelled base buildings (hdmesh.h): the mg*_ / mn*_ models of the same generator with rounded hard edges; collision
	// keeps the original shapes (MeshModelClass::Set_Collision_Model). Applies from the next map like SMOOTH_VEHICLES.
	SMOOTH_BUILDINGS,
	// HUD and purchase-screen pictures the setup upscaled (hdtexture_hud.h, setup/hd/make_hd.py make_hud): loaded from
	// <HD folder>\hud in place of the archive's; nothing for the device. Does nothing without the files.
	HD_HUD,
	// Ambient life (rhi_ambient_life.h, Combat/ambientlife.cpp): dust behind vehicles, sparks on metal hits, leaves and
	// dust in the wind, birds. Game-side particle emitters, read by the game every frame; turning it off ends them.
	AMBIENT_LIFE,
	// Glinting bare metal at fresh bullet holes (rhi_metal_glint.h): the trace pass (vk_traces.cpp, trace.frag) brightens
	// the bare ring of metal hole pictures with a sheen and a sun highlight; read by the device every frame, so it applies
	// to holes already made. Needs traces, i.e. Bump maps on.
	METAL_GLINT,
	// First-person weapon sun fade (wwphys sun_test.h, PhysClass SUN_FADE): the view model's sun fades in and out over a
	// quarter second when its centre ray changes its verdict, instead of the whole gun snapping between sunlit and unlit.
	// Read by the game at each lighting update of the weapon; nothing for the device.
	VIEWMODEL_SUN_FADE,
	// Screen-space sun shafts (vk_sun_shafts.cpp / vk_sun_shafts.h): rays past cliffs, buildings and trees when looking
	// toward the sun, a radial blur over the sky near the sun at half render resolution, added before bloom. RT and raster
	// alike; needs HDR; skipped in frames where the volumetric fog runs (it draws the real shafts).
	SUN_SHAFTS,
	// First-person weapon shadows (2026-12-29): the sun's shadow falls on the gun and hands per pixel, with ray traced shadows
	// and with the shadow maps; without, the weapon keeps the one centre ray. Read every frame by the game's sun test
	// (wwphys sun_test.h) and the device (vk_rt_instance.h Rt_Contains_Eye, Shadow_Map_Casts); nothing to rebuild.
	VIEWMODEL_SHADOWS,
	// Eye adaptation (vk_eye_adapt.h, vk_hdr.cpp): the exposure follows the scene's brightness, measured on the GPU each frame
	// (interiors lift over about a second, a doorway to a bright exterior over-exposes for a moment). Needs HDR; read by the
	// device every frame.
	EYE_ADAPTATION,
	// Per-map colour looks (vk_level_look.h, vk_hdr.cpp): after the filmic grade, hue-selective saturation and split toning
	// authored per map family, vivid colours (team colours, tiberium, screens) kept, rain cooler and flatter.
	// Part of the filmic pass (needs HDR and FILMIC); read by the device every frame.
	LEVEL_GRADES,
	// Impact effects (rhi_impact_effects.h, Combat/ambientlife.cpp): a bullet hit gets a package of its surface next to the
	// game's own emitter (dust and chips on stone, a kick of earth, splinters, powder, a spray column and a ring on water).
	// Game-side particle emitters made at each hit; nothing for the device.
	IMPACT_EFFECTS,
	// Vehicle dirt (rhi_vehicle_dirt.h, ffp.frag Vehicle_Dirt): dust and mud in the map's ground colour on the lower hull, wheels
	// and tracks, by the height above the vehicle's ground contact. RT and raster alike (the same raster draw); read by the
	// device per draw, nothing to rebuild. Strength OPENW3D_VEHICLE_DIRT_STRENGTH (0..1).
	VEHICLE_DIRT,
	// Relit world (vk_relit_world.h, docs/specs/relit-world.md): prelit world geometry lit by the renderer's own sun, sky, bounce
	// and local lights instead of the baked vertex colours and lightmaps, mixed with today's look by a per-level blend
	// (OPENW3D_RELIT_WORLD_BLEND overrides it). RT: a specialization of the relight pipelines (needs RayTracedRelight), made
	// again when it flips. Non-RT: irradiance probes baked on the player's PC (Combat/lightprobebake.cpp) shade the prelit
	// draws in ffp.frag with the sun through the shadow maps (vk_light_probes.cpp); not a ray-query-only row, the device
	// reports "could not turn on" while neither path can run (no RT relight and no shadow maps). Off by default: the
	// checks pass everywhere but with RT in PrelitMode 2 (docs/RHI_DESIGN.md "Relit world: the default").
	RELIT_WORLD,
	// Generated normal maps (docs/specs/surface-detail.md, hdnormal_line.h): the per-texture height and normal maps the setup
	// made (Data\HD\normals, setup/hd/hd_height.py) in place of the run-time luminance estimate, for the raster bump
	// (Texture::Get_Normal_Map) and the RT relight's surface detail (rt_relight.comp bumped_normal). Effective only with
	// BUMP_MAPS on; a texture without a generated map keeps the luminance estimate. The device drops the cached normal maps
	// when it flips (read with the flags), nothing else is made again.
	GENERATED_NORMAL_MAPS,
	// Parallax occlusion mapping (docs/specs/surface-detail.md, vk_parallax.h, parallax.glsl): stage 0's picture of opaque
	// world draws is read where the eye ray meets the relief of the setup's height map (the alpha of the generated normal
	// map), faded out with distance and at grazing angles; prelit draws also take the relief's light toward the sun and its
	// self-shadow, and the RT relight marches the same relief. Needs the setup's maps and GENERATED_NORMAL_MAPS on (their
	// height); independent of BUMP_MAPS. Depth: ParallaxDepth (50..200 % of the setup's relief, default 100). Pipelines are
	// keyed by it (ffp.frag specialization constant 6, made on first use).
	PARALLAX_MAPPING,
	// Surface wear (docs/specs/surface-detail.md, vk_wear.h, wear.glsl): dark grime where the setup's height and the material
	// map's AO lie below their local means (grooves, seams, pits), on static prelit world draws (not vehicles, characters, rock
	// or grass); RT and non-RT (the RT relight multiplies the raster colour). Needs the setup's height maps (Generated normal
	// maps) or material maps; no edge wear (the 2002 shells are smooth-shaded, user decision 2026-12-29). Strength:
	// SurfaceWearStrength (0..200 %, default 100). Pipelines are keyed by it (ffp.frag specialization constant 7, made on
	// first use).
	SURFACE_WEAR,
	COUNT
};

struct RhiEnhancementInfo {
	RhiEnhancement which;
	const char *ini_key;		// cRegistryInt key under the Options key
	const char *flag;			// command line: <flag> on|off
	const char *env;			// environment variable the device reads for it (overrides the option), nullptr if none
	bool default_on;			// code default (INI default and --visual-defaults)
	bool needs_ray_query;		// does nothing without ray queries (Enhancement_Effective)
	bool restart;				// true: read only when the device is created
};

inline constexpr RhiEnhancementInfo RhiEnhancementTable[] = {
	{ RhiEnhancement::BUMP_MAPS,           "BumpMaps",          "--bump-maps",          "OPENW3D_BUMP",            false, false, false },
	{ RhiEnhancement::SMOOTH_SILHOUETTES,  "SmoothSilhouettes", "--smooth-silhouettes", "OPENW3D_PN",              false, false, false },
	{ RhiEnhancement::SOFT_PARTICLES,      "SoftParticles",     "--soft-particles",     "OPENW3D_SOFT_PARTICLES",  true,  false, false },
	{ RhiEnhancement::VOLUMETRIC_FOG,      "VolumetricFog",     "--volumetric-fog",     "OPENW3D_VOLUMETRIC",      true,  false, false },
	{ RhiEnhancement::DYNAMIC_LIGHTS,      "DynamicLights",     "--dynamic-lights",     "OPENW3D_DYNAMIC_LIGHTS",  true,  false, false },
	{ RhiEnhancement::HDR,                 "HDR",               "--hdr",                "OPENW3D_HDR",             true,  false, false },
	{ RhiEnhancement::EMISSIVE_LIGHTS,     "EmissiveLights",    "--emissive-lights",    "OPENW3D_EMISSIVE_LIGHTS", false, true,  false },
	{ RhiEnhancement::WATER,               "Water",             "--water",              "OPENW3D_WATER",           true,  false, false },
	{ RhiEnhancement::MOTION_BLUR,         "MotionBlur",        "--motion-blur",        "OPENW3D_MOTION_BLUR",     false, false, false },
	{ RhiEnhancement::VOLUMETRIC_SMOKE,    "VolumetricSmoke",   "--volumetric-smoke",   "OPENW3D_SMOKE",           true,  true,  false },
	{ RhiEnhancement::GRASS,               "Grass",             "--grass",              "OPENW3D_GRASS",           true,  false, false },
	{ RhiEnhancement::FILMIC,              "Filmic",            "--filmic",             "OPENW3D_FILMIC",          true,  false, false },
	{ RhiEnhancement::CLOUDS,              "Clouds",            "--clouds",             "OPENW3D_CLOUDS",          true,  false, false },
	{ RhiEnhancement::AERIAL_HAZE,         "AerialHaze",        "--aerial-haze",        "OPENW3D_HAZE",            true,  false, false },
	{ RhiEnhancement::SHADOW_MAPS,         "ShadowMaps",        "--shadow-maps",        "OPENW3D_SHADOW_MAPS",     true,  false, false },
	{ RhiEnhancement::SCREEN_SPACE_AO,     "ScreenSpaceAO",     "--ssao",               "OPENW3D_SSAO",            true,  false, false },
	{ RhiEnhancement::MATERIALS,           "Materials",         "--materials",          "OPENW3D_MATERIALS",       true,  false, false },
	{ RhiEnhancement::DETAIL_TEXTURES,     "DetailTextures",    "--detail-textures",    "OPENW3D_DETAIL_TEXTURES", true,  false, false },
	{ RhiEnhancement::LENS,                "Lens",              "--lens",               "OPENW3D_LENS",            false, false, false },
	{ RhiEnhancement::SHARPEN,             "Sharpen",           "--sharpen",            "OPENW3D_SHARPEN",         true,  false, false },
	{ RhiEnhancement::GROUND_CLUTTER,      "GroundClutter",     "--ground-clutter",     "OPENW3D_GROUND_CLUTTER",  true,  false, false },
	{ RhiEnhancement::SMOOTH_VEHICLES,     "SmoothVehicles",    "--smooth-vehicles",    "OPENW3D_SMOOTH_VEHICLES", true,  false, false },
	{ RhiEnhancement::ROCK_DISPLACEMENT,   "RockDisplacement",  "--rock-displacement",  "OPENW3D_ROCK_DISPLACEMENT", true, false, false },
	{ RhiEnhancement::SHARP_HUD_TEXT,      "SharpHudText",      "--sharp-hud-text",     "OPENW3D_SHARP_HUD_TEXT",  true,  false, false },
	{ RhiEnhancement::TERRAIN_MAPPING,     "TerrainMapping",    "--terrain-mapping",    "OPENW3D_TERRAIN_MAPPING", true,  false, false },
	{ RhiEnhancement::SMOOTH_CHARACTERS,   "SmoothCharacters",  "--smooth-characters",  "OPENW3D_SMOOTH_CHARACTERS", true, false, false },
	{ RhiEnhancement::CONTACT_SHADOWS,     "ContactShadows",    "--contact-shadows",    "OPENW3D_CONTACT_SHADOWS", true,  false, false },
	{ RhiEnhancement::HD_MOVIES,           "HdMovies",          "--hd-movies",          "OPENW3D_HD_MOVIES",       true,  false, false },
	{ RhiEnhancement::SKIN_SHADING,        "SkinShading",       "--skin-shading",       "OPENW3D_SKIN_SHADING",    true,  false, false },
	{ RhiEnhancement::HEADLIGHTS,          "Headlights",        "--headlights",         "OPENW3D_HEADLIGHTS",      true,  false, false },
	{ RhiEnhancement::IMPACT_CRATERS,      "ImpactCraters",     "--impact-craters",     "OPENW3D_IMPACT_CRATERS",  true,  false, false },
	{ RhiEnhancement::SMOOTH_BUILDINGS,    "SmoothBuildings",   "--smooth-buildings",   "OPENW3D_SMOOTH_BUILDINGS", true, false, false },
	{ RhiEnhancement::HD_HUD,              "HdHud",             "--hd-hud",             "OPENW3D_HD_HUD",          true,  false, false },
	{ RhiEnhancement::AMBIENT_LIFE,        "AmbientLife",       "--ambient-life",       "OPENW3D_AMBIENT_LIFE",    true,  false, false },
	{ RhiEnhancement::METAL_GLINT,         "MetalGlint",        "--metal-glint",        "OPENW3D_METAL_GLINT",     true,  false, false },
	{ RhiEnhancement::VIEWMODEL_SUN_FADE,  "ViewModelSunFade",  "--viewmodel-sun-fade", "OPENW3D_VIEWMODEL_SUN_FADE", true, false, false },
	{ RhiEnhancement::SUN_SHAFTS,          "SunShafts",         "--sun-shafts",         "OPENW3D_SUN_SHAFTS",      true,  false, false },
	{ RhiEnhancement::VIEWMODEL_SHADOWS,   "ViewModelShadows",  "--viewmodel-shadows",  "OPENW3D_VIEWMODEL_SHADOWS", true, false, false },
	{ RhiEnhancement::EYE_ADAPTATION,      "EyeAdaptation",     "--eye-adaptation",     "OPENW3D_EYE_ADAPTATION",  true,  false, false },
	{ RhiEnhancement::LEVEL_GRADES,        "LevelGrades",       "--level-grades",       "OPENW3D_LEVEL_GRADES",    true,  false, false },
	{ RhiEnhancement::IMPACT_EFFECTS,      "ImpactEffects",     "--impact-effects",     "OPENW3D_IMPACT_EFFECTS",  true,  false, false },
	{ RhiEnhancement::VEHICLE_DIRT,        "VehicleDirt",       "--vehicle-dirt",       "OPENW3D_VEHICLE_DIRT",    true,  false, false },
	{ RhiEnhancement::RELIT_WORLD,         "RelitWorld",        "--relit-world",        "OPENW3D_RELIT_WORLD",     true,  false, false },
	{ RhiEnhancement::GENERATED_NORMAL_MAPS, "GeneratedNormalMaps", "--generated-normal-maps", "OPENW3D_GENERATED_NORMAL_MAPS", true, false, false },
	{ RhiEnhancement::PARALLAX_MAPPING,    "ParallaxMapping",   "--parallax-mapping",   "OPENW3D_PARALLAX_MAPPING", true,  false, false },
	{ RhiEnhancement::SURFACE_WEAR,        "SurfaceWear",       "--surface-wear",       "OPENW3D_SURFACE_WEAR",    true,  false, false },
};

static_assert(sizeof(RhiEnhancementTable) / sizeof(RhiEnhancementTable[0]) == size_t(RhiEnhancement::COUNT),
	"one RhiEnhancementTable row per RhiEnhancement value");

constexpr bool Rhi_Enhancement_Table_In_Order()
{
	for (int i = 0; i < int(RhiEnhancement::COUNT); ++i) {
		if (int(RhiEnhancementTable[i].which) != i) {
			return false;
		}
	}
	return true;
}
static_assert(Rhi_Enhancement_Table_In_Order(), "RhiEnhancementTable rows in enum order");

// Code default of the volumetric fog quality (VolumetricFogQuality, 1 low, 2 medium, 3 high; vk_volumetric_quality.h):
// the highest level whose far readability views (readability_day, readability_night_far) keep unit-to-background
// contrast within 10 % of fog off (2026-12-29, docs/BENCHMARK.md "Volumetric fog on by default").
constexpr int RHI_VOLUMETRIC_FOG_QUALITY_DEFAULT = 3;

constexpr const RhiEnhancementInfo &Rhi_Enhancement_Info(RhiEnhancement which)
{
	return RhiEnhancementTable[int(which)];
}

// The row of a command-line flag ("--ssao"), nullptr if it is no enhancement flag.
inline const RhiEnhancementInfo *Rhi_Enhancement_By_Flag(const char *flag)
{
	if (flag == nullptr) {
		return nullptr;
	}
	for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
		if (std::strcmp(info.flag, flag) == 0) {
			return &info;
		}
	}
	return nullptr;
}

// Whether an enhancement does anything: off when switched off, or when it needs ray queries the device lacks.
constexpr bool Enhancement_Effective(bool option_on, bool needs_ray_query, bool has_ray_query)
{
	return option_on && (!needs_ray_query || has_ray_query);
}
