// Glass reflection (vk_glass.h): the sky reflected in glass texels of the generated material maps, its Fresnel rise, the
// sun's glint, when it is active; and the glass column of materials.txt (hdmaterial_line.h).

#include "vk_glass.h"
#include "hdmaterial_line.h"

#include <cmath>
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

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Active only with materials on, the glass option on and glass in the picture.
	Check(Glass_Active(true, true, 0.02f), "an atlas with windows gets it");
	Check(!Glass_Active(false, true, 0.02f), "materials off: none");
	Check(!Glass_Active(true, false, 0.02f), "OPENW3D_GLASS=0: none");
	Check(!Glass_Active(true, true, 0.0f), "no glass (older maps without the column read 0): none");

	// Schlick Fresnel with the dielectric F0: 4 % head on, all of it at grazing view, rising in between.
	Check(Near(Glass_Fresnel(1.0f), GLASS_F0), "head on: F0");
	Check(Near(Glass_Fresnel(0.0f), 1.0f), "grazing: everything");
	Check(Glass_Fresnel(0.3f) > Glass_Fresnel(0.6f) && Glass_Fresnel(0.6f) > Glass_Fresnel(0.9f), "rises towards grazing");

	// The sky in it: the horizon colour level, the zenith colour straight up, the ground below the horizon darker.
	const float horizon = 0.6f, zenith = 0.3f;
	Check(Near(Glass_Sky(0.0f, horizon, zenith), horizon), "level: the horizon");
	Check(Near(Glass_Sky(1.0f, horizon, zenith), zenith), "up: the zenith");
	Check(Glass_Sky(0.25f, horizon, zenith) < horizon && Glass_Sky(0.25f, horizon, zenith) > zenith, "between: a blend");
	Check(Near(Glass_Sky(-1.0f, horizon, zenith), horizon * GLASS_GROUND), "down: the darker ground");
	Check(Glass_Sky(-0.1f, horizon, zenith) < horizon && Glass_Sky(-0.1f, horizon, zenith) > horizon * GLASS_GROUND,
		"just below the horizon: fading into the ground");

	// Clearly visible (user decision 2026-12-25): head on, a bright sky adds a visible share over a black window; at
	// grazing the reflection dominates, never more than the cap.
	const float head_on = Glass_Reflection(1.0f, 0.0f, 1.0f, 0.7f, 1.0f, 1.0f);
	Check(head_on > 0.05f, "head on: visible over black glass");
	Check(Glass_Reflection(0.2f, 0.0f, 1.0f, 0.7f, 1.0f, 1.0f) > 3.0f * head_on, "grazing: much more");
	Check(Glass_Reflection(0.0f, 0.0f, 1.0f, 2.0f, 1.0f, 1.0f) <= GLASS_MAX_ADDED, "capped");
	Check(Glass_Reflection(0.5f, 0.6f, 1.0f, 0.7f, 1.0f, 1.0f) < Glass_Reflection(0.5f, 0.05f, 1.0f, 0.7f, 1.0f, 1.0f),
		"rough glass reflects less sharply");
	Check(Near(Glass_Reflection(0.5f, 0.05f, 0.0f, 0.7f, 1.0f, 1.0f), 0.0f), "glass flag 0 (paint): nothing");
	Check(Glass_Reflection(0.5f, 0.05f, 1.0f, 0.7f, 0.3f, 1.0f) < Glass_Reflection(0.5f, 0.05f, 1.0f, 0.7f, 1.0f, 1.0f),
		"a dim place (indoors, baked dark) reflects less of the sky");

	// What shows through: the rest after the reflection (energy kept).
	Check(Near(Glass_Transmit(1.0f, 1.0f), 1.0f - GLASS_F0), "head on: nearly all of the picture");
	Check(Near(Glass_Transmit(0.0f, 1.0f), 0.0f), "grazing: none");
	Check(Near(Glass_Transmit(0.0f, 0.0f), 1.0f), "not glass: unchanged");

	// The sun's glint: a sharp, bright spot where the mirror direction meets the sun, nothing away from it.
	Check(Glass_Glint(1.0f, 0.7f, 0.7f, 0.05f) > 1.0f, "mirror direction: a bright glint");
	Check(Glass_Glint(1.0f, 0.7f, 0.7f, 0.05f) <= GLASS_MAX_GLINT, "glint capped");
	Check(Glass_Glint(0.95f, 0.7f, 0.7f, 0.05f) < 0.05f, "off the mirror direction: nothing");
	Check(Near(Glass_Glint(1.0f, 0.0f, 0.7f, 0.05f), 0.0f), "sun behind the glass: nothing");

	// RT reflections per texel (rt_reflect.comp): the reflection pass traces the glass texels when RT reflections and the
	// glossy material pass are on and the draw has glass; the raster block then leaves the sky to it.
	Check(Glass_Rt_Traced(true, true, true, false), "RT reflections, glossy pass, glass, no alpha test: traced");
	Check(!Glass_Rt_Traced(false, true, true, false), "RT reflections off: the raster sky");
	Check(!Glass_Rt_Traced(true, false, true, false), "OPENW3D_RT_GLOSSY=0: the raster sky");
	Check(!Glass_Rt_Traced(true, true, false, false), "no glass in the draw: nothing traced");
	Check(!Glass_Rt_Traced(true, true, true, true), "alpha-tested draw (not glossy in the scene): the raster sky");

	// The traced term: the sky (a miss) brightened as in the raster block, so a miss matches what the raster gave; a hit
	// (a building, a vehicle, the ground) brightened less (it is a lit surface, not the sky), still visible over black glass.
	const float sky_raster = Glass_Reflection(1.0f, 0.05f, 1.0f, 0.6f, 1.0f, 1.0f);
	Check(Near(Glass_Rt_Reflection(1.0f, 0.05f, 1.0f, 0.6f, true, 1.0f), sky_raster), "miss: the raster sky's amount");
	const float hit_head_on = Glass_Rt_Reflection(1.0f, 0.05f, 1.0f, 0.6f, false, 1.0f);
	Check(hit_head_on > 0.04f && hit_head_on < sky_raster, "hit head on: visible, less than the sky");
	Check(Glass_Rt_Reflection(0.2f, 0.05f, 1.0f, 0.6f, false, 1.0f) > 3.0f * hit_head_on, "hit at grazing: much more");
	Check(Glass_Rt_Reflection(0.0f, 0.0f, 1.0f, 5.0f, false, 1.0f) <= GLASS_MAX_ADDED, "traced term capped");
	Check(Near(Glass_Rt_Reflection(0.5f, 0.05f, 0.0f, 0.6f, false, 1.0f), 0.0f), "paint texel: nothing");
	Check(Near(Glass_Rt_Reflection(0.5f, 0.05f, 1.0f, 0.6f, false, 0.0f), 0.0f), "strength 0: nothing");
	// Per texel: the glass flag decides (bilinear between pane and frame: the pane side).
	Check(Glass_Rt_Texel(0.9f) && Glass_Rt_Texel(0.5f) && !Glass_Rt_Texel(0.3f) && !Glass_Rt_Texel(0.0f), "glass texel by the flag");

	// Blended glass: SRCALPHA / INVSRCALPHA (map glass) and ONE / SRCALPHA (the Humvee's and Nod truck's 'windows'), op ADD.
	Check(Glass_Blend_Mode(false, 0, 0, 0) == GLASS_BLEND_OPAQUE, "opaque: the old path");
	Check(Glass_Blend_Mode(true, GLASS_D3DBLEND_SRCALPHA, GLASS_D3DBLEND_INVSRCALPHA, 1) == GLASS_BLEND_ALPHA, "SRCALPHA / INVSRCALPHA");
	Check(Glass_Blend_Mode(true, GLASS_D3DBLEND_ONE, GLASS_D3DBLEND_SRCALPHA, 1) == GLASS_BLEND_TRANSMIT, "ONE / SRCALPHA ('windows')");
	Check(Glass_Blend_Mode(true, GLASS_D3DBLEND_SRCALPHA, GLASS_D3DBLEND_ONE, 1) == GLASS_BLEND_NONE, "additive: no");
	Check(Glass_Blend_Mode(true, GLASS_D3DBLEND_ONE, GLASS_D3DBLEND_ONE, 1) == GLASS_BLEND_NONE, "ONE / ONE: no");
	Check(Glass_Blend_Mode(true, GLASS_D3DBLEND_SRCALPHA, GLASS_D3DBLEND_INVSRCALPHA, 2) == GLASS_BLEND_NONE, "SUBTRACT: no");
	Check(Glass_Blend_Mode(true, GLASS_D3DBLEND_ONE, GLASS_D3DBLEND_SRCALPHA, 0) == GLASS_BLEND_TRANSMIT, "op outside 2..5 blends with ADD");

	// ONE / SRCALPHA: the result is colour + background x alpha; the pane reflects s of both the picture and the background away
	// and adds the reflection at full strength.
	{
		const float a = 0.7f, s = 0.2f, picture = 0.03f, added = 0.25f, behind = 0.6f;
		const float composite = Glass_Transmit_Colour(picture, s, added) + behind * Glass_Transmit_Alpha(a, s);
		Check(Near(composite, (picture + behind * a) * (1.0f - s) + added), "transmit blend: picture and background through, plus the reflection");
		Check(composite - (picture + behind * a) > 0.1f, "the reflection shows at full strength");
		Check(Near(Glass_Transmit_Alpha(a, 0.0f), a) && Near(Glass_Transmit_Colour(picture, 0.0f, 0.0f), picture), "nothing reflected: unchanged");
	}

	// The raised alpha: the pane reflects the share s of what is behind it away, so the background shows (1 - a)(1 - s) and
	// the draw's colour times its alpha carries the picture's (a, less the reflected share) plus what the reflection adds.
	{
		const float a = 0.3f, s = 0.2f, picture = 0.05f, added = 0.25f, behind = 0.6f;
		const float raised = Glass_Blend_Alpha(a, s, picture * a * (1.0f - s) + added);
		Check(Near(raised, 1.0f - (1.0f - a) * (1.0f - s)), "alpha raised by the reflected share");
		const float colour = Glass_Blend_Colour(picture, a, s, added, raised);
		const float composite = colour * raised + behind * (1.0f - raised);
		Check(Near(composite, picture * a * (1.0f - s) + added + behind * (1.0f - a) * (1.0f - s)),
			"blended result: picture and background through the pane, plus the reflection, whatever the low alpha");
		Check(composite - (picture * a + behind * (1.0f - a)) > 0.1f, "the reflection shows at full strength over the low alpha");
	}
	Check(Near(Glass_Blend_Alpha(0.4f, 0.0f, 0.0f), 0.4f), "nothing reflected: alpha unchanged");
	Check(Near(Glass_Blend_Alpha(1.0f, 0.3f, 0.5f), 1.0f), "opaque stays opaque");
	// A draw target without float range: the alpha rises to the brightest channel to carry, so the colour stays <= 1.
	Check(Near(Glass_Blend_Alpha(0.05f, 0.04f, 0.4f), 0.4f), "a bright reflection over a nearly clear pane raises the alpha to it");
	Check(Glass_Blend_Colour(0.0f, 0.05f, 0.04f, 0.4f, Glass_Blend_Alpha(0.05f, 0.04f, 0.4f)) <= 1.0001f, "its colour stays <= 1");
	Check(Near(Glass_Blend_Alpha(0.05f, 0.04f, 3.0f), 1.0f), "alpha never above 1");
	Check(Near(Glass_Blend_Colour(0.5f, 0.0f, 0.0f, 0.0f, 0.0f), 0.5f), "zero alpha, nothing added: colour kept (no division by 0)");

	// materials.txt: the glass share is the seventh column (after the skin share); older lines read 0.
	HDMaterialLine line;
	Check(Parse_HD_Material_Line("0.130\t0.000\t0.997\tglass\t0.000\t1.000", line) && Near(line.Glass, 1.0f), "glass column read");
	Check(Parse_HD_Material_Line("0.668\t0.010\t0.880\tpainted\t0.000\t0.013", line) && Near(line.Glass, 0.013f) &&
		Near(line.Skin, 0.0f), "an atlas with windows: its share");
	Check(Parse_HD_Material_Line("0.700\t0.000\t0.900\tcharacter\t0.129", line) && Near(line.Glass, 0.0f) && Near(line.Skin, 0.129f),
		"version 12 to 21 line: no glass");
	Check(Parse_HD_Material_Line("0.700\t0.000\t0.900\tcharacter", line) && Near(line.Glass, 0.0f), "older line: no glass");

	if (Failures == 0) {
		std::cout << "glass tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
