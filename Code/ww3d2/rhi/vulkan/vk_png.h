#pragma once

// A small PNG decoder for the generated material maps (Data\HD\materials\<stem>_mat.png, setup/hd/hd_materials.py:
// R roughness, G metalness, B ambient occlusion). The game has no image library for PNG, and these files are plain:
// 8 bits per channel, RGB or RGBA, not interlaced. Anything else (palette, 16 bit, interlaced, broken data) is refused,
// and the texture then keeps today's look. Every read is bounds checked; the CRCs and the zlib checksum are not (a
// corrupt file decodes to wrong values at worst, never out of bounds). No Vulkan: tests/ww3d2/PngDecodeTests.cpp.
// Also the mip chain the material map is uploaded with (box filtered, A8R8G8B8 words as the generated normal maps).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace vkrhi {

namespace png_detail {

// Inflate (RFC 1951) into a buffer of known size.
class Inflater
{
public:
	Inflater(const uint8_t *data, size_t size, uint8_t *out, size_t out_size) : In(data), InSize(size), Out(out), OutSize(out_size) {}

	bool Run()
	{
		bool last = false;
		while (!last) {
			int bit, type;
			if (!Bits(1, bit) || !Bits(2, type)) {
				return false;
			}
			last = bit != 0;
			if (type == 0) {
				if (!Stored()) return false;
			} else if (type == 1) {
				Huffman lit, dist;
				Fixed_Tables(lit, dist);
				if (!Block(lit, dist)) return false;
			} else if (type == 2) {
				Huffman lit, dist;
				if (!Dynamic_Tables(lit, dist) || !Block(lit, dist)) return false;
			} else {
				return false;
			}
		}
		return OutPos == OutSize;
	}

private:
	struct Huffman
	{
		uint16_t Counts[16] = {};
		uint16_t Symbols[288] = {};
	};

	const uint8_t *In;
	size_t InSize;
	size_t InPos = 0;
	uint32_t BitBuf = 0;
	int BitCount = 0;
	uint8_t *Out;
	size_t OutSize;
	size_t OutPos = 0;

	bool Bits(int n, int &value)
	{
		while (BitCount < n) {
			if (InPos >= InSize) return false;
			BitBuf |= uint32_t(In[InPos++]) << BitCount;
			BitCount += 8;
		}
		value = int(BitBuf & ((1u << n) - 1));
		BitBuf >>= n;
		BitCount -= n;
		return true;
	}

	bool Stored()
	{
		BitBuf = 0;
		BitCount = 0;
		if (InPos + 4 > InSize) return false;
		const unsigned len = In[InPos] | (In[InPos + 1] << 8);
		const unsigned nlen = In[InPos + 2] | (In[InPos + 3] << 8);
		InPos += 4;
		if ((len ^ 0xFFFFu) != nlen || InPos + len > InSize || OutPos + len > OutSize) return false;
		memcpy(Out + OutPos, In + InPos, len);
		InPos += len;
		OutPos += len;
		return true;
	}

	// Canonical code from code lengths; false for an over-subscribed set.
	static bool Build(Huffman &h, const uint8_t *lengths, int n)
	{
		memset(h.Counts, 0, sizeof(h.Counts));
		for (int i = 0; i < n; ++i) h.Counts[lengths[i]]++;
		h.Counts[0] = 0;
		int left = 1;
		for (int len = 1; len < 16; ++len) {
			left <<= 1;
			left -= h.Counts[len];
			if (left < 0) return false;
		}
		uint16_t offs[16] = {};
		for (int len = 1; len < 15; ++len) offs[len + 1] = uint16_t(offs[len] + h.Counts[len]);
		for (int i = 0; i < n; ++i) {
			if (lengths[i] != 0) h.Symbols[offs[lengths[i]]++] = uint16_t(i);
		}
		return true;
	}

	bool Decode(const Huffman &h, int &symbol)
	{
		int code = 0, first = 0, index = 0;
		for (int len = 1; len < 16; ++len) {
			int bit;
			if (!Bits(1, bit)) return false;
			code |= bit;
			const int count = h.Counts[len];
			if (code - count < first) {
				symbol = h.Symbols[index + (code - first)];
				return true;
			}
			index += count;
			first += count;
			first <<= 1;
			code <<= 1;
		}
		return false;
	}

	static void Fixed_Tables(Huffman &lit, Huffman &dist)
	{
		uint8_t lengths[288];
		int i = 0;
		for (; i < 144; ++i) lengths[i] = 8;
		for (; i < 256; ++i) lengths[i] = 9;
		for (; i < 280; ++i) lengths[i] = 7;
		for (; i < 288; ++i) lengths[i] = 8;
		Build(lit, lengths, 288);
		for (i = 0; i < 30; ++i) lengths[i] = 5;
		Build(dist, lengths, 30);
	}

