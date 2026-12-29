#pragma once

// Vehicle dirt (RhiEnhancement::VEHICLE_DIRT, 2026-12-29): dust and mud on the lower hull, wheels and tracks of the vehicles,
// strongest at the ground and gone at VEHICLE_DIRT_FADE_END (at most VEHICLE_DIRT_HEIGHT_SHARE of the vehicle's height, so
// the team colours of the upper hull stay as they are), in the colour of the map's ground pictures. The game reports each
// vehicle's ground contact (VehicleGameObj -> VehicleDirtClass), the mesh renderer passes it with the vehicle's draws
// (RhiDevice::SetDrawDirt), ffp.frag blends the picture towards the dirt colour by the pixel's height above the contact,
// broken up by a world-space noise, and makes it rough. The same raster draw runs with and without ray tracing, so the RT
// passes (shadows, AO, GI, relight of the world around it) see the dirty colour. Portable, no Vulkan: the game, the device
// and the tests use it. ffp.frag Vehicle_Dirt keeps its noise in step with nothing here; the gradient and the colour are
// computed here and sent per draw.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

// One vehicle's ground contact, world space: the point under the middle of its box at the box's bottom, the vehicle's
// unit up axis, and its height (metres). Amount: how much dirt it has gathered (Vehicle_Dirt_Buildup, 1 = all of it).
// Frame: world -> the vehicle's own space (3x4, by rows; Vehicle_Dirt_Frame), where the noise lives on its CPU-skinned
// meshes (drawn with an identity world), so the blotches stay on the hull when it drives.
struct RhiVehicleDirt
{
	float Ground[3] = { 0.0f, 0.0f, 0.0f };
	float Up[3] = { 0.0f, 0.0f, 1.0f };
	float Height = 0.0f;
	float Amount = 1.0f;
	float Frame[12] = { 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f };
};

constexpr float VEHICLE_DIRT_STRENGTH = 0.85f;		// share of the picture the dirt covers at the ground (OPENW3D_VEHICLE_DIRT_STRENGTH)
constexpr float VEHICLE_DIRT_FULL = 0.3f;			// metres above the contact: full strength below
constexpr float VEHICLE_DIRT_FADE_END = 1.5f;		// metres: none above
constexpr float VEHICLE_DIRT_HEIGHT_SHARE = 0.38f;	// the fade ends at most at this share of the vehicle's height
constexpr float VEHICLE_DIRT_MIN_FADE_END = 0.8f;	// ... but not below this (a low buggy still gets dirty wheels)
constexpr float VEHICLE_DIRT_ROUGHNESS = 0.9f;		// roughness of the dirt (generated materials: no sun highlight on it)
constexpr float VEHICLE_DIRT_DUST_DESATURATE = 0.15f;	// dust is paler and greyer than the ground it came from
constexpr float VEHICLE_DIRT_DUST_LIFT = 1.15f;
// Build-up (2026-12-29): a vehicle starts with VEHICLE_DIRT_BUILDUP_START of the dirt (a fresh one from the factory is not
// spotless: it drove out of the bay) and gathers the rest as it drives, 1 - (1 - start) x e^(-distance / scale): 80 % of the
// way after about 1.6 x scale. Steps longer than VEHICLE_DIRT_MAX_STEP in one update are teleports and do not count.
constexpr float VEHICLE_DIRT_BUILDUP_START = 0.6f;
constexpr float VEHICLE_DIRT_BUILDUP_SCALE = 150.0f;		// metres
constexpr float VEHICLE_DIRT_MAX_STEP = 15.0f;				// metres per update
// Wet mud (2026-12-29): under rain (the ground's wetness, 0..1) the dirt darkens, turns glossy and the mud band at the
// bottom climbs higher.
constexpr float VEHICLE_DIRT_WET_ROUGHNESS = 0.35f;		// roughness of soaked mud
constexpr float VEHICLE_DIRT_WET_DARKEN = 0.62f;		// its colour x this when soaked
constexpr float VEHICLE_DIRT_MUD_BAND = 0.45f;			// metres: the dark mud band ends here when dry ...
constexpr float VEHICLE_DIRT_MUD_BAND_WET = 0.5f;		// ... and this much higher when soaked
// Earth, when no ground picture has been seen yet (interiors, the first frame).
constexpr float VEHICLE_DIRT_FALLBACK[3] = { 0.40f, 0.34f, 0.27f };

// Where the dirt ends above the contact (metres) for a vehicle 'height' metres tall.
inline float Vehicle_Dirt_Fade_End(float height)
{
	if (!(height > 0.0f)) {
		return VEHICLE_DIRT_MIN_FADE_END;
	}
	return std::min(VEHICLE_DIRT_FADE_END, std::max(height * VEHICLE_DIRT_HEIGHT_SHARE, VEHICLE_DIRT_MIN_FADE_END));
}

