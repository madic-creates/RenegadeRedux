// Ambient life (rhi_ambient_life.h): which ground throws up which dust and how much, which hits spark, what the wind
// picks up around the camera, and when and how birds cross the sky.

#include "rhi_ambient_life.h"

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
	// Dust behind vehicles: soft ground only.
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_SAND) == AmbientDust::SAND, "sand throws sand dust");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_DIRT) == AmbientDust::DIRT, "dirt throws dirt dust");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_ROCK) == AmbientDust::GRAVEL, "rock (gravel roads) throws grit");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_SNOW) == AmbientDust::SNOW, "snow throws powder");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_GRASS) == AmbientDust::GRASS, "grass throws a little");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_CONCRETE) == AmbientDust::NONE, "none from concrete");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_LIGHT_METAL) == AmbientDust::NONE, "none from metal ramps");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_WATER) == AmbientDust::NONE, "none from water");
	Check(Ambient_Dust_Ground(AMBIENT_SURFACE_MUD) == AmbientDust::NONE, "none from wet mud");
	Check(Ambient_Dust_Ground(-1) == AmbientDust::NONE, "none from no contact");

	Check(Ambient_Dust_Rate(AmbientDust::SAND, 0.0f) == 0.0f, "a standing vehicle kicks up nothing");
	Check(Ambient_Dust_Rate(AmbientDust::SAND, AMBIENT_DUST_MIN_SPEED) == 0.0f, "nor a crawling one");
	Check(Ambient_Dust_Rate(AmbientDust::NONE, 20.0f) == 0.0f, "nothing on hard ground at any speed");
	Check(Ambient_Dust_Rate(AmbientDust::SAND, 8.0f) < Ambient_Dust_Rate(AmbientDust::SAND, 12.0f), "faster, more dust");
	Check(Ambient_Dust_Rate(AmbientDust::SAND, 40.0f) == AMBIENT_DUST_MAX_RATE, "capped at full speed");
	Check(Ambient_Dust_Rate(AmbientDust::GRASS, 12.0f) < Ambient_Dust_Rate(AmbientDust::DIRT, 12.0f), "grass less than dirt");
	Check(Ambient_Dust_Rate(AmbientDust::DIRT, 12.0f) < Ambient_Dust_Rate(AmbientDust::SAND, 12.0f), "dirt less than sand");
	Check(std::isfinite(Ambient_Dust_Rate(AmbientDust::SAND, NAN)) && Ambient_Dust_Rate(AmbientDust::SAND, NAN) == 0.0f, "no dust from a bad speed");
	// The particle budget holds what the most dust lives (3.2 s, ambientlife.cpp).
	Check(AMBIENT_DUST_MAX_RATE * 3.2f <= float(AMBIENT_DUST_MAX_PARTICLES), "dust budget holds a full trail");
	{
		float sand[3], snow[3];
		Ambient_Dust_Color(AmbientDust::SAND, sand);
		Ambient_Dust_Color(AmbientDust::SNOW, snow);
		Check(sand[0] > sand[2], "sand dust is warm");
		Check(snow[0] > 0.9f && snow[2] >= snow[0], "snow is white");
	}

	// Sparks: lead bullets on metal, with the option.
	Check(Ambient_Spark_Count(true, AMBIENT_SURFACE_LIGHT_METAL, true) > 0, "bullet on sheet metal sparks");
	Check(Ambient_Spark_Count(true, AMBIENT_SURFACE_HEAVY_METAL, true) > Ambient_Spark_Count(true, AMBIENT_SURFACE_LIGHT_METAL, true), "heavy metal sparks more");
	Check(Ambient_Spark_Count(false, AMBIENT_SURFACE_HEAVY_METAL, true) == 0, "none with the option off");
	Check(Ambient_Spark_Count(true, AMBIENT_SURFACE_HEAVY_METAL, false) == 0, "none from lasers or chemicals");
	Check(Ambient_Spark_Count(true, AMBIENT_SURFACE_CONCRETE, true) == 0, "none on concrete");
	Check(Ambient_Spark_Count(true, AMBIENT_SURFACE_DIRT, true) == 0, "none in dirt");

	// Wind drift around the camera.
	Check(Ambient_Wind_Speed(0.0f) > 1.0f, "a light breeze where the map has no wind");
	Check(Ambient_Wind_Speed(6.0f) == 6.0f, "the map's wind otherwise");
	Check(Ambient_Wind_Speed(100.0f) <= 12.0f, "a storm is capped");
	Check(Ambient_Drift_Ground(AMBIENT_SURFACE_GRASS) == AmbientDrift::LEAVES, "leaves over grass");
	Check(Ambient_Drift_Ground(AMBIENT_SURFACE_FOLIAGE_PERMEABLE) == AmbientDrift::LEAVES, "leaves in foliage");
	Check(Ambient_Drift_Ground(AMBIENT_SURFACE_SAND) == AmbientDrift::DUST, "dust over sand");
	Check(Ambient_Drift_Ground(AMBIENT_SURFACE_SNOW) == AmbientDrift::SNOW, "powder over snow");
	Check(Ambient_Drift_Ground(AMBIENT_SURFACE_CONCRETE) == AmbientDrift::NONE, "nothing over concrete");
	Check(Ambient_Drift_Rate(AmbientDrift::LEAVES, false, 5.0f) == 0.0f, "nothing indoors");
	Check(Ambient_Drift_Rate(AmbientDrift::NONE, true, 5.0f) == 0.0f, "nothing over hard ground");
	Check(Ambient_Drift_Rate(AmbientDrift::LEAVES, true, 10.0f) > Ambient_Drift_Rate(AmbientDrift::LEAVES, true, 2.2f), "more in a stronger wind");
	Check(Ambient_Drift_Rate(AmbientDrift::LEAVES, true, 100.0f) * AMBIENT_LEAF_LIFE <= float(AMBIENT_LEAF_MAX_PARTICLES), "leaf budget holds");
	Check(Ambient_Drift_Rate(AmbientDrift::DUST, true, 100.0f) * AMBIENT_DRIFT_DUST_LIFE <= float(AMBIENT_DRIFT_DUST_MAX_PARTICLES), "drift dust budget holds");
	Check(Ambient_Drift_Rate(AmbientDrift::SNOW, true, 100.0f) * AMBIENT_DRIFT_DUST_LIFE <= float(AMBIENT_DRIFT_DUST_MAX_PARTICLES), "powder budget holds");

	// Birds.
	Check(Ambient_Flock_Delay(0.0f) == AMBIENT_FLOCK_MIN_DELAY && Ambient_Flock_Delay(1.0f) == AMBIENT_FLOCK_MAX_DELAY, "delay range");
	Check(Ambient_Flock_Delay(-3.0f) == AMBIENT_FLOCK_MIN_DELAY && Ambient_Flock_Delay(7.0f) == AMBIENT_FLOCK_MAX_DELAY, "delay clamps");
	Check(Ambient_Flock_Size(0.0f) == 4 && Ambient_Flock_Size(1.0f) == 9 && Ambient_Flock_Size(0.5f) == 7, "4 to 9 birds");
	Check(Ambient_Flock_Height(0.0f) >= 25.0f && Ambient_Flock_Height(1.0f) <= 60.0f, "high over the ground");
	Check(Ambient_Flock_Wanted(true, true, 0, 30.0f, 20.0f), "a flock when it is time");
	Check(!Ambient_Flock_Wanted(true, true, 0, 10.0f, 20.0f), "not before");
	Check(!Ambient_Flock_Wanted(true, false, 0, 30.0f, 20.0f), "not indoors");
	Check(!Ambient_Flock_Wanted(false, true, 0, 30.0f, 20.0f), "not with the option off");
	Check(!Ambient_Flock_Wanted(true, true, AMBIENT_FLOCK_MAX, 30.0f, 20.0f), "at most AMBIENT_FLOCK_MAX at once");
	// The wing beat keeps going for the whole flight: the frame value wraps by 4 (part_buf.cpp masks it).
	Check(Ambient_Flock_Frame_End(AMBIENT_FLOCK_LIFE) >= 4.0f * 20.0f, "many wing beats in a flight");
	Check(std::fabs(Ambient_Flock_Frame_End(1.0f) - 4.0f * AMBIENT_FLOCK_FLAPS) < 1e-5f, "flaps per second");

	// Pictures go into the incircle of the triangle pointgr.cpp maps a cell onto: UVs (0.5, 0), (0, 0.866), (1, 0.866),
	// corners at circumradius 2 x size (so the incircle is 2 x size across).
	{
		const float au = 0.5f, av = 0.0f, bu = 0.0f, bv = 0.866f, cu = 1.0f, cv = 0.866f;
		const float side = 1.0f;		// (all three sides are about 1)
		const float centre_u = (au + bu + cu) / 3.0f, centre_v = (av + bv + cv) / 3.0f;
		Check(std::fabs(AMBIENT_TRI_CENTRE_U - centre_u) < 1e-3f && std::fabs(AMBIENT_TRI_CENTRE_V - centre_v) < 1e-3f, "incircle centre");
		Check(std::fabs(AMBIENT_TRI_INRADIUS - side / (2.0f * std::sqrt(3.0f))) < 1e-3f, "inradius");
		Check(std::fabs(AMBIENT_TRI_CENTRE_V + AMBIENT_TRI_INRADIUS - bv) < 1e-3f, "incircle touches the bottom edge");
		Check(std::fabs(AMBIENT_TRI_PICTURE_PER_SIZE - 2.0f) < 1e-5f, "picture 2 x size across (circumradius 2, inradius 1)");
	}

	if (Failures == 0) {
		std::cout << "ambient life tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
