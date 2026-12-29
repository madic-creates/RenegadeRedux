#pragma once

// Glass reflection (docs/RHI_DESIGN.md "Glass reflection", part of RhiEnhancement::MATERIALS). The generated material maps
// (setup/hd/hd_materials.py, HD version 22) flag glass texels in their alpha: every texel of a glass picture and the windows
// painted into vehicle atlases (GLASS_REGIONS); materials.txt carries each picture's glass share (seventh column). In
// ffp.frag those texels reflect the sky (horizon to zenith colour of the weather by the reflected direction's elevation,
// the ground below the horizon) with a Schlick Fresnel rise, show less of their picture where they reflect, and catch the
// sun in a sharp glint. Without RT and with it (with RT reflections the pass traces the glass texels and the raster block leaves the sky to it: Glass_Rt_Traced). This is the CPU reference
// of those terms and their constants. No Vulkan: the tests use it. Keep in step with the glass block in shaders/ffp.frag.
//
// Switch: OPENW3D_GLASS=0 off, another number scales the strength (1 = GLASS_STRENGTH); otherwise on with Materials.

#include "vk_materials.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>

namespace vkrhi {

// Reflectance of glass at normal incidence (dielectric, n = 1.5).
constexpr float GLASS_F0 = 0.04f;
// The sky is far brighter than the lit surfaces its LDR colour stands beside (the weather's horizon and zenith colours are
// what the sky dome shows, about 0.3 to 0.7; a real daylight sky is 5 to 10 times a sunlit wall): this factor makes the 4 %
// head on read as a grey sheen of the sky over a dark window, as a windscreen looks in daylight. At 2.5 the GDI transport's
// cockpit windows in the Hourglass captures hardly changed (about 0.08 added); 6 adds about 0.15 head on and the cap at
// grazing view.
constexpr float GLASS_SKY_BRIGHTNESS = 6.0f;
// Below the horizon the glass reflects the ground: the horizon colour darkened, fading in over GLASS_GROUND_FADE of the
// reflected direction's downward component.
constexpr float GLASS_GROUND = 0.35f;
constexpr float GLASS_GROUND_FADE = 4.0f;
// Upper bound of what the sky adds per channel (a grazing windscreen against a bright sky turns into a bright sheet, not
// white).
constexpr float GLASS_MAX_ADDED = 0.85f;
// The sun's glint: GGX with this roughness floor (the glass panes are flat; below it the spot shrinks to sub-pixel
// sparkles at render resolution), capped at GLASS_MAX_GLINT times the sun colour (bright enough for the bloom).
constexpr float GLASS_MIN_ROUGHNESS = 0.08f;
constexpr float GLASS_MAX_GLINT = 2.0f;
// Default strength (scales reflection and glint).
constexpr float GLASS_STRENGTH = 1.0f;
// Pictures with less glass than this (materials.txt share) take no glass draw.
constexpr float GLASS_MIN_SHARE = 0.0005f;

// Whether a draw gets the glass reflection: Materials on, the glass switch on, and glass in its picture. Without the maps
// (no HD set, or one older than version 22, whose materials.txt has no glass column) the share is 0 and nothing changes.
inline bool Glass_Active(bool materials_on, bool glass_on, float glass_share)
{
	return materials_on && glass_on && glass_share >= GLASS_MIN_SHARE;
}

// The strength from OPENW3D_GLASS (0 off, a number the strength in units of GLASS_STRENGTH), else GLASS_STRENGTH.
inline float Glass_Strength(const char *env)
{
	if (env == nullptr || *env == 0) {
		return GLASS_STRENGTH;
	}
	return std::max(float(atof(env)), 0.0f) * GLASS_STRENGTH;
}

// OPENW3D_GLASS, read once (the raster draws and the RT records use the same strength).
inline float Glass_Env_Strength(void)
{
	static const float strength = Glass_Strength(getenv("OPENW3D_GLASS"));
	return strength;
}

// Schlick Fresnel of glass at the angle with the view (n_dot_v 1 head on, 0 grazing).
inline float Glass_Fresnel(float n_dot_v)
{
	const float m = 1.0f - std::min(std::max(n_dot_v, 0.0f), 1.0f);
	return GLASS_F0 + (1.0f - GLASS_F0) * m * m * m * m * m;
}

// The colour (one channel) seen in the reflected direction of elevation up (its world z, -1..1): the horizon colour level,
// the zenith colour straight up (by the square root: most of the dome is near the zenith colour), the darker ground below.
inline float Glass_Sky(float up, float horizon, float zenith)
{
	if (up >= 0.0f) {
		const float t = std::sqrt(std::min(up, 1.0f));
		return horizon + (zenith - horizon) * t;
	}
	const float t = std::min(-up * GLASS_GROUND_FADE, 1.0f);
	return horizon + (horizon * GLASS_GROUND - horizon) * t;
}

// What the reflection adds (one channel): the sky colour seen, brightened, times Fresnel, times the gloss (1 - roughness)^2,
// times the glass flag, times how much of the sky the place sees (place: 1 outdoors, less where the baked or vertex light
// is dim), times the strength; capped.
inline float Glass_Reflection(float n_dot_v, float roughness, float glass, float sky, float place, float strength)
{
	const float r = std::min(std::max(roughness, 0.0f), 1.0f);
	const float gloss = (1.0f - r) * (1.0f - r);
	const float added = sky * GLASS_SKY_BRIGHTNESS * Glass_Fresnel(n_dot_v) * gloss * std::max(glass, 0.0f) *
		std::min(std::max(place, 0.0f), 1.0f) * std::max(strength, 0.0f);
	return std::min(std::max(added, 0.0f), GLASS_MAX_ADDED);
}

// The share of the picture that still shows (what the glass does not reflect).
inline float Glass_Transmit(float n_dot_v, float glass)
{
	return 1.0f - Glass_Fresnel(n_dot_v) * std::min(std::max(glass, 0.0f), 1.0f);
}

// The sun's glint (multiplies the sun colour): GGX of glass with the roughness floored, Fresnel at the view, times N.L,
// capped.
inline float Glass_Glint(float n_dot_h, float n_dot_l, float n_dot_v, float roughness)
{
	if (n_dot_l <= 0.0f || n_dot_v <= 0.0f) {
		return 0.0f;
	}
	const float s = Specular_Ggx(n_dot_h, n_dot_l, n_dot_v, std::max(roughness, GLASS_MIN_ROUGHNESS), Glass_Fresnel(n_dot_v)) * n_dot_l;
	return std::min(std::max(s, 0.0f), GLASS_MAX_GLINT);
}

// RT reflections per texel (rt_reflect.comp, docs/RHI_DESIGN.md "Glass reflection", RT section). With ray traced reflections
// the reflection pass traces a mirror ray on each glass texel of the map (RtMaterial.glass_map, a slot in rt_textures[]),
// whatever the texture-wide class of the picture: the windows of an atlas reflect the vehicles, buildings and ground around
// them, not only the sky. The raster block then keeps the picture's share and the sun's glint but leaves the sky to the
// pass (DrawState fall[1].w = 1), so nothing is added twice.
//
// What a hit adds is brightened less than the sky: it is a lit surface on screen (or the hit's material), not the sky the
// LDR colours stand for. 2.5: a mid-grey wall head on adds about 0.05 over black glass, which reads as a faint image of
// the wall; at grazing view it takes over.
constexpr float GLASS_HIT_BRIGHTNESS = 2.5f;
// A texel is glass for the ray when its flag is at least this (bilinear between pane and frame: the pane side).
constexpr float GLASS_RT_TEXEL = 0.5f;

// Whether the reflection pass traces the glass texels of a draw: RT reflections on, the glossy material pass on
// (OPENW3D_RT_GLOSSY), glass active for the draw (Glass_Active), and not alpha tested (alpha-tested instances get no
// reflection, as for the texture-wide classes).
inline bool Glass_Rt_Traced(bool rt_reflections_on, bool rt_glossy, bool glass_active, bool alpha_tested)
{
	return rt_reflections_on && rt_glossy && glass_active && !alpha_tested;
}

// OPENW3D_GLASS_RT=0: the RT reflection pass leaves the glass texels alone (the raster sky as without RT; comparison).
inline bool Glass_Rt_Env_On(void)
{
	static const bool on = getenv("OPENW3D_GLASS_RT") == nullptr || atoi(getenv("OPENW3D_GLASS_RT")) != 0;
	return on;
}

inline bool Glass_Rt_Texel(float glass)
{
	return glass >= GLASS_RT_TEXEL;
}

// What the traced reflection adds (one channel): what the ray found (reflected: the sky on a miss, else the hit's colour),
// brightened (GLASS_SKY_BRIGHTNESS for the sky, as the raster block, GLASS_HIT_BRIGHTNESS for a hit), times Fresnel, gloss,
// the glass flag and the strength; capped. No 'place' factor: the ray itself sees whether the pane is indoors.
inline float Glass_Rt_Reflection(float n_dot_v, float roughness, float glass, float reflected, bool sky, float strength)
{
	const float r = std::min(std::max(roughness, 0.0f), 1.0f);
	const float gloss = (1.0f - r) * (1.0f - r);
	const float added = reflected * (sky ? GLASS_SKY_BRIGHTNESS : GLASS_HIT_BRIGHTNESS) * Glass_Fresnel(n_dot_v) * gloss *
		std::min(std::max(glass, 0.0f), 1.0f) * std::max(strength, 0.0f);
	return std::min(std::max(added, 0.0f), GLASS_MAX_ADDED);
}

// Blended glass. Two blends carry glass pictures over what is behind the pane:
// - GLASS_BLEND_ALPHA, SRCALPHA / INVSRCALPHA (alpha = how opaque the pane is; map glass such as ref_glass). Its alpha is
//   low, so a reflection added to the colour alone would be scaled down by it and hardly show. The pane instead reflects the
//   share s (Fresnel x glass flag) of the light from behind away, and the draw's alpha rises to cover that: the background
//   shows (1 - a)(1 - s), and colour x alpha carries the picture (a (1 - s)) plus what the reflection and glint add.
// - GLASS_BLEND_TRANSMIT, ONE / SRCALPHA (the colour is added as it is, alpha = how much of the background shows through;
//   the Humvee's and the Nod truck's near-black 'windows'): the colour becomes picture x (1 - s) + added, the alpha a (1 - s).
// D3D9 values (this header includes no D3D).
constexpr uint32_t GLASS_D3DBLEND_ONE = 2;
constexpr uint32_t GLASS_D3DBLEND_SRCALPHA = 5;
constexpr uint32_t GLASS_D3DBLEND_INVSRCALPHA = 6;

enum GlassBlend : int {
	GLASS_BLEND_NONE = -1,		// a blend that takes no glass term (additive particles, glows, decals, other ops)
	GLASS_BLEND_OPAQUE = 0,
	GLASS_BLEND_ALPHA = 1,
	GLASS_BLEND_TRANSMIT = 2,
};

// Which glass blend a draw has: opaque, one of the two above with op ADD (D3D9 ops 2..5 are SUBTRACT, REVSUBTRACT, MIN, MAX;
// anything else blends with ADD, as in vk_pipeline_manifest.h), or none.
inline GlassBlend Glass_Blend_Mode(bool blend, uint32_t src_blend, uint32_t dest_blend, uint32_t blend_op)
{
	if (!blend) {
		return GLASS_BLEND_OPAQUE;
	}
	if (blend_op >= 2 && blend_op <= 5) {
		return GLASS_BLEND_NONE;
	}
	if (src_blend == GLASS_D3DBLEND_SRCALPHA && dest_blend == GLASS_D3DBLEND_INVSRCALPHA) {
		return GLASS_BLEND_ALPHA;
	}
	if (src_blend == GLASS_D3DBLEND_ONE && dest_blend == GLASS_D3DBLEND_SRCALPHA) {
		return GLASS_BLEND_TRANSMIT;
	}
	return GLASS_BLEND_NONE;
}

// GLASS_BLEND_TRANSMIT: the colour (one channel) and the alpha (the background's share) of a glass texel.
inline float Glass_Transmit_Colour(float picture, float s, float added)
{
	return picture * (1.0f - std::min(std::max(s, 0.0f), 1.0f)) + added;
}

inline float Glass_Transmit_Alpha(float a, float s)
{
	return std::min(std::max(a, 0.0f), 1.0f) * (1.0f - std::min(std::max(s, 0.0f), 1.0f));
}

// The raised alpha of a blended glass texel: alpha a, reflected share s, carried the brightest channel of colour x alpha
// that the draw must carry (picture x a x (1 - s) + added). At least 1 - (1 - a)(1 - s), and at least carried, so the
// colour stays <= 1 also on a draw target without float range (a bright glint then hides a little more of the background);
// never above 1.
inline float Glass_Blend_Alpha(float a, float s, float carried)
{
	const float clamped_a = std::min(std::max(a, 0.0f), 1.0f), clamped_s = std::min(std::max(s, 0.0f), 1.0f);
	const float raised = 1.0f - (1.0f - clamped_a) * (1.0f - clamped_s);
	return std::min(std::max(raised, carried), 1.0f);
}

// The colour (one channel) of a blended glass texel with the raised alpha, so that colour x raised = picture x a x (1 - s)
// + added. Raised 0 (nothing reflected over a clear texel): the picture as it was.
inline float Glass_Blend_Colour(float picture, float a, float s, float added, float raised)
{
	if (raised <= 1e-4f) {
		return picture;
	}
	return (picture * a * (1.0f - s) + added) / raised;
}

} // namespace vkrhi
