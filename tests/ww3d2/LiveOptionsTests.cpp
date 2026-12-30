// Live graphics options (rhi_live_options.h): which resource groups a change of the option snapshot rebuilds,
// and which upscaler switches can happen without a restart.

#include "rhi_live_options.h"

#include <cstdio>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

static RhiOptionState Defaults()
{
	RhiOptionState s = {};
	for (int i = 0; i < int(RhiEnhancement::COUNT); ++i) {
		s.enhancement[i] = Rhi_Enhancement_Info(RhiEnhancement(i)).default_on;
	}
	s.fog_quality = 2;
	s.ground_clutter_density = 2;
	s.rock_displacement_height = 70;
	s.parallax_depth = 100;
	s.surface_wear_strength = 100;
	s.rt_shadows = s.rt_ao = s.rt_reflections = s.rt_gi = s.rt_relight = true;
	s.rt_sun_contrast = true;
	s.rt_ao_strength = 100;
	s.upscaler = int(RhiUpscaler::DLSS);
	s.render_scale = 0.67f;
	s.dlaa = false;
	return s;
}

static RhiOptionState Flipped(RhiEnhancement which)
{
	RhiOptionState s = Defaults();
	s.enhancement[int(which)] = !s.enhancement[int(which)];
	return s;
}

// Fake environments for Env_Forces.
static const char *Env_Zero(const char *) { return "0"; }
static const char *Env_Unset(const char *) { return nullptr; }
static const char *Env_Empty(const char *) { return ""; }

static bool Has(uint32_t set, uint32_t bits)
{
	return (set & bits) == bits;
}

