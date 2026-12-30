/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

// Lights of aircraft (TransientLights::Submit). The aircraft models carry light sprites (dazzles): a white lamp under the nose
// (REN_VEHICLELIGHT_WHITE on the transports and the Orca, REN_HEADLIGHT on the Apache) and small position lights
// (REN_BLINKLIGHT_*, REN_VEHICLELIGHT_RED on the C-130). Only aircraft have the BLINKLIGHT and VEHICLELIGHT types, so they mark
// the model as an aircraft, whether it is a vehicle or a prop of a mission's cinematic. No game headers: the tests use it
// (tests/Combat/AircraftLampTests.cpp).

#include <algorithm>
#include <cctype>
#include <cmath>

enum class AircraftLamp { NONE, LANDING, POSITION_WHITE, POSITION_RED };

struct AircraftLampLight
{
	float Color[3];
	float Range;			// metres, linear fall-off
	float SpotCos;			// cosine of the cone's half angle; -1: all round, weaker towards the back
	float Direction[3];	// in the model's space (x ahead, z up), unit
};

inline bool Lamp_Name_Starts(const char *name, const char *prefix)
{
	if (name == nullptr) {
		return false;
	}
	for (; *prefix != 0; ++name, ++prefix) {
		if (std::toupper(static_cast<unsigned char>(*name)) != *prefix) {
			return false;
		}
	}
	return true;
}

// Whether a sprite of this dazzle type marks its model as an aircraft.
inline bool Aircraft_Lamp_Marks(const char *type_name)
{
	return Lamp_Name_Starts(type_name, "REN_BLINKLIGHT") || Lamp_Name_Starts(type_name, "REN_VEHICLELIGHT");
}

// What a sprite of this dazzle type is on an aircraft.
inline AircraftLamp Aircraft_Lamp_Kind(const char *type_name)
{
	if (Lamp_Name_Starts(type_name, "REN_VEHICLELIGHT_WHITE") || Lamp_Name_Starts(type_name, "REN_HEADLIGHT")) {
		return AircraftLamp::LANDING;
	}
	if (Lamp_Name_Starts(type_name, "REN_BLINKLIGHT_WHITE")) {
		return AircraftLamp::POSITION_WHITE;
	}
	return Aircraft_Lamp_Marks(type_name) ? AircraftLamp::POSITION_RED : AircraftLamp::NONE;
}

// The light of a lamp. 'night' as TransientLights::Get_Headlight_Need: 1 at night, 0 by day. Unlike the headlights of cars and
// tanks the lamps stay on by day: an aircraft hovers over shadowed ground with its lamp plainly visible.
inline AircraftLampLight Aircraft_Lamp_Light(AircraftLamp kind, float night)
{
	if (kind == AircraftLamp::LANDING) {
		// Down and a little ahead, 70 degrees to each side: the ground below and a cliff ahead.
		// Less at night, when little else lights a wall (concrete near the lamp would burn out) and an aircraft that is a vehicle
		// has its headlight beam ahead as well (VehicleGameObj::Update_Headlight_Beam).
		const float s = 2.2f - 0.8f * night;
		return { { s, 0.97f * s, 0.9f * s }, 32.0f, 0.35f, { 0.6f, 0.0f, -0.8f } };
	}
	const float s = 0.8f - 0.2f * night;
	if (kind == AircraftLamp::POSITION_WHITE) {
		return { { s, s, s }, 10.0f, -1.0f, { 0.0f, 0.0f, -1.0f } };
	}
	return { { s, 0.08f * s, 0.05f * s }, 10.0f, -1.0f, { 0.0f, 0.0f, -1.0f } };
}

// Aircraft far away fade out (150 to 200 m), so distant flyovers cost nothing.
inline float Aircraft_Lamp_Distance_Weight(float distance)
{
	return std::min(std::max((200.0f - distance) / 50.0f, 0.0f), 1.0f);
}

// The vehicles' headlights and the aircraft lamps share a cap: the lowest priority value first (the distance to the eye, larger for
// lights of a small range, in units of the headlights' 38 m).
inline float Spot_Light_Priority(float distance, float range)
{
	return distance * 38.0f / std::max(range, 1.0f);
}

// A kept light's weight; 'first_dropped' is the priority of the first light over the cap (negative: none). Lights fade out over the
// last fifth before it, so one that leaves the cap or takes another's place never pops.
inline float Spot_Light_Cap_Weight(float priority, float first_dropped)
{
	if (first_dropped < 0.0f) {
		return 1.0f;
	}
	return std::min(std::max((first_dropped - priority) / std::max(first_dropped * 0.2f, 1e-3f), 0.0f), 1.0f);
}
