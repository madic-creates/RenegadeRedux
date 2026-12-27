// The volumetric smoke's march start offset per pixel (vk_blue_noise.h, rt_smoke.comp march_offset). It used interleaved
// gradient noise: 32 steps undersample the billow noise, so the per-pixel error took that noise's regular diagonal
// structure and the smoke and fireballs showed a fine hatch of stripes. The offset now comes from a 64 x 64 blue noise
// tile: every value equally often, no dominant frequency and little coarse energy, so the error reads as a fine,
// even grain.

#include "vk_blue_noise.h"

#include <cmath>
#include <complex>
#include <cstdint>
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

const int N = vkrhi::BLUE_NOISE_SIZE;

struct Spectrum {
	double peak_share;	// the strongest frequency's share of the power above the lowest band
	double low_share;	// the power below a radial frequency of 1/8 (wavelengths over 8 pixels), as a share of all
};

// Power spectrum of a tile of values in [0, 1) (mean removed), by a plain 2D DFT (64 x 64 is small).
Spectrum Analyse(const std::vector<double> &tile)
{
	double mean = 0.0;
	for (double v : tile) {
		mean += v;
	}
	mean /= double(tile.size());
	const double pi = 3.14159265358979323846;
	std::vector<std::complex<double>> rows(size_t(N) * N);
	for (int y = 0; y < N; ++y) {
		for (int u = 0; u < N; ++u) {
			std::complex<double> s = 0.0;
			for (int x = 0; x < N; ++x) {
				s += (tile[size_t(y) * N + x] - mean) * std::polar(1.0, -2.0 * pi * u * x / N);
			}
			rows[size_t(y) * N + u] = s;
		}
	}
	double total = 0.0, low = 0.0, peak = 0.0;
	for (int v = 0; v < N; ++v) {
		for (int u = 0; u < N; ++u) {
			std::complex<double> s = 0.0;
			for (int y = 0; y < N; ++y) {
				s += rows[size_t(y) * N + u] * std::polar(1.0, -2.0 * pi * v * y / N);
			}
			const double power = std::norm(s);
			const double fu = double(u <= N / 2 ? u : u - N) / N, fv = double(v <= N / 2 ? v : v - N) / N;
			const double r = std::sqrt(fu * fu + fv * fv);
			total += power;
			if (r < 0.125) {
				low += power;
			} else {
				peak = std::max(peak, power);
			}
		}
	}
	return { peak / std::max(total - low, 1e-12), low / std::max(total, 1e-12) };
}

// The old offset (rt_smoke.comp before this change, still selectable with OPENW3D_SMOKE_JITTER=0), at frame seed 0.
double Interleaved_Gradient(int x, int y)
{
	const double f = 0.06711056 * x + 0.00583715 * y;
	const double g = 52.9829189 * (f - std::floor(f));
	return g - std::floor(g);
}

// White noise for reference (a fixed integer hash).
double White(int x, int y)
{
	uint32_t h = uint32_t(x) * 73856093u ^ uint32_t(y) * 19349663u;
	h ^= h >> 16; h *= 0x7feb352du; h ^= h >> 15; h *= 0x846ca68bu; h ^= h >> 16;
	return double(h >> 8) / 16777216.0;
}

} // namespace

int main()
{
	using namespace vkrhi;

	const std::vector<uint8_t> &tile = Blue_Noise_Tile();
	Check(tile.size() == size_t(N) * N, "64 x 64 values");
	Check(&Blue_Noise_Tile() == &tile, "made once");

	// Every value equally often: the offsets are spread evenly over a step.
	std::vector<int> counts(256, 0);
	for (uint8_t v : tile) {
		++counts[v];
	}
	bool even = true;
	for (int c : counts) {
		even = even && c == N * N / 256;
	}
	Check(even, "each of the 256 values 16 times");

	// The same tile on every machine and run (captures compare across builds).
	Check(Blue_Noise_Make() == tile, "deterministic");

	// Packed four to a uint for the shader (rt_smoke.comp SmokeRef blue[]): texel i in byte i % 4 of word i / 4.
	uint32_t words[BLUE_NOISE_WORDS];
	Blue_Noise_Pack(tile, words);
	Check((words[0] & 0xFFu) == tile[0] && (words[0] >> 24) == tile[3] && (words[5] >> 8 & 0xFFu) == tile[21], "packed little end first");

	std::vector<double> blue(size_t(N) * N), ign(size_t(N) * N), white(size_t(N) * N);
	for (int y = 0; y < N; ++y) {
		for (int x = 0; x < N; ++x) {
			blue[size_t(y) * N + x] = (tile[size_t(y) * N + x] + 0.5) / 256.0;
			ign[size_t(y) * N + x] = Interleaved_Gradient(x, y);
			white[size_t(y) * N + x] = White(x, y);
		}
	}
	const Spectrum b = Analyse(blue), i = Analyse(ign), w = Analyse(white);
	std::cout << "peak share: blue " << b.peak_share << ", interleaved gradient " << i.peak_share << ", white " << w.peak_share << "\n";
	std::cout << "coarse share: blue " << b.low_share << ", interleaved gradient " << i.low_share << ", white " << w.low_share << "\n";

	// The cause of the stripes: interleaved gradient noise puts much of its power into a few frequencies (straight,
	// regular bands). Blue noise has no such peak: no single frequency holds more than a white noise peak would.
	Check(i.peak_share > 0.05, "interleaved gradient noise has a dominant frequency (the stripes)");
	Check(b.peak_share < 0.01, "blue noise has no dominant frequency");
	// And little power in wavelengths over 8 pixels (blotches the upscaler and the eye do not average away): far less
	// than white noise, whose power is flat.
	Check(b.low_share < 0.25 * w.low_share, "blue noise has little coarse energy");

	if (Failures == 0) {
		std::cout << "all smoke blue noise tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