	bool Dynamic_Tables(Huffman &lit, Huffman &dist)
	{
		static const uint8_t order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
		int nlen, ndist, ncode;
		if (!Bits(5, nlen) || !Bits(5, ndist) || !Bits(4, ncode)) return false;
		nlen += 257;
		ndist += 1;
		ncode += 4;
		if (nlen > 286 || ndist > 30) return false;
		uint8_t lengths[320] = {};
		for (int i = 0; i < ncode; ++i) {
			int v;
			if (!Bits(3, v)) return false;
			lengths[order[i]] = uint8_t(v);
		}
		Huffman code;
		if (!Build(code, lengths, 19)) return false;
		int index = 0;
		while (index < nlen + ndist) {
			int symbol;
			if (!Decode(code, symbol)) return false;
			if (symbol < 16) {
				lengths[index++] = uint8_t(symbol);
				continue;
			}
			int len = 0, repeat;
			if (symbol == 16) {
				if (index == 0 || !Bits(2, repeat)) return false;
				len = lengths[index - 1];
				repeat += 3;
			} else if (symbol == 17) {
				if (!Bits(3, repeat)) return false;
				repeat += 3;
			} else {
				if (!Bits(7, repeat)) return false;
				repeat += 11;
			}
			if (index + repeat > nlen + ndist) return false;
			while (repeat-- > 0) lengths[index++] = uint8_t(len);
		}
		if (lengths[256] == 0) return false;
		return Build(lit, lengths, nlen) && Build(dist, lengths + nlen, ndist);
	}