// The dirt's share before the noise, 'h' metres above the contact: 1 up to VEHICLE_DIRT_FULL, smoothly to 0 at 'fade_end'.
// Below the contact (a wheel sunk into the ground) it is 1. ffp.frag does the same with dirt.y, dirt.z.
inline float Vehicle_Dirt_Gradient(float h, float fade_end)
{
	if (h <= VEHICLE_DIRT_FULL) {
		return 1.0f;
	}
	if (h >= fade_end) {
		return 0.0f;
	}
	const float t = (h - VEHICLE_DIRT_FULL) / (fade_end - VEHICLE_DIRT_FULL);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

// The dirt colour from the mean colour of the map's ground pictures: paler and greyer (dried dust), kept within a range so
// a black or white picture does not paint the hulls black or white.
inline void Vehicle_Dirt_Color(const float ground[3], float out[3])
{
	const float luma = 0.299f * ground[0] + 0.587f * ground[1] + 0.114f * ground[2];
	for (int k = 0; k < 3; ++k) {
		const float c = (ground[k] + (luma - ground[k]) * VEHICLE_DIRT_DUST_DESATURATE) * VEHICLE_DIRT_DUST_LIFT;
		out[k] = std::min(std::max(c, 0.08f), 0.72f);
	}
}

// The share of the dirt a vehicle carries after driving 'distance' metres (VEHICLE_DIRT_BUILDUP_*).
inline float Vehicle_Dirt_Buildup(float distance)
{
	if (!(distance > 0.0f)) {
		return VEHICLE_DIRT_BUILDUP_START;
	}
	return 1.0f - (1.0f - VEHICLE_DIRT_BUILDUP_START) * std::exp(-distance / VEHICLE_DIRT_BUILDUP_SCALE);
}

// The distance driven between two positions (world, metres) along the ground: the horizontal part; 0 for a teleport (longer
// than VEHICLE_DIRT_MAX_STEP) or a broken position.
inline float Vehicle_Dirt_Step(const float from[3], const float to[3])
{
	const float dx = to[0] - from[0], dy = to[1] - from[1];
	const float d = std::sqrt(dx * dx + dy * dy);
	return d >= 0.0f && d <= VEHICLE_DIRT_MAX_STEP ? d : 0.0f;
}

// World -> the vehicle's own space from the vehicle's transform 'to_world' (3x4 by rows: rotation | translation, rigid):
// the transposed rotation and the translation turned back.
inline void Vehicle_Dirt_Frame(const float to_world[12], float out[12])
{
	for (int r = 0; r < 3; ++r) {
		float t = 0.0f;
		for (int c = 0; c < 3; ++c) {
			out[r * 4 + c] = to_world[c * 4 + r];
			t -= to_world[c * 4 + r] * to_world[c * 4 + 3];
		}
		out[r * 4 + 3] = t;
	}
}

// Is a draw's world matrix (4x4, D3D layout) the identity, i.e. a CPU-skinned mesh whose vertices are already in world space?
// Its noise then lives in the vehicle's frame; a rigid sub-object (a turret, a wheel) keeps its own space and turns with it.
inline bool Vehicle_Dirt_Skinned(const float m[16])
{
	for (int i = 0; i < 16; ++i) {
		if (std::fabs(m[i] - ((i % 5) == 0 ? 1.0f : 0.0f)) > 1e-5f) {
			return false;
		}
	}
	return true;
}

// Wet mud: the roughness of the dirt and its colour (x 'rgb' in place) at the ground's wetness 'wet' (0..1).
inline float Vehicle_Dirt_Wet_Roughness(float wet)
{
	wet = std::min(std::max(wet, 0.0f), 1.0f);
	return VEHICLE_DIRT_ROUGHNESS + (VEHICLE_DIRT_WET_ROUGHNESS - VEHICLE_DIRT_ROUGHNESS) * wet;
}
inline void Vehicle_Dirt_Wet_Color(float wet, float rgb[3])
{
	wet = std::min(std::max(wet, 0.0f), 1.0f);
	const float f = 1.0f + (VEHICLE_DIRT_WET_DARKEN - 1.0f) * wet;
	for (int k = 0; k < 3; ++k) {
		rgb[k] *= f;
	}
}

// RT reflections (rt_reflect.comp): how much of a glossy reflection is left where the dirt covers 'share' of the paint with
// its 'roughness': dry dust (0.9) takes it all away, soaked mud (0.35) keeps it. rt_reflect.comp does the same.
inline float Vehicle_Dirt_Reflection_Keep(float share, float roughness)
{
	float t = std::min(std::max((roughness - 0.5f) / 0.4f, 0.0f), 1.0f);
	const float gloss = 1.0f - t * t * (3.0f - 2.0f * t);
	share = std::min(std::max(share, 0.0f), 1.0f);
	return 1.0f + (gloss - 1.0f) * share;
}

// The strength: 'text' (OPENW3D_VEHICLE_DIRT_STRENGTH) overrides VEHICLE_DIRT_STRENGTH, clamped to 0..1.
inline float Vehicle_Dirt_Strength(const char *text)
{
	const float s = text != nullptr && text[0] != '\0' ? float(atof(text)) : VEHICLE_DIRT_STRENGTH;
	return std::min(std::max(s, 0.0f), 1.0f);
}

// Does a sub-object mesh of a vehicle model count for its ground contact and height? Helper boxes (WORLDBOX, BOUNDINGBOX),
// blob shadows and muzzle flashes do not (the capture harness places bare models by the same rule).
inline bool Vehicle_Dirt_Counts_Mesh(const char *name)
{
	return name != nullptr && strstr(name, "BOX") == nullptr && strstr(name, "SHAD") == nullptr && strstr(name, "MUZZLEFLASH") == nullptr &&
		strstr(name, "MZ") == nullptr;
}

// Vehicles that stay clean: harvesters (the issue's call: they belong to the base's look) by their model's name.
inline bool Vehicle_Dirt_Excluded(const char *model_name)
{
	if (model_name == nullptr) {
		return false;
	}
	std::string lower(model_name);
	for (char &c : lower) {
		c = char(tolower((unsigned char)c));
	}
	return lower.find("harv") != std::string::npos || lower.find("hrvst") != std::string::npos;		// (the models are v_gdi_hrvstr, v_nod_hrvstr)
}

// The map's ground colour: the mean colours of the ground pictures drawn on the level, each weighted by the triangles of its
// draws (the caller adds each draw once: terrain comes in chunks of a few dozen triangles). Reset per level.
class VehicleDirtGround
{
public:
	void Reset() { Pictures.clear(); }
	void Add(const std::string &name, const float rgb[3], float triangles)
	{
		if (!(triangles > 0.0f)) {
			return;
		}
		Picture &p = Pictures[name];
		p.Weight += triangles;
		memcpy(p.Rgb, rgb, sizeof(p.Rgb));
	}
	// The weighted mean; the fallback earth when nothing was added.
	void Mean(float out[3]) const
	{
		double sum[3] = { 0.0, 0.0, 0.0 }, weight = 0.0;
		for (const auto &entry : Pictures) {
			for (int k = 0; k < 3; ++k) {
				sum[k] += double(entry.second.Rgb[k]) * entry.second.Weight;
			}
			weight += entry.second.Weight;
		}
		for (int k = 0; k < 3; ++k) {
			out[k] = weight > 0.0 ? float(sum[k] / weight) : VEHICLE_DIRT_FALLBACK[k];
		}
	}
	size_t Count() const { return Pictures.size(); }

private:
	struct Picture { float Rgb[3] = { 0.0f, 0.0f, 0.0f }; float Weight = 0.0f; };
	std::map<std::string, Picture> Pictures;
};

// Entries not refreshed for this long are dropped (a vehicle that was removed without saying so).
const unsigned int VEHICLE_DIRT_STALE_MS = 3000;

// The ground contact of each vehicle this frame, keyed by its model. A key is only compared, never dereferenced, so the
// entry of a model that has been freed (a mission script swapped the vehicle's model) can still be forgotten.
class VehicleDirtTable
{
public:
	// 'now' is the game's sync time in ms. Pinned entries are never dropped as stale.
	void Set(const void *key, const RhiVehicleDirt &dirt, unsigned int now, bool pinned = false)
	{
		if (key == nullptr) {
			return;
		}
		for (size_t i = 0; i < Entries.size(); ) {
			if (Entries[i].Key != key && !Entries[i].Pinned && now - Entries[i].Time > VEHICLE_DIRT_STALE_MS) {
				Entries[i] = Entries.back();
				Entries.pop_back();
			} else {
				++i;
			}
		}
		Entry *found = Lookup(key);
		if (found == nullptr) {
			Entries.push_back(Entry());
			found = &Entries.back();
			found->Key = key;
		}
		found->Dirt = dirt;
		found->Time = now;
		found->Pinned = pinned;
	}
	// Drops the entry of 'key'; false if there was none.
	bool Forget(const void *key)
	{
		for (size_t i = 0; i < Entries.size(); ++i) {
			if (key != nullptr && Entries[i].Key == key) {
				Entries[i] = Entries.back();
				Entries.pop_back();
				return true;
			}
		}
		return false;
	}
	const RhiVehicleDirt *Find(const void *key) const
	{
		for (const Entry &entry : Entries) {
			if (key != nullptr && entry.Key == key) {
				return &entry.Dirt;
			}
		}
		return nullptr;
	}
	size_t Size() const { return Entries.size(); }

private:
	struct Entry { const void *Key = nullptr; RhiVehicleDirt Dirt; unsigned int Time = 0; bool Pinned = false; };
	Entry *Lookup(const void *key)
	{
		for (Entry &entry : Entries) {
			if (entry.Key == key) {
				return &entry;
			}
		}
		return nullptr;
	}
	std::vector<Entry> Entries;
};
