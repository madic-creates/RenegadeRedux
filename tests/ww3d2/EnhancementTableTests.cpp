// Enhancement options table (rhi_enhancements.h): one row per RhiEnhancement value with its INI key,
// command-line flag and defaults, plus the ray query gate.

#include "rhi_enhancements.h"

#include <cstdio>
#include <cstring>
#include <set>
#include <string>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

static void Check_Row(RhiEnhancement which, const char *ini_key, const char *flag, bool default_on)
{
	const RhiEnhancementInfo &info = Rhi_Enhancement_Info(which);
	CHECK(info.which == which);
	CHECK(std::strcmp(info.ini_key, ini_key) == 0);
	CHECK(std::strcmp(info.flag, flag) == 0);
	CHECK(info.default_on == default_on);
	const RhiEnhancementInfo *by_flag = Rhi_Enhancement_By_Flag(flag);
	CHECK(by_flag != nullptr && by_flag->which == which);
}

int main()
{
	// Every value has exactly one row, with non-empty, unique keys and flags.
	std::set<std::string> keys;
	std::set<std::string> flags;
	for (int i = 0; i < int(RhiEnhancement::COUNT); ++i) {
		const RhiEnhancementInfo &info = Rhi_Enhancement_Info(RhiEnhancement(i));
		CHECK(int(info.which) == i);
		CHECK(info.ini_key != nullptr && info.ini_key[0] != '\0');
		CHECK(info.flag != nullptr && std::strncmp(info.flag, "--", 2) == 0 && info.flag[2] != '\0');
		CHECK(keys.insert(info.ini_key).second);
		CHECK(flags.insert(info.flag).second);
	}
	CHECK(int(keys.size()) == int(RhiEnhancement::COUNT));

	// Existing rows keep their INI keys and flags; defaults as decided (HDR on since 2026-12-25).
	Check_Row(RhiEnhancement::BUMP_MAPS, "BumpMaps", "--bump-maps", false);
	Check_Row(RhiEnhancement::SMOOTH_SILHOUETTES, "SmoothSilhouettes", "--smooth-silhouettes", false);
	Check_Row(RhiEnhancement::SOFT_PARTICLES, "SoftParticles", "--soft-particles", true);	// on by default since 2026-12-27 (VU-17 lit smoke without RT needs it; RT: depth fade, RT particle light)
	Check_Row(RhiEnhancement::VOLUMETRIC_FOG, "VolumetricFog", "--volumetric-fog", true);	// on by default since 2026-12-29; without ray queries the shadow-map fog (vk_shadow_fog.h)
	Check_Row(RhiEnhancement::DYNAMIC_LIGHTS, "DynamicLights", "--dynamic-lights", true);	// on by default since 2026-12-26 (VU-13; without RT the screen-space pass since 2026-12-29)
	Check_Row(RhiEnhancement::HDR, "HDR", "--hdr", true);	// on by default since 2026-12-25 (internal HDR rendering)
	Check_Row(RhiEnhancement::EMISSIVE_LIGHTS, "EmissiveLights", "--emissive-lights", false);
	Check_Row(RhiEnhancement::WATER, "Water", "--water", true);	// on by default since 2026-12-26 (VU-09 ray traced; VU-12 raster without ray queries)
	Check_Row(RhiEnhancement::MOTION_BLUR, "MotionBlur", "--motion-blur", false);
	// Depth of field was removed on 2026-12-29 (docs/RHI_DESIGN.md): no option, flag or variable is left for it, so a
	// DepthOfField key still in a player's INI is never read.
	for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
		CHECK(std::strcmp(info.ini_key, "DepthOfField") != 0);
		CHECK(std::strcmp(info.flag, "--depth-of-field") != 0);
		CHECK(info.env == nullptr || std::strncmp(info.env, "OPENW3D_DOF", 11) != 0);
	}
	Check_Row(RhiEnhancement::RELIT_WORLD, "RelitWorld", "--relit-world", true);	// on by default since 2026-12-30 (docs/specs/relit-world.md "Default"; RT traces, non-RT uses the baked probes)
	Check_Row(RhiEnhancement::VOLUMETRIC_SMOKE, "VolumetricSmoke", "--volumetric-smoke", true);
	Check_Row(RhiEnhancement::GRASS, "Grass", "--grass", true);

	// Volumetric fog quality default: the highest level whose far readability views keep unit-to-background contrast
	// within 10 % of fog off (2026-12-29, docs/BENCHMARK.md "Volumetric fog on by default").
	CHECK(RHI_VOLUMETRIC_FOG_QUALITY_DEFAULT == 3);

	// Ray query and restart flags.
	for (int i = 0; i < int(RhiEnhancement::COUNT); ++i) {
		const RhiEnhancement which = RhiEnhancement(i);
		const RhiEnhancementInfo &info = Rhi_Enhancement_Info(which);
		const bool rq = which == RhiEnhancement::EMISSIVE_LIGHTS || which == RhiEnhancement::VOLUMETRIC_SMOKE;
		CHECK(info.needs_ray_query == rq);
		CHECK(info.restart == false);	// every option applies live (docs/specs/live-graphics-options.md)
	}

	// Environment variable column: what the device reads, unique where set.
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::HDR).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::HDR).env, "OPENW3D_HDR") == 0);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::LENS).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::LENS).env, "OPENW3D_LENS") == 0);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SHARPEN).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SHARPEN).env, "OPENW3D_SHARPEN") == 0);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::AERIAL_HAZE).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::AERIAL_HAZE).env, "OPENW3D_HAZE") == 0);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SHADOW_MAPS).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SHADOW_MAPS).env, "OPENW3D_SHADOW_MAPS") == 0);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SCREEN_SPACE_AO).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SCREEN_SPACE_AO).env, "OPENW3D_SSAO") == 0);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::MATERIALS).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::MATERIALS).env, "OPENW3D_MATERIALS") == 0);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::DETAIL_TEXTURES).env != nullptr && std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::DETAIL_TEXTURES).env, "OPENW3D_DETAIL_TEXTURES") == 0);
	{
		std::set<std::string> envs;
		int with_env = 0;
		for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
			if (info.env != nullptr) {
				++with_env;
				CHECK(std::strncmp(info.env, "OPENW3D_", 8) == 0);
				CHECK(envs.insert(info.env).second);
			}
		}
		CHECK(with_env == 46);
	}

	// New rows of the visual upgrade, appended in this order.
	CHECK(int(RhiEnhancement::FILMIC) == int(RhiEnhancement::GRASS) + 1);
	CHECK(int(RhiEnhancement::SHARPEN) == int(RhiEnhancement::LENS) + 1);
	CHECK(int(RhiEnhancement::GROUND_CLUTTER) == int(RhiEnhancement::SHARPEN) + 1);
	CHECK(int(RhiEnhancement::SMOOTH_VEHICLES) == int(RhiEnhancement::GROUND_CLUTTER) + 1);
	CHECK(int(RhiEnhancement::ROCK_DISPLACEMENT) == int(RhiEnhancement::SMOOTH_VEHICLES) + 1);
	CHECK(int(RhiEnhancement::SHARP_HUD_TEXT) == int(RhiEnhancement::ROCK_DISPLACEMENT) + 1);
	CHECK(int(RhiEnhancement::TERRAIN_MAPPING) == int(RhiEnhancement::SHARP_HUD_TEXT) + 1);
	CHECK(int(RhiEnhancement::SMOOTH_CHARACTERS) == int(RhiEnhancement::TERRAIN_MAPPING) + 1);
	CHECK(int(RhiEnhancement::CONTACT_SHADOWS) == int(RhiEnhancement::SMOOTH_CHARACTERS) + 1);
	CHECK(int(RhiEnhancement::HD_MOVIES) == int(RhiEnhancement::CONTACT_SHADOWS) + 1);
	CHECK(int(RhiEnhancement::SKIN_SHADING) == int(RhiEnhancement::HD_MOVIES) + 1);
	CHECK(int(RhiEnhancement::HEADLIGHTS) == int(RhiEnhancement::SKIN_SHADING) + 1);
	CHECK(int(RhiEnhancement::IMPACT_CRATERS) == int(RhiEnhancement::HEADLIGHTS) + 1);
	CHECK(int(RhiEnhancement::SMOOTH_BUILDINGS) == int(RhiEnhancement::IMPACT_CRATERS) + 1);
	CHECK(int(RhiEnhancement::HD_HUD) == int(RhiEnhancement::SMOOTH_BUILDINGS) + 1);
	CHECK(int(RhiEnhancement::AMBIENT_LIFE) == int(RhiEnhancement::HD_HUD) + 1);
	CHECK(int(RhiEnhancement::METAL_GLINT) == int(RhiEnhancement::AMBIENT_LIFE) + 1);
	CHECK(int(RhiEnhancement::VIEWMODEL_SUN_FADE) == int(RhiEnhancement::METAL_GLINT) + 1);
	CHECK(int(RhiEnhancement::SUN_SHAFTS) == int(RhiEnhancement::VIEWMODEL_SUN_FADE) + 1);
	CHECK(int(RhiEnhancement::VIEWMODEL_SHADOWS) == int(RhiEnhancement::SUN_SHAFTS) + 1);
	CHECK(int(RhiEnhancement::EYE_ADAPTATION) == int(RhiEnhancement::VIEWMODEL_SHADOWS) + 1);
	CHECK(int(RhiEnhancement::LEVEL_GRADES) == int(RhiEnhancement::EYE_ADAPTATION) + 1);
	CHECK(int(RhiEnhancement::IMPACT_EFFECTS) == int(RhiEnhancement::LEVEL_GRADES) + 1);
	CHECK(int(RhiEnhancement::VEHICLE_DIRT) == int(RhiEnhancement::IMPACT_EFFECTS) + 1);
	CHECK(int(RhiEnhancement::RELIT_WORLD) == int(RhiEnhancement::VEHICLE_DIRT) + 1);
	CHECK(int(RhiEnhancement::GENERATED_NORMAL_MAPS) == int(RhiEnhancement::RELIT_WORLD) + 1);
	CHECK(int(RhiEnhancement::PARALLAX_MAPPING) == int(RhiEnhancement::GENERATED_NORMAL_MAPS) + 1);
	CHECK(int(RhiEnhancement::SURFACE_WEAR) == int(RhiEnhancement::PARALLAX_MAPPING) + 1);
	CHECK(int(RhiEnhancement::SURFACE_WEAR) + 1 == int(RhiEnhancement::COUNT));
	Check_Row(RhiEnhancement::FILMIC, "Filmic", "--filmic", true);
	Check_Row(RhiEnhancement::CLOUDS, "Clouds", "--clouds", true);
	Check_Row(RhiEnhancement::AERIAL_HAZE, "AerialHaze", "--aerial-haze", true);
	Check_Row(RhiEnhancement::SHADOW_MAPS, "ShadowMaps", "--shadow-maps", true);
	Check_Row(RhiEnhancement::SCREEN_SPACE_AO, "ScreenSpaceAO", "--ssao", true);
	Check_Row(RhiEnhancement::MATERIALS, "Materials", "--materials", true);
	Check_Row(RhiEnhancement::DETAIL_TEXTURES, "DetailTextures", "--detail-textures", true);
	Check_Row(RhiEnhancement::LENS, "Lens", "--lens", false);
	Check_Row(RhiEnhancement::SHARPEN, "Sharpen", "--sharpen", true);	// Clarity + CAS after the upscaler (2026-12-26)
	// Rubble and small rocks at wall and cliff feet (visual upgrade phase 3, GEO-01).
	Check_Row(RhiEnhancement::GROUND_CLUTTER, "GroundClutter", "--ground-clutter", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::GROUND_CLUTTER).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::GROUND_CLUTTER).env, "OPENW3D_GROUND_CLUTTER") == 0);
	// Generated smooth vehicle and prop meshes (GEO-02): on by default, does nothing until the setup generated them. Not
	// restart-only: models are freed at every level end, so a change applies from the next map (hdmesh.h).
	Check_Row(RhiEnhancement::SMOOTH_VEHICLES, "SmoothVehicles", "--smooth-vehicles", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_VEHICLES).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_VEHICLES).env, "OPENW3D_SMOOTH_VEHICLES") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_VEHICLES).needs_ray_query);
	// Rock displaced by its relief (GEO-03): on by default, effective only with Bump maps and tessellation.
	Check_Row(RhiEnhancement::ROCK_DISPLACEMENT, "RockDisplacement", "--rock-displacement", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::ROCK_DISPLACEMENT).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::ROCK_DISPLACEMENT).env, "OPENW3D_ROCK_DISPLACEMENT") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::ROCK_DISPLACEMENT).needs_ray_query);
	// HUD counters from a TrueType font at screen resolution (font3d_sharp.h): on by default, live, no ray queries.
	Check_Row(RhiEnhancement::SHARP_HUD_TEXT, "SharpHudText", "--sharp-hud-text", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SHARP_HUD_TEXT).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SHARP_HUD_TEXT).env, "OPENW3D_SHARP_HUD_TEXT") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SHARP_HUD_TEXT).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SHARP_HUD_TEXT).restart);
	// Terrain mapping (vk_terrain.h): ground pictures laid on from the sides on steep slopes, layer edges by the pictures.
	Check_Row(RhiEnhancement::TERRAIN_MAPPING, "TerrainMapping", "--terrain-mapping", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::TERRAIN_MAPPING).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::TERRAIN_MAPPING).env, "OPENW3D_TERRAIN_MAPPING") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::TERRAIN_MAPPING).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::TERRAIN_MAPPING).restart);
	// Generated smooth character meshes (c_* files of the same generator): on by default, a switch of its own.
	Check_Row(RhiEnhancement::SMOOTH_CHARACTERS, "SmoothCharacters", "--smooth-characters", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_CHARACTERS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_CHARACTERS).env, "OPENW3D_SMOOTH_CHARACTERS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_CHARACTERS).needs_ray_query);
	// Screen-space contact shadows (2026-12-28): on by default, for every GPU, only while RT sun shadows do not run.
	Check_Row(RhiEnhancement::CONTACT_SHADOWS, "ContactShadows", "--contact-shadows", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::CONTACT_SHADOWS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::CONTACT_SHADOWS).env, "OPENW3D_CONTACT_SHADOWS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::CONTACT_SHADOWS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::CONTACT_SHADOWS).restart);
	// Cutscene movies the setup upscaled (hdmovie.h): on by default, does nothing until the setup made them.
	Check_Row(RhiEnhancement::HD_MOVIES, "HdMovies", "--hd-movies", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::HD_MOVIES).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::HD_MOVIES).env, "OPENW3D_HD_MOVIES") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::HD_MOVIES).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::HD_MOVIES).restart);
	// Skin shading (vk_skin.h): subsurface scattering on skin found by the generated material maps; raster and RT, on by default.
	Check_Row(RhiEnhancement::SKIN_SHADING, "SkinShading", "--skin-shading", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SKIN_SHADING).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SKIN_SHADING).env, "OPENW3D_SKIN_SHADING") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SKIN_SHADING).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SKIN_SHADING).restart);
	// Vehicle headlights as spot lights (2026-12-28): on by default, for every GPU (screen-space without RT), live.
	Check_Row(RhiEnhancement::HEADLIGHTS, "Headlights", "--headlights", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::HEADLIGHTS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::HEADLIGHTS).env, "OPENW3D_HEADLIGHTS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::HEADLIGHTS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::HEADLIGHTS).restart);
	// Lasting impact craters under heavy blasts (rhi_crater.h, 2026-12-28): on by default, read by the game per blast.
	Check_Row(RhiEnhancement::IMPACT_CRATERS, "ImpactCraters", "--impact-craters", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::IMPACT_CRATERS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::IMPACT_CRATERS).env, "OPENW3D_IMPACT_CRATERS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::IMPACT_CRATERS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::IMPACT_CRATERS).restart);
	// Bevelled base buildings (mg*_ / mn*_ files of the same generator): on by default, a switch of its own.
	Check_Row(RhiEnhancement::SMOOTH_BUILDINGS, "SmoothBuildings", "--smooth-buildings", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_BUILDINGS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_BUILDINGS).env, "OPENW3D_SMOOTH_BUILDINGS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_BUILDINGS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SMOOTH_BUILDINGS).restart);
	// HD HUD (hdtexture_hud.h): the HUD pictures the setup upscaled (Data\HD\hud); on by default, reloaded live.
	Check_Row(RhiEnhancement::HD_HUD, "HdHud", "--hd-hud", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::HD_HUD).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::HD_HUD).env, "OPENW3D_HD_HUD") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::HD_HUD).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::HD_HUD).restart);
	// Ambient life (rhi_ambient_life.h, 2026-12-28): on by default, game-side emitters read every frame.
	Check_Row(RhiEnhancement::AMBIENT_LIFE, "AmbientLife", "--ambient-life", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::AMBIENT_LIFE).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::AMBIENT_LIFE).env, "OPENW3D_AMBIENT_LIFE") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::AMBIENT_LIFE).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::AMBIENT_LIFE).restart);
	// Impact effects (rhi_impact_effects.h, 2026-12-29): on by default, game-side emitters made at each hit.
	Check_Row(RhiEnhancement::IMPACT_EFFECTS, "ImpactEffects", "--impact-effects", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::IMPACT_EFFECTS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::IMPACT_EFFECTS).env, "OPENW3D_IMPACT_EFFECTS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::IMPACT_EFFECTS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::IMPACT_EFFECTS).restart);
	// Relit world (vk_relit_world.h, docs/specs/relit-world.md, 2026-12-29): off by default until the plan's last task, applied
	// live by rebuilding the relight pipelines. Not ray-query-only: non-RT GPUs get it from probes (later plan tasks).
	Check_Row(RhiEnhancement::RELIT_WORLD, "RelitWorld", "--relit-world", false);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::RELIT_WORLD).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::RELIT_WORLD).env, "OPENW3D_RELIT_WORLD") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::RELIT_WORLD).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::RELIT_WORLD).restart);
	// Generated normal maps (hdnormal_line.h, docs/specs/surface-detail.md, 2026-12-29): the setup's per-texture normal maps in
	// place of the luminance estimate, on by default; effective where Bump maps draw (raster and the RT relight).
	Check_Row(RhiEnhancement::GENERATED_NORMAL_MAPS, "GeneratedNormalMaps", "--generated-normal-maps", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::GENERATED_NORMAL_MAPS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::GENERATED_NORMAL_MAPS).env, "OPENW3D_GENERATED_NORMAL_MAPS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::GENERATED_NORMAL_MAPS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::GENERATED_NORMAL_MAPS).restart);
	// Parallax mapping (vk_parallax.h, docs/specs/surface-detail.md, 2026-12-29): stage 0's picture read where the eye ray
	// meets the generated height; raster and RT, a specialization constant of ffp.frag.
	Check_Row(RhiEnhancement::PARALLAX_MAPPING, "ParallaxMapping", "--parallax-mapping", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::PARALLAX_MAPPING).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::PARALLAX_MAPPING).env, "OPENW3D_PARALLAX_MAPPING") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::PARALLAX_MAPPING).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::PARALLAX_MAPPING).restart);
	// Surface wear (vk_wear.h, docs/specs/surface-detail.md, 2026-12-29): grime in the cavities of static prelit world
	// surfaces, a specialization constant of ffp.frag.
	Check_Row(RhiEnhancement::SURFACE_WEAR, "SurfaceWear", "--surface-wear", Rhi_Enhancement_Info(RhiEnhancement::SURFACE_WEAR).default_on);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SURFACE_WEAR).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SURFACE_WEAR).env, "OPENW3D_SURFACE_WEAR") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SURFACE_WEAR).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SURFACE_WEAR).restart);
	// Metal glint (rhi_metal_glint.h, 2026-12-28): on by default, the trace pass reads it every frame.
	Check_Row(RhiEnhancement::METAL_GLINT, "MetalGlint", "--metal-glint", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::METAL_GLINT).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::METAL_GLINT).env, "OPENW3D_METAL_GLINT") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::METAL_GLINT).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::METAL_GLINT).restart);
	// Weapon sun fade (wwphys sun_test.h, 2026-12-29): on by default, the game reads it at each lighting update of the gun.
	Check_Row(RhiEnhancement::VIEWMODEL_SUN_FADE, "ViewModelSunFade", "--viewmodel-sun-fade", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SUN_FADE).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SUN_FADE).env, "OPENW3D_VIEWMODEL_SUN_FADE") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SUN_FADE).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SUN_FADE).restart);
	// Screen-space sun shafts (vk_sun_shafts.h, 2026-12-29): on by default, RT and raster, made with the HDR resources.
	Check_Row(RhiEnhancement::SUN_SHAFTS, "SunShafts", "--sun-shafts", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::SUN_SHAFTS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::SUN_SHAFTS).env, "OPENW3D_SUN_SHAFTS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SUN_SHAFTS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::SUN_SHAFTS).restart);
	// Weapon shadows (2026-12-29): on by default; the game's sun test and the device read it every frame.
	Check_Row(RhiEnhancement::VIEWMODEL_SHADOWS, "ViewModelShadows", "--viewmodel-shadows", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SHADOWS).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SHADOWS).env, "OPENW3D_VIEWMODEL_SHADOWS") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SHADOWS).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::VIEWMODEL_SHADOWS).restart);
	// Eye adaptation (vk_eye_adapt.h, 2026-12-29): on by default, RT and non-RT, the HDR resolve reads it every frame.
	Check_Row(RhiEnhancement::EYE_ADAPTATION, "EyeAdaptation", "--eye-adaptation", true);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::EYE_ADAPTATION).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::EYE_ADAPTATION).restart);
	// Per-map colour looks (vk_level_look.h, 2026-12-29): on by default, RT and non-RT, read every frame.
	Check_Row(RhiEnhancement::LEVEL_GRADES, "LevelGrades", "--level-grades", true);
	CHECK(Rhi_Enhancement_Info(RhiEnhancement::LEVEL_GRADES).env != nullptr &&
		std::strcmp(Rhi_Enhancement_Info(RhiEnhancement::LEVEL_GRADES).env, "OPENW3D_LEVEL_GRADES") == 0);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::LEVEL_GRADES).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::LEVEL_GRADES).restart);
	Check_Row(RhiEnhancement::VEHICLE_DIRT, "VehicleDirt", "--vehicle-dirt", true);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::VEHICLE_DIRT).needs_ray_query);
	CHECK(!Rhi_Enhancement_Info(RhiEnhancement::VEHICLE_DIRT).restart);

	// Flag lookup.
	CHECK(Rhi_Enhancement_By_Flag("--ssao") != nullptr && Rhi_Enhancement_By_Flag("--ssao")->which == RhiEnhancement::SCREEN_SPACE_AO);
	CHECK(Rhi_Enhancement_By_Flag("--nope") == nullptr);
	CHECK(Rhi_Enhancement_By_Flag("") == nullptr);
	CHECK(Rhi_Enhancement_By_Flag(nullptr) == nullptr);

	// Ray query gate.
	CHECK(Enhancement_Effective(true, true, false) == false);
	CHECK(Enhancement_Effective(true, true, true) == true);
	CHECK(Enhancement_Effective(true, false, false) == true);
	CHECK(Enhancement_Effective(false, false, true) == false);

	if (Failures != 0) {
		std::printf("%d failure(s)\n", Failures);
		return 1;
	}
	std::printf("all enhancement table tests passed\n");
	return 0;
}
