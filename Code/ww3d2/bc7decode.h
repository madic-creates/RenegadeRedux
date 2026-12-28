/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

// BC7 (BPTC, DXGI_FORMAT_BC7_UNORM) block decoder for the CPU paths that read texels of a compressed texture: thumbnails
// and format conversion in DDSFileClass, the glow colour and generated normal maps in the Vulkan RHI. The GPU samples BC7
// itself. Header only and portable (tests/ww3d2/DdsBc7Tests.cpp checks it against Pillow's decoder).

#include <cstdint>

namespace Bc7 {

namespace Detail {

struct ModeInfo
{
	uint8_t Subsets, PartitionBits, RotationBits, IndexSelectionBits, ColorBits, AlphaBits, EndpointPBits, SharedPBits,
		IndexBits, IndexBits2;
};

inline const ModeInfo &Mode(unsigned mode)
{
	static const ModeInfo modes[8] = {
		{ 3, 4, 0, 0, 4, 0, 1, 0, 3, 0 },
		{ 2, 6, 0, 0, 6, 0, 0, 1, 3, 0 },
		{ 3, 6, 0, 0, 5, 0, 0, 0, 2, 0 },
		{ 2, 6, 0, 0, 7, 0, 1, 0, 2, 0 },
		{ 1, 0, 2, 1, 5, 6, 0, 0, 2, 3 },
		{ 1, 0, 2, 0, 7, 8, 0, 0, 2, 2 },
		{ 1, 0, 0, 0, 7, 7, 1, 0, 4, 0 },
		{ 2, 6, 0, 0, 5, 5, 1, 0, 2, 0 },
	};
	return modes[mode];
}

// Subset of each texel per partition, two texels per byte would save little: 16 digits per row.
inline unsigned Partition(unsigned subsets, unsigned partition, unsigned texel)
{
	static const char *const two[64] = {
		"0011001100110011", "0001000100010001", "0111011101110111", "0001001100110111", "0000000100010011", "0011011101111111",
		"0001001101111111", "0000000100110111", "0000000000010011", "0011011111111111", "0000000101111111", "0000000000010111",
		"0001011111111111", "0000000011111111", "0000111111111111", "0000000000001111", "0000100011101111", "0111000100000000",
		"0000000010001110", "0111001100010000", "0011000100000000", "0000100011001110", "0000000010001100", "0111001100110001",
		"0011000100010000", "0000100010001100", "0110011001100110", "0011011001101100", "0001011111101000", "0000111111110000",
		"0111000110001110", "0011100110011100", "0101010101010101", "0000111100001111", "0101101001011010", "0011001111001100",
		"0011110000111100", "0101010110101010", "0110100101101001", "0101101010100101", "0111001111001110", "0001001111001000",
		"0011001001001100", "0011101111011100", "0110100110010110", "0011110011000011", "0110011010011001", "0000011001100000",
		"0100111001000000", "0010011100100000", "0000001001110010", "0000010011100100", "0110110010010011", "0011011011001001",
		"0110001110011100", "0011100111000110", "0110110011001001", "0110001100111001", "0111111010000001", "0001100011100111",
		"0000111100110011", "0011001111110000", "0010001011101110", "0100010001110111",
	};
	static const char *const three[64] = {
		"0011001102212222", "0001001122112221", "0000200122112211", "0222002200110111", "0000000011221122", "0011001100220022",
		"0022002211111111", "0011001122112211", "0000000011112222", "0000111111112222", "0000111122222222", "0012001200120012",
		"0112011201120112", "0122012201220122", "0011011211221222", "0011200122002220", "0001001101121122", "0111001120012200",
		"0000112211221122", "0022002200221111", "0111011102220222", "0001000122212221", "0000001101220122", "0000110022102210",
		"0122012200110000", "0012001211222222", "0110122112210110", "0000011012211221", "0022110211020022", "0110011020022222",
		"0011012201220011", "0000200022112221", "0000000211221222", "0222002200120011", "0011001200220222", "0120012001200120",
		"0000111122220000", "0120120120120120", "0120201212010120", "0011220011220011", "0011112222000011", "0101010122222222",
		"0000000021212121", "0022112200221122", "0022001100220011", "0220122102201221", "0101222222220101", "0000212121212121",
		"0101010101012222", "0222011102220111", "0002111200021112", "0000211221122112", "0222011101110222", "0002111211120002",
		"0110011001102222", "0000000021122112", "0110011022222222", "0022001100110022", "0022112211220022", "0000000000002112",
		"0002000100020001", "0222122202221222", "0101222222222222", "0111201122012220",
	};
	if (subsets == 2) {
		return unsigned(two[partition][texel] - '0');
	}
	if (subsets == 3) {
		return unsigned(three[partition][texel] - '0');
	}
	return 0;
}

// The texel whose index is stored with one bit less (its top bit is 0), per subset.
inline unsigned Anchor(unsigned subsets, unsigned partition, unsigned subset)
{
	static const uint8_t anchor2[64] = {
		15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15,
		15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
		15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6,
		6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15,
	};
	static const uint8_t anchor3_second[64] = {
		3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3,
		3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
		8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15,
		3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3,
	};
	static const uint8_t anchor3_third[64] = {
		15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8,
		15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8,
		15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8,
		15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8,
	};
	if (subset == 0) {
		return 0;
	}
	if (subsets == 2) {
		return anchor2[partition];
	}
	return subset == 1 ? anchor3_second[partition] : anchor3_third[partition];
}

class BitReader
{
public:
	explicit BitReader(const uint8_t *block) : Block(block), Pos(0) {}

