// BC7 textures (HD vehicles, characters, weapons and logos): the DDS header parser (ddsheader.h, DX9 FourCC and DX10
// headers) and the BC7 block decoder (bc7decode.h) that the CPU paths use. The decoder is checked against Pillow 13's
// BC7 decoder: per mode 256 pseudo-random blocks (Next_Byte below), FNV-1a of the decoded A8R8G8B8 texels; the hashes
// were made by decoding the same blocks with Pillow. A wrong partition, anchor or weight table changes them.

#include "bc7decode.h"
#include "ddsheader.h"

#include <cstdint>
#include <cstring>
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

uint64_t State = 12345;

uint8_t Next_Byte()
{
	State = State * 6364136223846793005ull + 1442695040888963407ull;
	return uint8_t(State >> 56);
}

void Put_U32(std::vector<uint8_t> &v, size_t at, uint32_t value)
{
	memcpy(v.data() + at, &value, 4);
}

// A DDS file: header, optional DX10 header (dxgi != 0), then data.
std::vector<uint8_t> Make_Dds(const char *four_cc, uint32_t dxgi, unsigned w, unsigned h, unsigned mips, const std::vector<uint8_t> &data)
{
	std::vector<uint8_t> f(DdsHeader::LEGACY_SIZE + (dxgi ? 20 : 0), 0);
	memcpy(f.data(), "DDS ", 4);
	Put_U32(f, 4, 124);
	Put_U32(f, 8, 0x21007);
	Put_U32(f, 12, h);
	Put_U32(f, 16, w);
	Put_U32(f, 28, mips);
	Put_U32(f, 76, 32);
	Put_U32(f, 80, 4);	// DDPF_FOURCC
	memcpy(f.data() + 84, four_cc, 4);
	Put_U32(f, 108, 0x401008);
	if (dxgi) {
		Put_U32(f, 128, dxgi);
		Put_U32(f, 132, 3);	// TEXTURE2D
		Put_U32(f, 140, 1);	// array size
	}
	f.insert(f.end(), data.begin(), data.end());
	return f;
}

// Mode 6 block of one colour: 7 bit endpoints and their p-bit make 8 bits, every index 0.
void Solid_Mode6(uint8_t block[16], uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
	memset(block, 0, 16);
	unsigned pos = 0;
	auto put = [&](unsigned value, unsigned bits) {
		for (unsigned i = 0; i < bits; ++i, ++pos) {
			block[pos >> 3] |= uint8_t(((value >> i) & 1) << (pos & 7));
		}
	};
	put(1u << 6, 7);
	for (uint8_t c : { r, g, b, a }) {
		put(c >> 1, 7);
		put(c >> 1, 7);
	}
	put(r & 1, 1);	// p-bits: one per endpoint, shared by all four channels; r, g, b, a must share their low bit
	put(r & 1, 1);
}

void Test_Decoder_Against_Pillow()
{
	static const uint32_t expected[8] = {
		0xb5f65edeu, 0x6fce4be6u, 0x242adcedu, 0x0b4ee6efu, 0x645bf3f5u, 0x5acc1243u, 0x976e16a8u, 0x61e2177eu,
	};
	State = 12345;
	for (unsigned mode = 0; mode < 8; ++mode) {
		uint32_t hash = 0x811c9dc5u;
		for (int n = 0; n < 256; ++n) {
			uint8_t block[16];
			for (uint8_t &b : block) {
				b = Next_Byte();
			}
			block[0] = uint8_t((block[0] & ~((1u << (mode + 1)) - 1)) | (1u << mode));
			uint32_t texels[16];
			Bc7::Decode_Block(block, texels);
			for (uint32_t t : texels) {
				for (int k = 0; k < 4; ++k) {
					hash = (hash ^ ((t >> (8 * k)) & 0xFF)) * 0x01000193u;
				}
			}
		}
		if (hash != expected[mode]) {
			std::cerr << "mode " << mode << " hash " << std::hex << hash << std::dec << "\n";
		}
		Check(hash == expected[mode], "BC7 decode matches Pillow for every mode");
	}
}

void Test_Decoder_Literal_Blocks()
{
	uint8_t block[16];
	uint32_t texels[16];
	Solid_Mode6(block, 201, 103, 41, 255);
	Bc7::Decode_Block(block, texels);
	bool solid = true;
	for (uint32_t t : texels) {
		solid &= t == 0xFFC96729u;
	}
	Check(solid, "mode 6 solid block decodes to its colour");

	memset(block, 0, sizeof(block));
	Bc7::Decode_Block(block, texels);
	bool black = true;
	for (uint32_t t : texels) {
		black &= t == 0;
	}
	Check(black, "reserved mode decodes to transparent black");
}

