#pragma once

// Skin shading (RhiEnhancement::SKIN_SHADING, docs/RHI_DESIGN.md "Skin shading"): subsurface scattering for the bare skin of
// characters. Which texels are skin comes from the alpha channel of the generated material maps (setup/hd/hd_materials.py,
// HD version 12), the share of skin of a picture from the sixth column of materials.txt (HDTextures::Find_Skin). Light that
// enters skin comes out again a little further on, reddened (blood absorbs green and blue): shading falls off softer, and the
// shade and the edge of the light turn warm instead of grey. This is the CPU reference of the terms in shaders/skin.glsl (keep
// in step) and their constants. No Vulkan: the tests use it.
//
// Raster (ffp.frag, every light, baked or not): the light a texel got (its lit colour over its picture) is softened per
// channel, red most (Skin_Light). With a sun: the light that scatters past the edge of the sunlit side (wrap lighting), in
// the colour of skin (Skin_Sun_Scatter). RT: the sun shadow on skin is lighter (light passes through ears, nose and
// fingers, Skin_Rt_Shadow), and dynamic hits of skin are lit with the wrapped sun (Skin_Sun_Rt) in the GI, reflection and
// relighting rays.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vkrhi {

// Exponents of the softened light, per channel (red, green, blue): a texel that got light L (0..1 of its picture) shows
// L^e. Below 1 lifts the shade; red the most, blue hardly. Measured on faces in the M01 cutscene and close-up infantry:
// at 0.65 / 0.88 / 0.97 a face in shade turns warm and soft, sunlit skin keeps its look (L near 1 hardly changes).
constexpr float SKIN_EXPONENT[3] = { 0.65f, 0.88f, 0.97f };
// Wrap of the sun's light past the edge of the sunlit side: N.L down to -SKIN_WRAP still gets some (Green 2004, wrap
// lighting). 0.5: the band of scattered light reaches about 30 degrees into the shaded side.
constexpr float SKIN_WRAP = 0.5f;
// Colour of the light that scatters past the edge (times the sun's colour and the picture): deep red, a little orange.
constexpr float SKIN_SCATTER_TINT[3] = { 1.0f, 0.38f, 0.22f };
// Strength of that band (at the edge, N.L = 0, it adds SKIN_SUN_SCATTER x 1/3 of the sun's light, coloured).
constexpr float SKIN_SUN_SCATTER = 0.9f;
// Overall strength (the share of the skin look, times the texel's skin weight). OPENW3D_SKIN_STRENGTH overrides it.
constexpr float SKIN_STRENGTH = 1.0f;
// RT sun shadow on skin: this much of the shadow is taken away on full skin (light through thin parts, soft shadow edges).
constexpr float SKIN_RT_SHADOW_SOFTEN = 0.35f;
// A picture with less skin than this (share of its texels) gets no skin shading: no texture read for it.
constexpr float SKIN_MIN_SHARE = 0.002f;
// RtMaterial.flags bits 16-23 (rt_common.glsl RT_MATERIAL_SKIN_SHIFT): the instance's skin share, unorm.
constexpr uint32_t RT_MATERIAL_SKIN_SHIFT = 16;

// Whether a draw gets skin shading: the option on and its picture has skin in its material map. Without the maps (no HD set,
// or one older than version 12, whose materials.txt has no skin column) the share is 0 and nothing changes.
inline bool Skin_Active(bool option_on, float skin_share)
{
	return option_on && skin_share >= SKIN_MIN_SHARE;
}

// The softened light of one channel (c 0 red, 1 green, 2 blue): light L at or above 1 stays (no darker highlights).
inline float Skin_Light(float light, int c)
{
	if (!(light > 0.0f)) {
		return 0.0f;
	}
	return light >= 1.0f ? light : std::pow(light, SKIN_EXPONENT[c]);
}

// The extra share of the sun's light that wrap lighting gives over plain N.L: 0 on the sunlit side far from the edge and
// deep in the shade, largest at the edge (SKIN_WRAP / (1 + SKIN_WRAP) at N.L = 0).
inline float Skin_Wrap_Extra(float n_dot_l)
{
	const float wrapped = std::max((n_dot_l + SKIN_WRAP) / (1.0f + SKIN_WRAP), 0.0f);
	return std::max(wrapped - std::max(n_dot_l, 0.0f), 0.0f);
}

// The scattered sun a skin texel gains in channel c (times the sun's colour and the picture's colour).
inline float Skin_Sun_Scatter(float n_dot_l, int c)
{
	return SKIN_SUN_SCATTER * SKIN_SCATTER_TINT[c] * Skin_Wrap_Extra(n_dot_l);
}

// One channel of a skin texel: colour (lit), picture (albedo), skin weight (0..1, map alpha x strength), sun term (the
// sun's colour x Skin_Sun_Scatter, 0 without a sun). Blends the softened light in by the weight.
inline float Skin_Shade(float color, float albedo, float skin, float sun_scatter, int c)
{
	const float w = std::min(std::max(skin, 0.0f), 1.0f);
	if (w <= 0.0f || albedo < 0.02f) {
		return color;
	}
	const float light = color / albedo;
	const float soft = albedo * (Skin_Light(light, c) + sun_scatter);
	return color + (soft - color) * w;
}

// RT sun shadow (the share of light taken away, 0..1) on a texel with skin share 'skin'.
inline float Skin_Rt_Shadow(float shadow, float skin)
{
	return shadow * (1.0f - SKIN_RT_SHADOW_SOFTEN * std::min(std::max(skin, 0.0f), 1.0f));
}

// The sun factor of a dynamic hit in the RT passes (channel c) instead of max(N.L, 0): plus the scattered band, by skin share.
inline float Skin_Sun_Rt(float n_dot_l, float skin, int c)
{
	return std::max(n_dot_l, 0.0f) + std::min(std::max(skin, 0.0f), 1.0f) * Skin_Sun_Scatter(n_dot_l, c);
}

// The skin share packed into RtMaterial.flags (bits 16-23) and back.
inline uint32_t Skin_Pack(float skin)
{
	const float s = std::min(std::max(skin, 0.0f), 1.0f);
	return uint32_t(s * 255.0f + 0.5f) << RT_MATERIAL_SKIN_SHIFT;
}

inline float Skin_Unpack(uint32_t flags)
{
	return float((flags >> RT_MATERIAL_SKIN_SHIFT) & 0xFFu) / 255.0f;
}

} // namespace vkrhi
