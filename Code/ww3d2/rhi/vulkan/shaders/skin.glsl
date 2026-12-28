// Skin shading (RhiEnhancement::SKIN_SHADING, docs/RHI_DESIGN.md "Skin shading"): subsurface scattering for the bare skin of
// characters. CPU reference, constants and their reasons: vk_skin.h (keep in step). Used by ffp.frag (raster, per texel from
// the material map's alpha) and the RT passes (per instance from the skin share in RtMaterial.flags bits 16-23).

const vec3 SKIN_EXPONENT = vec3(0.65, 0.88, 0.97);
const float SKIN_WRAP = 0.5;
const vec3 SKIN_SCATTER_TINT = vec3(1.0, 0.38, 0.22);
const float SKIN_SUN_SCATTER = 0.9;
const float SKIN_RT_SHADOW_SOFTEN = 0.35;
const uint RT_MATERIAL_SKIN_SHIFT = 16u;

// The softened light (Skin_Light): L^e below full light, unchanged at and above it.
vec3 Skin_Light(vec3 light)
{
	vec3 l = max(light, vec3(0.0));
	vec3 soft = pow(max(l, vec3(1e-6)), SKIN_EXPONENT);
	return mix(soft, l, step(vec3(1.0), l));
}

// Extra share of the sun's light from wrap lighting over plain N.L (Skin_Wrap_Extra).
float Skin_Wrap_Extra(float n_dot_l)
{
	float wrapped = max((n_dot_l + SKIN_WRAP) / (1.0 + SKIN_WRAP), 0.0);
	return max(wrapped - max(n_dot_l, 0.0), 0.0);
}

// The scattered sun a skin texel gains per channel (times the sun's colour and the picture) (Skin_Sun_Scatter).
vec3 Skin_Sun_Scatter(float n_dot_l)
{
	return SKIN_SUN_SCATTER * SKIN_SCATTER_TINT * Skin_Wrap_Extra(n_dot_l);
}

// A skin texel: lit colour, picture, skin weight (0..1), sun term (sun colour x Skin_Sun_Scatter) (Skin_Shade).
vec3 Skin_Shade(vec3 color, vec3 albedo, float skin, vec3 sun_scatter)
{
	float w = clamp(skin, 0.0, 1.0);
	vec3 safe = max(albedo, vec3(0.02));
	vec3 soft = albedo * (Skin_Light(color / safe) + sun_scatter);
	vec3 shaded = mix(color, soft, w);
	return mix(shaded, color, step(albedo, vec3(0.0199)));		// near-black picture channels stay
}

// RT sun shadow on skin (Skin_Rt_Shadow).
float Skin_Rt_Shadow(float shadow, float skin)
{
	return shadow * (1.0 - SKIN_RT_SHADOW_SOFTEN * clamp(skin, 0.0, 1.0));
}

// Sun factor of a dynamic hit in the RT passes instead of max(N.L, 0) (Skin_Sun_Rt).
vec3 Skin_Sun_Rt(float n_dot_l, float skin)
{
	return vec3(max(n_dot_l, 0.0)) + clamp(skin, 0.0, 1.0) * Skin_Sun_Scatter(n_dot_l);
}

// The instance's skin share from RtMaterial.flags (Skin_Unpack).
float Skin_Unpack(uint flags)
{
	return float((flags >> RT_MATERIAL_SKIN_SHIFT) & 0xFFu) / 255.0;
}
