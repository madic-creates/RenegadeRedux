#pragma once

// Whether a particle emitter's particles are a gas (smoke, dust, steam), from its name: only those become volumes
// with volumetric smoke on (ParticleBufferClass::Is_Smoke_Emitter_Name, pointgr.cpp). Rocks, glass, wood chips and
// leaves share the blend mode, so the name decides. Not the explosions' dirt trails (e_exp_trail01, E_EXPTRAIL): the
// clods come down and their dust lies on the ground, where a volume cut by the ground is a flat grey blob; as sprites
// they are faint dust puffs. "rock" does not match inside "rocket": rocket smoke trails (e_RocketTrail) are gas.
// Portable: the tests use it.

#include <cstring>

inline bool Smoke_Emitter_Name(const char *name)
{
	if (name == nullptr) {
		return false;
	}
	char lower[128];
	size_t n = 0;
	for (; name[n] != 0 && n + 1 < sizeof(lower); ++n) {
		lower[n] = char((name[n] >= 'A' && name[n] <= 'Z') ? name[n] - 'A' + 'a' : name[n]);
	}
	lower[n] = 0;
	static const char *const excluded[] = { "rock", "wood", "glass", "foliage", "grass", "debris", "mud", "fire", "flame", "lava", "blob", "tire", "metal", "slag", "bullet", "gun",
		"exp_trail", "exptrail" };
	for (const char *word : excluded) {
		const size_t len = strlen(word);
		for (const char *hit = strstr(lower, word); hit != nullptr; hit = strstr(hit + 1, word)) {
			if (strcmp(word, "rock") == 0 && strncmp(hit + len, "et", 2) == 0) {
				continue; // "rocket", not rock chips
			}
			return false;
		}
	}
	static const char *const gases[] = { "smoke", "smk", "damage", "gas", "puff", "trail", "trial", "dust", "steam", "vapor", "exhaust", "cloud", "smolder", "smoulder" };
	for (const char *word : gases) {
		if (strstr(lower, word) != nullptr) {
			return true;
		}
	}
	return false;
}
