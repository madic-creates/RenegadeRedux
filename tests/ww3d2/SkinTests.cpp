// Skin shading (vk_skin.h): softened, reddened light on skin texels, the sun scattered past the edge of the light, the RT
// shadow and hit terms, the skin share in RtMaterial.flags; and the skin column of materials.txt (hdmaterial_line.h).

#include "vk_skin.h"
#include "hdmaterial_line.h"

#include <cmath>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Active only with the option on and skin in the picture.
	Check(Skin_Active(true, 0.2f), "a head with skin gets it");
	Check(!Skin_Active(false, 0.2f), "option off: none");
	Check(!Skin_Active(true, 0.0f), "no skin (older maps without the column read 0): none");

	// Softened light: the shade is lifted, red the most, blue hardly; full light and above stay.
	Check(Skin_Light(0.3f, 0) > Skin_Light(0.3f, 1) && Skin_Light(0.3f, 1) > Skin_Light(0.3f, 2), "red lifted most");
	Check(Skin_Light(0.3f, 0) > 0.3f + 0.1f, "red clearly lifted in the shade (visible)");
	Check(Skin_Light(0.3f, 2) < 0.33f, "blue hardly");
	Check(Near(Skin_Light(1.0f, 0), 1.0f) && Near(Skin_Light(1.6f, 1), 1.6f), "full light and highlights unchanged");
	Check(Skin_Light(0.0f, 0) == 0.0f && Skin_Light(-1.0f, 0) == 0.0f && Skin_Light(std::nanf(""), 0) == 0.0f, "no light stays dark");
	for (int c = 0; c < 3; ++c) {
		float last = 0.0f;
		for (int i = 1; i <= 100; ++i) {
			const float l = Skin_Light(i / 100.0f, c);
			Check(l >= last, "monotonic");
			Check(l >= i / 100.0f - 1e-6f, "never darker than the light");
			last = l;
		}
	}

	// Wrap: no extra deep in the light or the shade, the most at the edge.
	Check(Near(Skin_Wrap_Extra(1.0f), 0.0f), "lit side: no extra");
	Check(Near(Skin_Wrap_Extra(-SKIN_WRAP), 0.0f) && Near(Skin_Wrap_Extra(-1.0f), 0.0f), "deep shade: none");
	Check(Near(Skin_Wrap_Extra(0.0f), SKIN_WRAP / (1.0f + SKIN_WRAP)), "edge: the most");
	Check(Skin_Wrap_Extra(0.0f) > Skin_Wrap_Extra(0.3f) && Skin_Wrap_Extra(0.0f) > Skin_Wrap_Extra(-0.3f), "peak at the edge");
	Check(Skin_Sun_Scatter(0.0f, 0) > 2.0f * Skin_Sun_Scatter(0.0f, 1) && Skin_Sun_Scatter(0.0f, 1) > Skin_Sun_Scatter(0.0f, 2), "the band is red");

	// Shading a texel: weight 0 leaves it; weight 1 takes the soft light; tiny albedo channels stay.
	Check(Near(Skin_Shade(0.2f, 0.6f, 0.0f, 0.0f, 0), 0.2f), "no skin: unchanged");
	Check(Near(Skin_Shade(0.2f, 0.6f, 1.0f, 0.0f, 0), 0.6f * Skin_Light(0.2f / 0.6f, 0)), "full skin: soft light");
	Check(Near(Skin_Shade(0.2f, 0.6f, 0.5f, 0.0f, 0), 0.5f * (0.2f + 0.6f * Skin_Light(0.2f / 0.6f, 0))), "half: halfway");
	Check(Near(Skin_Shade(0.01f, 0.01f, 1.0f, 0.3f, 2), 0.01f), "black picture channel: unchanged");
	Check(Skin_Shade(0.3f, 0.6f, 1.0f, Skin_Sun_Scatter(0.0f, 0), 0) > Skin_Shade(0.3f, 0.6f, 1.0f, 0.0f, 0), "the sun's band adds");
	Check(Near(Skin_Shade(0.6f, 0.6f, 1.0f, 0.0f, 1), 0.6f), "fully lit skin keeps its colour");

	// RT: lighter shadow on skin; dynamic hits get the band by their share.
	Check(Near(Skin_Rt_Shadow(0.6f, 0.0f), 0.6f), "no skin: shadow unchanged");
	Check(Near(Skin_Rt_Shadow(0.6f, 1.0f), 0.6f * (1.0f - SKIN_RT_SHADOW_SOFTEN)), "skin: lighter");
	Check(Near(Skin_Sun_Rt(0.5f, 0.0f, 0), 0.5f) && Near(Skin_Sun_Rt(-0.2f, 0.0f, 0), 0.0f), "no skin: plain N.L");
	Check(Skin_Sun_Rt(-0.2f, 1.0f, 0) > 0.0f && Skin_Sun_Rt(-0.2f, 1.0f, 0) > Skin_Sun_Rt(-0.2f, 1.0f, 2), "skin: red past the edge");

	// The share in RtMaterial.flags: bits 16-23, the low flags (RT_MATERIAL_*, up to 1024) untouched.
	Check((Skin_Pack(1.0f) & 0xFFFFu) == 0 && Skin_Pack(1.0f) == (255u << 16), "packed in bits 16-23");
	Check(Near(Skin_Unpack(Skin_Pack(0.25f) | 1024u | 8u), 64.0f / 255.0f), "round trip");
	Check(Skin_Pack(2.0f) == Skin_Pack(1.0f) && Skin_Pack(-1.0f) == 0u, "clamped");

	// materials.txt lines: version 12 with the skin column, older without it (skin 0).
	{
		HDMaterialLine line;
		Check(Parse_HD_Material_Line("0.700\t0.000\t0.900\tcharacter\t0.129\n", line), "new line parses");
		Check(Near(line.Roughness, 0.7f) && Near(line.Ao, 0.9f) && Near(line.Skin, 0.129f), "new line values");
		Check(Parse_HD_Material_Line("0.736\t0.065\t0.992\tpainted\n", line), "old line parses");
		Check(Near(line.Metalness, 0.065f) && line.Skin == 0.0f, "old line: no skin");
		Check(Parse_HD_Material_Line("0.5\t0.0\t1.0", line) && line.Skin == 0.0f, "no category: no skin");
		Check(Parse_HD_Material_Line("0.5\t0.0\t1.0\tskin\t7\n", line) && line.Skin == 1.0f, "clamped");
		Check(!Parse_HD_Material_Line("bad", line), "bad line");
	}

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "skin tests passed\n";
	return 0;
}
