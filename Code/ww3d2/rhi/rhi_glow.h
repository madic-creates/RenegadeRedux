#pragma once

// Texture names of light sources: lamps, light panels, screens, neon (drawn unlit and bright). The RT path makes the glowing
// surfaces of such textures lights (vk_raytrace.cpp Rt_Add_Emissive), the Relit world probe bake makes them bake lights
// (Code/Combat/lightprobebake.cpp, rhi_light_probe_bake.h Light_Probe_Bake_Glow_Light). Portable: the tests use it.

#include <algorithm>
#include <cctype>
#include <string>

inline bool Rhi_Is_Glow_Name(const char *name)
{
	if (name == nullptr) {
		return false;
	}
	std::string n(name);
	for (char &c : n) {
		c = char(tolower((unsigned char)c));
	}
	auto has = [&n](const char *word) { return n.find(word) != std::string::npos; };
	if (has("lightning") || has("highlight") || has("flight") || has("lighthouse") || has("dmg") || has("off")) {
		return false;
	}
	return has("glow") || has("neon") || has("lamp") || has("lite") || has("light") || has("screen") || has("monitor") || has("bulb") ||
		has("flour") || has("fluor") || has("led_");
}

// Relit world: the level's makers put a W3D light at most terminals, for the light its screens give (C&C_Field: a neutral one at
// the Hand of Nod's purchase terminals, a green one in the barracks). A static glowing surface this close to one (metres, centre to
// light) takes that light's colour, not its picture's, which painted the walls round a neutral light green and yellow. Its
// brightness (luma) stays, no channel above its old brightest. Ceiling lamps keep their own colour.
constexpr float RHI_GLOW_OWN_LIGHT_DISTANCE = 2.0f;

// One level light: takes over 'nearest' (squared distance, start at RHI_GLOW_OWN_LIGHT_DISTANCE squared) when it is closer to
// the glowing surface than the ones before; true then.
inline bool Rhi_Is_Glows_Own_Light(const float glow_position[3], const float level_light[3], float &nearest)
{
	const float dx = glow_position[0] - level_light[0], dy = glow_position[1] - level_light[1], dz = glow_position[2] - level_light[2];
	const float d2 = dx * dx + dy * dy + dz * dz;
	if (!(d2 < nearest)) {
		return false;
	}
	nearest = d2;
	return true;
}

inline void Rhi_Glow_Take_Colour(float glow[3], const float level[3])
{
	const float level_luma = 0.299f * level[0] + 0.587f * level[1] + 0.114f * level[2];
	const float level_max = std::max(level[0], std::max(level[1], level[2]));
	if (!(level_luma > 1e-3f)) {
		return;
	}
	const float luma = 0.299f * glow[0] + 0.587f * glow[1] + 0.114f * glow[2];
	const float scale = std::min(luma / level_luma, std::max(glow[0], std::max(glow[1], glow[2])) / level_max);
	for (int c = 0; c < 3; ++c) {
		glow[c] = std::max(level[c], 0.0f) * scale;
	}
}

// An opaque surface (no blending, no alpha test) as Rhi_Surface_Glows judges it.
struct RhiGlowSurface
{
	bool Prelit;				// its light is baked (vertex colours or lightmaps; RhiDrawLighting::BAKED)
	bool Lighting;				// drawn with lighting on
	bool EmissiveFromVertex;	// the emissive colour comes from the vertex colours
	float Emissive[3];			// the material's emissive colour
	bool GlowName;				// Rhi_Is_Glow_Name of its picture (on a lightmapped surface the albedo, never the lightmap)
	bool Darkened = false;		// a later pass multiplies it down (dst x src colour); on a prelit surface that pass is its lightmap
};

// Whether the surface is a light source, and its tint. One rule for the ray traced path's draws (vk_raytrace.cpp) and the
// level's surfaces (Code/Combat/lightprobebake.cpp). A prelit surface glows by its picture's name alone, in every PrelitMode:
// the lightmap modes (1 and 2) draw ordinary walls lit with emissive 1, only to pass the lightmap through, so their material
// says nothing about lamps. Other surfaces glow by a self-lit material when lit, by the name when unlit.
inline bool Rhi_Surface_Glows(const RhiGlowSurface &surface, float tint[3])
{
	tint[0] = tint[1] = tint[2] = 1.0f;
	if (surface.Darkened && !surface.Prelit) {
		return false;		// what the first pass says is not what shows: a purchase terminal's bars are nearly black on screen
	}
	if (surface.Prelit || !surface.Lighting) {
		return surface.GlowName;
	}
	if (surface.EmissiveFromVertex) {
		return true;
	}
	if (std::max(surface.Emissive[0], std::max(surface.Emissive[1], surface.Emissive[2])) <= 0.2f) {
		return false;
	}
	for (int c = 0; c < 3; ++c) {
		tint[c] = surface.Emissive[c];
	}
	return true;
}
