#pragma once

// Sharpening (RhiEnhancement::SHARPEN, docs/RHI_DESIGN.md "Sharpening: Clarity and CAS"). The CPU reference of what
// sharpen_blur.comp and sharpen.comp do to the finished world image (after the upscaler, before the HUD):
//   1. Clarity: local contrast. The luma is blurred with a wide Gaussian at half resolution; every pixel is then
//      Hard Light blended with the grey layer 0.5 + (luma - blur) / 2, limited to the mid-tones (blend-if range) and
//      with separate dark / light intensities.
//   2. Contrast Adaptive Sharpening: AMD FidelityFX CAS (MIT), the non-scaling 3x3 filter, on the Clarity result.
// Both are written from the published descriptions (no ReShade shader code). The defaults reproduce the vkPost setup
// the user ran before (Clarity.fx radius 3, offset 2, Hard Light, blend-if 50..205, strength 0.40, dark 0.40,
// light 0.00, then CAS 0.45). sharpen.comp has the same formulas. Portable, no Vulkan: the tests use it.

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace vkrhi {

// Player settings in percent (INI SharpenStrength / ClarityStrength; OPENW3D_SHARPEN_STRENGTH / OPENW3D_CLARITY_STRENGTH
// override them). 0 turns that step off.
constexpr int SHARPEN_CAS_PERCENT_DEFAULT = 45;
constexpr int SHARPEN_CLARITY_PERCENT_DEFAULT = 40;

// Clarity: extra push of the darkening / brightening side (0 = plain Hard Light, 1 = the full smoothstep boost).
constexpr float CLARITY_DARK_INTENSITY = 0.40f;
constexpr float CLARITY_LIGHT_INTENSITY = 0.0f;
// Luma range the local contrast applies to (Clarity's BlendIfDark 50 / BlendIfLight 205 of 255), with soft edges.
constexpr float CLARITY_BLEND_IF_DARK = 50.0f / 255.0f;
constexpr float CLARITY_BLEND_IF_LIGHT = 205.0f / 255.0f;
// Blur: CLARITY_TAPS taps per side, CLARITY_OFFSET half-resolution pixels apart (radius about 28 output pixels), a
// Gaussian with sigma CLARITY_SIGMA taps.
constexpr int CLARITY_TAPS = 7;
constexpr float CLARITY_OFFSET = 2.0f;
constexpr float CLARITY_SIGMA = 3.5f;

inline float Sharpen_Saturate(float v)
{
	return std::min(std::max(v, 0.0f), 1.0f);
}

inline float Sharpen_Smoothstep(float e0, float e1, float x)
{
	const float t = Sharpen_Saturate((x - e0) / (e1 - e0));
	return t * t * (3.0f - 2.0f * t);
}

// Percent setting -> 0..1, clamped.
inline float Sharpen_Percent(int percent)
{
	return float(std::min(std::max(percent, 0), 100)) / 100.0f;
}

// The percent this run uses: the setting, or env_value (OPENW3D_SHARPEN_STRENGTH / OPENW3D_CLARITY_STRENGTH) when set
// (nullptr = not set); 0..100. The device (Sharpen_Pass) and the greyed-out options slider both read it.
inline int Sharpen_Effective_Percent(int option, const char *env_value)
{
	return std::min(std::max(env_value != nullptr ? atoi(env_value) : option, 0), 100);
}

// Rec. 709 luma of the display-referred colour.
inline float Sharpen_Luma(const float rgb[3])
{
	return 0.2126f * rgb[0] + 0.7152f * rgb[1] + 0.0722f * rgb[2];
}

// Blur weights: w[0] the centre, w[i] each of the two taps at distance i; they sum to 1.
inline void Clarity_Blur_Weights(float w[CLARITY_TAPS + 1])
{
	float sum = 0.0f;
	for (int i = 0; i <= CLARITY_TAPS; ++i) {
		w[i] = std::exp(-float(i * i) / (2.0f * CLARITY_SIGMA * CLARITY_SIGMA));
		sum += i == 0 ? w[i] : 2.0f * w[i];
	}
	for (int i = 0; i <= CLARITY_TAPS; ++i) {
		w[i] /= sum;
	}
}

// How much of the local contrast a pixel of this luma gets: 0 in the deep shadows and highlights, 1 in the mid-tones.
inline float Clarity_Blend_If(float luma)
{
	const float dark = Sharpen_Smoothstep(CLARITY_BLEND_IF_DARK * 0.5f, CLARITY_BLEND_IF_DARK * 1.5f, luma);
	const float light_room = 1.0f - CLARITY_BLEND_IF_LIGHT;
	const float light = 1.0f - Sharpen_Smoothstep(1.0f - light_room * 1.5f, 1.0f - light_room * 0.5f, luma);
	return dark * light;
}

// The grey blend layer: 0.5 + (luma - blur) / 2, its darkening / brightening side pushed further by the intensities.
inline float Clarity_Layer(float luma, float blur)
{
	const float s = Sharpen_Saturate(0.5f + 0.5f * (luma - blur));
	const float boosted = Sharpen_Smoothstep(0.0f, 1.0f, s);
	const float k = s < 0.5f ? CLARITY_DARK_INTENSITY : CLARITY_LIGHT_INTENSITY;
	return s + (boosted - s) * k;
}

inline float Hard_Light(float base, float layer)
{
	return layer <= 0.5f ? 2.0f * base * layer : 1.0f - 2.0f * (1.0f - base) * (1.0f - layer);
}

// One pixel of the Clarity step: rgb in 0..1, blur the blurred luma around it, strength 0..1.
inline void Clarity_Pixel(const float rgb[3], float blur, float strength, float out[3])
{
	const float luma = Sharpen_Luma(rgb);
	const float layer = Clarity_Layer(luma, blur);
	const float amount = strength * Clarity_Blend_If(luma);
	for (int k = 0; k < 3; ++k) {
		const float c = Sharpen_Saturate(rgb[k]);
		out[k] = Sharpen_Saturate(c + (Hard_Light(c, layer) - c) * amount);
	}
}

// CAS negative lobe: -1/8 at sharpness 0 up to -1/5 at 1.
inline float Cas_Peak(float sharpness)
{
	const float s = Sharpen_Saturate(sharpness);
	return -1.0f / (8.0f + (5.0f - 8.0f) * s);
}

// One pixel of CAS (FidelityFX CasFilter without scaling). n is the 3x3 neighbourhood row by row (a b c / d e f /
// g h i), e = n[4] the pixel itself.
inline void Cas_Pixel(const float n[9][3], float sharpness, float out[3])
{
	const float peak = Cas_Peak(sharpness);
	for (int k = 0; k < 3; ++k) {
		const float a = n[0][k], b = n[1][k], c = n[2][k], d = n[3][k], e = n[4][k], f = n[5][k];
		const float g = n[6][k], h = n[7][k], i = n[8][k];
		// Soft min / max: the cross plus the cross-and-diagonals (range 0..2).
		float mn = std::min(std::min(std::min(d, e), std::min(f, b)), h);
		float mx = std::max(std::max(std::max(d, e), std::max(f, b)), h);
		mn += std::min(mn, std::min(std::min(a, c), std::min(g, i)));
		mx += std::max(mx, std::max(std::max(a, c), std::max(g, i)));
		const float amp = std::sqrt(Sharpen_Saturate(std::min(mn, 2.0f - mx) / std::max(mx, 1e-5f)));
		const float w = amp * peak;
		out[k] = Sharpen_Saturate((w * (b + d + f + h) + e) / (1.0f + 4.0f * w));
	}
}

// CAS runs when its strength is above 0, except under FSR with FSR's own sharpening on (OPENW3D_FSR_SHARPNESS): no
// double sharpening. Clarity is local contrast, not edge sharpening, and runs either way.
constexpr bool Sharpen_Cas_Runs(bool cas_on, bool fsr_active, bool fsr_sharpening)
{
	return cas_on && !(fsr_active && fsr_sharpening);
}

} // namespace vkrhi
