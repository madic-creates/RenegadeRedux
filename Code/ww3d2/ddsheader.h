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

// The header of a block compressed DDS file: the DX9 form (FourCC DXT1 to DXT5) and the DX10 form (FourCC "DX10" and a
// second 20 byte header with the DXGI format), which BC7 needs. Header only and portable: DDSFileClass reads its files
// with it, tests/ww3d2/DdsBc7Tests.cpp checks it on generated files.

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace DdsHeader {

enum class BlockFormat { Unknown, DXT1, DXT2, DXT3, DXT4, DXT5, BC7 };

constexpr size_t LEGACY_SIZE = 4 + 124;		// "DDS " and DDS_HEADER
constexpr size_t DX10_SIZE = LEGACY_SIZE + 20;	// plus DDS_HEADER_DXT10
constexpr unsigned DXGI_FORMAT_BC1_UNORM = 71, DXGI_FORMAT_BC2_UNORM = 74, DXGI_FORMAT_BC3_UNORM = 77,
	DXGI_FORMAT_BC7_UNORM = 98;

struct Info
{
	BlockFormat Format = BlockFormat::Unknown;
	unsigned Width = 0;
	unsigned Height = 0;
	unsigned MipLevels = 0;	// as in the file, at least 1
	unsigned DataOffset = 0;	// first byte of level 0
};

inline unsigned Block_Bytes(BlockFormat format)
{
	switch (format) {
		case BlockFormat::DXT1: return 8;
		case BlockFormat::DXT2:
		case BlockFormat::DXT3:
		case BlockFormat::DXT4:
		case BlockFormat::DXT5:
		case BlockFormat::BC7: return 16;
		default: return 0;
	}
}

// Bytes of one level, whole 4x4 blocks (at least one).
inline unsigned Level_Size(BlockFormat format, unsigned width, unsigned height)
{
	const unsigned bw = width < 4 ? 1 : width / 4, bh = height < 4 ? 1 : height / 4;
	return bw * bh * Block_Bytes(format);
}

inline uint32_t Read_U32(const uint8_t *p)
{
	uint32_t v;
	memcpy(&v, p, 4);	// DDS is little endian, as every platform the game runs on
	return v;
}

inline uint32_t Four_CC(const char *s)
{
	return uint32_t(uint8_t(s[0])) | uint32_t(uint8_t(s[1])) << 8 | uint32_t(uint8_t(s[2])) << 16 |
		uint32_t(uint8_t(s[3])) << 24;
}

// bytes: the start of the file (size bytes of it, DX10_SIZE are enough). False for anything but a block compressed
// texture this engine can load: then out is left as Unknown.
inline bool Parse(const uint8_t *bytes, size_t size, Info &out)
{
	out = Info();
	if (size < LEGACY_SIZE || memcmp(bytes, "DDS ", 4) != 0 || Read_U32(bytes + 4) != 124) {
		return false;
	}
	const uint32_t four_cc = Read_U32(bytes + 84);
	BlockFormat format = BlockFormat::Unknown;
	unsigned offset = LEGACY_SIZE;
	if (four_cc == Four_CC("DXT1")) format = BlockFormat::DXT1;
	else if (four_cc == Four_CC("DXT2")) format = BlockFormat::DXT2;
	else if (four_cc == Four_CC("DXT3")) format = BlockFormat::DXT3;
	else if (four_cc == Four_CC("DXT4")) format = BlockFormat::DXT4;
	else if (four_cc == Four_CC("DXT5")) format = BlockFormat::DXT5;
	else if (four_cc == Four_CC("DX10")) {
		if (size < DX10_SIZE) {
			return false;
		}
		const uint32_t dxgi = Read_U32(bytes + LEGACY_SIZE), dimension = Read_U32(bytes + LEGACY_SIZE + 4),
			array_size = Read_U32(bytes + LEGACY_SIZE + 12);
		if (dimension != 3 || array_size > 1) {	// a single 2D texture only
			return false;
		}
		switch (dxgi) {
			case DXGI_FORMAT_BC1_UNORM: format = BlockFormat::DXT1; break;
			case DXGI_FORMAT_BC2_UNORM: format = BlockFormat::DXT3; break;
			case DXGI_FORMAT_BC3_UNORM: format = BlockFormat::DXT5; break;
			case DXGI_FORMAT_BC7_UNORM: format = BlockFormat::BC7; break;
			default: return false;
		}
		offset = DX10_SIZE;
	}
	if (format == BlockFormat::Unknown) {
		return false;
	}
	out.Format = format;
	out.Height = Read_U32(bytes + 12);
	out.Width = Read_U32(bytes + 16);
	out.MipLevels = Read_U32(bytes + 28);
	if (out.MipLevels == 0) {
		out.MipLevels = 1;
	}
	out.DataOffset = offset;
	return true;
}

} // namespace DdsHeader
