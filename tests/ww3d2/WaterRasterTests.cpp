// Raster water for GPUs without ray tracing (vk_water_raster.h): Fresnel, shore foam, depth tint, which surfaces are water
// and when the raster path runs instead of the ray traced one.

#include "vk_water_raster.h"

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

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }

} // namespace

int main()
{
	using namespace vkrhi;

	// Schlick with f0 0.02: looking straight down little is reflected, at grazing angles everything.
	Check(WATER_F0 == 0.02f, "WATER_F0 is 0.02");
	Check(Near(Water_Fresnel(1.0f), 0.02f, 1e-4f), "Water_Fresnel(1) == 0.02");
	Check(Near(Water_Fresnel(0.0f), 1.0f, 1e-6f), "Water_Fresnel(0) == 1");
	float previous = 2.0f;
	bool falling = true;
	for (float nv = 0.0f; nv <= 1.0f; nv += 0.05f) {
		const float f = Water_Fresnel(nv);
		falling = falling && f <= previous && f >= WATER_F0 - 1e-6f && f <= 1.0f;
		previous = f;
	}
	Check(falling, "Water_Fresnel falls from 1 to f0 as the view turns to the normal");
	Check(Near(Water_Fresnel(-0.5f), 1.0f, 1e-6f) && Near(Water_Fresnel(2.0f), 0.02f, 1e-4f), "Water_Fresnel clamps n.v to 0..1");
	Check(!std::isnan(Water_Fresnel(NAN)), "Water_Fresnel(NaN) is a number");

	// Foam where the water is shallow: full at the waterline, gone from SHORE_FOAM_DEPTH on.
	Check(SHORE_FOAM_DEPTH == 1.5f, "SHORE_FOAM_DEPTH is 1.5 m");
	Check(Shore_Foam(0.0f) == 1.0f, "Shore_Foam(0) == 1");
	Check(Shore_Foam(1.5f) == 0.0f, "Shore_Foam(1.5) == 0");
	Check(Shore_Foam(10.0f) == 0.0f, "Shore_Foam beyond 1.5 m is 0");
	Check(Shore_Foam(-0.2f) == 1.0f, "Shore_Foam of ground in front of the water (negative depth) is 1");
	Check(!std::isnan(Shore_Foam(NAN)) && Shore_Foam(NAN) == 0.0f, "Shore_Foam(NaN) is 0");
	previous = 2.0f;
	falling = true;
	for (float d = 0.0f; d <= 2.0f; d += 0.05f) {
		const float f = Shore_Foam(d);
		falling = falling && f <= previous && f >= 0.0f && f <= 1.0f;
		previous = f;
	}
	Check(falling, "Shore_Foam never rises with depth");

	// How much of the ground shows through: all of it at the waterline, little at a few times the clarity.
	Check(Water_Transmittance(0.0f, 4.0f) == 1.0f, "Water_Transmittance(0) == 1");
	Check(Water_Transmittance(4.0f, 4.0f) < 0.4f, "a clarity's depth hides most of the ground");
	Check(Water_Transmittance(2.0f, 4.0f) > Water_Transmittance(3.0f, 4.0f), "deeper water hides more");
	Check(Water_Transmittance(-1.0f, 4.0f) == 1.0f, "negative depth shows the ground");
	Check(Water_Transmittance(3.0f, 0.0f) == 0.0f, "clarity 0: nothing shows through");
	Check(!std::isnan(Water_Transmittance(NAN, 4.0f)), "Water_Transmittance(NaN) is a number");

	// Which surfaces get the raster water: large, flat and level, as the ray traced pass picks them (vk_raytrace.cpp).
	Check(Water_Raster_Surface(60.0f, 0.0f), "a 60 m flat plane is water");
	Check(Water_Raster_Surface(25.0f, 0.3f), "a 25 m plane with 0.3 m of rise is still water");
	Check(!Water_Raster_Surface(10.0f, 0.0f), "a 10 m plane is too small");
	Check(!Water_Raster_Surface(60.0f, 5.0f), "a sloped surface is not water");
	Check(!Water_Raster_Surface(NAN, 0.0f), "NaN extent is not water");

	// The raster path runs only when the option is on and the ray traced water is not running.
	Check(Water_Raster_Active(true, false), "option on, no RT water: raster");
	Check(!Water_Raster_Active(true, true), "option on, RT water running: no raster");
	Check(!Water_Raster_Active(false, false), "option off: no raster");
	Check(!Water_Raster_Active(false, true), "option off, RT water (cannot happen): no raster");

	if (Failures == 0) {
		std::cout << "WaterRasterTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
