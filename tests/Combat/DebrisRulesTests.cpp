// How many debris chunks an explosion throws (debris_rules.h): vehicle deaths as before, heavy other explosions a few,
// small ones none; the live cap stays.

#include "debris_rules.h"

#include <cmath>
#include <cstring>
#include <string>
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

} // namespace

int main()
{
	// Small explosions (bullets, grenades below the threshold): nothing.
	Check(Debris_Count(false, 0.0f) == 0, "Debris_Count(false, 0) == 0");
	Check(Debris_Count(false, 2.0f) == 0, "Debris_Count(false, 2) == 0");
	Check(Debris_Count(false, 3.99f) == 0, "Debris_Count(false, 3.99) == 0");

	// Heavy explosions: 4 to 8 chunks (enough to read in a still), growing with the radius, capped.
	Check(DEBRIS_HEAVY_MIN == 4 && DEBRIS_HEAVY_MAX == 8, "heavy explosions throw 4 - 8");
	Check(Debris_Count(false, DEBRIS_HEAVY_RADIUS) == 4, "Debris_Count(false, threshold) == 4");
	Check(Debris_Count(false, 8.0f) >= 4 && Debris_Count(false, 8.0f) <= 8, "4 <= Debris_Count(false, 8) <= 8");
	Check(Debris_Count(false, 10.0f) == 8, "Debris_Count(false, 10) == 8");
	Check(Debris_Count(false, 1000.0f) == 8, "Debris_Count(false, 1000) == 8");
	Check(DEBRIS_HEAVY_MAX * 4 <= DEBRIS_MAX_LIVE, "four heavy bursts fit under the live cap");
	int last = 0;
	for (float r = 0.0f; r <= 50.0f; r += 0.25f) {
		int count = Debris_Count(false, r);
		Check(count >= last, "Debris_Count(false, r) monotonic");
		Check(count == 0 || (count >= 4 && count <= 8), "Debris_Count(false, r) is 0 or 4 - 8");
		last = count;
	}
	Check(Debris_Count(false, -1.0f) == 0, "Debris_Count(false, -1) == 0");

	// Heavy explosions: chunks scaled up and launched hard enough to leave the fireball and read in a still.
	Check(Debris_Heavy_Launch(DEBRIS_HEAVY_RADIUS) == DEBRIS_HEAVY_LAUNCH_MIN, "Debris_Heavy_Launch(threshold) == min");
	Check(Debris_Heavy_Launch(1000.0f) == DEBRIS_HEAVY_LAUNCH_MAX, "Debris_Heavy_Launch(1000) == max");
	Check(DEBRIS_HEAVY_LAUNCH_MIN >= 1.2f, "heavy launch at least 1.2 (clears the fireball)");
	Check(DEBRIS_HEAVY_LAUNCH_MAX <= 2.2f, "heavy launch at most 2.2 (stays near the blast)");
	Check(Debris_Heavy_Launch(std::nanf("")) == DEBRIS_HEAVY_LAUNCH_MIN, "Debris_Heavy_Launch(NaN) == min");
	float last_launch = 0.0f;
	for (float r = 0.0f; r <= 50.0f; r += 0.25f) {
		float launch = Debris_Heavy_Launch(r);
		Check(launch >= last_launch, "Debris_Heavy_Launch(r) monotonic");
		Check(launch >= DEBRIS_HEAVY_LAUNCH_MIN && launch <= DEBRIS_HEAVY_LAUNCH_MAX, "Debris_Heavy_Launch(r) in range");
		last_launch = launch;
	}

	// Vehicle deaths: today's base of 4, plus a random 0 - 4 the caller adds, at most 8.
	Check(Debris_Count(true, 0.0f) == 4, "Debris_Count(true, 0) == 4 (today's base)");
	Check(Debris_Count(true, 8.0f) == 4, "Debris_Count(true, 8) == 4 (radius does not matter)");
	Check(DEBRIS_VEHICLE_EXTRA == 4, "DEBRIS_VEHICLE_EXTRA is 4 (4 - 8 as before)");
	Check(DEBRIS_VEHICLE_MAX == 8, "DEBRIS_VEHICLE_MAX is 8");

	// Live cap: positive and unchanged.
	Check(DEBRIS_MAX_LIVE > 0, "DEBRIS_MAX_LIVE > 0");
	Check(DEBRIS_MAX_LIVE == 32, "DEBRIS_MAX_LIVE is 32 (as before)");

	// Piece sets: vehicle deaths throw vehicle parts, every other explosion throws rock pieces, never vehicle parts.
	const DebrisPieceSet vehicle_set = Debris_Pieces(true);
	const DebrisPieceSet ground_set = Debris_Pieces(false);
	Check(vehicle_set.Names == DEBRIS_VEHICLE_PIECES && vehicle_set.Count == DEBRIS_NUM_VEHICLE_PIECES, "vehicle deaths use the vehicle pieces");
	Check(ground_set.Names == DEBRIS_GROUND_PIECES && ground_set.Count == DEBRIS_NUM_GROUND_PIECES, "other explosions use the ground pieces");
	Check(ground_set.Count > 0 && vehicle_set.Count > 0, "both piece sets are filled");
	auto container = [](const char *name) { return std::string(name, std::strchr(name, '.') ? std::strchr(name, '.') - name : std::strlen(name)); };
	for (int g = 0; g < ground_set.Count; g++) {
		const char *piece = ground_set.Names[g];
		Check(std::strchr(piece, '.') != nullptr, "ground piece is a container.mesh name");
		for (int v = 0; v < vehicle_set.Count; v++) {
			Check(container(piece) != container(vehicle_set.Names[v]), "no ground piece comes from a vehicle death explosion");
		}
		static const char * const vehicle_words[] = { "HUMV", "MAM", "BUG", "TNK", "TANK", "HVST", "TRUCK", "MRLS", "ARTLRY", "STELTH", "TREAD", "WHEEL", "HULL", "TURRET", "CHASSIS" };
		for (const char *word : vehicle_words) {
			Check(std::strstr(piece, word) == nullptr, "ground piece names no vehicle part");
		}
	}
	// Rock pieces are 0.5 - 1.2 m as modelled: drawn larger so they read in a still, but no boulders (at most 2x).
	Check(DEBRIS_GROUND_CHUNK_SCALE >= 1.0f && DEBRIS_GROUND_CHUNK_SCALE <= 2.0f, "1 <= DEBRIS_GROUND_CHUNK_SCALE <= 2");

	// Surface-matched pieces: dirt from natural ground, concrete from buildings, rock otherwise (and with no surface).
	Check(Debris_Ground(DEBRIS_SURFACE_DIRT) == DEBRIS_GROUND_DIRT, "dirt throws dirt");
	Check(Debris_Ground(DEBRIS_SURFACE_GRASS) == DEBRIS_GROUND_DIRT, "grass throws dirt");
	Check(Debris_Ground(DEBRIS_SURFACE_SAND) == DEBRIS_GROUND_DIRT, "sand throws dirt");
	Check(Debris_Ground(DEBRIS_SURFACE_MUD) == DEBRIS_GROUND_DIRT, "mud throws dirt");
	Check(Debris_Ground(DEBRIS_SURFACE_TIBERIUM_FIELD) == DEBRIS_GROUND_DIRT, "tiberium field throws dirt");
	Check(Debris_Ground(DEBRIS_SURFACE_CONCRETE) == DEBRIS_GROUND_CONCRETE, "concrete throws concrete");
	Check(Debris_Ground(DEBRIS_SURFACE_LIGHT_METAL) == DEBRIS_GROUND_CONCRETE, "light metal (buildings) throws concrete");
	Check(Debris_Ground(DEBRIS_SURFACE_HEAVY_METAL) == DEBRIS_GROUND_CONCRETE, "heavy metal (buildings) throws concrete");
	Check(Debris_Ground(DEBRIS_SURFACE_ROCK) == DEBRIS_GROUND_ROCK, "rock throws rock");
	Check(Debris_Ground(DEBRIS_SURFACE_DEFAULT) == DEBRIS_GROUND_ROCK, "default surface throws rock (today's look)");
	Check(Debris_Ground(DEBRIS_SURFACE_SNOW) == DEBRIS_GROUND_ROCK, "snow throws rock");
	Check(Debris_Ground(DEBRIS_SURFACE_NONE) == DEBRIS_GROUND_ROCK, "no surface found throws rock");
	Check(Debris_Ground(-5) == DEBRIS_GROUND_ROCK && Debris_Ground(1000) == DEBRIS_GROUND_ROCK, "out of range throws rock");
	Check(Debris_Ground_Texture(DEBRIS_GROUND_ROCK) == nullptr, "rock keeps the pieces' own texture");
	Check(Debris_Ground_Texture(DEBRIS_GROUND_DIRT) != nullptr && Debris_Ground_Texture(DEBRIS_GROUND_CONCRETE) != nullptr, "dirt and concrete swap the texture");
	Check(std::string(Debris_Ground_Texture(DEBRIS_GROUND_DIRT)) != Debris_Ground_Texture(DEBRIS_GROUND_CONCRETE), "dirt and concrete look different");
	Check(Debris_Ground_Texture(DEBRIS_GROUND_COUNT) == nullptr, "Debris_Ground_Texture(COUNT) == nullptr");

	if (Failures == 0) {
		std::cout << "DebrisRulesTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