	unsigned Read(unsigned count)
	{
		unsigned value = 0;
		for (unsigned i = 0; i < count; ++i, ++Pos) {
			value |= unsigned((Block[Pos >> 3] >> (Pos & 7)) & 1) << i;
		}
		return value;
	}

	unsigned Position() const { return Pos; }
	void Seek(unsigned pos) { Pos = pos; }

private:
	const uint8_t *Block;
	unsigned Pos;
};

inline unsigned Interpolate(unsigned e0, unsigned e1, unsigned index, unsigned bits)
{
	static const uint8_t w2[4] = { 0, 21, 43, 64 };
	static const uint8_t w3[8] = { 0, 9, 18, 27, 37, 46, 55, 64 };
	static const uint8_t w4[16] = { 0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64 };
	const unsigned w = bits == 2 ? w2[index] : bits == 3 ? w3[index] : w4[index];
	return ((64 - w) * e0 + w * e1 + 32) >> 6;
}

inline unsigned Expand(unsigned value, unsigned bits)
{
	value <<= 8 - bits;
	return value | (value >> bits);
}

} // namespace Detail

// Decodes one 16 byte block into 16 texels, row by row, as A8R8G8B8 (alpha in the top byte). A block of the reserved
// mode (first byte 0) decodes to transparent black, as on the GPU.
inline void Decode_Block(const uint8_t block[16], uint32_t out[16])
{
	using namespace Detail;
	unsigned mode = 0;
	while (mode < 8 && !(block[0] & (1u << mode))) {
		++mode;
	}
	if (mode == 8) {
		for (int i = 0; i < 16; ++i) {
			out[i] = 0;
		}
		return;
	}
	const ModeInfo &m = Mode(mode);
	BitReader bits(block);
	bits.Read(mode + 1);
	const unsigned partition = bits.Read(m.PartitionBits);
	const unsigned rotation = bits.Read(m.RotationBits);
	const unsigned index_selection = bits.Read(m.IndexSelectionBits);

	// endpoints[subset * 2 + end][channel], channels r, g, b, a
	unsigned endpoints[6][4] = {};
	const unsigned ends = m.Subsets * 2u;
	for (unsigned c = 0; c < 3; ++c) {
		for (unsigned e = 0; e < ends; ++e) {
			endpoints[e][c] = bits.Read(m.ColorBits);
		}
	}
	for (unsigned e = 0; e < ends; ++e) {
		endpoints[e][3] = m.AlphaBits ? bits.Read(m.AlphaBits) : 255u;
	}
	unsigned color_bits = m.ColorBits, alpha_bits = m.AlphaBits;
	if (m.EndpointPBits || m.SharedPBits) {
		unsigned pbits[6] = {};
		if (m.EndpointPBits) {
			for (unsigned e = 0; e < ends; ++e) {
				pbits[e] = bits.Read(1);
			}
		} else {
			for (unsigned s = 0; s < m.Subsets; ++s) {
				pbits[s * 2] = pbits[s * 2 + 1] = bits.Read(1);
			}
		}
		for (unsigned e = 0; e < ends; ++e) {
			for (unsigned c = 0; c < 4; ++c) {
				if (c < 3 || m.AlphaBits) {
					endpoints[e][c] = (endpoints[e][c] << 1) | pbits[e];
				}
			}
		}
		++color_bits;
		if (alpha_bits) {
			++alpha_bits;
		}
	}
	for (unsigned e = 0; e < ends; ++e) {
		for (unsigned c = 0; c < 3; ++c) {
			endpoints[e][c] = Expand(endpoints[e][c], color_bits);
		}
		if (alpha_bits) {
			endpoints[e][3] = Expand(endpoints[e][3], alpha_bits);
		}
	}

	unsigned index[16], index2[16];
	for (unsigned t = 0; t < 16; ++t) {
		const unsigned subset = Partition(m.Subsets, partition, t);
		const bool anchor = t == Anchor(m.Subsets, partition, subset);
		index[t] = bits.Read(m.IndexBits - (anchor ? 1u : 0u));
	}
	if (m.IndexBits2) {
		for (unsigned t = 0; t < 16; ++t) {
			index2[t] = bits.Read(m.IndexBits2 - (t == 0 ? 1u : 0u));
		}
	}

	for (unsigned t = 0; t < 16; ++t) {
		const unsigned subset = Partition(m.Subsets, partition, t);
		const unsigned *e0 = endpoints[subset * 2], *e1 = endpoints[subset * 2 + 1];
		unsigned color_index = index[t], color_index_bits = m.IndexBits;
		unsigned alpha_index = index[t], alpha_index_bits = m.IndexBits;
		if (m.IndexBits2) {
			alpha_index = index2[t];
			alpha_index_bits = m.IndexBits2;
			if (index_selection) {
				color_index = index2[t];
				color_index_bits = m.IndexBits2;
				alpha_index = index[t];
				alpha_index_bits = m.IndexBits;
			}
		}
		unsigned rgba[4];
		for (unsigned c = 0; c < 3; ++c) {
			rgba[c] = Interpolate(e0[c], e1[c], color_index, color_index_bits);
		}
		rgba[3] = Interpolate(e0[3], e1[3], alpha_index, alpha_index_bits);
		if (rotation) {
			const unsigned tmp = rgba[3];
			rgba[3] = rgba[rotation - 1];
			rgba[rotation - 1] = tmp;
		}
		out[t] = (rgba[3] << 24) | (rgba[0] << 16) | (rgba[1] << 8) | rgba[2];
	}
}

} // namespace Bc7
