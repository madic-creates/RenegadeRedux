// Procedural scatter placement (geometry probe, vk_scatter_place.h): deterministic for one seed, nothing on steep
// triangles, rubble only in the band at a wall's foot, and the density per square metre met.

#include "vk_scatter_place.h"

#include <cmath>
#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

std::vector<float> Scatter_All(const float *t, float density, uint32_t seed)
{
	std::vector<float> points;
	uint32_t random = seed;
	vkrhi::Scatter_Triangle(t, density, random, [&](const float *p, const float *) { points.insert(points.end(), p, p + 3); });
	return points;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// A flat 10 x 10 m quad as two triangles, one wound each way (level meshes come in both).
	const float flat_a[9] = { 0, 0, 0, 10, 0, 0, 10, 10, 0 };
	const float flat_b[9] = { 0, 0, 0, 0, 10, 0, 10, 10, 0 };

	// Deterministic for one seed, different for another.
	const std::vector<float> first = Scatter_All(flat_a, 3.0f, 12345u), again = Scatter_All(flat_a, 3.0f, 12345u);
	Check(!first.empty() && first == again, "same seed: same placement");
	Check(Scatter_All(flat_a, 3.0f, 777u) != first, "other seed: other placement");

	// Points lie on the triangle.
	bool inside = true;
	for (size_t i = 0; i < first.size(); i += 3) {
		inside = inside && first[i] >= -1e-4f && first[i] <= 10.0001f && first[i + 1] >= -1e-4f && first[i + 1] <= first[i] + 1e-4f && first[i + 2] == 0.0f;
	}
	Check(inside, "every point on its triangle");

	// Nothing lands on a triangle steeper than the limit: a 60 degree slope and a vertical wall get none; a gentle
	// 20 degree slope does.
	const float s60 = std::tan(60.0f * 3.14159265f / 180.0f), s20 = std::tan(20.0f * 3.14159265f / 180.0f);
	const float steep[9] = { 0, 0, 0, 10, 0, 0, 10, 10, 10 * s60 };
	const float gentle[9] = { 0, 0, 0, 10, 0, 0, 10, 10, 10 * s20 };
	const float wall[9] = { 0, 5, 0, 10, 5, 0, 10, 5, 4 };
	Check(Scatter_All(steep, 3.0f, 9u).empty(), "60 degree slope: nothing");
	Check(Scatter_All(wall, 3.0f, 9u).empty(), "vertical wall: nothing");
	Check(!Scatter_All(gentle, 3.0f, 9u).empty(), "20 degree slope: scattered");
	float n[3], area;
	Check(Scatter_Normal(wall, n, area) && Scatter_Is_Wall(n), "a vertical triangle is a wall");
	Check(Scatter_Normal(flat_a, n, area) && !Scatter_Is_Wall(n) && Scatter_Is_Ground(n), "flat ground is ground, not a wall");
	Check(!Scatter_Normal(steep, n, area) || !Scatter_Is_Wall(n) || std::fabs(n[2]) < SCATTER_WALL_UP, "wall test consistent");
	const float degenerate[9] = { 0, 0, 0, 1, 1, 1, 2, 2, 2 };
	Check(!Scatter_Normal(degenerate, n, area), "degenerate triangle has no normal");

	// The wall-foot band: a vertical wall from (0,0) to (10,0), 4 m high, standing on the ground at z = 0.
	const float foot_wall[9] = { 0, 0, 0, 10, 0, 0, 5, 0, 4 };
	const float one_metre[3] = { 5, 1, 0 }, three_metres[3] = { 5, 3, 0 }, beyond_end[3] = { 11.2f, 0.5f, 0 };
	Check(Scatter_Near_Wall(one_metre, foot_wall), "ground 1 m from a wall: in the band");
	Check(!Scatter_Near_Wall(three_metres, foot_wall), "ground 3 m from a wall: outside");
	Check(Scatter_Near_Wall(beyond_end, foot_wall), "just past the wall's end: in the band");
	// A wall that hangs 5 m above the ground (a bridge's side) drops nothing under it.
	const float high_wall[9] = { 0, 0, 5, 10, 0, 5, 5, 0, 9 };
	const float under[3] = { 5, 0.5f, 0 };
	Check(!Scatter_Near_Wall(under, high_wall), "overhanging wall: nothing below");
	Check(std::fabs(Scatter_Point_Triangle_Distance(one_metre, foot_wall) - 1.0f) < 1e-4f, "point-triangle distance 1 m");

	// Density per square metre within 10 % on the flat quad (100 m^2), averaged over seeds so the test is not luck.
	for (float density : { 0.5f, 2.0f, 6.0f }) {
		double total = 0.0;
		const int runs = 20;
		for (int s = 0; s < runs; ++s) {
			total += double(Scatter_All(flat_a, density, 1000u + uint32_t(s) * 7919u).size() / 3);
			total += double(Scatter_All(flat_b, density, 5000u + uint32_t(s) * 104729u).size() / 3);
		}
		const double per_m2 = total / runs / 100.0;
		Check(std::fabs(per_m2 - density) <= density * 0.1, "density per square metre within 10 %");
	}
	// A single run on the quad meets it too (the count is exact in expectation, rounding is the only noise).
	const size_t one = Scatter_All(flat_a, 4.0f, 31u).size() / 3 + Scatter_All(flat_b, 4.0f, 37u).size() / 3;
	Check(one >= 360 && one <= 440, "one run: 4 per m^2 on 100 m^2 within 10 %");

	if (Failures == 0) {
		std::cout << "scatter place tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
