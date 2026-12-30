// Impact effects (rhi_impact_effects.h): which surface gets which impact package, how big by weapon and distance,
// the limits that keep big fights readable, and the ring on water.

#include "rhi_impact_effects.h"

#include <cmath>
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
	// Surface to package.
	Check(Impact_Package(IMPACT_SURFACE_CONCRETE) == ImpactPackage::STONE, "concrete: dust and chips");
	Check(Impact_Package(IMPACT_SURFACE_ROCK) == ImpactPackage::STONE, "rock: dust and chips");
	Check(Impact_Package(IMPACT_SURFACE_DEFAULT) == ImpactPackage::STONE, "the default surface: dust and chips");
	Check(Impact_Package(IMPACT_SURFACE_SAND) == ImpactPackage::GROUND, "sand: a kick of earth");
	Check(Impact_Package(IMPACT_SURFACE_DIRT) == ImpactPackage::GROUND, "dirt: a kick of earth");
	Check(Impact_Package(IMPACT_SURFACE_MUD) == ImpactPackage::GROUND, "mud: a kick of earth");
	Check(Impact_Package(IMPACT_SURFACE_GRASS) == ImpactPackage::GROUND, "grass: a kick of earth");
	Check(Impact_Package(IMPACT_SURFACE_TIBERIUM_FIELD) == ImpactPackage::GROUND, "Tiberium field: a kick of earth");
	Check(Impact_Package(IMPACT_SURFACE_WOOD) == ImpactPackage::WOOD, "wood: splinters");
	Check(Impact_Package(IMPACT_SURFACE_SNOW) == ImpactPackage::SNOW, "snow: powder");
	Check(Impact_Package(IMPACT_SURFACE_ICE) == ImpactPackage::SNOW, "ice: powder");
	Check(Impact_Package(IMPACT_SURFACE_WATER) == ImpactPackage::WATER, "water: spray and ring");
	Check(Impact_Package(IMPACT_SURFACE_WATER_PERMEABLE) == ImpactPackage::WATER, "water that bullets pass (the Islands sea): spray and ring");
	Check(Impact_Package(IMPACT_SURFACE_TIBERIUM_WATER) == ImpactPackage::WATER, "Tiberium water: spray and ring");
	Check(Impact_Package(IMPACT_SURFACE_TIBERIUM_WATER_PERMEABLE) == ImpactPackage::WATER, "Tiberium water bullets pass: spray and ring");
	Check(Impact_Package(IMPACT_SURFACE_UNDERWATER_DIRT) == ImpactPackage::NONE, "no dust from the sea floor under the water");
	Check(Impact_Package(IMPACT_SURFACE_UNDERWATER_TIBERIUM_DIRT) == ImpactPackage::NONE, "nor from Tiberium sea floor");
	Check(Impact_Package(IMPACT_SURFACE_LIGHT_METAL) == ImpactPackage::NONE, "light metal keeps the sparks");
	Check(Impact_Package(IMPACT_SURFACE_HEAVY_METAL) == ImpactPackage::NONE, "heavy metal keeps the sparks");
	Check(Impact_Package(IMPACT_SURFACE_FLESH) == ImpactPackage::NONE, "nothing on flesh");
	Check(Impact_Package(IMPACT_SURFACE_GLASS) == ImpactPackage::NONE, "nothing on glass");
	Check(Impact_Package(IMPACT_SURFACE_FOLIAGE_PERMEABLE) == ImpactPackage::NONE, "nothing on foliage");
	Check(Impact_Package(-1) == ImpactPackage::NONE, "nothing on no surface");
	Check(Impact_Package(99) == ImpactPackage::NONE, "nothing on an unknown surface");

	// Weapon scale.
	Check(Impact_Weapon_Scale(IMPACT_HITTER_BULLET) == 1.0f, "a rifle round is the reference");
	Check(Impact_Weapon_Scale(IMPACT_HITTER_BULLET_SNIPER) > Impact_Weapon_Scale(IMPACT_HITTER_BULLET), "a sniper round throws more");
	Check(Impact_Weapon_Scale(IMPACT_HITTER_BULLET_SHOTGUN) < Impact_Weapon_Scale(IMPACT_HITTER_BULLET), "a pellet throws less");
	Check(Impact_Weapon_Scale(IMPACT_HITTER_BULLET_SILENCED) > 0.0f && Impact_Weapon_Scale(IMPACT_HITTER_BULLET_SILENCED) < 1.0f, "a silenced round a little less");
	Check(Impact_Weapon_Scale(12) == 0.0f, "lasers bring their own effect");
	Check(Impact_Weapon_Scale(2) == 0.0f, "footsteps throw nothing");

	// Counts.
	{
		const ImpactCounts stone = Impact_Counts(ImpactPackage::STONE, 1.0f);
		Check(stone.Dust >= 2 && stone.Dust <= 4, "stone: 2-4 dust puffs");
		Check(stone.Chips >= 4 && stone.Chips <= 8, "stone: 4-8 chips");
		Check(stone.Spray == 0 && stone.Mist == 0 && !stone.Ring, "stone: no spray");
		const ImpactCounts water = Impact_Counts(ImpactPackage::WATER, 1.0f);
		Check(water.Spray > 0 && water.Mist > 0 && water.Ring, "water: spray, mist and a ring");
		Check(water.Dust == 0 && water.Chips == 0, "water: no dust, no chips");
		const ImpactCounts none = Impact_Counts(ImpactPackage::NONE, 1.0f);
		Check(none.Dust == 0 && none.Chips == 0 && none.Spray == 0 && none.Mist == 0 && !none.Ring, "no package: nothing");
		const ImpactCounts zero = Impact_Counts(ImpactPackage::STONE, 0.0f);
		Check(zero.Dust == 0 && zero.Chips == 0, "scale 0: nothing");
		Check(Impact_Counts(ImpactPackage::STONE, 1.7f).Chips > stone.Chips, "a sniper round throws more chips");
		Check(Impact_Counts(ImpactPackage::STONE, 0.6f).Dust >= 2, "a pellet still shows a puff");
		Check(Impact_Counts(ImpactPackage::STONE, 50.0f).Chips <= 2 * 7 + 1, "counts are capped");
		const ImpactCounts ground = Impact_Counts(ImpactPackage::GROUND, 1.0f);
		Check(ground.Chips > stone.Chips, "soft ground throws more clods than concrete chips");
	}

	// Colours: chips darker than their dust, snow and water white.
	{
		float dust[3], chip[3];
		Impact_Dust_Color(IMPACT_SURFACE_CONCRETE, dust);
		Impact_Chip_Color(IMPACT_SURFACE_CONCRETE, chip);
		Check(chip[0] < dust[0] && chip[1] < dust[1] && chip[2] < dust[2], "concrete chips darker than the dust");
		Impact_Dust_Color(IMPACT_SURFACE_DIRT, dust);
		Check(dust[0] > dust[2] + 0.1f, "dirt dust is brown");
		Impact_Dust_Color(IMPACT_SURFACE_WATER, dust);
		Check(dust[0] > 0.85f && dust[1] > 0.85f && dust[2] > 0.85f, "spray is white");
		Impact_Dust_Color(IMPACT_SURFACE_SNOW, dust);
		Check(dust[2] > 0.95f, "snow powder is white");
	}

	// Every part ends within the option's rule (a burst lasts at most 1.2 s).
	Check(IMPACT_DUST_LIFE <= IMPACT_MAX_LIFE && IMPACT_CHIP_LIFE <= IMPACT_MAX_LIFE && IMPACT_SPRAY_LIFE <= IMPACT_MAX_LIFE &&
		IMPACT_MIST_LIFE <= IMPACT_MAX_LIFE && IMPACT_RING_LIFE <= IMPACT_MAX_LIFE, "nothing lasts longer than 1.2 s");
	Check(IMPACT_MAX_LIFE <= 1.2f, "the rule");
	Check(IMPACT_SPRAY_SPEED * IMPACT_SPRAY_SPEED / (2.0f * 9.8f) >= 0.6f &&
		IMPACT_SPRAY_SPEED * IMPACT_SPRAY_SPEED / (2.0f * 9.8f) <= 1.4f, "the spray column is 0.6-1.4 m high");
	Check(IMPACT_DUST_SIZE_END >= 0.4f && IMPACT_DUST_SIZE_END <= 1.2f, "the dust burst grows to 0.4-1.2 m");

	// Distance growth: a far hit still covers IMPACT_MIN_PIXELS, a near one is not grown, growth is capped.
	{
		const float ppm = 1440.0f / (2.0f * std::tan(0.5f * 1.0472f));		// 1440 lines, 60 degrees
		Check(Impact_Distance_Growth(10.0f, 0.5f, ppm) == 1.0f, "no growth at 10 m");
		Check(Impact_Distance_Growth(5.0f, 0.5f, ppm) == 1.0f, "never shrunk");
		const float small_ppm = 360.0f / (2.0f * std::tan(0.5f * 1.0472f));	// a small window
		const float far = Impact_Distance_Growth(70.0f, 0.3f, small_ppm);
		Check(far > 1.0f, "grown far away on a small screen");
		Check(far <= IMPACT_MAX_DISTANCE_GROWTH, "growth capped");
		Check(std::fabs(0.3f * far * small_ppm / 70.0f - IMPACT_MIN_PIXELS) < 0.01f || far == IMPACT_MAX_DISTANCE_GROWTH, "grown to the minimum pixels");
		Check(Impact_Distance_Growth(1e6f, 0.3f, small_ppm) == IMPACT_MAX_DISTANCE_GROWTH, "capped at any distance");
		Check(Impact_Distance_Growth(0.0f, 0.3f, ppm) == 1.0f, "no growth for a bad distance");
		Check(Impact_Distance_Growth(10.0f, 0.3f, 0.0f) == 1.0f, "no growth without a camera");
	}

	// Limits.
	Check(Impact_Wanted(true, ImpactPackage::STONE, 1.0f, 10.0f, 0, 0), "a near hit gets its package");
	Check(!Impact_Wanted(false, ImpactPackage::STONE, 1.0f, 10.0f, 0, 0), "option off: none");
	Check(!Impact_Wanted(true, ImpactPackage::NONE, 1.0f, 10.0f, 0, 0), "no package for the surface: none");
	Check(!Impact_Wanted(true, ImpactPackage::STONE, 0.0f, 10.0f, 0, 0), "no package for the weapon: none");
	Check(!Impact_Wanted(true, ImpactPackage::STONE, 1.0f, IMPACT_MAX_DISTANCE + 1.0f, 0, 0), "too far: none");
	Check(!Impact_Wanted(true, ImpactPackage::STONE, 1.0f, 10.0f, IMPACT_MAX_BURSTS, 0), "too many alive: none");
	Check(!Impact_Wanted(true, ImpactPackage::STONE, 1.0f, 10.0f, 0, IMPACT_MAX_NEW_PER_FRAME), "too many this frame: none");
	Check(IMPACT_MAX_NEW_PER_FRAME >= 1 && IMPACT_MAX_NEW_PER_FRAME < IMPACT_MAX_BURSTS, "per-frame cap below the total");

	// The ring on water.
	Check(Impact_Ring_Radius(0.0f) < Impact_Ring_Radius(0.5f) && Impact_Ring_Radius(0.5f) < Impact_Ring_Radius(IMPACT_RING_LIFE), "the ring grows");
	Check(std::fabs(Impact_Ring_Radius(IMPACT_RING_LIFE) - IMPACT_RING_RADIUS_END) < 1e-5f, "to its end radius");
	Check(Impact_Ring_Radius(10.0f) == Impact_Ring_Radius(IMPACT_RING_LIFE), "and stays there");
	Check(Impact_Ring_Radius(0.25f) - Impact_Ring_Radius(0.0f) > Impact_Ring_Radius(IMPACT_RING_LIFE) - Impact_Ring_Radius(IMPACT_RING_LIFE - 0.25f), "fast first, slow later");
	Check(Impact_Ring_Opacity(0.0f) == 0.0f, "fades in");
	Check(Impact_Ring_Opacity(0.15f) > 0.4f, "clearly visible early");
	Check(Impact_Ring_Opacity(0.3f) > Impact_Ring_Opacity(0.8f), "fades out");
	Check(Impact_Ring_Opacity(IMPACT_RING_LIFE) == 0.0f && Impact_Ring_Opacity(5.0f) == 0.0f, "gone at the end");
	Check(Impact_Ring_Opacity(-1.0f) == 0.0f, "nothing before it starts");

	// The water parts at night (the moon lights the level): foam in moonlight, not white.
	{
		float day[3], night[3], old[3];
		Impact_Water_Light(false, IMPACT_WATER_NIGHT_LEVEL, day);
		Impact_Water_Light(true, IMPACT_WATER_NIGHT_LEVEL, night);
		Impact_Water_Light(true, 1.0f, old);
		Check(day[0] == 1.0f && day[1] == 1.0f && day[2] == 1.0f, "by day the spray keeps its colour");
		Check(old[0] == 1.0f && old[1] == 1.0f && old[2] == 1.0f, "level 1: at night too");
		const float luma = 0.299f * night[0] + 0.587f * night[1] + 0.114f * night[2];
		Check(luma <= 0.5f, "at night clearly dimmer");
		Check(luma >= 0.15f, "but readable on dark water");
		Check(night[2] > night[0], "and cooler");
		Check(night[0] > 0.0f && night[2] <= 1.0f, "in range");
		Impact_Water_Light(true, std::nanf(""), night);
		Check(night[0] > 0.0f && night[0] < 1.0f, "a bad level counts as the default");
		Impact_Water_Light(true, 5.0f, night);
		Check(night[0] == 1.0f && night[2] == 1.0f, "never brighter than by day");
	}
	// The game's own splash emitter follows for bullets on water only (steam, flames and footsteps keep theirs).
	Check(Impact_Dims_Game_Splash(true, IMPACT_SURFACE_WATER, IMPACT_HITTER_BULLET), "a bullet on water at night");
	Check(Impact_Dims_Game_Splash(true, IMPACT_SURFACE_WATER_PERMEABLE, IMPACT_HITTER_BULLET_SNIPER), "a sniper round on the sea at night");
	Check(!Impact_Dims_Game_Splash(false, IMPACT_SURFACE_WATER, IMPACT_HITTER_BULLET), "not by day");
	Check(!Impact_Dims_Game_Splash(true, IMPACT_SURFACE_CONCRETE, IMPACT_HITTER_BULLET), "not on a wall");
	Check(!Impact_Dims_Game_Splash(true, IMPACT_SURFACE_WATER, 12), "not a laser's effect");

	if (Failures == 0) {
		std::cout << "impact effects tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