void Test_Parse_Bc7_File()
{
	// 8x8 with two levels: four blocks, then one; each level a solid colour.
	std::vector<uint8_t> data(5 * 16);
	for (int i = 0; i < 4; ++i) {
		Solid_Mode6(data.data() + i * 16, 255, 129, 1, 255);
	}
	Solid_Mode6(data.data() + 64, 21, 41, 61, 255);
	const std::vector<uint8_t> file = Make_Dds("DX10", DdsHeader::DXGI_FORMAT_BC7_UNORM, 8, 8, 2, data);

	DdsHeader::Info info;
	Check(DdsHeader::Parse(file.data(), file.size(), info), "DX10 BC7 header parses");
	Check(info.Format == DdsHeader::BlockFormat::BC7, "DX10 BC7 format");
	Check(info.Width == 8 && info.Height == 8 && info.MipLevels == 2, "DX10 BC7 size and levels");
	Check(info.DataOffset == DdsHeader::DX10_SIZE, "DX10 data starts after the second header");
	Check(DdsHeader::Block_Bytes(info.Format) == 16, "BC7 blocks are 16 bytes");
	Check(DdsHeader::Level_Size(info.Format, 8, 8) == 64 && DdsHeader::Level_Size(info.Format, 4, 4) == 16 &&
		DdsHeader::Level_Size(info.Format, 2, 2) == 16, "BC7 level sizes");
	Check(file.size() == info.DataOffset + 64 + 16, "file size is header plus both levels");

	uint32_t texels[16];
	Bc7::Decode_Block(file.data() + info.DataOffset + 48, texels);
	Check(texels[5] == 0xFFFF8101u, "last block of level 0 decodes");
	Bc7::Decode_Block(file.data() + info.DataOffset + 64, texels);
	Check(texels[15] == 0xFF15293Du, "level 1 decodes");

	Check(!DdsHeader::Parse(file.data(), DdsHeader::DX10_SIZE - 1, info) && info.Format == DdsHeader::BlockFormat::Unknown,
		"a cut DX10 header is refused");
}

void Test_Parse_Legacy_And_Other_Formats()
{
	const std::vector<uint8_t> blocks(16 * 16, 0);
	DdsHeader::Info info;
	struct Case { const char *four_cc; uint32_t dxgi; DdsHeader::BlockFormat want; };
	const Case cases[] = {
		{ "DXT1", 0, DdsHeader::BlockFormat::DXT1 },
		{ "DXT3", 0, DdsHeader::BlockFormat::DXT3 },
		{ "DXT5", 0, DdsHeader::BlockFormat::DXT5 },
		{ "DX10", DdsHeader::DXGI_FORMAT_BC1_UNORM, DdsHeader::BlockFormat::DXT1 },
		{ "DX10", DdsHeader::DXGI_FORMAT_BC3_UNORM, DdsHeader::BlockFormat::DXT5 },
	};
	for (const Case &c : cases) {
		const std::vector<uint8_t> file = Make_Dds(c.four_cc, c.dxgi, 16, 8, 0, blocks);
		Check(DdsHeader::Parse(file.data(), file.size(), info) && info.Format == c.want, "DX9 and DX10 block formats parse");
		Check(info.Width == 16 && info.Height == 8 && info.MipLevels == 1, "no mip count means one level");
		Check(info.DataOffset == (c.dxgi ? DdsHeader::DX10_SIZE : DdsHeader::LEGACY_SIZE), "data offset per header kind");
	}
	Check(DdsHeader::Level_Size(DdsHeader::BlockFormat::DXT1, 16, 8) == 64, "DXT1 level size");

	const std::vector<uint8_t> bc6 = Make_Dds("DX10", 95, 8, 8, 1, blocks);	// BC6H_UF16: not loadable
	Check(!DdsHeader::Parse(bc6.data(), bc6.size(), info), "other DXGI formats are refused");
	std::vector<uint8_t> array = Make_Dds("DX10", DdsHeader::DXGI_FORMAT_BC7_UNORM, 8, 8, 1, blocks);
	Put_U32(array, 140, 6);
	Check(!DdsHeader::Parse(array.data(), array.size(), info), "texture arrays are refused");
	std::vector<uint8_t> rgb = Make_Dds("DXT1", 0, 8, 8, 1, blocks);
	Put_U32(rgb, 84, 0);
	Check(!DdsHeader::Parse(rgb.data(), rgb.size(), info), "uncompressed DDS is refused");
	std::vector<uint8_t> magic = Make_Dds("DXT1", 0, 8, 8, 1, blocks);
	magic[0] = 'X';
	Check(!DdsHeader::Parse(magic.data(), magic.size(), info), "a file without the DDS magic is refused");
}

} // namespace

int main()
{
	Test_Decoder_Against_Pillow();
	Test_Decoder_Literal_Blocks();
	Test_Parse_Bc7_File();
	Test_Parse_Legacy_And_Other_Formats();
	if (Failures) {
		std::cerr << Failures << " check(s) failed\n";
		return 1;
	}
	std::cout << "DDS BC7 tests passed\n";
	return 0;
}
