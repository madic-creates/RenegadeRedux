// The camera path of a recorded scene (capturepath.h).

#include "capturepath.h"

#include <cmath>
#include <iostream>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

bool Same(const CapturePathPoint &a, const CapturePathPoint &b)
{
	for (int k = 0; k < 6; ++k) {
		if (std::fabs(a.V[k] - b.V[k]) > 0.001f) {
			return false;
		}
	}
	return true;
}

float Step(const std::vector<CapturePathPoint> &path, float at)
{
	const CapturePathPoint a = Capture_Path_At(path, at), b = Capture_Path_At(path, at + 0.001f);
	return std::sqrt((a.V[0] - b.V[0]) * (a.V[0] - b.V[0]) + (a.V[1] - b.V[1]) * (a.V[1] - b.V[1]));
}

} // namespace

int main()
{
	const CapturePathPoint a{ { 0, 0, 2, 0, 5, 2 } }, b{ { 10, 0, 2, 10, 5, 2 } }, c{ { 10, 30, 2, 10, 35, 2 } };
	const std::vector<CapturePathPoint> path = { a, b, c };

	Expect(Same(Capture_Path_At({}, 0.5f), CapturePathPoint()), "no view");
	Expect(Same(Capture_Path_At({ b }, 0.5f), b), "one view stands still");
	Expect(Same(Capture_Path_At({ b, b }, 0.5f), b), "twice the same view stands still");
	Expect(Same(Capture_Path_At(path, 0.0f), a) && Same(Capture_Path_At(path, -1.0f), a), "starts at the first view");
	Expect(Same(Capture_Path_At(path, 1.0f), c) && Same(Capture_Path_At(path, 2.0f), c), "ends at the last view");
	Expect(Same(Capture_Path_At({ a, b }, 0.5f), CapturePathPoint{ { 5, 0, 2, 5, 5, 2 } }), "two views: half way in the middle");

	float nearest = 1000.0f, widest = 0.0f;
	for (int i = 0; i < 1000; ++i) {
		const CapturePathPoint p = Capture_Path_At(path, i / 1000.0f);
		nearest = std::min(nearest, std::fabs(p.V[0] - b.V[0]) + std::fabs(p.V[1] - b.V[1]));
		widest = std::max(widest, Step(path, i / 1000.0f));
	}
	Expect(nearest < 0.1f, "passes the middle view");
	Expect(widest < 0.001f * 40.0f * 2.0f, "no jump");
	Expect(Step(path, 0.0f) < 0.1f * Step(path, 0.5f) && Step(path, 0.998f) < 0.1f * Step(path, 0.5f), "starts and ends gently");

	if (Failures == 0) {
		std::cout << "capture path tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
