#pragma once

// A 64 x 64 blue noise tile for the volumetric smoke's march start offset (rt_smoke.comp march_offset, vk_smoke.cpp).
// Interleaved gradient noise, used before, has a regular diagonal structure: where the 32 march steps undersample the
// billow noise, the per-pixel error took that structure and smoke and fireballs showed a fine hatch of stripes. Blue
// noise spreads the offsets as evenly but without a pattern, so the error reads as a fine grain.
//
// Made by void and cluster (Ulichney 1993) on the torus, Gaussian energy (sigma 1.5, cut at 6 pixels), from a fixed seed:
// the same tile everywhere. Each of the 256 values appears 16 times. Portable, no Vulkan: the tests use it.

#include <cmath>
#include <cstdint>
#include <vector>

namespace vkrhi {

const int BLUE_NOISE_SIZE = 64;
const int BLUE_NOISE_WORDS = BLUE_NOISE_SIZE * BLUE_NOISE_SIZE / 4;	// four texels per uint (rt_smoke.comp SmokeRef blue[])

namespace blue_noise_detail {

const int N = BLUE_NOISE_SIZE;
const int RADIUS = 6;

struct Energy {
	float kernel[2 * RADIUS + 1][2 * RADIUS + 1];
	std::vector<float> value;

	Energy() : value(size_t(N) * N, 0.0f)
	{
		for (int dy = -RADIUS; dy <= RADIUS; ++dy) {
			for (int dx = -RADIUS; dx <= RADIUS; ++dx) {
				kernel[dy + RADIUS][dx + RADIUS] = std::exp(-float(dx * dx + dy * dy) / (2.0f * 1.5f * 1.5f));
			}
		}
	}

	// A point set or cleared at i: its kernel added to or taken from the energy around it (wrapping at the edges).
	void Splat(int i, float sign)
	{
		const int x = i % N, y = i / N;
		for (int dy = -RADIUS; dy <= RADIUS; ++dy) {
			const int row = ((y + dy + N) % N) * N;
			for (int dx = -RADIUS; dx <= RADIUS; ++dx) {
				value[size_t(row + (x + dx + N) % N)] += sign * kernel[dy + RADIUS][dx + RADIUS];
			}
		}
	}

	// The set point with the highest energy (tightest cluster) or the free one with the lowest (largest void).
	int Find(const std::vector<uint8_t> &set, bool cluster) const
	{
		int best = -1;
		for (int i = 0; i < N * N; ++i) {
			if ((set[size_t(i)] != 0) != cluster) {
				continue;
			}
			if (best < 0 || (cluster ? value[size_t(i)] > value[size_t(best)] : value[size_t(i)] < value[size_t(best)])) {
				best = i;
			}
		}
		return best;
	}
};

inline uint32_t Hash(uint32_t x)
{
	x ^= x >> 16; x *= 0x7feb352du;
	x ^= x >> 15; x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

} // namespace blue_noise_detail

// The tile, row by row, values 0..255.
inline std::vector<uint8_t> Blue_Noise_Make()
{
	using namespace blue_noise_detail;
	const int count = N * N;
	// Initial pattern: a tenth of the points from a fixed hash, then the tightest cluster moved into the largest void
	// until that changes nothing.
	std::vector<uint8_t> initial(size_t(count), 0);
	Energy energy;
	int ones = 0;
	for (uint32_t k = 0; ones < count / 10; ++k) {
		const int i = int(Hash(k + 1u) % uint32_t(count));
		if (initial[size_t(i)] == 0) {
			initial[size_t(i)] = 1;
			energy.Splat(i, 1.0f);
			++ones;
		}
	}
	for (int guard = 0; guard < count; ++guard) {
		const int cluster = energy.Find(initial, true);
		initial[size_t(cluster)] = 0;
		energy.Splat(cluster, -1.0f);
		const int void_at = energy.Find(initial, false);
		initial[size_t(void_at)] = 1;
		energy.Splat(void_at, 1.0f);
		if (void_at == cluster) {
			break;
		}
	}
	std::vector<int> rank(size_t(count), 0);
	// Ranks below the initial count: take the tightest cluster away, one at a time.
	{
		std::vector<uint8_t> set = initial;
		Energy e = energy;
		for (int r = ones - 1; r >= 0; --r) {
			const int i = e.Find(set, true);
			set[size_t(i)] = 0;
			e.Splat(i, -1.0f);
			rank[size_t(i)] = r;
		}
	}
	// The rest: fill the largest void, one at a time (past half this is the tightest cluster of the free points).
	{
		std::vector<uint8_t> set = initial;
		Energy e = energy;
		for (int r = ones; r < count; ++r) {
			const int i = e.Find(set, false);
			set[size_t(i)] = 1;
			e.Splat(i, 1.0f);
			rank[size_t(i)] = r;
		}
	}
	std::vector<uint8_t> tile(static_cast<size_t>(count));
	for (int i = 0; i < count; ++i) {
		tile[size_t(i)] = uint8_t(rank[size_t(i)] * 256 / count);
	}
	return tile;
}

// Made on first use (a few milliseconds), then kept.
inline const std::vector<uint8_t> &Blue_Noise_Tile()
{
	static const std::vector<uint8_t> tile = Blue_Noise_Make();
	return tile;
}

// Four texels per uint, texel i in byte i % 4 of word i / 4 (the shader unpacks it so).
inline void Blue_Noise_Pack(const std::vector<uint8_t> &tile, uint32_t *words)
{
	for (int w = 0; w < BLUE_NOISE_WORDS; ++w) {
		words[w] = uint32_t(tile[size_t(w) * 4]) | uint32_t(tile[size_t(w) * 4 + 1]) << 8 | uint32_t(tile[size_t(w) * 4 + 2]) << 16 |
			uint32_t(tile[size_t(w) * 4 + 3]) << 24;
	}
}

} // namespace vkrhi