	bool Block(const Huffman &lit, const Huffman &dist)
	{
		static const uint16_t len_base[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
		static const uint8_t len_extra[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
		static const uint16_t dist_base[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
		static const uint8_t dist_extra[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };
		for (;;) {
			int symbol;
			if (!Decode(lit, symbol)) return false;
			if (symbol < 256) {
				if (OutPos >= OutSize) return false;
				Out[OutPos++] = uint8_t(symbol);
				continue;
			}
			if (symbol == 256) return true;
			symbol -= 257;
			if (symbol >= 29) return false;
			int extra, d;
			if (!Bits(len_extra[symbol], extra)) return false;
			const size_t len = size_t(len_base[symbol]) + size_t(extra);
			if (!Decode(dist, d) || d >= 30 || !Bits(dist_extra[d], extra)) return false;
			const size_t distance = size_t(dist_base[d]) + size_t(extra);
			if (distance > OutPos || OutPos + len > OutSize) return false;
			for (size_t i = 0; i < len; ++i, ++OutPos) Out[OutPos] = Out[OutPos - distance];
		}
	}
};

inline uint32_t Be32(const uint8_t *p)
{
	return (uint32_t(p[0]) << 24) | (uint32_t(p[1]) << 16) | (uint32_t(p[2]) << 8) | uint32_t(p[3]);
}

} // namespace png_detail

// Largest side accepted (the maps are at most 256; HD sizes stay well inside this).
constexpr unsigned PNG_MAX_SIDE = 8192;

// Decodes an 8-bit RGB or RGBA, non-interlaced PNG to RGBA bytes (RGB gets alpha 255). False for anything else.
inline bool Png_Decode_Rgba8(const uint8_t *data, size_t size, std::vector<uint8_t> &rgba, unsigned &width, unsigned &height)
{
	using png_detail::Be32;
	static const uint8_t signature[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
	if (data == nullptr || size < 8 + 25 || memcmp(data, signature, 8) != 0) return false;
	size_t pos = 8;
	unsigned w = 0, h = 0, channels = 0;
	bool header = false;
	std::vector<uint8_t> z;
	for (;;) {
		if (pos + 12 > size) return false;
		const uint32_t len = Be32(data + pos);
		const uint8_t *type = data + pos + 4;
		if (len > size - pos - 12) return false;
		const uint8_t *body = data + pos + 8;
		if (memcmp(type, "IHDR", 4) == 0) {
			if (len != 13 || header) return false;
			w = Be32(body);
			h = Be32(body + 4);
			const unsigned depth = body[8], color = body[9];
			if (w == 0 || h == 0 || w > PNG_MAX_SIDE || h > PNG_MAX_SIDE || depth != 8 || (color != 2 && color != 6) ||
				body[10] != 0 || body[11] != 0 || body[12] != 0) {
				return false;
			}
			channels = color == 6 ? 4 : 3;
			header = true;
		} else if (memcmp(type, "IDAT", 4) == 0) {
			if (!header) return false;
			z.insert(z.end(), body, body + len);
		} else if (memcmp(type, "IEND", 4) == 0) {
			break;
		} else if (!(type[0] & 0x20)) {
			return false;		// another critical chunk (PLTE): not a plain map
		}
		pos += size_t(len) + 12;
	}
	if (!header || z.size() < 2 || (z[0] & 0x0F) != 8 || ((unsigned(z[0]) << 8) | z[1]) % 31 != 0 || (z[1] & 0x20) != 0) return false;
	const size_t stride = size_t(w) * channels;
	std::vector<uint8_t> raw((stride + 1) * h);
	png_detail::Inflater inflater(z.data() + 2, z.size() - 2, raw.data(), raw.size());
	if (!inflater.Run()) return false;

	// Undo the row filters in place.
	const size_t bpp = channels;
	for (unsigned y = 0; y < h; ++y) {
		uint8_t *row = raw.data() + y * (stride + 1);
		const uint8_t filter = row[0];
		uint8_t *cur = row + 1;
		const uint8_t *prev = y > 0 ? raw.data() + (y - 1) * (stride + 1) + 1 : nullptr;
		if (filter > 4) return false;
		for (size_t i = 0; i < stride; ++i) {
			const int a = i >= bpp ? cur[i - bpp] : 0;
			const int b = prev ? prev[i] : 0;
			const int c = prev && i >= bpp ? prev[i - bpp] : 0;
			int pred = 0;
			switch (filter) {
				case 1: pred = a; break;
				case 2: pred = b; break;
				case 3: pred = (a + b) >> 1; break;
				case 4: {
					const int p = a + b - c, pa = abs(p - a), pb = abs(p - b), pc = abs(p - c);
					pred = (pa <= pb && pa <= pc) ? a : (pb <= pc ? b : c);
					break;
				}
				default: break;
			}
			cur[i] = uint8_t(cur[i] + pred);
		}
	}
	rgba.resize(size_t(w) * h * 4);
	for (unsigned y = 0; y < h; ++y) {
		const uint8_t *src = raw.data() + y * (stride + 1) + 1;
		uint8_t *dst = rgba.data() + size_t(y) * w * 4;
		for (unsigned x = 0; x < w; ++x) {
			dst[x * 4 + 0] = src[x * channels + 0];
			dst[x * 4 + 1] = src[x * channels + 1];
			dst[x * 4 + 2] = src[x * channels + 2];
			dst[x * 4 + 3] = channels == 4 ? src[x * channels + 3] : 255;
		}
	}
	width = w;
	height = h;
	return true;
}

// Full mip chain of an RGBA image, all levels back to back as A8R8G8B8 words (B, G, R, A in memory, uploaded as
// B8G8R8A8: the shader reads .r .g .b .a as the PNG's R G B A). Each level is the rounded 2x2 box average of the one above
// (a side of 1 stays 1, an odd side drops its last texel). levels receives the level count.
inline std::vector<uint32_t> Png_Mip_Chain_Argb(const std::vector<uint8_t> &rgba, unsigned w, unsigned h, unsigned &levels)
{
	levels = 1;
	for (unsigned s = std::max(w, h); s > 1; s >>= 1) ++levels;
	std::vector<uint32_t> chain;
	if (w == 0 || h == 0 || rgba.size() < size_t(w) * h * 4) {
		levels = 0;
		return chain;
	}
	std::vector<uint8_t> level(rgba.begin(), rgba.begin() + size_t(w) * h * 4);
	unsigned lw = w, lh = h;
	for (unsigned l = 0; l < levels; ++l) {
		for (size_t i = 0; i < size_t(lw) * lh; ++i) {
			const uint8_t *p = &level[i * 4];
			chain.push_back((uint32_t(p[3]) << 24) | (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | uint32_t(p[2]));
		}
		if (l + 1 == levels) break;
		const unsigned nw = std::max(lw / 2, 1u), nh = std::max(lh / 2, 1u);
		std::vector<uint8_t> next(size_t(nw) * nh * 4);
		for (unsigned y = 0; y < nh; ++y) {
			for (unsigned x = 0; x < nw; ++x) {
				const unsigned x0 = std::min(x * 2, lw - 1), x1 = std::min(x * 2 + 1, lw - 1);
				const unsigned y0 = std::min(y * 2, lh - 1), y1 = std::min(y * 2 + 1, lh - 1);
				for (int c = 0; c < 4; ++c) {
					const unsigned sum = level[(size_t(y0) * lw + x0) * 4 + c] + level[(size_t(y0) * lw + x1) * 4 + c] +
						level[(size_t(y1) * lw + x0) * 4 + c] + level[(size_t(y1) * lw + x1) * 4 + c];
					next[(size_t(y) * nw + x) * 4 + c] = uint8_t((sum + 2) / 4);
				}
			}
		}
		level.swap(next);
		lw = nw;
		lh = nh;
	}
	return chain;
}

} // namespace vkrhi
