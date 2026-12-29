#ifndef WEAR_GLSL
#define WEAR_GLSL
// Surface wear (RhiEnhancement::SURFACE_WEAR): grime in the cavities of static prelit world draws, from the height and the
// material map's AO each relative to its local mean. vk_wear.h holds the same constants and formulas line by line; its
// tests (tests/ww3d2/WearTests.cpp) pin them. A change here goes there too.

const float WEAR_GRIME_DEPTH_GAIN = 6.0;		// vk_wear.h WEAR_GRIME_DEPTH_GAIN
const float WEAR_GRIME_AO_GAIN = 4.0;			// WEAR_GRIME_AO_GAIN
const float WEAR_GRIME_MEAN_SCALE = 8.0;		// WEAR_GRIME_MEAN_SCALE
const float WEAR_GRIME_DARKEN = 0.45;			// WEAR_GRIME_DARKEN
const float WEAR_GRIME_ROUGHEN = 0.4;			// WEAR_GRIME_ROUGHEN

// vk_wear.h Wear_Grime: depth of the height below its local mean (0..1 units), the material map's AO and its local mean.
float Wear_Grime(float depth_below_mean, float ao, float ao_mean)
{
	if (isnan(depth_below_mean) || isnan(ao) || isnan(ao_mean)) {
		return 0.0;
	}
	float cavity = clamp(depth_below_mean * WEAR_GRIME_DEPTH_GAIN, 0.0, 1.0);
	float occluded = clamp((ao_mean - ao) * WEAR_GRIME_AO_GAIN, 0.0, 1.0);
	return 1.0 - (1.0 - cavity) * (1.0 - occluded);
}

// vk_wear.h Wear_Albedo.
vec3 Wear_Albedo(vec3 rgb, float grime, float strength)
{
	float darken = clamp(WEAR_GRIME_DARKEN * grime * strength, 0.0, 1.0);
	return clamp(rgb * (1.0 - darken), 0.0, 1.0);
}

#endif