int main()
{
	const RhiOptionState a = Defaults();

	// Nothing changed: nothing to rebuild.
	CHECK(Live_Rebuild_Set(a, a, true) == 0);
	CHECK(Live_Rebuild_Set(a, a, false) == 0);

	// HDR.
	{
		const uint32_t set = Live_Rebuild_Set(a, Flipped(RhiEnhancement::HDR), true);
		CHECK(Has(set, REBUILD_HDR | REBUILD_SMOKE_FIRE | REBUILD_HISTORY | REBUILD_FLAGS));
		CHECK((set & REBUILD_GRASS_TREES) == 0);
	}

	// Read every frame or not wired yet: nothing.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::MOTION_BLUR), true) == 0);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::LENS), true) == 0);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SHARPEN), true) == 0);	// vk_post.cpp reads it every frame

	// Table rows with groups.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::BUMP_MAPS), true) == (REBUILD_FLAGS | REBUILD_TRACES_ROCKS | REBUILD_RELIGHT_PIPELINES));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SMOOTH_SILHOUETTES), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::FILMIC), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SOFT_PARTICLES), true) == (REBUILD_FLAGS | REBUILD_PARTICLE_LIGHTING));
	// Weapon lights: the RT dynamic light pass, and without it the screen-space pass of the headlights (made with the HDR
	// resources, in place), so also without ray queries.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::DYNAMIC_LIGHTS), true) == (REBUILD_FLAGS | REBUILD_DYNLIGHT | REBUILD_HDR | REBUILD_HISTORY));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::DYNAMIC_LIGHTS), false) == (REBUILD_FLAGS | REBUILD_DYNLIGHT | REBUILD_HDR | REBUILD_HISTORY));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::EMISSIVE_LIGHTS), true) == (REBUILD_FLAGS | REBUILD_DYNLIGHT));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::WATER), true) == (REBUILD_FLAGS | REBUILD_WATER_WEATHER));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::VOLUMETRIC_SMOKE), true) == (REBUILD_FLAGS | REBUILD_SMOKE_FIRE));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::GRASS), true) == (REBUILD_FLAGS | REBUILD_GRASS_TREES | REBUILD_TEXTURES));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::CLOUDS), true) == (REBUILD_FLAGS | REBUILD_CLOUDS | REBUILD_WATER_WEATHER));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::VOLUMETRIC_FOG), true) == (REBUILD_FLAGS | REBUILD_VOLUMETRIC));
	// Haze pipeline lives with the HDR resources (vk_haze.cpp), the weather reads HazeOn for the horizon colour.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::AERIAL_HAZE), true) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_WATER_WEATHER));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::AERIAL_HAZE), false) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_WATER_WEATHER));
	// SSAO is made with the HDR resources and needs SceneColor with storage usage (re-made with the histories).
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SCREEN_SPACE_AO), true) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_HISTORY));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SCREEN_SPACE_AO), false) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_HISTORY));

	// Sun shadow maps (no ray queries needed): their own group, also on a device without ray queries.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SHADOW_MAPS), true) == (REBUILD_FLAGS | REBUILD_SHADOW_MAPS));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SHADOW_MAPS), false) == (REBUILD_FLAGS | REBUILD_SHADOW_MAPS));

	// Generated materials: the draws read MaterialsOn (flags, pipelines keyed by it); the RT reflection class of each texture
	// is set when the texture is named, so the textures are named again.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::MATERIALS), true) == (REBUILD_FLAGS | REBUILD_TEXTURES));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::MATERIALS), false) == (REBUILD_FLAGS | REBUILD_TEXTURES));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::DETAIL_TEXTURES), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::DETAIL_TEXTURES), false) == REBUILD_FLAGS);

	// Ground clutter: re-planted only (scatter state cleared, no pipeline or grass resource rebuilt).
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::GROUND_CLUTTER), true) == (REBUILD_FLAGS | REBUILD_SCATTER));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::GROUND_CLUTTER), false) == (REBUILD_FLAGS | REBUILD_SCATTER));
	CHECK((Live_Enhancement_Rebuild(RhiEnhancement::GROUND_CLUTTER) & (REBUILD_GRASS_TREES | REBUILD_TEXTURES | REBUILD_RELIGHT_PIPELINES)) == 0);
	// Smooth vehicles: models the asset manager loads (hdmesh.h); the renderer rebuilds nothing.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SMOOTH_VEHICLES), true) == 0);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SMOOTH_CHARACTERS), true) == 0);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SMOOTH_CHARACTERS), false) == 0);
	// Skin shading: the draws read the flag (pipelines are keyed by FFP_MATERIALS, which it also sets); the skin share of a
	// texture is read when it is named, whatever the option: nothing else is made again.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SKIN_SHADING), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SKIN_SHADING), false) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SMOOTH_BUILDINGS), true) == 0);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SMOOTH_BUILDINGS), false) == 0);
	// HD HUD: nothing for the renderer's snapshot; the game reloads the textures itself (liveoptions.cpp, REBUILD_TEXTURES
	// only when the effective switch changed, like HD textures).
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::HD_HUD), true) == 0);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::HD_HUD), false) == 0);
	// Rock displacement: displaced rock draws use their own pipelines (keyed by FFP_DISPLACE, made on first use); the
	// draws read the flag again (REBUILD_FLAGS), nothing else is made again. The height is a uniform: no rebuild.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::ROCK_DISPLACEMENT), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::ROCK_DISPLACEMENT), false) == REBUILD_FLAGS);
	// Sharp HUD text: the 2D text picks its atlas per draw, nothing for the device to make again.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SHARP_HUD_TEXT), true) == 0);
	// Terrain mapping: the draws read the flag again and use the rock shader's pipelines (made on first use); nothing else.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::TERRAIN_MAPPING), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::TERRAIN_MAPPING), false) == REBUILD_FLAGS);
	// Contact shadows are made with the HDR resources and apply in place (SceneColor with storage usage), as SSAO.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::CONTACT_SHADOWS), true) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_HISTORY));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::CONTACT_SHADOWS), false) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_HISTORY));
	// HD movies: the movie player picks the file when a movie starts; nothing for the device.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::HD_MOVIES), true) == 0);
	// Headlights: the pass is made with the HDR resources and applies in place; the device reads the option for its dynamic
	// light list every frame.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::HEADLIGHTS), true) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_HISTORY));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::HEADLIGHTS), false) == (REBUILD_FLAGS | REBUILD_HDR | REBUILD_HISTORY));
	// Impact craters: the game reads the switch at each blast; only new marks follow it, nothing for the device.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::IMPACT_CRATERS), true) == 0);
	// Ambient life: the game reads the switch every frame; nothing for the device.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::AMBIENT_LIFE), true) == 0);
	// Metal glint: the trace pass reads the switch every frame; nothing rebuilt.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::METAL_GLINT), true) == 0);
	// Weapon sun fade: the game reads the switch at each lighting update of the gun; nothing rebuilt.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::VIEWMODEL_SUN_FADE), true) == 0);
	// Sun shafts: made with the HDR resources (vk_sun_shafts.cpp), as the aerial haze.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SUN_SHAFTS), true) == (REBUILD_FLAGS | REBUILD_HDR));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SUN_SHAFTS), false) == (REBUILD_FLAGS | REBUILD_HDR));
	// Weapon shadows: read every frame by the game and the device; nothing rebuilt.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::VIEWMODEL_SHADOWS), true) == 0);
	// Eye adaptation: the HDR resolve reads the switch every frame; nothing rebuilt.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::EYE_ADAPTATION), true) == 0);
	// Per-map colour looks: the HDR resolve reads the switch every frame; nothing rebuilt.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::LEVEL_GRADES), true) == 0);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::VEHICLE_DIRT), true) == 0);
	// Relit world: a specialization of the relight pipelines (vk_raytrace.cpp). Also without ray queries the group runs: it
	// is where the device reports that the option could not be turned on (no probes yet).
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::RELIT_WORLD), true) == (REBUILD_FLAGS | REBUILD_RELIGHT_PIPELINES | REBUILD_DYNLIGHT));
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::RELIT_WORLD), false) == (REBUILD_FLAGS | REBUILD_RELIGHT_PIPELINES | REBUILD_DYNLIGHT));
	// Generated normal maps: the device drops the textures' cached normal maps when the flag flips (read with the flags); no
	// pipeline, no texture reload, no RT rebuild.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::GENERATED_NORMAL_MAPS), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::GENERATED_NORMAL_MAPS), false) == REBUILD_FLAGS);
	// Parallax mapping: its pipelines are keyed by FFP_PARALLAX (ffp.frag specialization constant 6, made on first use, like
	// the detail tiles'); the draws read the flag again. The depth is a uniform per draw: no rebuild.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::PARALLAX_MAPPING), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::PARALLAX_MAPPING), false) == REBUILD_FLAGS);
	// Surface wear: pipelines keyed by FFP_WEAR (ffp.frag specialization constant 7, made on first use); the strength is a
	// uniform per draw: no rebuild.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SURFACE_WEAR), true) == REBUILD_FLAGS);
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::SURFACE_WEAR), false) == REBUILD_FLAGS);
	{
		RhiOptionState worn = a;
		worn.surface_wear_strength = 200;
		CHECK(Live_Rebuild_Set(a, worn, true) == 0);
	}
	{
		RhiOptionState deep = a;
		deep.parallax_depth = 200;
		CHECK(Live_Rebuild_Set(a, deep, true) == 0);
	}
	{
		RhiOptionState high = a;
		high.rock_displacement_height = 100;
		CHECK(Live_Rebuild_Set(a, high, true) == 0);
	}
	// Ground clutter density re-plants while it is on, and does nothing while it is off.
	{
		RhiOptionState low = a;
		low.ground_clutter_density = 1;
		CHECK(Live_Rebuild_Set(a, low, true) == (REBUILD_FLAGS | REBUILD_SCATTER));
		RhiOptionState off = a, off_low = a;
		off.enhancement[int(RhiEnhancement::GROUND_CLUTTER)] = false;
		off_low.enhancement[int(RhiEnhancement::GROUND_CLUTTER)] = false;
		off_low.ground_clutter_density = 1;
		CHECK(Live_Rebuild_Set(off, off_low, true) == 0);
	}

	// Fog quality only matters while the fog is on.
	{
		RhiOptionState fog_off = a;
		fog_off.enhancement[int(RhiEnhancement::VOLUMETRIC_FOG)] = false;
		RhiOptionState fog_off_q3 = fog_off;
		fog_off_q3.fog_quality = 3;
		CHECK(Live_Rebuild_Set(fog_off, fog_off_q3, true) == 0);

		RhiOptionState fog_on = a;
		fog_on.enhancement[int(RhiEnhancement::VOLUMETRIC_FOG)] = true;
		RhiOptionState fog_on_q3 = fog_on;
		fog_on_q3.fog_quality = 3;
		CHECK(Live_Rebuild_Set(fog_on, fog_on_q3, true) == (REBUILD_FLAGS | REBUILD_VOLUMETRIC));
		CHECK(Live_Rebuild_Set(fog_on, fog_on_q3, false) == (REBUILD_FLAGS | REBUILD_VOLUMETRIC));	// the shadow-map fog without ray queries
	}

	// RT options: nothing without ray queries.
	{
		RhiOptionState b = a;
		b.rt_gi = !b.rt_gi;
		CHECK(Live_Rebuild_Set(a, b, false) == 0);
		CHECK(Live_Rebuild_Set(a, b, true) == (REBUILD_FLAGS | REBUILD_HISTORY));

		RhiOptionState c = a;
		c.rt_ao_strength = 50;
		CHECK(Live_Rebuild_Set(a, c, true) == (REBUILD_FLAGS | REBUILD_HISTORY));
		CHECK(Live_Rebuild_Set(a, c, false) == 0);

		// Relit world off (it is on by default): RT relighting then leaves the glowing-surface lights alone, see r below.
		RhiOptionState a_plain = a;
		a_plain.enhancement[int(RhiEnhancement::RELIT_WORLD)] = false;
		RhiOptionState d = a_plain;
		d.rt_shadows = false;
		d.rt_ao = false;
		d.rt_reflections = false;
		d.rt_relight = false;
		// RT AO on/off also decides whether SSAO runs (made with the HDR resources, vk_ssao.cpp); RT sun shadows on/off
		// whether the shadow maps run (they stand in for them, Shadow_Maps_Active) and whether the contact shadows run
		// (made with the HDR resources too, vk_contact_shadows.cpp).
		CHECK(Live_Rebuild_Set(a_plain, d, true) == (REBUILD_FLAGS | REBUILD_HISTORY | REBUILD_HDR | REBUILD_SHADOW_MAPS));
		d.rt_ao = true;
		CHECK(Live_Rebuild_Set(a_plain, d, true) == (REBUILD_FLAGS | REBUILD_HISTORY | REBUILD_HDR | REBUILD_SHADOW_MAPS));
		CHECK(Live_Rebuild_Set(a_plain, d, false) == 0);

		RhiOptionState e = a;
		e.rt_reflections = false;
		CHECK(Live_Rebuild_Set(a, e, true) == (REBUILD_FLAGS | REBUILD_HISTORY));

		// Sun-averted contrast is a specialization constant of the relight pipelines (vk_raytrace.cpp): only they are made
		// again, also while relighting is off (they exist whenever there are ray queries).
		RhiOptionState f = a;
		f.rt_sun_contrast = false;
		CHECK(Live_Rebuild_Set(a, f, true) == (REBUILD_FLAGS | REBUILD_RELIGHT_PIPELINES));
		CHECK(Live_Rebuild_Set(a, f, false) == 0);
		RhiOptionState g = f;
		g.rt_relight = false;
		RhiOptionState h = g;
		h.rt_sun_contrast = true;
		CHECK(Live_Rebuild_Set(g, h, true) == (REBUILD_FLAGS | REBUILD_RELIGHT_PIPELINES));

		// With Relit world on, RT relighting decides whether the glowing-surface lights run (Rt_Glowing_Lights_Wanted):
		// flipping it rebuilds them too. Without Relit world it does not (d above).
		RhiOptionState r = a;
		r.enhancement[int(RhiEnhancement::RELIT_WORLD)] = true;
		RhiOptionState r_off = r;
		r_off.rt_relight = false;
		CHECK(Live_Rebuild_Set(r, r_off, true) == (REBUILD_FLAGS | REBUILD_HISTORY | REBUILD_DYNLIGHT));
		CHECK(Live_Rebuild_Set(r_off, r, true) == (REBUILD_FLAGS | REBUILD_HISTORY | REBUILD_DYNLIGHT));
		CHECK(Live_Rebuild_Set(r, r_off, false) == 0);
	}
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::VOLUMETRIC_SMOKE), false) == 0);
	// A row without ray queries still rebuilds on a device without them.
	CHECK(Live_Rebuild_Set(a, Flipped(RhiEnhancement::HDR), false) != 0);

	// Upscaler.
	{
		RhiOptionState fsr = a;
		fsr.upscaler = int(RhiUpscaler::FSR);
		const uint32_t to_fsr = Live_Rebuild_Set(a, fsr, true);
		CHECK(Has(to_fsr, REBUILD_FSR | REBUILD_HISTORY | REBUILD_RELIGHT_PIPELINES | REBUILD_FLAGS));

		RhiOptionState taau = a;
		taau.upscaler = int(RhiUpscaler::TAAU);
		const uint32_t to_taau = Live_Rebuild_Set(fsr, taau, true);
		CHECK((to_taau & REBUILD_FSR) == 0);
		CHECK(Has(to_taau, REBUILD_HISTORY | REBUILD_RELIGHT_PIPELINES | REBUILD_FLAGS));
	}

	// Render scale and DLAA.
	{
		RhiOptionState b = a;
		b.render_scale = 1.0f;
		CHECK(Live_Rebuild_Set(a, b, true) == (REBUILD_FLAGS | REBUILD_HISTORY));
		b.dlaa = true;
		CHECK(Live_Rebuild_Set(a, b, true) == (REBUILD_FLAGS | REBUILD_HISTORY));
		RhiOptionState c = a;
		c.dlaa = true;
		CHECK(Live_Rebuild_Set(a, c, false) == (REBUILD_FLAGS | REBUILD_HISTORY));
	}

	// DLSS needs Streamline loaded at start.
	CHECK(Live_Upscaler_Possible(int(RhiUpscaler::DLSS), false) == false);
	CHECK(Live_Upscaler_Possible(int(RhiUpscaler::DLSS), true) == true);
	CHECK(Live_Upscaler_Possible(int(RhiUpscaler::FSR), false) == true);
	CHECK(Live_Upscaler_Possible(int(RhiUpscaler::TAAU), false) == true);
	CHECK(Live_Upscaler_Possible(int(RhiUpscaler::NONE), false) == true);

	// Streamline is loaded at start whenever possible; OPENW3D_STREAMLINE=0 keeps the old rule (only when asked for).
	CHECK(Streamline_Load_Wanted(false, false, nullptr) == true);
	CHECK(Streamline_Load_Wanted(false, false, "") == true);
	CHECK(Streamline_Load_Wanted(false, false, "1") == true);
	CHECK(Streamline_Load_Wanted(false, false, "0") == false);
	CHECK(Streamline_Load_Wanted(true, false, "0") == true);
	CHECK(Streamline_Load_Wanted(false, true, "0") == true);

	// What a live switch to an upscaler gives.
	CHECK(Upscaler_Switch(int(RhiUpscaler::DLSS), true, true, false) == RhiUpscalerSwitch::LIVE);
	CHECK(Upscaler_Switch(int(RhiUpscaler::DLSS), false, false, true) == RhiUpscalerSwitch::RESTART);
	CHECK(Upscaler_Switch(int(RhiUpscaler::DLSS), true, false, true) == RhiUpscalerSwitch::FAILED);
	CHECK(Upscaler_Switch(int(RhiUpscaler::FSR), false, false, true) == RhiUpscalerSwitch::LIVE);
	CHECK(Upscaler_Switch(int(RhiUpscaler::FSR), true, true, false) == RhiUpscalerSwitch::FAILED);
	CHECK(Upscaler_Switch(int(RhiUpscaler::TAAU), false, false, false) == RhiUpscalerSwitch::LIVE);
	CHECK(Upscaler_Switch(int(RhiUpscaler::NONE), false, false, false) == RhiUpscalerSwitch::LIVE);

	// DLAA is DLSS at 100 %.
	CHECK(Dlaa_For(int(RhiUpscaler::DLSS), 100) == true);
	CHECK(Dlaa_For(int(RhiUpscaler::DLSS), 67) == false);
	CHECK(Dlaa_For(int(RhiUpscaler::FSR), 100) == false);
	CHECK(Dlaa_For(int(RhiUpscaler::TAAU), 100) == false);

	// Options forced by the command line: one entry per key.
	{
		RhiForcedOptions f;
		CHECK(!f.Has("Hdr"));
		CHECK(f.Count() == 0);
		f.Mark("Hdr");
		CHECK(f.Has("Hdr"));
		CHECK(!f.Has("Grass"));
		f.Mark("Hdr");
		CHECK(f.Count() == 1);
		f.Mark("Grass");
		CHECK(f.Has("Grass"));
		CHECK(f.Count() == 2);
		f.Mark(nullptr);
		CHECK(f.Count() == 2);
		CHECK(!f.Has(nullptr));
		// Keys are compared by text, not by pointer.
		char key[] = "Grass";
		CHECK(f.Has(key));
	}

	// An environment variable forces an option when it is set and not empty, whatever its value.
	CHECK(Env_Forces("OPENW3D_HDR", Env_Zero) == true);
	CHECK(Env_Forces("OPENW3D_HDR", Env_Unset) == false);
	CHECK(Env_Forces("OPENW3D_HDR", Env_Empty) == false);
	CHECK(Env_Forces(nullptr, Env_Zero) == false);

	// The value a forced switch shows: as the device reads it (a number, > 0 is on).
	CHECK(Env_Switch_On("1", false) == true);
	CHECK(Env_Switch_On("0", true) == false);
	CHECK(Env_Switch_On("1.5", false) == true);
	CHECK(Env_Switch_On("0.5", false) == true);
	CHECK(Env_Switch_On(nullptr, true) == true);
	CHECK(Env_Switch_On(nullptr, false) == false);

	// The failure message after an apply: shown for a failed enhancement or a failed upscaler (a DLSS failure sets no
	// group bit), naming the enhancements in table order and the upscaler last.
	{
		bool failed[int(RhiEnhancement::COUNT)] = {};
		CHECK(!Apply_Failure_Shown(failed, false));
		CHECK(Apply_Failure_Shown(failed, true));
		int order[int(RhiEnhancement::COUNT) + 1];
		int count = 0;
		auto collect = [&](int index) { order[count++] = index; };
		For_Each_Apply_Failure(failed, false, collect);
		CHECK(count == 0);
		failed[int(RhiEnhancement::GRASS)] = true;
		failed[int(RhiEnhancement::VOLUMETRIC_FOG)] = true;
		CHECK(Apply_Failure_Shown(failed, false));
		For_Each_Apply_Failure(failed, true, collect);
		CHECK(count == 3);
		CHECK(order[0] == int(RhiEnhancement::VOLUMETRIC_FOG));
		CHECK(order[1] == int(RhiEnhancement::GRASS));
		CHECK(order[2] == APPLY_FAILURE_UPSCALER);
	}

	if (Failures != 0) {
		std::printf("%d failure(s)\n", Failures);
		return 1;
	}
	std::printf("all live options tests passed\n");
	return 0;
}
