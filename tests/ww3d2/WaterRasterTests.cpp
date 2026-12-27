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
	// A river that runs downhill is still one water surface (M02's creek: 233 m long, 12 m drop; 242 m, 7.8 m), so its
	// stretches do not switch between shaded and plain (td-83e542: a hard edge across the river).
	Check(Water_Raster_Surface(233.3f, 12.04f), "a 233 m river stretch dropping 12 m is water");
	Check(Water_Raster_Surface(242.1f, 7.8f), "a 242 m river stretch dropping 7.8 m is water");
	// Triangles of a water surface steeper than about 30 degrees (creek falls) keep their own look.
	Check(Water_Flat_Triangle(0.0f, 0.0f, 1.0f), "a level triangle is water");
	Check(Water_Flat_Triangle(0.05f, 0.0f, -0.9987f), "a 5 % slope (either winding) is water");
	Check(!Water_Flat_Triangle(0.6f, 0.0f, 0.8f), "a 37 degree slope is not");
	Check(!Water_Flat_Triangle(0.0f, 0.0f, 0.0f), "a degenerate triangle is not");

	// The bottom through the water: blue-green absorption tints the bottom, but the fade into the water's own colour is
	// one amount for all channels, so a dark bed under grey water never turns red (td-83e542: red goes first in the
	// absorption; mixed per channel, red kept the water's colour while green and blue went to the dark bed).
	{
		const float deep[3] = { 0.40f, 0.42f, 0.45f };		// grey-blue creek
		const float bed[3] = { 0.10f, 0.08f, 0.06f };		// dark wet dirt
		for (float distance : { 0.5f, 2.0f, 4.0f, 8.0f }) {
			float out[3];
			Water_Refraction(deep, bed, distance, 4.0f, out);
			Check(out[0] / out[2] <= std::fmax(bed[0] / bed[2], deep[0] / deep[2]) + 1e-4f, "water over a dark bed is not redder than the bed or the water");
			Check(out[0] <= deep[0] + 1e-4f && out[2] <= deep[2] + 1e-4f, "nor brighter than the water's colour");
		}
		float shallow[3], far[3];
		Water_Refraction(deep, bed, 0.0f, 4.0f, shallow);
		Water_Refraction(deep, bed, 100.0f, 4.0f, far);
		Check(Near(shallow[2], bed[2] * WATER_BOTTOM_TINT[2], 1e-4f), "at the surface the bottom shows (tinted)");
		Check(Near(far[0], deep[0], 1e-3f) && Near(far[2], deep[2], 1e-3f), "far down only the water's colour");
		Water_Refraction(deep, bed, 4.0f, 0.0f, far);
		Check(!std::isnan(far[0]) && Near(far[0], deep[0], 1e-4f), "clarity 0: the water's colour");
	}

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
