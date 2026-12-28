#pragma once

#include <cstdio>
#include <vector>

// Where render capture runs (--capture-map, rendercapture.cpp) put the player, and when they count it as fallen out
// of the map. A mission map loaded as a practice map has no multiplayer spawner, so the game puts the player at the
// origin (SpawnManager::Get_Multiplayer_Spawn_Location); on M05 and M07 nothing is under it there, and it falls under
// the level during the settle frames. The generated spawn_* views then look up at the underside of the terrain, and
// a --capture-play run follows a falling player. Capture runs move such a player to a spawner with ground under it
// (the mission's own start first), and flag a run whose player still ends up below the level.

const int CAPTURE_STAR_KEEP = -1;		// ground under the player: it stays where the game put it
const int CAPTURE_STAR_NOWHERE = -2;	// no ground under it and no candidate spawner with ground

// star_has_ground: ground under the player's spawn; candidate_has_ground: the same for each candidate spawner, in
// order of preference. Returns CAPTURE_STAR_KEEP, the index of the candidate to use, or CAPTURE_STAR_NOWHERE.
inline int Choose_Capture_Star_Spawn(bool star_has_ground, const std::vector<bool> &candidate_has_ground)
{
	if (star_has_ground) {
		return CAPTURE_STAR_KEEP;
	}
	for (size_t i = 0; i < candidate_has_ground.size(); ++i) {
		if (candidate_has_ground[i]) {
			return int(i);
		}
	}
	return CAPTURE_STAR_NOWHERE;
}

// Below the lowest point of the level's geometry (PhysicsSceneClass::Get_Level_Extents) by more than a margin:
// nothing is under the player any more. Basements and tunnels lie above that floor.
const float CAPTURE_STAR_OUT_MARGIN = 2.0f;

inline bool Is_Capture_Star_Out_Of_Map(float star_z, float level_floor_z)
{
	return star_z < level_floor_z - CAPTURE_STAR_OUT_MARGIN;
}

// OPENW3D_CAPTURE_PLAYER_AT="x y facing_degrees [z]": a capture run puts the player there once the level is loaded
// (walks into building corners with OPENW3D_PLAY_INPUT). Without z on the ground under x y, with z at that height
// (inside a building, on a roof).
struct CaptureStarAt
{
	float X = 0.0f;
	float Y = 0.0f;
	float Degrees = 0.0f;
	bool HasZ = false;
	float Z = 0.0f;
};

inline bool Parse_Capture_Star_At(const char *text, CaptureStarAt &at)
{
	at = CaptureStarAt();
	if (text == nullptr) {
		return false;
	}
	float x = 0.0f, y = 0.0f, deg = 0.0f, z = 0.0f;
	const int n = sscanf(text, "%f %f %f %f", &x, &y, &deg, &z);
	if (n < 3) {
		return false;
	}
	at.X = x;
	at.Y = y;
	at.Degrees = deg;
	at.HasZ = n == 4;
	at.Z = at.HasZ ? z : 0.0f;
	return true;
}
