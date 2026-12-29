#pragma once

// Texture names of light sources: lamps, light panels, screens, neon (drawn unlit and bright). The RT path makes the glowing
// surfaces of such textures lights (vk_raytrace.cpp Rt_Add_Emissive), the Relit world probe bake makes them bake lights
// (Code/Combat/lightprobebake.cpp, rhi_light_probe_bake.h Light_Probe_Bake_Glow_Light). Portable: the tests use it.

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
