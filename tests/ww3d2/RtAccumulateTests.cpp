// Temporal accumulation of the RT lighting signals (vk_rt_accumulate.h, rt_accumulate.comp).

#include "vk_rt_accumulate.h"

#include <cmath>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAILED: " << what << "\n";
		++Failures;
	}
}

// A static pixel fed 1-ray noise (0 or 1 at random, mean 0.3) for many frames: how much does the accumulated value still move
// from frame to frame, and where does it settle?
void Noise_Settles(void)
{
	unsigned state = 12345u;
	auto next = [&]() {
		state = state * 1664525u + 1013904223u;
		return float(state >> 8) / 16777216.0f;
	};
	float history = 0.0f;
	bool have = false;
	double sum = 0.0, step_sum = 0.0;
	int counted = 0;
	for (int frame = 0; frame < 4000; ++frame) {
		const float current = next() < 0.3f ? 1.0f : 0.0f;
		// The neighbourhood of 1-ray noise: mean 0.3, sigma about 0.46.
		const float accumulated = have ? vkrhi::Rt_Accum_Blend(history, current, 0.3f, 0.46f) : current;
		if (frame >= 200) {
			sum += accumulated;
			step_sum += std::fabs(accumulated - history);
			++counted;
		}
		history = accumulated;
		have = true;
	}
	const double mean = sum / counted, step = step_sum / counted;
	// Without accumulation the mean step between frames of this noise is 2 x 0.3 x 0.7 = 0.42.
	Check(std::fabs(mean - 0.3) < 0.03, "noise settles at its mean");
	Check(step < 0.42 * 0.25, "frame-to-frame change of 1-ray noise down to under a quarter");
}

} // namespace

int main()
{
	// Few enough frames that a changed light shows within a few frames, enough to average 1-ray noise.
	Check(vkrhi::RT_ACCUM_ALPHA >= 0.08f && vkrhi::RT_ACCUM_ALPHA <= 0.25f, "RT_ACCUM_ALPHA in 0.08 .. 0.25");

	// Reprojection: the same surface (view distance within a few percent), nothing where none was stored.
	Check(vkrhi::Rt_Accum_Match(20.0f, 20.3f), "20 m vs 20.3 m is the same surface");
	Check(!vkrhi::Rt_Accum_Match(20.0f, 24.0f), "20 m vs 24 m is another surface");
	Check(vkrhi::Rt_Accum_Match(0.5f, 0.55f), "close up: 0.1 m slack");
	Check(!vkrhi::Rt_Accum_Match(-1.0f, 10.0f), "nothing stored (negative distance) never matches");

	// Static camera, same jitter: the same pixel. Different jitter: the nearest of last frame's samples.
	for (int j = 0; j < 9; ++j) {
		const float current_jitter = -0.5f + 0.125f * float(j);
		for (int k = 0; k < 9; ++k) {
			const float previous_jitter = -0.5f + 0.125f * float(k);
			const float screen = 100.0f - current_jitter;	// pixel 100 this frame, the camera did not move
			const int q = vkrhi::Rt_Accum_Texel(screen, previous_jitter);
			if (j == k) {
				Check(q == 100, "same jitter, static camera: same pixel");
			}
			Check(std::fabs(float(q) - previous_jitter - screen) <= 0.5f, "texel nearest to where last frame sampled");
		}
	}
	Check(vkrhi::Rt_Accum_Texel(-0.7f, 0.0f) == -1, "left of the image stays outside (floor, not truncation)");

	// Clip: a history far outside the neighbourhood (a shadow moved away: the rays agree on lit) is pulled into its box first.
	{
		const float lit_now = vkrhi::Rt_Accum_Blend(0.0f, 1.0f, 1.0f, 0.02f);
		Check(lit_now > 0.95f, "agreeing rays replace a stale history at once");
		const float noisy = vkrhi::Rt_Accum_Blend(0.2f, 1.0f, 0.3f, 0.46f);
		Check(std::fabs(noisy - (0.2f + 0.8f * vkrhi::RT_ACCUM_ALPHA)) < 1e-5f, "inside a noisy box the history is kept, blended by RT_ACCUM_ALPHA");
	}

	Noise_Settles();
	return Failures == 0 ? 0 : 1;
}
