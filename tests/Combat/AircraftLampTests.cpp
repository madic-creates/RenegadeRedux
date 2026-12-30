// Lights of aircraft (aircraft_lamp.h): which light sprites are lamps, what light they give, and how the shared cap of
// the spot lights fades them in and out.

#include "aircraft_lamp.h"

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

bool Near(float a, float b, float tolerance = 1e-4f) { return std::fabs(a - b) <= tolerance; }

} // namespace

int main()
{
	// The sprites of the shipped aircraft models, and those of cars, tanks and street lamps.
	Check(Aircraft_Lamp_Marks("REN_VEHICLELIGHT_WHITE") && Aircraft_Lamp_Marks("REN_BLINKLIGHT_RED") &&
		Aircraft_Lamp_Marks("ren_blinklight_white") && Aircraft_Lamp_Marks("REN_VEHICLELIGHT_RED"), "aircraft sprites");
	Check(!Aircraft_Lamp_Marks("REN_HEADLIGHT") && !Aircraft_Lamp_Marks("REN_BRAKELIGHT") && !Aircraft_Lamp_Marks("REN_L5_STREETLIGHT") &&
		!Aircraft_Lamp_Marks("REN_NUKE") && !Aircraft_Lamp_Marks("") && !Aircraft_Lamp_Marks(nullptr), "other sprites");

	Check(Aircraft_Lamp_Kind("REN_VEHICLELIGHT_WHITE") == AircraftLamp::LANDING, "transport and Orca lamp");
	Check(Aircraft_Lamp_Kind("REN_HEADLIGHT") == AircraftLamp::LANDING, "Apache lamp");
	Check(Aircraft_Lamp_Kind("REN_VEHICLELIGHT_RED") == AircraftLamp::POSITION_RED, "C-130 wing tip");
	Check(Aircraft_Lamp_Kind("REN_BLINKLIGHT_RED") == AircraftLamp::POSITION_RED, "blinking red");
	Check(Aircraft_Lamp_Kind("REN_BLINKLIGHT_WHITE") == AircraftLamp::POSITION_WHITE, "blinking white");
	Check(Aircraft_Lamp_Kind("REN_BRAKELIGHT") == AircraftLamp::NONE && Aircraft_Lamp_Kind(nullptr) == AircraftLamp::NONE, "no lamp");

	const AircraftLampLight day = Aircraft_Lamp_Light(AircraftLamp::LANDING, 0.0f);
	const AircraftLampLight night = Aircraft_Lamp_Light(AircraftLamp::LANDING, 1.0f);
	const AircraftLampLight red = Aircraft_Lamp_Light(AircraftLamp::POSITION_RED, 0.0f);
	Check(day.Color[0] >= 1.0f, "the landing light shows by day too (shadowed ground under it)");
	Check(night.Color[0] < day.Color[0] && night.Color[0] >= 1.0f, "less at night, against burnt out walls, but clearly there");
	Check(red.Color[0] > 5.0f * red.Color[1] && red.Color[0] > 5.0f * red.Color[2], "red sprite, red light");
	Check(red.Range < 0.5f * day.Range && red.Color[0] < day.Color[0], "position lights are small");
	Check(day.SpotCos > -1.0f && day.SpotCos < 0.7f && red.SpotCos >= -1.0f, "spot lights, wide ones");

	// The landing light shines down and a little ahead: the ground straight below and a cliff ahead at the lamp's height are
	// in its cone, what is above or behind at its height is not.
	const float *dir = day.Direction;		// x ahead, z up
	Check(Near(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2], 1.0f), "unit direction");
	Check(-dir[2] > day.SpotCos + 0.2f, "straight below is well inside the cone");
	Check(dir[0] > day.SpotCos, "straight ahead is inside the cone");
	Check(dir[2] < day.SpotCos && -dir[0] < day.SpotCos, "above and behind are outside");

	// The cap: the priority grows with the distance, faster for small lights.
	Check(Spot_Light_Priority(20.0f, 38.0f) < Spot_Light_Priority(30.0f, 38.0f), "near first");
	Check(Spot_Light_Priority(20.0f, 38.0f) < Spot_Light_Priority(20.0f, 10.0f), "large first");
	// The first one left out sets the edge: a light at the edge has faded out, so two lights swapping places never pop.
	Check(Near(Spot_Light_Cap_Weight(50.0f, 50.0f), 0.0f), "none at the edge");
	Check(Near(Spot_Light_Cap_Weight(49.9f, 50.0f), 0.0f, 0.02f), "nearly none just inside");
	Check(Near(Spot_Light_Cap_Weight(20.0f, 50.0f), 1.0f), "full well inside");
	Check(Near(Spot_Light_Cap_Weight(20.0f, -1.0f), 1.0f), "full when nothing is left out");
	float last = 1.0f;
	for (float p = 30.0f; p <= 60.0f; p += 0.5f) {
		const float w = Spot_Light_Cap_Weight(p, 50.0f);
		Check(w <= last + 1e-6f && last - w < 0.1f && w >= 0.0f, "falls smoothly toward the edge");
		last = w;
	}

	Check(Near(Aircraft_Lamp_Distance_Weight(100.0f), 1.0f) && Near(Aircraft_Lamp_Distance_Weight(400.0f), 0.0f) &&
		Aircraft_Lamp_Distance_Weight(175.0f) > 0.0f && Aircraft_Lamp_Distance_Weight(175.0f) < 1.0f, "far away: fades out");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "aircraft lamp tests passed\n";
	return 0;
}
