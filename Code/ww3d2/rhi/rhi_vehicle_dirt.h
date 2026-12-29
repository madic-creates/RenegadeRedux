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
// unit up axis, and its height (metres).
struct RhiVehicleDirt
{
	float Ground[3];
	float Up[3];
	float Height;
};

constexpr float VEHICLE_DIRT_STRENGTH = 0.85f;		// share of the picture the dirt covers at the ground (OPENW3D_VEHICLE_DIRT_STRENGTH)
constexpr float VEHICLE_DIRT_FULL = 0.3f;			// metres above the contact: full strength below
constexpr float VEHICLE_DIRT_FADE_END = 1.5f;		// metres: none above
constexpr float VEHICLE_DIRT_HEIGHT_SHARE = 0.38f;	// the fade ends at most at this share of the vehicle's height
constexpr float VEHICLE_DIRT_MIN_FADE_END = 0.8f;	// ... but not below this (a low buggy still gets dirty wheels)
constexpr float VEHICLE_DIRT_ROUGHNESS = 0.9f;		// roughness of the dirt (generated materials: no sun highlight on it)
constexpr float VEHICLE_DIRT_DUST_DESATURATE = 0.15f;	// dust is paler and greyer than the ground it came from
constexpr float VEHICLE_DIRT_DUST_LIFT = 1.15f;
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
	struct Entry { const void *Key = nullptr; RhiVehicleDirt Dirt = {}; unsigned int Time = 0; bool Pinned = false; };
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
