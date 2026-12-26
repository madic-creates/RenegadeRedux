#pragma once

// Generated materials in shading (RhiEnhancement::MATERIALS, docs/RHI_DESIGN.md "Generated materials in shading"). The
// per-texture roughness and metalness of Data\HD\materials\materials.txt (hdtex/build_materials.py, HDTextures::Find_Material)
// give lit and prelit surfaces a specular highlight of the sun in ffp.frag. This is the CPU reference of that lobe and its
// constants. No Vulkan: the tests use it. Keep in step with Material_Highlight in shaders/ffp.frag.

#include <algorithm>
#include <cmath>

namespace vkrhi {

// Reflectance at normal incidence of dielectrics (concrete, paint, plastic, wood): the usual 4 %.
constexpr float MATERIAL_DIELECTRIC_F0 = 0.04f;
// Roughness floor: the materials file has near-mirror entries (glass, water, polished tile at 0.05 to 0.2). At render
// resolution (DLSS 67 %) a lobe that narrow on bumpy, low-polygon surfaces aliases into sparkles that the upscaler smears;
// 0.25 keeps a tight, steady highlight.
constexpr float MATERIAL_MIN_ROUGHNESS = 0.25f;
// Upper bound of the highlight added to a pixel (times the sun colour). A metal sheet facing the low sun would otherwise add
// ten times its colour; 1.5 still blooms in HDR but never turns a soldier standing in front of it into a white shape.
constexpr float MATERIAL_MAX_HIGHLIGHT = 1.5f;
// Strength of the highlight (scales the sun colour). 1: physically plain GGX with the generated values. The materials are
// rough on the whole (most entries 0.8 to 0.95), so concrete and soil stay matte by themselves; no damping is needed.
constexpr float MATERIAL_STRENGTH = 1.0f;

// Roughness as shaded: floored at MATERIAL_MIN_ROUGHNESS, at most 1.
inline float Material_Roughness(float roughness)
{
	return std::min(std::max(roughness, MATERIAL_MIN_ROUGHNESS), 1.0f);
}

// Reflectance at normal incidence: 4 % for dielectrics, the albedo's brightness for metal, blended by metalness.
inline float Material_F0(float metalness, float albedo_luma)
{
	const float m = std::min(std::max(metalness, 0.0f), 1.0f);
	return MATERIAL_DIELECTRIC_F0 * (1.0f - m) + albedo_luma * m;
}

// The specular BRDF: GGX distribution times the height-correlated Smith visibility, times f0. The Fresnel term stays at
// f0 (no Schlick rise at grazing view): the rise would light every wall seen at a slant, which the game's flat textures
// and low polygon counts do not hold up to, and it would cost readability at the edges of the view.
inline float Specular_Ggx(float n_dot_h, float n_dot_l, float n_dot_v, float roughness, float f0)
{
	const float a = std::max(roughness * roughness, 1e-3f);
	const float a2 = a * a;
	const float nh = std::min(std::max(n_dot_h, 0.0f), 1.0f);
	const float nl = std::min(std::max(n_dot_l, 0.0f), 1.0f);
	const float nv = std::min(std::max(n_dot_v, 0.0f), 1.0f);
	const float d_denom = nh * nh * (a2 - 1.0f) + 1.0f;
	const float d = a2 / (3.14159265f * d_denom * d_denom);
	const float v_denom = nl * std::sqrt(nv * nv * (1.0f - a2) + a2) + nv * std::sqrt(nl * nl * (1.0f - a2) + a2);
	const float v = 0.5f / std::max(v_denom, 1e-5f);
	return std::max(d * v * std::max(f0, 0.0f), 0.0f);
}

// The highlight a pixel gets (multiplies the sun colour): the BRDF times N.L times strength, capped.
inline float Material_Highlight(float n_dot_h, float n_dot_l, float n_dot_v, float roughness, float f0, float strength)
{
	if (n_dot_l <= 0.0f || n_dot_v <= 0.0f || strength <= 0.0f) {
		return 0.0f;
	}
	const float s = Specular_Ggx(n_dot_h, n_dot_l, n_dot_v, Material_Roughness(roughness), f0) * n_dot_l * strength;
	return std::min(s, MATERIAL_MAX_HIGHLIGHT);
}

// Whether a draw gets the highlight: the option on and its texture has a generated material. Without the materials file
// (no HD pack built on this PC) or for a texture without an entry, the look stays as it was.
inline bool Materials_Active(bool option_on, bool has_material)
{
	return option_on && has_material;
}

} // namespace vkrhi
