#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// OPENW3D_CAPTURE_PATH=1 with OPENW3D_CAPTURE_RECORD and the held view (OPENW3D_CAPTURE_SEQUENCE_VIEW): over the recorded
// scene the camera glides through all views of the views file instead of staying at the first. The place depends only on
// the scene's frame number, so two runs see the same path (tools/linux/split_video.py).
struct CapturePathPoint
{
	float V[6] = {};		// eye x y z, target x y z
};

// The point at 'at' (0 = first view, 1 = last): a smooth curve through every view, the time between two views in
// proportion to how far eye and target move, starting and ending gently.
inline CapturePathPoint Capture_Path_At(const std::vector<CapturePathPoint> &points, float at)
{
	const int count = int(points.size());
	if (count == 0) {
		return CapturePathPoint();
	}
	std::vector<float> reached(count, 0.0f);
	for (int i = 1; i < count; ++i) {
		float eye = 0.0f, target = 0.0f;
		for (int k = 0; k < 3; ++k) {
			eye += (points[i].V[k] - points[i - 1].V[k]) * (points[i].V[k] - points[i - 1].V[k]);
			target += (points[i].V[k + 3] - points[i - 1].V[k + 3]) * (points[i].V[k + 3] - points[i - 1].V[k + 3]);
		}
		reached[i] = reached[i - 1] + std::max(std::sqrt(eye), std::sqrt(target));
	}
	if (reached[count - 1] <= 0.0f || at <= 0.0f) {
		return points[0];
	}
	if (at >= 1.0f) {
		return points[count - 1];
	}

	// Speed rises over the first fifth of the scene and falls over the last.
	const float ramp = 0.2f;
	const float eased = at < ramp ? at * at / (2.0f * ramp) :
		at > 1.0f - ramp ? 1.0f - ramp - (1.0f - at) * (1.0f - at) / (2.0f * ramp) : at - ramp * 0.5f;
	const float way = eased / (1.0f - ramp) * reached[count - 1];

	int i = 0;
	while (i < count - 2 && way >= reached[i + 1]) {
		++i;
	}
	const float length = reached[i + 1] - reached[i];
	const float t = length > 0.0f ? (way - reached[i]) / length : 0.0f;
	// Cubic Hermite; the slope at a view is that of the line between its neighbours over the way.
	const auto slope = [&](int p, int k) {
		const int a = std::max(p - 1, 0), b = std::min(p + 1, count - 1);
		const float d = reached[b] - reached[a];
		return d > 0.0f ? (points[b].V[k] - points[a].V[k]) / d * length : 0.0f;
	};
	CapturePathPoint result;
	for (int k = 0; k < 6; ++k) {
		const float a = points[i].V[k], b = points[i + 1].V[k];
		const float t2 = t * t, t3 = t2 * t;
		result.V[k] = (2 * t3 - 3 * t2 + 1) * a + (t3 - 2 * t2 + t) * slope(i, k) + (3 * t2 - 2 * t3) * b + (t3 - t2) * slope(i + 1, k);
	}
	return result;
}
