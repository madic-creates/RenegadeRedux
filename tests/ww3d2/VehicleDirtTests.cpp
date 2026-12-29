// Vehicle dirt (rhi_vehicle_dirt.h): the height gradient, where it ends for small and tall vehicles, the dirt colour from the
// map's ground pictures, the strength override, the excluded vehicles and the option row.

#include "rhi_vehicle_dirt.h"
#include "rhi_enhancements.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	// Gradient: full at and below the contact, gone at the fade end, falling in between.
	Check(Vehicle_Dirt_Gradient(-0.3f, 1.2f) == 1.0f, "below the contact: full");
	Check(Vehicle_Dirt_Gradient(0.0f, 1.2f) == 1.0f, "at the contact: full");
	Check(Vehicle_Dirt_Gradient(VEHICLE_DIRT_FULL, 1.2f) == 1.0f, "full up to VEHICLE_DIRT_FULL");
	Check(Vehicle_Dirt_Gradient(1.2f, 1.2f) == 0.0f, "none at the fade end");
	Check(Vehicle_Dirt_Gradient(3.0f, 1.2f) == 0.0f, "none above");
	float last = 1.0f;
	bool falling = true;
	for (float h = 0.0f; h <= 1.3f; h += 0.05f) {
		const float g = Vehicle_Dirt_Gradient(h, 1.2f);
		falling = falling && g <= last + 1e-6f && g >= 0.0f && g <= 1.0f;
		last = g;
	}
	Check(falling, "falls monotonically between 0 and 1");
	const float middle = 0.5f * (VEHICLE_DIRT_FULL + 1.2f);
	Check(Near(Vehicle_Dirt_Gradient(middle, 1.2f), 0.5f, 1e-3f), "half way: half (smoothstep)");

	// Fade end: the upper part of every vehicle stays clean (team colours).
	Check(Vehicle_Dirt_Fade_End(4.0f) == VEHICLE_DIRT_FADE_END, "a tall Mammoth: the fixed 1.5 m");
	Check(Vehicle_Dirt_Fade_End(4.0f) <= 4.0f / 3.0f + 0.2f, "Mammoth: dirt stays in the lower third or so");
	Check(Near(Vehicle_Dirt_Fade_End(2.4f), 2.4f * VEHICLE_DIRT_HEIGHT_SHARE), "an APC: its share of the height");
	Check(Vehicle_Dirt_Fade_End(2.4f) < 2.4f / 2.5f, "APC: below 40 % of the height");
	Check(Vehicle_Dirt_Fade_End(1.0f) == VEHICLE_DIRT_MIN_FADE_END, "a low buggy: at least the wheels");
	Check(Vehicle_Dirt_Fade_End(0.0f) == VEHICLE_DIRT_MIN_FADE_END, "unknown height: the minimum");
	Check(Vehicle_Dirt_Fade_End(-1.0f) == VEHICLE_DIRT_MIN_FADE_END, "bad height: the minimum");
	Check(VEHICLE_DIRT_FULL < VEHICLE_DIRT_MIN_FADE_END, "the full band lies below every fade end");

	// Colour: follows the ground's hue, paler and greyer, within range.
	const float sand[3] = { 0.70f, 0.55f, 0.35f }, earth[3] = { 0.30f, 0.24f, 0.18f }, snow[3] = { 0.95f, 0.96f, 1.0f }, black[3] = { 0.0f, 0.0f, 0.0f };
	float out[3];
	Vehicle_Dirt_Color(sand, out);
	Check(out[0] > out[1] && out[1] > out[2], "sand dust keeps the sand's hue");
	Check(out[0] - out[2] < sand[0] - sand[2], "sand dust is greyer than the sand");
	float dark[3];
	Vehicle_Dirt_Color(earth, dark);
	Check(dark[0] < out[0] && dark[1] < out[1], "dark earth gives darker dirt than sand");
	Vehicle_Dirt_Color(snow, out);
	Check(out[0] <= 0.72f && out[1] <= 0.72f && out[2] <= 0.72f, "snow: grey slush, not white paint");
	Vehicle_Dirt_Color(black, out);
	Check(out[0] >= 0.08f && out[2] >= 0.08f, "black picture: not black paint");

	// Ground: weighted by the triangles of each picture's draws, fallback without any.
	VehicleDirtGround ground;
	ground.Mean(out);
	Check(Near(out[0], VEHICLE_DIRT_FALLBACK[0]) && Near(out[2], VEHICLE_DIRT_FALLBACK[2]), "nothing seen: the fallback earth");
	const float red[3] = { 1.0f, 0.0f, 0.0f }, blue[3] = { 0.0f, 0.0f, 1.0f };
	ground.Add("decal.tga", blue, 0.0f);
	Check(ground.Count() == 0, "empty draws do not count");
	ground.Add("sand.tga", red, 300.0f);
	ground.Add("grass.tga", blue, 60.0f);
	ground.Add("grass.tga", blue, 40.0f);		// another chunk of the same picture
	ground.Mean(out);
	Check(Near(out[0], 0.75f) && Near(out[2], 0.25f), "weighted 3:1 by the triangles");
	Check(ground.Count() == 2, "one entry per picture");
	ground.Add("grass.tga", blue, 200.0f);
	ground.Mean(out);
	Check(Near(out[0], 0.5f) && Near(out[2], 0.5f), "more chunks raise the picture's weight");
	ground.Reset();
	Check(ground.Count() == 0, "reset per level");

	// Strength override.
	Check(Vehicle_Dirt_Strength(nullptr) == VEHICLE_DIRT_STRENGTH, "default strength");
	Check(Vehicle_Dirt_Strength("") == VEHICLE_DIRT_STRENGTH, "empty: default strength");
	Check(Vehicle_Dirt_Strength("0.4") == 0.4f, "override");
	Check(Vehicle_Dirt_Strength("3") == 1.0f && Vehicle_Dirt_Strength("-1") == 0.0f, "clamped to 0..1");

	// Excluded vehicles.
	Check(Vehicle_Dirt_Excluded("V_GDI_HRVSTR") && Vehicle_Dirt_Excluded("v_nod_hrvstr"), "the harvester models stay clean");
	Check(Vehicle_Dirt_Excluded("V_GDI_HARV"), "GDI harvester stays clean");
	Check(Vehicle_Dirt_Excluded("v_nod_harvester"), "Nod harvester stays clean");
	Check(!Vehicle_Dirt_Excluded("V_GDI_MAMMTH") && !Vehicle_Dirt_Excluded("v_nod_buggy") && !Vehicle_Dirt_Excluded(nullptr), "the rest gets dirty");

	// Meshes that count for the contact.
	Check(Vehicle_Dirt_Counts_Mesh("V_GDI_MAMMTH.TRACK01") && Vehicle_Dirt_Counts_Mesh("V_GDI_HUMVEE.WHEEL_FL"), "tracks and wheels count");
	Check(!Vehicle_Dirt_Counts_Mesh("V_GDI_MAMMTH.WORLDBOX") && !Vehicle_Dirt_Counts_Mesh("V_GDI_MAMMTH.BOUNDINGBOX"), "helper boxes do not");
	Check(!Vehicle_Dirt_Counts_Mesh("V_GDI_MAMMTH.SHADOW") && !Vehicle_Dirt_Counts_Mesh("V_GDI_MEDTNK.MUZZLEFLASH") &&
		!Vehicle_Dirt_Counts_Mesh("V_NOD_BUGGY.MZ01") && !Vehicle_Dirt_Counts_Mesh(nullptr), "shadows and muzzle flashes do not");

	// Contact table: keys are never dereferenced (a freed model's address can be forgotten safely), stale entries go,
	// pinned ones stay, a reused key is overwritten.
	{
		VehicleDirtTable table;
		const void *freed = reinterpret_cast<const void *>(uintptr_t(0x10));		// would crash if touched
		const void *other = reinterpret_cast<const void *>(uintptr_t(0x20));
		const void *pinned = reinterpret_cast<const void *>(uintptr_t(0x30));
		RhiVehicleDirt a = {}, b = {};
		a.Height = 2.0f;
		b.Height = 3.0f;
		table.Set(freed, a, 1000);
		table.Set(pinned, a, 1000, true);
		Check(table.Find(freed) != nullptr && table.Find(freed)->Height == 2.0f, "set and found");
		table.Set(freed, b, 1100);
		Check(table.Size() == 2 && table.Find(freed)->Height == 3.0f, "same key overwritten, not added");
		Check(table.Forget(freed) && table.Find(freed) == nullptr && table.Size() == 1, "forget drops the entry by key");
		Check(!table.Forget(freed), "forgetting twice is harmless");
		table.Set(other, a, 1000);
		table.Set(freed, a, 1000 + VEHICLE_DIRT_STALE_MS + 1);
		Check(table.Find(other) == nullptr, "stale entries dropped on the next set");
		Check(table.Find(pinned) != nullptr, "pinned entries never stale");
		Check(table.Find(nullptr) == nullptr && !table.Forget(nullptr), "null key");
	}

	// Option row.
	const RhiEnhancementInfo &row = Rhi_Enhancement_Info(RhiEnhancement::VEHICLE_DIRT);
	Check(std::strcmp(row.ini_key, "VehicleDirt") == 0, "INI name");
	Check(std::strcmp(row.flag, "--vehicle-dirt") == 0, "flag");
	Check(row.env != nullptr && std::strcmp(row.env, "OPENW3D_VEHICLE_DIRT") == 0, "env");
	Check(row.default_on && !row.needs_ray_query && !row.restart, "on by default, RT and raster, live");

	// Build-up over drive distance: the start share when standing, rising, approaching all of it.
	Check(Near(Vehicle_Dirt_Buildup(0.0f), VEHICLE_DIRT_BUILDUP_START), "fresh vehicle: the start share");
	Check(Near(Vehicle_Dirt_Buildup(-5.0f), VEHICLE_DIRT_BUILDUP_START) && Near(Vehicle_Dirt_Buildup(NAN), VEHICLE_DIRT_BUILDUP_START), "broken distance: the start");
	Check(VEHICLE_DIRT_BUILDUP_START > 0.0f && VEHICLE_DIRT_BUILDUP_START < 1.0f, "start between clean and full");
	{
		float last = Vehicle_Dirt_Buildup(0.0f);
		bool rising = true;
		for (float d = 10.0f; d <= 1000.0f; d += 10.0f) {
			const float a = Vehicle_Dirt_Buildup(d);
			rising = rising && a > last && a <= 1.0f;
			last = a;
		}
		Check(rising, "build-up rises with the distance, at most 1");
		Check(Vehicle_Dirt_Buildup(300.0f) > 0.9f, "most of it after 300 m");
		Check(Vehicle_Dirt_Buildup(3000.0f) > 0.999f, "all of it after a long drive");
	}
	// Steps: horizontal distance, teleports and broken positions count nothing.
	{
		const float a[3] = { 0.0f, 0.0f, 0.0f }, b[3] = { 3.0f, 4.0f, 9.0f }, far[3] = { 100.0f, 0.0f, 0.0f }, nan[3] = { NAN, 0.0f, 0.0f };
		Check(Near(Vehicle_Dirt_Step(a, b), 5.0f), "step: along the ground, height ignored");
		Check(Vehicle_Dirt_Step(a, far) == 0.0f, "step: a teleport counts nothing");
		Check(Vehicle_Dirt_Step(a, nan) == 0.0f, "step: a broken position counts nothing");
	}
	// Frame: world -> the vehicle's own space inverts its rigid transform.
	{
		// turned 90 degrees about z, standing at (10, 20, 3)
		const float to_world[12] = { 0.0f, -1.0f, 0.0f, 10.0f, 1.0f, 0.0f, 0.0f, 20.0f, 0.0f, 0.0f, 1.0f, 3.0f };
		float frame[12];
		Vehicle_Dirt_Frame(to_world, frame);
		const float local[3] = { 1.5f, -2.0f, 0.5f };
		float world[3], back[3];
		for (int r = 0; r < 3; ++r) {
			world[r] = to_world[r * 4] * local[0] + to_world[r * 4 + 1] * local[1] + to_world[r * 4 + 2] * local[2] + to_world[r * 4 + 3];
		}
		for (int r = 0; r < 3; ++r) {
			back[r] = frame[r * 4] * world[0] + frame[r * 4 + 1] * world[1] + frame[r * 4 + 2] * world[2] + frame[r * 4 + 3];
		}
		Check(Near(back[0], local[0]) && Near(back[1], local[1]) && Near(back[2], local[2]), "frame: a point on the hull comes back to its own place");
		RhiVehicleDirt fresh;
		Check(fresh.Amount == 1.0f && fresh.Frame[0] == 1.0f && fresh.Frame[5] == 1.0f && fresh.Frame[10] == 1.0f && fresh.Frame[3] == 0.0f, "defaults: all the dirt, identity frame");
	}
	// Skinned meshes: identity world.
	{
		float m[16] = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 };
		Check(Vehicle_Dirt_Skinned(m), "identity world: skinned");
		m[12] = 4.0f;
		Check(!Vehicle_Dirt_Skinned(m), "moved: a rigid sub-object");
		m[12] = 0.0f;
		m[0] = 0.0f; m[1] = 1.0f; m[4] = -1.0f; m[5] = 0.0f;
		Check(!Vehicle_Dirt_Skinned(m), "turned: a rigid sub-object");
	}
	// Wet mud: rougher dry, glossy soaked, darker when wet, clamped.
	Check(Near(Vehicle_Dirt_Wet_Roughness(0.0f), VEHICLE_DIRT_ROUGHNESS), "dry dirt: its roughness");
	Check(Near(Vehicle_Dirt_Wet_Roughness(1.0f), VEHICLE_DIRT_WET_ROUGHNESS) && Near(Vehicle_Dirt_Wet_Roughness(3.0f), VEHICLE_DIRT_WET_ROUGHNESS), "soaked mud: glossy, clamped");
	Check(Vehicle_Dirt_Wet_Roughness(0.5f) < VEHICLE_DIRT_ROUGHNESS && Vehicle_Dirt_Wet_Roughness(0.5f) > VEHICLE_DIRT_WET_ROUGHNESS, "half wet: between");
	{
		float dry[3] = { 0.5f, 0.4f, 0.3f }, wet[3] = { 0.5f, 0.4f, 0.3f };
		Vehicle_Dirt_Wet_Color(0.0f, dry);
		Vehicle_Dirt_Wet_Color(1.0f, wet);
		Check(Near(dry[0], 0.5f) && Near(dry[2], 0.3f), "dry: colour unchanged");
		Check(Near(wet[0], 0.5f * VEHICLE_DIRT_WET_DARKEN) && wet[1] < 0.4f, "soaked: darker");
	}
	// RT reflections: dry dust takes the reflection away where it covers the paint, soaked mud keeps it.
	Check(Near(Vehicle_Dirt_Reflection_Keep(0.0f, VEHICLE_DIRT_ROUGHNESS), 1.0f), "no dirt: the reflection stays");
	Check(Near(Vehicle_Dirt_Reflection_Keep(1.0f, VEHICLE_DIRT_ROUGHNESS), 0.0f), "dry dust everywhere: none");
	Check(Near(Vehicle_Dirt_Reflection_Keep(0.5f, VEHICLE_DIRT_ROUGHNESS), 0.5f), "half covered: half");
	Check(Near(Vehicle_Dirt_Reflection_Keep(1.0f, VEHICLE_DIRT_WET_ROUGHNESS), 1.0f), "soaked mud: reflects");

	if (Failures == 0) {
		std::cout << "vehicle dirt tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
