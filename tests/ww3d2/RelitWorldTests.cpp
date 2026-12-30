// Relit world (vk_relit_world.h, docs/specs/relit-world.md): per-level blend and gain, their overrides, and the relight
// constants with Relit world off.

#include "vk_relit_world.h"

#include <cmath>
#include <vector>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

bool Near(float a, float b)
{
	return std::fabs(a - b) < 1e-6f;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// The spec's clamp constants.
	Check(RELIT_RATIO_MAX == 8.0f, "ratio max 8");
	Check(RELIT_BAKE_FLOOR == 0.04f, "bake floor 0.04");
	Check(RELIT_CHROMA_MAX == 2.0f, "chroma max 2");
	Check(RELIT_EMISSIVE_GAIN == 4.0f, "emissive gain 4 (measured, plan Task 5)");
	Check(RELIT_EMISSIVE_CAP == 0.25f, "glowing-surface roll-off cap 0.25 (measured on the Field rooms and Hourglass power plants)");
	Check(RELIT_GLOW_BAKE == 0.3f, "glowing-surface bake bound 0.3 (measured on the Field rooms)");
	Check(RELIT_KNEE >= 0.5f && RELIT_KNEE <= 1.0f, "Relit world roll-off knee at or above today's 0.5");

	// Unknown levels (and no level) get blend 1 and gain 1.
	Check(Near(Relit_World_Blend("C&C_Unknown.mix", nullptr), 1.0f), "unknown level blend 1");
	Check(Near(Relit_World_Gain("C&C_Unknown.mix", nullptr), 1.0f), "unknown level gain 1");
	Check(Near(Relit_World_Blend(nullptr, nullptr), 1.0f), "no level blend 1");
	Check(Near(Relit_World_Gain(nullptr, nullptr), 1.0f), "no level gain 1");
	Check(Near(Relit_World_Blend("", nullptr), 1.0f), "empty level blend 1");

	// The shipped table (plan Task 6): the first mission (M13.mix, the campaign's intro cinematic) keeps half the bake,
	// gain 1 (the other levels: the built-in table check below).
	Check(Near(Relit_World_Blend("M13.mix", nullptr), 0.5f), "M13 blend 0.5 (intro cinematic's painted cliffs)");
	Check(Near(Relit_World_Gain("M13.mix", nullptr), 1.0f), "M13 gain 1");
	Check(Near(Relit_World_Blend("M13.mix", "1"), 1.0f), "override wins over the M13 entry");

	// OPENW3D_RELIT_WORLD_BLEND overrides every level; out of range clamps to 0..1; garbage is ignored.
	Check(Near(Relit_World_Blend("C&C_Field.mix", "0.3"), 0.3f), "blend override 0.3");
	Check(Near(Relit_World_Blend("M01.mix", "0.3"), 0.3f), "blend override any level");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "1.7"), 1.0f), "blend override clamps high");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "-2"), 0.0f), "blend override clamps low");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "0"), 0.0f), "blend override 0 is the bake");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "abc"), 1.0f), "blend garbage ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "0.3x"), 1.0f), "blend trailing garbage ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", ""), 1.0f), "blend empty ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", "nan"), 1.0f), "blend nan ignored");
	Check(Near(Relit_World_Blend("C&C_Field.mix", " 0.5 "), 0.5f), "blend with spaces");

	// OPENW3D_RELIT_WORLD_GAIN the same way, clamped to RELIT_GAIN_MIN..RELIT_GAIN_MAX.
	Check(Near(Relit_World_Gain("C&C_Field.mix", "1.5"), 1.5f), "gain override 1.5");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "100"), RELIT_GAIN_MAX), "gain override clamps high");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "0"), RELIT_GAIN_MIN), "gain override clamps low");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "inf"), 1.0f), "gain inf ignored");
	Check(Near(Relit_World_Gain("C&C_Field.mix", "x"), 1.0f), "gain garbage ignored");

	// Table entries match on the level's file name: any case, any directory, with or without the extension.
	const RelitWorldLevel table[] = {
		{ "C&C_Field.mix", 0.5f, 1.25f },
		{ "M01.mix", 0.0f, 0.8f },
		{ nullptr, 1.0f, 1.0f },
	};
	Check(Near(Relit_World_Blend("C&C_Field.mix", nullptr, table), 0.5f), "table blend exact");
	Check(Near(Relit_World_Blend("c&c_field", nullptr, table), 0.5f), "table blend lower case, no extension");
	Check(Near(Relit_World_Blend("C&C_FIELD.MIX", nullptr, table), 0.5f), "table blend upper case");
	Check(Near(Relit_World_Blend("data/maps\\C&C_Field.mix", nullptr, table), 0.5f), "table blend with directory");
	Check(Near(Relit_World_Gain("c&c_field", nullptr, table), 1.25f), "table gain case-insensitive");
	Check(Near(Relit_World_Gain("m01", nullptr, table), 0.8f), "table second entry");
	Check(Near(Relit_World_Blend("C&C_Field_Flying.mix", nullptr, table), 1.0f), "prefix is no match");
	Check(Near(Relit_World_Blend("C&C_Fiel.mix", nullptr, table), 1.0f), "shorter name is no match");
	Check(Near(Relit_World_Blend("C&C_Field.lsd", nullptr, table), 0.5f), "other extension still the level");
	// The override wins over the table.
	Check(Near(Relit_World_Blend("c&c_field", "0.25", table), 0.25f), "override wins over table blend");
	Check(Near(Relit_World_Gain("c&c_field", "2", table), 2.0f), "override wins over table gain");

	// The built-in table: every level but M13 gets 1 and 1; every level gets gain 1.
	for (const char *level : { "C&C_Field.mix", "C&C_Islands.mix", "M01.mix", "C&C_Hourglass.mix", "C&C_Glacier_Flying.mix" }) {
		Check(Near(Relit_World_Blend(level, nullptr), 1.0f), "built-in table blend 1");
	}
	for (const char *level : { "C&C_Field.mix", "C&C_Islands.mix", "M01.mix", "M13.mix", "C&C_Hourglass.mix" }) {
		Check(Near(Relit_World_Gain(level, nullptr), 1.0f), "built-in table gain 1");
	}

	// Off keeps today's constants: luminance-only apply, per-screen exposure to the bake at today's easing rate, today's
	// relight strength and sun-averted shares, no gain and no blend.
	{
		const RelitRelightConstants off = Relit_Relight_Constants(false, 1.7f, 0.4f);
		Check(!off.full_colour, "off: luminance only");
		Check(off.screen_exposure, "off: per-screen exposure to the bake");
		Check(off.exposure_rate == RT_RELIGHT_EXPOSURE_RATE, "off: today's exposure rate");
		Check(off.strength == RT_RELIGHT_STRENGTH, "off: today's relight strength");
		Check(off.averted_floor == RT_RELIGHT_AVERTED_FLOOR, "off: today's averted floor");
		Check(off.averted_sky == RT_RELIGHT_AVERTED_SKY, "off: today's averted sky share");
		Check(off.gain == 1.0f, "off: no gain");
		Check(off.blend == 0.0f, "off: no relit world share");
	}
	{
		const RelitRelightConstants on = Relit_Relight_Constants(true, 1.7f, 0.4f);
		Check(on.full_colour, "on: full colour");
		Check(!on.screen_exposure, "on: absolute exposure");
		Check(Near(on.gain, 1.7f), "on: level gain");
		Check(Near(on.blend, 0.4f), "on: level blend");
		Check(on.strength == RT_RELIGHT_STRENGTH, "on: same relight strength");
		const RelitRelightConstants wild = Relit_Relight_Constants(true, 100.0f, 3.0f);
		Check(Near(wild.gain, RELIT_GAIN_MAX) && Near(wild.blend, 1.0f), "on: gain and blend clamped");
		const RelitRelightConstants bad = Relit_Relight_Constants(true, NAN, NAN);
		Check(Near(bad.gain, 1.0f) && Near(bad.blend, 1.0f), "on: NaN gain and blend fall back to 1");
	}

	// Relit_Ratio: per channel new / max(bake, floor), limited to 0..RELIT_RATIO_MAX; NaN gives 1.
	{
		const RelitRgb black = Relit_Ratio({ 0.1f, 0.1f, 0.1f }, { 0.0f, 0.0f, 0.0f });
		Check(std::isfinite(black.r) && Near(black.r, 0.1f / RELIT_BAKE_FLOOR), "black bake: finite ratio at the floor");
		const RelitRgb high = Relit_Ratio({ 2.0f, 2.0f, 2.0f }, { 0.05f, 0.05f, 0.05f });
		Check(Near(high.r, RELIT_RATIO_MAX) && Near(high.g, RELIT_RATIO_MAX), "ratio above 8 clamps");
		const RelitRgb negative = Relit_Ratio({ -1.0f, 0.5f, 0.5f }, { 0.5f, 0.5f, 0.5f });
		Check(Near(negative.r, 0.0f) && Near(negative.g, 1.0f), "negative light clamps to 0");
		const RelitRgb nan = Relit_Ratio({ NAN, 0.5f, 0.5f }, { 0.5f, NAN, 0.5f });
		Check(Near(nan.r, 1.0f) && Near(nan.g, 1.0f) && Near(nan.b, 1.0f), "NaN inputs give 1");
		// A green bake under white new light: the scene colour (grey texture x bake) times the ratio is grey again.
		const RelitRgb bake = { 0.2f, 0.5f, 0.2f };
		const RelitRgb ratio = Relit_Ratio({ 1.0f, 1.0f, 1.0f }, bake);
		const float texture = 0.5f;
		const float r = texture * bake.r * ratio.r, g = texture * bake.g * ratio.g, b = texture * bake.b * ratio.b;
		Check(Near(r, g) && Near(g, b) && Near(r, 0.5f), "green bake: green bias removed");
	}

	// Relit_Saturation: (max - min) / max; 0 for grey and black.
	Check(Near(Relit_Saturation({ 0.5f, 0.5f, 0.5f }), 0.0f), "grey has no saturation");
	Check(Near(Relit_Saturation({ 0.0f, 0.0f, 0.0f }), 0.0f), "black has no saturation");
	Check(Near(Relit_Saturation({ 1.0f, 0.5f, 0.5f }), 0.5f), "saturation of a pink");

	// Relit_Chroma_Clamp: the albedo's saturation at most RELIT_CHROMA_MAX x the texture's, by moving it towards its own
	// luminance (which it keeps).
	{
		const RelitRgb tinted = { 0.2f, 0.6f, 0.2f };	// saturation 0.667
		const RelitRgb clamped = Relit_Chroma_Clamp(tinted, 0.05f);
		Check(Near(Relit_Saturation(clamped), 0.1f), "near-grey texture: albedo saturation limited to 2x");
		Check(Near(Relit_Luma(clamped), Relit_Luma(tinted)), "chroma clamp keeps the luminance");
		Check(clamped.g > clamped.r && Near(clamped.r, clamped.b), "chroma clamp keeps the hue");
		const RelitRgb grey = Relit_Chroma_Clamp(tinted, 0.0f);
		Check(Near(grey.r, grey.g) && Near(grey.g, grey.b), "grey texture: grey albedo");
		const RelitRgb kept = Relit_Chroma_Clamp(tinted, 0.5f);
		Check(Near(kept.r, tinted.r) && Near(kept.g, tinted.g) && Near(kept.b, tinted.b), "within the limit: unchanged");
		const RelitRgb nan = Relit_Chroma_Clamp({ NAN, 0.5f, 0.5f }, 0.1f);
		Check(std::isfinite(nan.r) && std::isfinite(nan.g) && std::isfinite(nan.b), "chroma clamp of NaN stays finite");
	}

	// Relit_World_Light: the relit colour of a pixel, scene colour / bake (chroma-clamped albedo) x new light, at most
	// RELIT_RATIO_MAX x the scene colour.
	{
		const RelitRgb scene = { 0.1f, 0.25f, 0.1f };	// grey 0.5 texture x green bake
		const RelitRgb lit = Relit_World_Light(scene, { 0.2f, 0.5f, 0.2f }, { 0.8f, 0.8f, 0.8f }, 0.0f);
		Check(Near(lit.r, 0.4f) && Near(lit.g, 0.4f) && Near(lit.b, 0.4f), "relit: texture x new light");
		const RelitRgb dark = Relit_World_Light({ 0.01f, 0.01f, 0.01f }, { 0.0f, 0.0f, 0.0f }, { 4.0f, 4.0f, 4.0f }, 1.0f);
		Check(Near(dark.r, 0.08f), "relit: black bake limited to 8x the scene colour");
		const RelitRgb nan = Relit_World_Light(scene, { NAN, 0.5f, 0.2f }, { 0.8f, NAN, 0.8f }, 0.0f);
		Check(std::isfinite(nan.r) && std::isfinite(nan.g) && std::isfinite(nan.b), "relit: NaN stays finite");
	}

	// Detail and texture saturation share the baked image's alpha in Relit world: exact integers in a half float.
	{
		for (float detail : { 0.35f, 0.5f, 1.0f, 1.4f, 1.5f }) {
			for (float saturation : { 0.0f, 0.02f, 0.05f, 0.3f, 1.0f }) {
				const float packed = Relit_Pack_Detail(detail, saturation);
				Check(packed >= 0.0f && packed <= 2047.0f && packed == std::floor(packed), "packed is an integer for a half float");
				float d = 0.0f, s = 0.0f;
				bool lightmapped = true;
				Relit_Unpack_Detail(packed, d, s, lightmapped);
				Check(!lightmapped, "vertex-baked pixel");
				Check(std::fabs(d - detail) <= 0.5f / 127.0f + 1e-6f, "detail survives the packing");
				Check(std::fabs(std::sqrt(s) - std::sqrt(saturation)) <= 0.5f / 7.0f + 1e-6f, "saturation survives the packing");
			}
		}
		float d = 0.0f, s = 0.0f;
		bool lightmapped = false;
		Relit_Unpack_Detail(Relit_Pack_Detail(1.0f, 0.0f), d, s, lightmapped);
		Check(Near(d, 1.0f) && Near(s, 0.0f), "detail 1 and grey are exact");
		Relit_Unpack_Detail(Relit_Pack_Detail(1.0f, 0.01f), d, s, lightmapped);
		Check(s > 0.0f && s < 0.05f, "a nearly grey texture stays nearly grey, not grey");
		Relit_Unpack_Detail(Relit_Pack_Detail(NAN, NAN), d, s, lightmapped);
		Check(Near(d, 1.0f), "NaN detail packs as 1");
		Check(Near(s, 1.0f), "NaN saturation packs as unknown (1, no limit)");
	}

	// Which bake a prelit draw multiplies (plan Task 4): vertex colours, a lightmap, or none (not relit).
	{
		// D3D8 values: MODULATE 4, SELECTARG1 2, SELECTARG2 3, DISABLE 1; DIFFUSE 0, CURRENT 1, TEXTURE 2.
		RelitDrawStages vertex = {};
		vertex.op[0] = 4;
		vertex.arg1[0] = 2;
		vertex.arg2[0] = 0;
		vertex.texture[0] = true;
		vertex.op[1] = 1;
		vertex.vertex_color = true;
		RelitBakeSource source = Relit_Bake_Source(vertex);
		Check(source.kind == RelitBake::VERTEX, "texture x diffuse, lighting off, vertex colours: vertex bake");
		vertex.arg1[0] = 0;
		vertex.arg2[0] = 2;
		Check(Relit_Bake_Source(vertex).kind == RelitBake::VERTEX, "diffuse x texture: vertex bake");
		RelitDrawStages diffuse_only = vertex;
		diffuse_only.op[0] = 3;
		diffuse_only.arg2[0] = 0;
		diffuse_only.texture[0] = false;
		Check(Relit_Bake_Source(diffuse_only).kind == RelitBake::VERTEX, "vertex colour alone: vertex bake");
		RelitDrawStages no_color = vertex;
		no_color.vertex_color = false;
		Check(Relit_Bake_Source(no_color).kind == RelitBake::NONE, "lighting off without vertex colours: none");
		RelitDrawStages self_lit = vertex;
		self_lit.self_lit = true;
		Check(Relit_Bake_Source(self_lit).kind == RelitBake::NONE, "self-lit texture: none");
		RelitDrawStages dynamic = vertex;
		dynamic.dynamic = true;
		Check(Relit_Bake_Source(dynamic).kind == RelitBake::NONE, "dynamically lit: none");
		RelitDrawStages add = vertex;
		add.op[0] = 7;	// ADD
		Check(Relit_Bake_Source(add).kind == RelitBake::NONE, "stage 0 not texture x diffuse: none");
		// The argument modifiers (complement, alpha replicate) are not plain arguments.
		RelitDrawStages complement = vertex;
		complement.arg2[0] = 0x10 | 2;
		Check(Relit_Bake_Source(complement).kind == RelitBake::VERTEX, "argument modifiers are masked as today (select mask)");

		// PrelitMode 2 as the game draws it: stage 0 = lightmap x lit material (lighting on, no vertex colours), stage 1 =
		// diffuse texture x current on UV set 1.
		RelitDrawStages lightmap = {};
		lightmap.op[0] = 4;
		lightmap.arg1[0] = 2;
		lightmap.arg2[0] = 0;
		lightmap.texture[0] = true;
		lightmap.op[1] = 4;
		lightmap.arg1[1] = 2;
		lightmap.arg2[1] = 1;
		lightmap.texture[1] = true;
		lightmap.texcoord[1] = 1;
		lightmap.lighting = true;
		source = Relit_Bake_Source(lightmap);
		Check(source.kind == RelitBake::LIGHTMAP, "stage 1 MODULATE of TEXTURE and CURRENT over a lit stage 0 texture: lightmap bake");
		Check(source.albedo_uv == 1, "lightmap bake: the albedo's UV set is stage 1's");
		// Without RT the probe path relights prelit receivers only (vk_shadowmap.cpp Shadow_Receiver_Flags): these lit draws are
		// such receivers while it runs, else they stay what they are today.
		Check(Relit_Lit_Draw_Is_Prelit_Receiver(false, RelitBake::LIGHTMAP, true), "lightmapped draw on the probe path: prelit receiver");
		Check(!Relit_Lit_Draw_Is_Prelit_Receiver(false, RelitBake::LIGHTMAP, false), "lightmapped draw without the probe path: unchanged");
		Check(Relit_Lit_Draw_Is_Prelit_Receiver(true, RelitBake::VERTEX, false), "lit vertex bake: prelit receiver");
		Check(!Relit_Lit_Draw_Is_Prelit_Receiver(false, RelitBake::NONE, true), "lit draw without a bake: no prelit receiver");
		Check(!Relit_Lit_Draw_Is_Prelit_Receiver(false, RelitBake::LIGHTMAP_PASS, true), "multi-pass base (PrelitMode 1): no prelit receiver");
		RelitDrawStages swapped = lightmap;
		swapped.arg1[1] = 1;
		swapped.arg2[1] = 2;
		swapped.texcoord[1] = 2;
		source = Relit_Bake_Source(swapped);
		Check(source.kind == RelitBake::LIGHTMAP && source.albedo_uv == 2, "current x texture, UV set 2: lightmap bake");
		RelitDrawStages generated = lightmap;
		generated.texcoord[1] = 0x10000 | 1;	// D3DTSS_TCI_CAMERASPACENORMAL
		Check(Relit_Bake_Source(generated).kind == RelitBake::NONE, "generated stage 1 coordinates: none");
		RelitDrawStages lm_self_lit = lightmap;
		lm_self_lit.self_lit = true;
		Check(Relit_Bake_Source(lm_self_lit).kind == RelitBake::NONE, "self-lit lightmapped draw: none");
		// The RT passes shade a hit on a lightmapped draw as picture x lightmap whatever the options; only Relit world relights it.
		Check(Relit_Lightmap_Picture(lightmap).kind == RelitBake::LIGHTMAP && Relit_Lightmap_Picture(lightmap).albedo_uv == 1, "lightmapped draw: its picture is stage 1's");
		Check(Relit_Lightmap_Picture(lm_self_lit).kind == RelitBake::LIGHTMAP, "self-lit lightmapped draw: its picture is kept");
		RelitDrawStages lm_one_stage = lightmap;
		lm_one_stage.texture[1] = false;
		Check(Relit_Lightmap_Picture(lm_one_stage).kind == RelitBake::NONE, "one texture: no lightmap picture");
		RelitDrawStages vertex_picture = lightmap;
		vertex_picture.lighting = false;
		vertex_picture.vertex_color = true;
		Check(Relit_Lightmap_Picture(vertex_picture).kind == RelitBake::NONE, "unlit vertex bake: no lightmap picture");
		Check(Relit_Lightmap_Relights(true, false), "Relit world: a lightmapped draw is a receiver");
		Check(!Relit_Lightmap_Relights(false, false), "Relit world off: a lightmapped draw is no receiver, its picture is still known");
		Check(!Relit_Lightmap_Relights(true, true), "self-lit lightmapped draw: no receiver");
		// A console's casing (small, shares its mesh with a self-lit panel): only without Relit world does it keep its bake.
		Check(Relit_Casing_Keeps_Bake(false, true, 4.0f), "Relit world off: a console's casing keeps its painted light");
		Check(!Relit_Casing_Keeps_Bake(true, true, 4.0f), "Relit world: a console's casing is relit like the room");
		Check(!Relit_Casing_Keeps_Bake(false, false, 4.0f), "small mesh without a panel: relit");
		Check(!Relit_Casing_Keeps_Bake(false, true, 100.0f), "a room's walls with a panel in the mesh: relit");
		RelitDrawStages lm_dynamic = lightmap;
		lm_dynamic.dynamic = true;
		Check(Relit_Bake_Source(lm_dynamic).kind == RelitBake::NONE, "dynamically lit two-texture draw: none");
		RelitDrawStages lm_vertex_material = lightmap;
		lm_vertex_material.material_from_vertex = true;
		Check(Relit_Bake_Source(lm_vertex_material).kind == RelitBake::NONE, "lit colour from vertex colours (unknown bake scale): none");
		RelitDrawStages no_second = lightmap;
		no_second.texture[1] = false;
		Check(Relit_Bake_Source(no_second).kind == RelitBake::NONE, "lit, one texture: none (nothing to tell bake from albedo)");
		RelitDrawStages add_second = lightmap;
		add_second.op[1] = 7;
		Check(Relit_Bake_Source(add_second).kind == RelitBake::NONE, "stage 1 ADD (a glow, not a lightmap): none");
		RelitDrawStages lit_vertex = vertex;
		lit_vertex.lighting = true;
		Check(Relit_Bake_Source(lit_vertex).kind == RelitBake::NONE, "lit single-texture draw: none (as today)");
		// Level meshes lit by the FFP whose lit colour is the vertex colour alone (C&C_Glacier_Flying: not prelit, COLORVERTEX
		// with the ambient from COLOR1, no lights, white global ambient): a vertex bake, though drawn lit and dynamic.
		RelitDrawStages lit_vertex_bake = lit_vertex;
		lit_vertex_bake.dynamic = true;
		lit_vertex_bake.material_from_vertex = true;
		lit_vertex_bake.lit_vertex_bake = true;
		Check(Relit_Bake_Source(lit_vertex_bake).kind == RelitBake::VERTEX, "lit, colour = vertex colour alone: vertex bake");
		RelitDrawStages lvb_self_lit = lit_vertex_bake;
		lvb_self_lit.self_lit = true;
		Check(Relit_Bake_Source(lvb_self_lit).kind == RelitBake::NONE, "lit vertex bake of a self-lit texture: none");
		RelitDrawStages lvb_add = lit_vertex_bake;
		lvb_add.op[0] = 7;
		Check(Relit_Bake_Source(lvb_add).kind == RelitBake::NONE, "lit vertex bake, stage 0 ADD: none");
		RelitDrawStages lvb_no_color = lit_vertex_bake;
		lvb_no_color.vertex_color = false;
		Check(Relit_Bake_Source(lvb_no_color).kind == RelitBake::NONE, "lit vertex bake without vertex colours: none");

		// When the lit colour is the vertex colour alone (D3DMCS: MATERIAL 0, COLOR1 1).
		RelitLitVertexState glacier = {};
		glacier.lighting = true;
		glacier.level = true;
		glacier.vertex_color = true;
		glacier.color_vertex = true;
		glacier.ambient_source = 1;
		glacier.emissive_source = 0;
		glacier.emissive = { 0.0f, 0.0f, 0.0f };
		glacier.global_ambient = { 1.0f, 1.0f, 1.0f };
		glacier.lights = 0;
		Check(Relit_Lit_Vertex_Is_Bake(glacier), "Glacier's level meshes: lit colour is the vertex colour");
		RelitLitVertexState lv = glacier;
		lv.lighting = false;
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "lighting off: the unlit rule, not this one");
		lv = glacier;
		lv.level = false;
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "not level geometry (objects, skins): no");
		lv = glacier;
		lv.vertex_color = false;
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "no vertex colours: no");
		lv = glacier;
		lv.color_vertex = false;
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "COLORVERTEX off: the material's ambient, not the vertex colour");
		lv = glacier;
		lv.ambient_source = 0;
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "ambient from the material: no");
		lv = glacier;
		lv.emissive_source = 1;
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "emissive from the vertex colour: no");
		lv = glacier;
		lv.emissive = { 0.0f, 0.3f, 0.0f };
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "emissive material adds light: no");
		lv = glacier;
		lv.lights = 1;
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "a light enabled adds its diffuse: no");
		lv = glacier;
		lv.global_ambient = { 1.0f, 0.5f, 1.0f };
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "global ambient not white: the colour is the vertex colour scaled, no");
		lv = glacier;
		lv.global_ambient = { NAN, 1.0f, 1.0f };
		Check(!Relit_Lit_Vertex_Is_Bake(lv), "NaN global ambient: no");
		lv = glacier;
		lv.global_ambient = { 2.0f, 1.0f, 1.5f };
		Check(Relit_Lit_Vertex_Is_Bake(lv), "global ambient above white still clamps to the vertex colour");

		// The vertex rule wins over the lightmap one when lighting is off (today's receivers stay as they are).
		RelitDrawStages unlit_two = lightmap;
		unlit_two.lighting = false;
		unlit_two.vertex_color = true;
		Check(Relit_Bake_Source(unlit_two).kind == RelitBake::VERTEX, "lighting off with a second stage: vertex bake as today");

		// The picture whose name makes a prelit surface a lamp (rhi_glow.h): stage 1's in PrelitMode 2, also for a self-lit one.
		{
			Check(Relit_Glow_Picture_Stage(lightmap) == 1, "lightmapped draw: the picture is stage 1's");
			RelitDrawStages lamp = lightmap;
			lamp.self_lit = true;
			Check(Relit_Glow_Picture_Stage(lamp) == 1 && Relit_Bake_Source(lamp).kind == RelitBake::NONE, "lightmapped lamp: no receiver, still stage 1's picture");
			RelitBakeSource kept = Relit_Lightmap_Picture(lamp);
			Check(kept.kind == RelitBake::LIGHTMAP && kept.albedo_uv == Relit_Bake_Source(lightmap).albedo_uv,
				"self-lit lightmapped draw (MCT housing): its picture and UV set are known all the same");
			RelitDrawStages lit_object = lamp;
			lit_object.dynamic = true;
			Check(Relit_Lightmap_Picture(lit_object).kind == RelitBake::NONE, "dynamically lit: no lightmap picture");
			RelitDrawStages vertex = lamp;
			vertex.lighting = false;
			vertex.vertex_color = true;
			Check(Relit_Lightmap_Picture(vertex).kind == RelitBake::NONE, "vertex bake: stage 0 is the picture already");
			RelitDrawStages off = lightmap;
			off.op[1] = 1;
			Check(Relit_Glow_Picture_Stage(off) == 0, "stage 1 off: stage 0's picture");
			RelitDrawStages one = lightmap;
			one.texture[1] = false;
			Check(Relit_Glow_Picture_Stage(one) == 0, "one texture: stage 0's picture");
			RelitDrawStages moving = lightmap;
			moving.dynamic = true;
			Check(Relit_Glow_Picture_Stage(moving) == 0, "dynamically lit: stage 0's picture");
		}

		// PrelitMode 1 (multi-pass lightmaps) as the game draws it: a base pass of the albedo x lit material (lighting on,
		// stage 0 TEXTURE x DIFFUSE, stage 1 off, UV set 0 of two), then a blended pass of the lightmap on the other set.
		RelitDrawStages base = {};
		base.op[0] = 4;
		base.arg1[0] = 2;
		base.arg2[0] = 0;
		base.texture[0] = true;
		base.op[1] = 1;
		base.lighting = true;
		RelitMultiPassBase mp = Relit_Multi_Pass_Base(base, 2);
		Check(mp.ok && mp.lightmap_uv == 1, "lit albedo pass on UV set 0 of two: multi-pass base, lightmap on set 1");
		RelitDrawStages base_set1 = base;
		base_set1.texcoord[0] = 1;
		mp = Relit_Multi_Pass_Base(base_set1, 2);
		Check(mp.ok && mp.lightmap_uv == 0, "albedo on set 1: lightmap on set 0");
		Check(!Relit_Multi_Pass_Base(base, 1).ok, "one UV set: no room for a lightmap's own coordinates");
		// Terrain with a blended layer (mp_field+\\21.tga): base on set 0, the layer on set 1, the lightmap on the last set.
		mp = Relit_Multi_Pass_Base(base, 3);
		Check(mp.ok && mp.lightmap_uv == 2, "three UV sets, albedo on set 0: lightmap on set 2");
		mp = Relit_Multi_Pass_Base(base_set1, 3);
		Check(mp.ok && mp.lightmap_uv == 2, "three UV sets, albedo on set 1: lightmap on set 2");
		RelitDrawStages base_set2 = base;
		base_set2.texcoord[0] = 2;
		Check(!Relit_Multi_Pass_Base(base_set2, 3).ok, "three UV sets, albedo on the last one: which one the lightmap takes is unknown");
		Check(!Relit_Multi_Pass_Base(base_set2, 2).ok, "albedo on a set the vertices do not have: none");
		Check(!Relit_Multi_Pass_Base(base, 4).ok, "four UV sets: none");

		// Which lightmap pass covers which triangle of a base pass (a mesh's textures split its polygons differently in each pass).
		{
			using Tris = std::vector<RelitTriangle>;
			const auto tri = Relit_Triangle;
			Check(tri(3, 1, 2) == tri(1, 2, 3) && tri(2, 1, 3) == tri(1, 2, 3) && !(tri(1, 2, 4) == tri(1, 2, 3)), "a triangle by its vertices, in any order");
			const Tris base_tris = { tri(0, 1, 2), tri(2, 1, 3), tri(4, 5, 6) };
			const Tris all = { tri(4, 5, 6), tri(1, 3, 2), tri(0, 1, 2), tri(7, 8, 9) };
			const Tris first = { tri(0, 1, 2), tri(7, 8, 9) }, rest = { tri(5, 6, 4), tri(1, 2, 3) };
			std::vector<uint16_t> split;
			Check(Relit_Split_Lightmaps(base_tris, { &all }, split) && split == std::vector<uint16_t>({ 0, 0, 0 }), "one pass over more than the base: all its triangles take it");
			Check(Relit_Split_Lightmaps(base_tris, { &first, &rest }, split) && split == std::vector<uint16_t>({ 0, 1, 1 }), "two passes share the base's triangles");
			Check(!Relit_Split_Lightmaps(base_tris, { &first }, split), "a triangle no pass covers: no (its bake is unknown)");
			Check(!Relit_Split_Lightmaps(base_tris, { &all, &first }, split), "a triangle two passes multiply: no");
			Check(!Relit_Split_Lightmaps(base_tris, {}, split) && !Relit_Split_Lightmaps({}, { &all }, split), "no pass or no triangle: no");
			const Tris with_strip = { tri(0, 1, 2), tri(1, 1, 3) };
			Check(Relit_Split_Lightmaps(with_strip, { &all }, split) && split == std::vector<uint16_t>({ 0, 0 }), "a degenerate triangle shows nothing: it needs no pass");
			// A picture blended over a base (grass and sand): part of the surface, unlike glass or smoke in front of it.
			Check(Relit_Layer_On_Bases(first, { &all }), "a layer over part of the base");
			Check(Relit_Layer_On_Bases(all, { &first, &base_tris }), "a layer over two base draws");
			Check(!Relit_Layer_On_Bases(all, { &first }), "a triangle on no base (glass in the same mesh): not a layer");
			Check(!Relit_Layer_On_Bases(first, {}) && !Relit_Layer_On_Bases({}, { &all }), "no base or no triangle: not a layer");
			Check(Relit_Layer_On_Bases(with_strip, { &all }), "a degenerate triangle needs no base");
		}
		RelitDrawStages base_unlit = base;
		base_unlit.lighting = false;
		base_unlit.vertex_color = true;
		Check(!Relit_Multi_Pass_Base(base_unlit, 2).ok, "lighting off: a vertex receiver, not a multi-pass base");
		RelitDrawStages base_two = lightmap;
		Check(!Relit_Multi_Pass_Base(base_two, 2).ok, "two textures (PrelitMode 2): not a multi-pass base");
		RelitDrawStages base_stage1_tex = base;
		base_stage1_tex.texture[1] = true;
		base_stage1_tex.op[1] = 4;
		Check(!Relit_Multi_Pass_Base(base_stage1_tex, 2).ok, "stage 1 in use: not a multi-pass base");
		RelitDrawStages base_dynamic = base;
		base_dynamic.dynamic = true;
		Check(!Relit_Multi_Pass_Base(base_dynamic, 2).ok, "dynamically lit: none");
		RelitDrawStages base_self_lit = base;
		base_self_lit.self_lit = true;
		Check(!Relit_Multi_Pass_Base(base_self_lit, 2).ok, "self-lit: none");
		RelitDrawStages base_vertex_material = base;
		base_vertex_material.material_from_vertex = true;
		Check(!Relit_Multi_Pass_Base(base_vertex_material, 2).ok, "lit colour from vertex colours (unknown bake scale): none");
		RelitDrawStages base_generated = base;
		base_generated.texcoord[0] = 0x10000;
		Check(!Relit_Multi_Pass_Base(base_generated, 2).ok, "generated albedo coordinates: none");
		RelitDrawStages base_select = base;
		base_select.op[0] = 2;		// SELECTARG1 TEXTURE: the lit colour is not in the picture
		Check(!Relit_Multi_Pass_Base(base_select, 2).ok, "stage 0 not texture x diffuse: none");

		// The lightmap pass: D3D8 blends ZERO 1, ONE 2, SRCCOLOR 3, SRCALPHA 5, INVSRCALPHA 6, DESTCOLOR 9.
		RelitPassStates pass = {};
		pass.blend = true;
		pass.src_blend = 1;
		pass.dst_blend = 3;
		pass.op = 2;
		pass.arg1 = 2;
		pass.arg2 = 1;
		pass.texture = true;
		pass.texcoord = 1;
		pass.op1 = 1;
		pass.lighting = true;
		RelitLightmapPass lm = Relit_Lightmap_Pass(pass);
		Check(lm.ok && lm.uv == 1 && Near(lm.scale, 1.0f) && !lm.lit_modulate,
			"ZERO / SRCCOLOR of a selected texture on set 1 without depth write: lightmap pass, scale 1");
		RelitPassStates dest = pass;
		dest.src_blend = 9;
		dest.dst_blend = 1;
		lm = Relit_Lightmap_Pass(dest);
		Check(lm.ok && Near(lm.scale, 1.0f), "DESTCOLOR / ZERO: lightmap pass, scale 1");
		RelitPassStates twice = pass;
		twice.src_blend = 9;
		twice.dst_blend = 3;
		lm = Relit_Lightmap_Pass(twice);
		Check(lm.ok && Near(lm.scale, 2.0f), "DESTCOLOR / SRCCOLOR (2x modulate): lightmap pass, scale 2");
		RelitPassStates arg2 = pass;
		arg2.op = 3;
		arg2.arg1 = 1;
		arg2.arg2 = 2;
		Check(Relit_Lightmap_Pass(arg2).ok, "SELECTARG2 of the texture: lightmap pass");
		RelitPassStates modulate = pass;
		modulate.op = 4;
		modulate.arg1 = 2;
		modulate.arg2 = 0;
		lm = Relit_Lightmap_Pass(modulate);
		Check(lm.ok && lm.lit_modulate, "lit texture x diffuse: lightmap pass x its own lit colour");
		RelitPassStates modulate_unlit = modulate;
		modulate_unlit.lighting = false;
		Check(!Relit_Lightmap_Pass(modulate_unlit).ok, "unlit texture x diffuse (vertex colours, unknown): none");
		RelitPassStates modulate_vertex = modulate;
		modulate_vertex.material_from_vertex = true;
		Check(!Relit_Lightmap_Pass(modulate_vertex).ok, "lit colour from the vertex colours: none");
		RelitPassStates additive = pass;
		additive.src_blend = 2;
		additive.dst_blend = 2;
		Check(!Relit_Lightmap_Pass(additive).ok, "additive (ONE / ONE): a glow, not a lightmap");
		RelitPassStates alpha_blend = pass;
		alpha_blend.src_blend = 5;
		alpha_blend.dst_blend = 6;
		Check(!Relit_Lightmap_Pass(alpha_blend).ok, "alpha blend: a decal, not a lightmap");
		RelitPassStates no_blend = pass;
		no_blend.blend = false;
		Check(!Relit_Lightmap_Pass(no_blend).ok, "not blended: a base pass, not a lightmap pass");
		RelitPassStates zwrite = pass;
		zwrite.zwrite = true;
		Check(!Relit_Lightmap_Pass(zwrite).ok, "writes depth: not a later pass");
		RelitPassStates no_texture = pass;
		no_texture.texture = false;
		Check(!Relit_Lightmap_Pass(no_texture).ok, "no texture: none");
		RelitPassStates pass_generated = pass;
		pass_generated.texcoord = 0x30000;
		Check(!Relit_Lightmap_Pass(pass_generated).ok, "generated coordinates (an environment map): none");
		RelitPassStates pass_transformed = pass;
		pass_transformed.transformed = true;
		Check(!Relit_Lightmap_Pass(pass_transformed).ok, "transformed coordinates: none");
		RelitPassStates pass_stage1 = pass;
		pass_stage1.op1 = 4;
		Check(!Relit_Lightmap_Pass(pass_stage1).ok, "a second stage in use: none");
		RelitPassStates pass_self_lit = pass;
		pass_self_lit.self_lit = true;
		Check(!Relit_Lightmap_Pass(pass_self_lit).ok, "self-lit texture: none");

		// The probe path's lightmap pass (no RT): what it multiplies the base pass with instead of the lightmap.
		{
			RelitProbePixel p = {};
			p.scene = { 0.9f, 0.1f, 0.5f };		// (not read: the pass does not know the base pass's colour)
			p.bake = { 0.4f, 0.5f, 0.3f };
			p.texture_saturation = 0.0f;
			p.sun = { 0.0f, 0.0f, 0.0f };
			p.sun_visible = 1.0f;
			p.probe = { 0.3f, 0.3f, 0.3f };
			p.tint = { 1.0f, 1.0f, 1.0f };
			p.gain = 1.0f;
			p.blend = 1.0f;
			p.prelit_shadow = 1.0f;
			RelitRgb f = Relit_Probe_Pass_Factor(p);
			Check(Near(f.r, 0.3f) && Near(f.g, 0.3f) && Near(f.b, 0.3f), "pass factor: the new light, not the lightmap");
			// Times an albedo it is what the one-draw path (PrelitMode 2) makes of the same wall.
			RelitProbePixel q = p;
			q.scene = { 0.6f * p.bake.r, 0.5f * p.bake.g, 0.4f * p.bake.b };
			q.texture_saturation = 1.0f;
			const RelitRgb one = Relit_Probe_Shade(q);
			Check(Near(one.r, 0.6f * f.r) && Near(one.g, 0.5f * f.g) && Near(one.b, 0.4f * f.b), "pass factor x albedo = the lightmapped draw's colour");
			p.blend = 0.0f;
			p.prelit_shadow = 0.5f;
			f = Relit_Probe_Pass_Factor(p);
			Check(Near(f.r, 0.2f) && Near(f.g, 0.25f) && Near(f.b, 0.15f), "blend 0: the lightmap with today's sun shadow");
			p.blend = 1.0f;
			p.probe = { 1.2f, 1.2f, 1.2f };
			f = Relit_Probe_Pass_Factor(p);
			Check(Near(f.r, 1.2f), "light above 1 brightens a mid-tone wall (knee at 0.8 / RELIT_PASS_ALBEDO)");
			p.probe = { 3.0f, 3.0f, 3.0f };
			f = Relit_Probe_Pass_Factor(p);
			Check(f.r < 3.0f && f.r > 1.6f, "strong light is rolled off as on a wall of albedo RELIT_PASS_ALBEDO");
		}

		// The lit material's colour the lightmap is multiplied with (no per-light diffuse): emissive + ambient terms, clamped.
		RelitRgb scale = Relit_Lit_Bake_Scale({ 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f }, { 1.0f, 1.0f, 1.0f }, { 0.0f, 0.0f, 0.0f });
		Check(Near(scale.r, 1.0f) && Near(scale.g, 1.0f) && Near(scale.b, 1.0f), "white emissive: bake scale 1");
		scale = Relit_Lit_Bake_Scale({ 0.0f, 0.0f, 0.0f }, { 0.5f, 0.25f, 1.0f }, { 0.5f, 1.0f, 1.0f }, { 0.25f, 0.25f, 0.5f });
		Check(Near(scale.r, 0.375f) && Near(scale.g, 0.5f) && Near(scale.b, 1.0f), "ambient: material ambient x (global + lights' ambient), clamped to 1");
		scale = Relit_Lit_Bake_Scale({ NAN, 0.0f, -1.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f }, { 0.0f, 0.0f, 0.0f });
		Check(Near(scale.r, 1.0f) && Near(scale.b, 1.0f), "NaN or black bake scale gives 1 (the lightmap alone)");
	}

	// Night tint (td night moonlight): the moon and sky of the new light take the bake's blue at night, in Relit world only.
	{
		RelitRgb tint = Relit_Night_Tint(true, true, nullptr);
		Check(Near(Relit_Luma(tint), 1.0f), "night tint keeps luminance");
		Check(tint.b > tint.g && tint.g > tint.r, "night tint is blue (moonlight)");
		Check(tint.b / tint.r > 1.3f, "night tint clearly blue: blue over red above 1.3");
		tint = Relit_Night_Tint(true, false, nullptr);
		Check(tint.r == 1.0f && tint.g == 1.0f && tint.b == 1.0f, "day: no tint");
		tint = Relit_Night_Tint(false, true, nullptr);
		Check(tint.r == 1.0f && tint.g == 1.0f && tint.b == 1.0f, "Relit world off: no tint");
		tint = Relit_Night_Tint(true, true, "1,1,2");
		Check(Near(Relit_Luma(tint), 1.0f) && Near(tint.b / tint.r, 2.0f) && Near(tint.g, tint.r), "env override r,g,b, normalised");
		tint = Relit_Night_Tint(true, false, "1,1,2");
		Check(tint.r == 1.0f && tint.b == 1.0f, "env override only at night");
		const RelitRgb fallback = Relit_Night_Tint(true, true, nullptr);
		for (const char *bad : { "abc", "1,1", "1,1,2,3", "1,x,2", "", "-1,1,1", "0,0,0", "nan,1,1" }) {
			tint = Relit_Night_Tint(true, true, bad);
			Check(Near(tint.r, fallback.r) && Near(tint.g, fallback.g) && Near(tint.b, fallback.b), "night tint garbage ignored");
		}
		tint = Relit_Night_Tint(true, true, " 1 , 1 , 1 ");
		Check(Near(tint.r, 1.0f) && Near(tint.g, 1.0f) && Near(tint.b, 1.0f), "night tint 1,1,1 with spaces: neutral");

		// Packing for the relight's push constant (rgb / 2 as unorm bytes r, g, b, a = 255 applies; 0 = untouched).
		Check(Relit_Pack_Night_Tint({ 1.0f, 1.0f, 1.0f }) == 0u, "neutral tint packs as 0 (shader leaves the light alone)");
		const uint32_t packed = Relit_Pack_Night_Tint(fallback);
		Check((packed >> 24) == 255u, "tint flag byte");
		const float r = float(packed & 0xFF) / 255.0f * 2.0f, b = float((packed >> 16) & 0xFF) / 255.0f * 2.0f;
		Check(std::fabs(r - fallback.r) < 0.005f && std::fabs(b - fallback.b) < 0.005f, "tint unpacks within a byte step");
		Check(((Relit_Pack_Night_Tint({ 9.0f, 0.5f, -1.0f }) >> 0) & 0xFF) == 255u && ((Relit_Pack_Night_Tint({ 9.0f, 0.5f, -1.0f }) >> 16) & 0xFF) == 0u,
			"tint packing clamps to 0..2");
	}

	// Sun-averted contrast at night (td rd_night_soldier_shade): in Relit world at night the moon is not the key light, so the
	// averted contrast (made against sunlit bounce) keeps only RELIT_NIGHT_AVERTED of its strength; the share rides in the
	// night push constant's flag byte (128 + share x 127, so the plain night tint with share 1 stays 255).
	{
		Check(Relit_Night_Averted(true, true, nullptr) == RELIT_NIGHT_AVERTED, "Relit world at night: the night share");
		Check(RELIT_NIGHT_AVERTED >= 0.0f && RELIT_NIGHT_AVERTED < 1.0f, "night share weakens the averted contrast");
		// Measured window (td-6760c0, rd_night_* unit contrast against off): share 0 left the tank at 0.89, 0.5 the soldier at 0.95.
		Check(RELIT_NIGHT_AVERTED >= 0.16f && RELIT_NIGHT_AVERTED <= 0.26f, "night share inside the window where soldier and tank both read");
		Check(Relit_Night_Averted(true, false, nullptr) == 1.0f, "day: full averted contrast");
		Check(Relit_Night_Averted(false, true, nullptr) == 1.0f, "Relit world off: full averted contrast (off renders as the parent)");
		Check(Near(Relit_Night_Averted(true, true, "0.5"), 0.5f), "env override at night");
		Check(Relit_Night_Averted(true, false, "0.5") == 1.0f, "env override only at night");
		Check(Near(Relit_Night_Averted(true, true, "7"), 1.0f) && Near(Relit_Night_Averted(true, true, "-1"), 0.0f), "env clamped to 0..1");
		for (const char *bad : { "abc", "", "nan", "0.5x" }) {
			Check(Relit_Night_Averted(true, true, bad) == RELIT_NIGHT_AVERTED, "night averted garbage ignored");
		}

		const RelitRgb tint = Relit_Night_Tint(true, true, nullptr);
		Check(Relit_Pack_Night_Tint(tint, 1.0f) == Relit_Pack_Night_Tint(tint), "share 1 packs as the plain tint");
		const uint32_t none = Relit_Pack_Night_Tint(tint, 0.0f);
		Check((none >> 24) == 128u, "share 0: flag byte 128 (still >= 0.5 unorm: the tint applies)");
		Check((none & 0xFFFFFFu) == (Relit_Pack_Night_Tint(tint) & 0xFFFFFFu), "share leaves the tint bytes alone");
		Check(std::fabs(Relit_Unpack_Night_Averted(Relit_Pack_Night_Tint(tint, 0.5f)) - 0.5f) < 0.005f, "share unpacks within a byte step");
		Check(Relit_Unpack_Night_Averted(none) == 0.0f && Relit_Unpack_Night_Averted(Relit_Pack_Night_Tint(tint)) == 1.0f, "share 0 and 1 exact");
		Check(Relit_Unpack_Night_Averted(0u) == 1.0f, "nothing packed (day, off): full averted contrast");
		Check(Relit_Pack_Night_Tint({ 1.0f, 1.0f, 1.0f }, 0.0f) != 0u, "neutral tint with a night share still packs (the shader must see the share)");
		Check((Relit_Pack_Night_Tint({ 1.0f, 1.0f, 1.0f }, 0.0f) & 0xFFFFFFu) == (128u | 128u << 8 | 128u << 16), "neutral tint packs as 1 per channel");
		Check(Near(Relit_Night_Averted_Scale(0.4f, 0.0f), 1.0f) && Near(Relit_Night_Averted_Scale(0.4f, 1.0f), 0.4f) &&
			Near(Relit_Night_Averted_Scale(0.4f, 0.5f), 0.7f), "averted scale weakened by the share: mix(1, scale, share)");
	}

	// Night outdoor light (RT relight, Relit world at night): the sky bounded by the pixel's own bake, the moon scaled.
	{
		Check(RELIT_NIGHT_SKY_BAKE > 0.0f, "night sky bound on by default");
		Check(RELIT_NIGHT_MOON > 0.0f && RELIT_NIGHT_MOON < 1.0f, "night moon below 1 (Field outdoors too bright at 1)");
		Check(Near(Relit_Night_Sky_Bake(nullptr), RELIT_NIGHT_SKY_BAKE) && Near(Relit_Night_Moon(nullptr), RELIT_NIGHT_MOON),
			"no env: the constants");
		Check(Near(Relit_Night_Sky_Bake("2.5"), 2.5f) && Near(Relit_Night_Sky_Bake("0"), 0.0f), "bound: env override, 0 = off");
		Check(Near(Relit_Night_Sky_Bake("-1"), 0.0f) && Near(Relit_Night_Sky_Bake("99"), RELIT_NIGHT_SKY_BAKE_MAX), "bound: env clamps");
		Check(Near(Relit_Night_Moon("0.8"), 0.8f), "moon: env override");
		Check(Near(Relit_Night_Moon("0"), RELIT_NIGHT_MOON_MIN) && Near(Relit_Night_Moon("99"), RELIT_NIGHT_MOON_MAX), "moon: env clamps");
		for (const char *bad : { "abc", "", "nan", "0.5x" }) {
			Check(Near(Relit_Night_Sky_Bake(bad), RELIT_NIGHT_SKY_BAKE) && Near(Relit_Night_Moon(bad), RELIT_NIGHT_MOON), "garbage ignored");
		}
		Check(Near(Relit_Night_Sky_Factor(0.1f, 0.4f, 1.0f), 0.25f), "dark bake: sky cut to bound x bake");
		Check(Near(Relit_Night_Sky_Factor(0.1f, 0.4f, 2.0f), 0.5f), "factor scales with the bound");
		Check(Near(Relit_Night_Sky_Factor(0.5f, 0.4f, 1.0f), 1.0f), "bake at or above the sky: untouched");
		Check(Near(Relit_Night_Sky_Factor(0.1f, 0.4f, 0.0f), 1.0f), "bound 0: off");
		Check(Near(Relit_Night_Sky_Factor(0.0f, 0.4f, 1.0f), 0.0f), "black bake: no sky");
		Check(Near(Relit_Night_Sky_Factor(0.1f, 0.0f, 1.0f), 1.0f), "black sky: factor 1");
		Check(Near(Relit_Night_Sky_Factor(NAN, 0.4f, 1.0f), 1.0f) && Near(Relit_Night_Sky_Factor(0.1f, 0.4f, NAN), 1.0f), "NaN: 1");
	}

	// Cast shadows by day (RT relight, Relit world by day): sun-facing ground under the sky whose sun ray is blocked keeps
	// RELIT_CAST_SHADE of its indirect light (islands_nod_ref: the silo's shadow on the grass).
	{
		Check(RELIT_CAST_SHADE > 0.0f && RELIT_CAST_SHADE < 1.0f, "cast shade on by default");
		// Measured (td-68a1c3): islands_nod_ref shade/sun 0.56 at 0.75, 0.72 at 1 against today's 0.61.
		Check(RELIT_CAST_SHADE >= 0.77f && RELIT_CAST_SHADE <= 0.85f, "cast shade inside the window that restores nod_ref's shadow");
		Check(Relit_Cast_Shade(false, false, nullptr) == 1.0f, "Relit world off: untouched (off renders as the parent)");
		Check(Relit_Cast_Shade(true, true, nullptr) == 1.0f, "night: untouched (the moon is not the key light)");
		Check(Near(Relit_Cast_Shade(true, false, nullptr), RELIT_CAST_SHADE), "day: the constant");
		Check(Near(Relit_Cast_Shade(true, false, "0.5"), 0.5f), "env override");
		Check(Relit_Cast_Shade(true, true, "0.5") == 1.0f && Relit_Cast_Shade(false, false, "0.5") == 1.0f, "env only by day in Relit world");
		Check(Near(Relit_Cast_Shade(true, false, "7"), 1.0f) && Near(Relit_Cast_Shade(true, false, "-1"), 0.0f), "env clamped to 0..1");
		for (const char *bad : { "abc", "", "nan", "0.5x" }) {
			Check(Near(Relit_Cast_Shade(true, false, bad), RELIT_CAST_SHADE), "cast shade garbage ignored");
		}
		// Relit_Cast_Shade_Scale(facing, open, sun visible, keep)
		Check(Near(Relit_Cast_Shade_Scale(0.5f, 1.0f, 0.0f, 0.6f), 0.6f), "facing the sun, open sky, shadowed: keep");
		Check(Near(Relit_Cast_Shade_Scale(0.5f, 1.0f, 1.0f, 0.6f), 1.0f), "in the sun: untouched");
		Check(Near(Relit_Cast_Shade_Scale(-0.5f, 1.0f, 0.0f, 0.6f), 1.0f), "turned away (the averted rule's case): untouched");
		Check(Near(Relit_Cast_Shade_Scale(0.5f, 0.0f, 0.0f, 0.6f), 1.0f), "no sky (interiors): untouched");
		Check(Near(Relit_Cast_Shade_Scale(0.5f, 0.5f, 0.0f, 0.6f), 1.0f), "half the sky (a wall, ground by a cliff): untouched");
		Check(Near(Relit_Cast_Shade_Scale(0.5f, 0.7f, 0.0f, 0.6f), 0.8f), "middle of the open-sky ramp: half the effect");
		Check(Near(Relit_Cast_Shade_Scale(0.5f, 0.9f, 0.0f, 0.6f), 0.6f), "open ground: full effect");
		Check(Near(Relit_Cast_Shade_Scale(0.0f, 1.0f, 0.0f, 0.6f), 1.0f), "grazing sun: untouched (no step at the terminator)");
		Check(Near(Relit_Cast_Shade_Scale(0.1f, 1.0f, 0.0f, 0.6f), 0.8f), "ramp in like the averted rule (smoothstep over 0..0.2)");
		Check(Near(Relit_Cast_Shade_Scale(0.5f, 1.0f, 0.0f, 1.0f), 1.0f), "keep 1: off");
		Check(Near(Relit_Cast_Shade_Scale(NAN, 1.0f, 0.0f, 0.6f), 1.0f) && Near(Relit_Cast_Shade_Scale(0.5f, NAN, 0.0f, 0.6f), 1.0f),
			"NaN: 1");
	}

	// Bounce ray length: a relight ray that hits nothing within it counts as open sky, so in Relit world it has to cross the largest
	// hall. C&C_Glacier_Flying's cave: 30 m let 91..99 % of the roof's rays out, 200 m at most 1 %.
	{
		Check(RELIT_BOUNCE_RANGE >= 200.0f, "bounce rays cross Glacier's cave");
		Check(Near(Relit_Bounce_Range(false, 30.0f, nullptr), 30.0f), "Relit world off: the indirect light's range");
		Check(Near(Relit_Bounce_Range(false, 30.0f, "100"), 30.0f), "bounce range env only in Relit world");
		Check(Near(Relit_Bounce_Range(true, 30.0f, nullptr), RELIT_BOUNCE_RANGE), "Relit world on: the constant");
		Check(Near(Relit_Bounce_Range(true, 30.0f, "30"), 30.0f), "bounce range env override");
		Check(Near(Relit_Bounce_Range(true, 30.0f, "0"), 1.0f) && Near(Relit_Bounce_Range(true, 30.0f, "1e9"), 10000.0f), "bounce range env clamped to 1..10000");
		for (const char *bad : { "abc", "", "nan", "30x" }) {
			Check(Near(Relit_Bounce_Range(true, 30.0f, bad), RELIT_BOUNCE_RANGE), "bounce range garbage ignored");
		}
	}

	// Level-light bake bound (rt_relight.comp mirrors Relit_Level_Light_Factor): the W3D level lights at a pixel send at most
	// RELIT_LEVEL_BAKE x its bake (luminance, bake floored at RELIT_BAKE_FLOOR). C&C_Field weapons factory: lamps 0.86x its dark bake.
	{
		Check(RELIT_LEVEL_BAKE > 0.0f, "level-light bound on by default");
		// Measured (td-770ed1): 0.5 brings int_wf_mct 1.76 -> 1.00 of today with every Field room at 0.95 or more; 0.3 drops
		// int_hon_mct to 0.87, 1 leaves the factory at 1.31.
		Check(RELIT_LEVEL_BAKE >= 0.4f && RELIT_LEVEL_BAKE <= 0.7f, "level-light bound inside the measured window");
		Check(Relit_Level_Bake(false, nullptr) == 0.0f, "Relit world off: no bound (off renders as the parent)");
		Check(Near(Relit_Level_Bake(true, nullptr), RELIT_LEVEL_BAKE), "Relit world on: the constant");
		Check(Near(Relit_Level_Bake(true, "1.5"), 1.5f), "env override");
		Check(Relit_Level_Bake(false, "1.5") == 0.0f, "env only in Relit world");
		Check(Near(Relit_Level_Bake(true, "0"), 0.0f), "env 0: none");
		Check(Near(Relit_Level_Bake(true, "99"), 16.0f) && Near(Relit_Level_Bake(true, "-1"), 0.0f), "env clamped to 0..16");
		for (const char *bad : { "abc", "", "nan", "1.5x" }) {
			Check(Near(Relit_Level_Bake(true, bad), RELIT_LEVEL_BAKE), "level bound garbage ignored");
		}
		// Relit_Level_Light_Factor(total, bake luma, bound): the factor on the level light.
		Check(Near(Relit_Level_Light_Factor(4.0f, 0.5f, 0.0f), 1.0f), "no bound: 1");
		Check(Near(Relit_Level_Light_Factor(0.2f, 0.5f, 0.5f), 1.0f), "under the bound: 1");
		Check(Near(Relit_Level_Light_Factor(0.25f, 0.5f, 0.5f), 1.0f), "at the bound: 1");
		Check(Near(Relit_Level_Light_Factor(1.0f, 0.5f, 0.5f), 0.25f), "over: brought to bound x bake");
		Check(Near(Relit_Level_Light_Factor(0.0f, 0.5f, 0.5f), 1.0f), "no light: 1");
		Check(Near(Relit_Level_Light_Factor(1.0f, 0.0f, 0.5f), RELIT_BAKE_FLOOR * 0.5f), "black bake: floored");
		Check(Near(Relit_Level_Light_Factor(NAN, 0.5f, 0.5f), 1.0f) && Near(Relit_Level_Light_Factor(INFINITY, 0.5f, 0.5f), 1.0f) &&
			Near(Relit_Level_Light_Factor(1.0f, NAN, 0.5f), 1.0f) && Near(Relit_Level_Light_Factor(1.0f, 0.5f, NAN), 1.0f), "non-finite: 1");
	}

	// Lightmap fill (rt_relight_apply.comp mirrors Relit_Lightmap_Fill): a lightmapped pixel's new light is raised to its bake where
	// it is darker, up to the cap (luminance).
	{
		Check(RELIT_LIGHTMAP_FILL > 0.0f && RELIT_LIGHTMAP_FILL <= 1.0f, "lightmap fill on by default");
		Check(Relit_Lightmap_Fill_Cap(false, false, nullptr) == 0.0f && Relit_Lightmap_Fill_Cap(false, false, "1") == 0.0f, "Relit world off: no fill");
		Check(Near(Relit_Lightmap_Fill_Cap(true, false, nullptr), RELIT_LIGHTMAP_FILL), "Relit world on: the constant");
		Check(Near(Relit_Lightmap_Fill_Cap(true, false, "0.2"), 0.2f) && Relit_Lightmap_Fill_Cap(true, false, "0") == 0.0f, "fill override");
		Check(Near(Relit_Lightmap_Fill_Cap(true, false, "9"), 4.0f) && Relit_Lightmap_Fill_Cap(true, false, "-1") == 0.0f, "fill override clamped to 0..4");
		Check(Near(Relit_Lightmap_Fill_Cap(true, true, nullptr), RELIT_LIGHTMAP_FILL_NIGHT) && RELIT_LIGHTMAP_FILL_NIGHT > RELIT_LIGHTMAP_FILL, "a higher cap at night");
		Check(Near(Relit_Lightmap_Fill_Cap(true, true, "0.2"), 0.2f) && Relit_Lightmap_Fill_Cap(false, true, nullptr) == 0.0f, "night: override and off");
		Check(Near(Relit_Lightmap_Fill_Cap(true, false, "0.2x"), RELIT_LIGHTMAP_FILL), "fill garbage ignored");

		const RelitRgb dim = { 0.05f, 0.05f, 0.05f };
		const RelitRgb pool = Relit_Lightmap_Fill(dim, { 0.2f, 0.2f, 0.2f }, 0.4f);
		Check(std::fabs(Relit_Luma(pool) - 0.2f * RELIT_LIGHTMAP_FILL_SHARE) < 1e-5f, "a dim pool comes back at its bake");
		const RelitRgb shadow = Relit_Lightmap_Fill(dim, { 0.9f, 0.9f, 0.9f }, 0.4f);
		Check(std::fabs(Relit_Luma(shadow) - 0.4f) < 1e-5f, "a shadow on a bright bake is filled to the cap only");
		const RelitRgb bright = Relit_Lightmap_Fill({ 0.5f, 0.4f, 0.3f }, { 0.2f, 0.2f, 0.2f }, 0.4f);
		Check(bright.r == 0.5f && bright.g == 0.4f && bright.b == 0.3f, "light above the bake is kept");
		const RelitRgb none = Relit_Lightmap_Fill(dim, { 0.9f, 0.9f, 0.9f }, 0.0f);
		Check(none.r == dim.r && none.g == dim.g && none.b == dim.b, "cap 0: none");
		const RelitRgb blue = Relit_Lightmap_Fill({ 0.0f, 0.0f, 0.0f }, { 0.1f, 0.2f, 0.4f }, 1.0f);
		Check(std::fabs(blue.r - 0.1f * RELIT_LIGHTMAP_FILL_SHARE) < 1e-5f && std::fabs(blue.b - 0.4f * RELIT_LIGHTMAP_FILL_SHARE) < 1e-5f, "the fill has the bake's colour");
		Check(Relit_Lightmap_Fill(dim, { 0.0f, 0.0f, 0.0f }, 0.4f).r == dim.r, "black bake: none");
		Check(Relit_Lightmap_Fill(dim, { NAN, 0.2f, 0.2f }, 0.4f).r == dim.r && Relit_Lightmap_Fill(dim, { INFINITY, 0.2f, 0.2f }, 0.4f).r == dim.r,
			"non-finite bake: none");

		// The baked image's alpha marks lightmapped pixels, detail and saturation as without the mark.
		for (float detail : { 0.0f, 1.0f, 2.0f }) {
			for (float saturation : { 0.0f, 1.0f }) {
				const float packed = Relit_Pack_Detail(detail, saturation, true);
				float d = 0.0f, s = 0.0f, d0 = 0.0f, s0 = 0.0f;
				bool lightmapped = false, plain = true;
				Relit_Unpack_Detail(packed, d, s, lightmapped);
				Relit_Unpack_Detail(Relit_Pack_Detail(detail, saturation), d0, s0, plain);
				Check(packed < 0.0f && packed >= -2048.0f && packed == std::floor(packed), "marked: an integer for a half float");
				Check(lightmapped && !plain && d == d0 && s == s0, "the mark survives the packing and changes nothing else");
			}
		}
	}

	// Non-RT probe shading of a prelit pixel (plan Task 9, ffp.frag mirrors Relit_Probe_Shade): light = (sun x N.L x the
	// shadow map's visibility + probe irradiance) x tint x gain, the albedo recovered as in the RT path, mixed with today's
	// colour (scene x the prelit shadow factor) by the blend.
	{
		RelitProbePixel p = {};
		p.scene = { 0.25f, 0.25f, 0.25f };	// grey texture 0.5 x bake 0.5
		p.bake = { 0.5f, 0.5f, 0.5f };
		p.texture_saturation = 0.0f;
		p.sun = { 1.0f, 1.0f, 1.0f };
		p.n_dot_l = 1.0f;
		p.sun_visible = 1.0f;
		p.probe = { 0.2f, 0.2f, 0.2f };
		p.tint = { 1.0f, 1.0f, 1.0f };
		p.gain = 1.0f;
		p.blend = 1.0f;
		p.prelit_shadow = 0.7f;
		const RelitRgb lit = Relit_Probe_Shade(p);
		Check(std::fabs(lit.r - 0.6f) < 1e-5f && std::fabs(lit.b - 0.6f) < 1e-5f, "probe shade: albedo 0.5 x (sun 1 + probe 0.2)");
		RelitProbePixel shaded = p;
		shaded.sun_visible = 0.0f;
		Check(std::fabs(Relit_Probe_Shade(shaded).g - 0.1f) < 1e-5f, "probe shade: in the shadow only the probe light");
		RelitProbePixel averted = p;
		averted.n_dot_l = -0.5f;
		Check(std::fabs(Relit_Probe_Shade(averted).g - 0.1f) < 1e-5f, "probe shade: a face turned from the sun gets no sun");
		RelitProbePixel other_shadow = p;
		other_shadow.prelit_shadow = 0.3f;
		Check(std::fabs(Relit_Probe_Shade(other_shadow).r - lit.r) < 1e-7f, "probe shade: the prelit shadow share does not touch the relit colour");
		RelitProbePixel off = p;
		off.blend = 0.0f;
		const RelitRgb today = Relit_Probe_Shade(off);
		Check(std::fabs(today.r - 0.25f * 0.7f) < 1e-7f && std::fabs(today.g - 0.25f * 0.7f) < 1e-7f, "probe shade: blend 0 is today's colour x the prelit shadow");
		RelitProbePixel half = p;
		half.blend = 0.5f;
		Check(std::fabs(Relit_Probe_Shade(half).r - 0.5f * (0.6f + 0.175f)) < 1e-5f, "probe shade: blend mixes the two colours");
		RelitProbePixel gained = p;
		gained.gain = 1.25f;
		Check(std::fabs(Relit_Probe_Shade(gained).r - 0.75f) < 1e-5f, "probe shade: gain scales the light (below the knee)");
		// Roll-off of brightened pixels as in the RT relight (rt_relight_finish.glsl, td-a4e495): above max(today's brightness,
		// the knee mixed from 0.5 to RELIT_KNEE by the blend) the added brightness approaches knee + 0.35.
		RelitProbePixel bright = p;
		bright.gain = 2.0f;		// 1.2 unrolled
		const float rolled = RELIT_KNEE + 0.35f * (1.0f - std::exp(-(1.2f - RELIT_KNEE) / 0.35f));
		const RelitRgb knee_lit = Relit_Probe_Shade(bright);
		Check(std::fabs(knee_lit.r - rolled) < 1e-5f && std::fabs(knee_lit.b - rolled) < 1e-5f, "probe shade: brightened pixel rolled off above the knee");
		Check(knee_lit.r < RELIT_KNEE + 0.35f, "probe shade: roll-off stays below knee + 0.35");
		Check(std::fabs(Relit_Knee_Rolloff({ 0.3f, 0.3f, 0.3f }, { 0.6f, 0.6f, 0.6f }, RELIT_KNEE).g - 0.6f) < 1e-7f, "knee: below the knee untouched");
		const RelitRgb kept = Relit_Knee_Rolloff({ 1.0f, 1.0f, 1.0f }, { 0.9f, 0.9f, 0.9f }, RELIT_KNEE);
		Check(std::fabs(kept.r - 0.9f) < 1e-7f, "knee: a pixel darker than today's bright one is not rolled off");
		const RelitRgb above_today = Relit_Knee_Rolloff({ 1.0f, 1.0f, 1.0f }, { 1.5f, 1.5f, 1.5f }, RELIT_KNEE);
		Check(std::fabs(above_today.r - (1.0f + 0.35f * (1.0f - std::exp(-0.5f / 0.35f)))) < 1e-5f, "knee: starts at today's brightness when that is higher");
		const RelitRgb hue = Relit_Knee_Rolloff({ 0.1f, 0.1f, 0.1f }, { 2.0f, 1.0f, 0.5f }, RELIT_KNEE);
		Check(std::fabs(hue.r / hue.g - 2.0f) < 1e-5f && std::fabs(hue.g / hue.b - 2.0f) < 1e-5f, "knee: keeps the hue (scales all channels)");
		const RelitRgb nan_safe = Relit_Knee_Rolloff({ std::nanf(""), 0.1f, 0.1f }, { std::nanf(""), 2.0f, 2.0f }, RELIT_KNEE);
		Check(std::isfinite(nan_safe.r) && nan_safe.r == 0.0f && std::isfinite(nan_safe.g) && Relit_Luma(nan_safe) <= RELIT_KNEE + 0.35f, "knee: NaN counts as 0, brightness rolled off");
		RelitProbePixel bright_half = bright;
		bright_half.blend = 0.0f;
		Check(std::fabs(Relit_Probe_Shade(bright_half).r - 0.25f * 0.7f) < 1e-7f, "probe shade: blend 0 untouched by the roll-off");
		RelitProbePixel night = p;
		night.tint = { 0.8f, 1.0f, 1.5f };
		const RelitRgb blue = Relit_Probe_Shade(night);
		Check(std::fabs(blue.r - 0.5f * (0.8f + 0.2f)) < 1e-5f && std::fabs(blue.b - 0.5f * (1.5f + 0.2f)) < 1e-5f,
			"probe shade: night tint on the moon only, the probe light keeps the bake's colour (its sky was tinted in the bake)");
		RelitProbePixel night_shade = shaded;	// no moon: the probe light alone, untinted (lamps stay warm, as on RT)
		night_shade.tint = { 0.8f, 1.0f, 1.5f };
		const RelitRgb probe_only = Relit_Probe_Shade(night_shade);
		Check(std::fabs(probe_only.r - 0.1f) < 1e-5f && std::fabs(probe_only.b - 0.1f) < 1e-5f, "probe shade: night tint leaves the probe light alone");
		// The bake's sky (Combat/lightprobebake.cpp): at night the level's ambient takes the night tint, so the probes' sky
		// share turns blue and their level lights and glowing surfaces keep their colour.
		const RelitRgb ambient = { 0.2f, 0.3f, 0.4f };
		const RelitRgb night_tint = Relit_Night_Tint(true, true, nullptr);
		const RelitRgb night_sky = Relit_Probe_Bake_Sky(ambient, true, nullptr);
		Check(Near(night_sky.r, 0.2f * night_tint.r) && Near(night_sky.g, 0.3f * night_tint.g) && Near(night_sky.b, 0.4f * night_tint.b),
			"bake sky: night tints the ambient");
		const RelitRgb day_sky = Relit_Probe_Bake_Sky(ambient, false, "1,1,2");
		Check(day_sky.r == 0.2f && day_sky.g == 0.3f && day_sky.b == 0.4f, "bake sky: by day the ambient as it is");
		const RelitRgb env_sky = Relit_Probe_Bake_Sky({ 1.0f, 1.0f, 1.0f }, true, "1,1,2");
		Check(Near(env_sky.b / env_sky.r, 2.0f), "bake sky: OPENW3D_RELIT_NIGHT_TINT applies");
		// Night on the probe path (td night readability): the probe light at most RELIT_NIGHT_PROBE_BAKE x the pixel's bake
		// (luminance), the direct moon times the moon strength; by day (bound 0, moon 1) nothing changes.
		Check(p.moon == 1.0f && p.probe_bound == 0.0f, "probe shade: no moon scale and no bound unless set");
		RelitProbePixel bounded = shaded;	// probe 0.2 in the shadow, bake 0.5
		bounded.probe = { 0.8f, 0.8f, 0.8f };
		bounded.probe_bound = 1.0f;
		Check(std::fabs(Relit_Probe_Shade(bounded).g - 0.25f) < 1e-5f, "probe shade: night bound keeps the probe light at the bake (albedo 0.5 x 0.5)");
		bounded.probe = { 0.2f, 0.2f, 0.2f };
		Check(std::fabs(Relit_Probe_Shade(bounded).g - 0.1f) < 1e-5f, "probe shade: probe light below the bound untouched");
		bounded.probe = { 0.8f, 0.8f, 0.8f };
		bounded.probe_bound = 0.5f;
		Check(std::fabs(Relit_Probe_Shade(bounded).g - 0.125f) < 1e-5f, "probe shade: the bound scales the cap");
		RelitProbePixel moonlit = p;
		moonlit.moon = 0.5f;
		Check(std::fabs(Relit_Probe_Shade(moonlit).r - 0.5f * (0.5f + 0.2f)) < 1e-5f, "probe shade: the moon strength scales the direct term only");
		// The night bake already holds the moonlight: what the direct moon brings unshadowed is taken off the probe term, down
		// to probe_keep of it, so a moonlit face stays at the bake and a moon shadow is darker.
		RelitProbePixel share = p;
		share.moon = 0.25f;
		share.probe = { 0.5f, 0.5f, 0.5f };
		share.sun = { 0.8f, 0.8f, 0.8f };
		share.n_dot_l = 1.0f;		// the moon brings 0.2 of the bake's 0.5
		share.sun_visible = 1.0f;
		Check(share.probe_keep == 1.0f && Near(Relit_Probe_Light(share).g, 0.7f), "moon share: nothing taken off unless set");
		share.probe_keep = 0.5f;
		Check(Near(Relit_Probe_Light(share).g, 0.5f), "moon share: a moonlit face keeps the bake's brightness");
		share.sun_visible = 0.0f;
		Check(Near(Relit_Probe_Light(share).g, 0.5f), "moon share: under a roof (no moonlight in the bake) nothing is taken off");
		share.sun_blocked = 1.0f;
		Check(Near(Relit_Probe_Light(share).g, 0.3f), "moon share: the moon's shadow outdoors loses the moonlight in the bake");
		share.sun_visible = 0.5f;
		share.sun_blocked = 0.5f;
		Check(Near(Relit_Probe_Light(share).g, 0.4f), "moon share: half in the shadow, half of the moon left");
		share.sun_visible = 1.0f;
		Check(Near(Relit_Probe_Light(share).g, 0.5f), "moon share: never more than the whole moon taken off");
		share.sun_visible = 0.0f;
		share.sun_blocked = std::nanf("");
		Check(Near(Relit_Probe_Light(share).g, 0.5f), "moon share: non-finite blocked counts as 0");
		share.sun_blocked = 1.0f;
		share.probe_keep = 0.8f;
		Check(Near(Relit_Probe_Light(share).g, 0.4f), "moon share: at least probe_keep of the probe light stays");
		share.n_dot_l = -0.5f;
		Check(Near(Relit_Probe_Light(share).g, 0.5f), "moon share: a face turned away from the moon loses nothing");
		share.n_dot_l = 1.0f;
		share.probe = { 0.0f, 0.0f, 0.0f };
		Check(Near(Relit_Probe_Light(share).g, 0.0f), "moon share: no probe light stays finite");
		share.probe_keep = std::nanf("");
		share.probe = { 0.5f, 0.5f, 0.5f };
		Check(Near(Relit_Probe_Light(share).g, 0.5f), "moon share: non-finite keep counts as 1");
		Check(RELIT_NIGHT_PROBE_KEEP > 0.0f && RELIT_NIGHT_PROBE_KEEP < 1.0f, "moon share: on by default, shade not black");
		Check(Near(Relit_Night_Probe_Keep(nullptr), RELIT_NIGHT_PROBE_KEEP) && Near(Relit_Night_Probe_Keep("0.8"), 0.8f) &&
			Near(Relit_Night_Probe_Keep("-1"), 0.0f) && Near(Relit_Night_Probe_Keep("9"), 1.0f) && Near(Relit_Night_Probe_Keep("x"), RELIT_NIGHT_PROBE_KEEP),
			"moon share: env override, clamps to 0..1, garbage ignored");
		Check(RELIT_NIGHT_PROBE_MOON > 0.0f && RELIT_NIGHT_PROBE_MOON <= RELIT_NIGHT_MOON, "probe moon: on, not above the RT relight's");
		Check(Near(Relit_Night_Probe_Moon(nullptr), RELIT_NIGHT_PROBE_MOON) && Near(Relit_Night_Probe_Moon("0.8"), 0.8f) &&
			Near(Relit_Night_Probe_Moon("0"), 0.0f) && Near(Relit_Night_Probe_Moon("-1"), 0.0f) &&
			Near(Relit_Night_Probe_Moon("99"), RELIT_NIGHT_MOON_MAX) && Near(Relit_Night_Probe_Moon("abc"), RELIT_NIGHT_PROBE_MOON),
			"probe moon: env override, 0 = none, clamps, garbage ignored");
		RelitProbePixel lamp = p;	// a lamp pool: bake 0.5 above the sky the probe brings, sun term not bounded
		lamp.probe_bound = 1.0f;
		Check(std::fabs(Relit_Probe_Shade(lamp).r - lit.r) < 1e-6f, "probe shade: sun term and probe below the bake untouched by the bound");
		RelitProbePixel floored = shaded;	// probe 0.2 in the shadow, bake 0.5: a lamp pool the probes miss
		floored.probe_floor = 0.8f;
		Check(std::fabs(Relit_Probe_Shade(floored).g - 0.5f * 0.4f) < 1e-5f, "probe shade: night floor lifts the probe light to floor x bake");
		floored.probe = { 0.0f, 0.0f, 0.0f };
		floored.bake = { 0.5f, 0.25f, 0.5f };
		floored.scene = { 0.25f, 0.125f, 0.25f };
		const RelitRgb lamp_fill = Relit_Probe_Shade(floored);
		Check(std::isfinite(lamp_fill.r) && std::fabs(lamp_fill.g / lamp_fill.r - 0.5f) < 1e-4f, "probe shade: no probe light: the floor fills in the bake's colour");
		floored = shaded;
		floored.probe = { 0.0f, 0.0f, 0.0f };
		floored.probe_floor = 1.0f;
		floored.tint = { 0.5f, 1.0f, 2.0f };
		const RelitRgb warm = Relit_Probe_Shade(floored);
		Check(std::fabs(warm.r - 0.25f) < 1e-5f && std::fabs(warm.b - 0.25f) < 1e-5f, "probe shade: the fill is the bake's lamp light, not tinted");
		floored = shaded;
		floored.probe_floor = 0.2f;
		Check(std::fabs(Relit_Probe_Shade(floored).g - 0.1f) < 1e-5f, "probe shade: probe light above the floor untouched");
		Check(p.probe_floor == 0.0f, "probe shade: no floor unless set");
		Check(Near(Relit_Night_Probe_Floor(nullptr), RELIT_NIGHT_PROBE_FLOOR) && Near(Relit_Night_Probe_Floor("0.5"), 0.5f) &&
			Near(Relit_Night_Probe_Floor("-1"), 0.0f) && Near(Relit_Night_Probe_Floor("9"), 1.0f) && Near(Relit_Night_Probe_Floor("x"), RELIT_NIGHT_PROBE_FLOOR),
			"night probe floor: env override, clamps to 0..1, garbage ignored");
		Check(RELIT_NIGHT_PROBE_FLOOR <= RELIT_NIGHT_PROBE_BAKE, "night probe floor not above the bound");
		Check(RELIT_NIGHT_PROBE_BAKE > 0.0f, "night probe bound on by default");
		Check(Near(Relit_Night_Probe_Bake(nullptr), RELIT_NIGHT_PROBE_BAKE) && Near(Relit_Night_Probe_Bake("0"), 0.0f) &&
			Near(Relit_Night_Probe_Bake("1.5"), 1.5f) && Near(Relit_Night_Probe_Bake("-2"), 0.0f) &&
			Near(Relit_Night_Probe_Bake("99"), RELIT_NIGHT_SKY_BAKE_MAX) && Near(Relit_Night_Probe_Bake("abc"), RELIT_NIGHT_PROBE_BAKE),
			"night probe bound: env override, 0 = off, clamps, garbage ignored");
		// Rooms by day: bound and floor count only where the probes see no sky.
		Check(Relit_Room_Share(0.0f) == 1.0f && Relit_Room_Share(RELIT_ROOM_OPEN_LOW) == 1.0f && Relit_Room_Share(RELIT_ROOM_OPEN_HIGH) == 0.0f &&
			Relit_Room_Share(0.5f) == 0.0f && Relit_Room_Share(std::nanf("")) == 0.0f, "room share: 1 in a closed room, 0 outdoors, NaN is outdoors");
		Check(Near(Relit_Room_Share(0.5f * (RELIT_ROOM_OPEN_LOW + RELIT_ROOM_OPEN_HIGH)), 0.5f), "room share: smooth between");
		RelitProbePixel room = shaded;	// bake 0.5, in the shadow
		room.probe = { 0.9f, 0.9f, 0.9f };
		room.probe_bound = 1.0f;
		room.probe_floor = 0.8f;
		room.rooms_only = true;
		room.open = 0.0f;
		Check(std::fabs(Relit_Probe_Shade(room).g - 0.25f) < 1e-5f, "room by day: probe light bounded by the bake");
		room.open = 0.4f;
		Check(std::fabs(Relit_Probe_Shade(room).g - 0.45f) < 1e-5f, "outdoors by day: no bound");
		room.probe = { 0.1f, 0.1f, 0.1f };
		Check(std::fabs(Relit_Probe_Shade(room).g - 0.05f) < 1e-5f, "outdoors by day: no floor");
		room.open = 0.0f;
		Check(std::fabs(Relit_Probe_Shade(room).g - 0.2f) < 1e-5f, "room by day: the floor fills what the probes miss");
		room.rooms_only = false;
		room.open = 0.4f;
		Check(std::fabs(Relit_Probe_Shade(room).g - 0.2f) < 1e-5f, "night: bound and floor everywhere, open or not");
		Check(RELIT_ROOM_PROBE_FLOOR >= 0.8f && RELIT_ROOM_PROBE_FLOOR <= RELIT_ROOM_PROBE_BAKE, "room floor: the spec's 80 %, not above the bound");
		Check(Near(Relit_Room_Probe_Bake(nullptr), RELIT_ROOM_PROBE_BAKE) && Relit_Room_Probe_Bake("0") == 0.0f && Near(Relit_Room_Probe_Bake("1.5"), 1.5f) &&
			Near(Relit_Room_Probe_Bake("x"), RELIT_ROOM_PROBE_BAKE) && Near(Relit_Room_Probe_Floor(nullptr), RELIT_ROOM_PROBE_FLOOR) &&
			Near(Relit_Room_Probe_Floor("0.5"), 0.5f) && Near(Relit_Room_Probe_Floor("7"), 1.0f), "room bound and floor: env overrides, clamps, garbage ignored");
		RelitProbePixel green_bake = p;
		green_bake.scene = { 0.1f, 0.25f, 0.1f };		// grey 0.5 under a green bake (0.2, 0.5, 0.2)
		green_bake.bake = { 0.2f, 0.5f, 0.2f };
		const RelitRgb neutral = Relit_Probe_Shade(green_bake);
		Check(std::fabs(neutral.r - neutral.g) < 1e-5f && std::fabs(neutral.g - 0.6f) < 1e-5f, "probe shade: the bake's green is divided out");
		RelitProbePixel broken = p;
		broken.probe = { std::nanf(""), 0.2f, 0.2f };
		broken.sun_visible = std::nanf("");
		broken.gain = std::nanf("");
		const RelitRgb safe = Relit_Probe_Shade(broken);
		Check(std::isfinite(safe.r) && std::isfinite(safe.g) && std::isfinite(safe.b), "probe shade: NaN inputs stay finite");
		RelitProbePixel black = p;
		black.bake = { 0.0f, 0.0f, 0.0f };
		black.scene = { 0.0f, 0.0f, 0.0f };
		const RelitRgb dark = Relit_Probe_Shade(black);
		Check(std::isfinite(dark.r) && dark.r >= 0.0f && dark.r <= 1e-6f, "probe shade: black bake and scene stay black, no NaN");
	}

	// OPENW3D_RELIT_DEBUG, for the RT relight and the probe path alike: Relit_Debug_View.
	Check(Relit_Debug_View(nullptr) == 0 && Relit_Debug_View("") == 0 && Relit_Debug_View("on") == 0, "debug view: none without a number");
	Check(Relit_Debug_View("1") == 1 && Relit_Debug_View("2") == 2 && Relit_Debug_View("3") == 3, "debug view: 1 to 3");
	Check(Relit_Debug_View("-1") == 0 && Relit_Debug_View("7") == 3, "debug view: clamped");

	// The later light pass (glowing surfaces, flashes) under the relight's debug views: Relit_Debug_Glow.
	{
		Check(Relit_Debug_Glow(true, 0, 0) == RelitDebugGlow::NORMAL, "debug glow: no debug view, as always");
		Check(Relit_Debug_Glow(true, 2, 0) == RelitDebugGlow::LIGHT, "debug glow: the new light shows the glowing surfaces' light");
		Check(Relit_Debug_Glow(true, 1, 0) == RelitDebugGlow::NONE && Relit_Debug_Glow(true, 3, 0) == RelitDebugGlow::NONE,
			"debug glow: nothing over the albedo and the bake");
		Check(Relit_Debug_Glow(false, 2, 0) == RelitDebugGlow::NORMAL, "debug glow: OPENW3D_RELIT_DEBUG without Relit world is no view");
		Check(Relit_Debug_Glow(false, 0, 1) == RelitDebugGlow::LIGHT, "debug glow: OPENW3D_RT_RELIGHT_DEBUG=1 is the new light");
		for (int view = 2; view <= 4; ++view) {
			Check(Relit_Debug_Glow(false, 0, view) == RelitDebugGlow::NONE && Relit_Debug_Glow(true, 0, view) == RelitDebugGlow::NONE,
				"debug glow: nothing over the ratio, the bake and the detail");
		}
		Check(Relit_Debug_Glow(true, 3, 1) == RelitDebugGlow::NONE, "debug glow: the Relit world view wins, as in rt_relight_apply.comp");
	}

	if (Failures == 0) {
		std::cout << "RelitWorldTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
