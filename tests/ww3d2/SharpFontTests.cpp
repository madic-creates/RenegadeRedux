// Sharp HUD text atlas layout (font3d_sharp.h): oversampling, cells, quads around the original quad, point size.

#include "font3d_sharp.h"

#include <cmath>
#include <cstdio>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

static bool Near(float a, float b) { return std::fabs(a - b) < 1e-4f; }

int main()
{
	using namespace SharpFont;

	// Not enlarged: the original font; enlarged: rounded up, capped.
	CHECK(Oversample(1.0f) == 1);
	CHECK(Oversample(0.5f) == 1);
	CHECK(Oversample(1.04f) == 1);
	CHECK(Oversample(1.5f) == 2);
	CHECK(Oversample(2.0f) == 2);		// HUD scale 200 % at 1440 lines
	CHECK(Oversample(2.02f) == 2);		// float noise does not double the atlas
	CHECK(Oversample(3.0f) == 3);		// 2160 lines
	CHECK(Oversample(9.0f) == MAX_OVERSAMPLE);

	// FONT12x16 at 2x: 64 px cells, 16 x 16 of them.
	Layout l = Atlas_Layout(16, 2);
	CHECK(l.cell == 64);
	CHECK(l.width == 1024 && l.height == 1024);
	CHECK(Cell_X(l, '0') == ('0' % 16) * 64);
	CHECK(Cell_Y(l, '0') == ('0' / 16) * 64);
	CHECK(Cell_X(l, 0xFF) == 15 * 64 && Cell_Y(l, 0xFF) == 15 * 64);
	// Non-power-of-two cells round the atlas up.
	l = Atlas_Layout(8, 3);
	CHECK(l.cell == 48);
	CHECK(l.width == 1024);

	// The quad is the cell around the original quad's centre: 2 font heights square, at the original's scale.
	const Rect orig{ 100.0f, 50.0f, 112.0f, 66.0f };	// a 12 x 16 glyph at 1 unit per font pixel
	Rect q = Screen_Quad(orig, 16);
	CHECK(Near(q.left, 106.0f - 16.0f) && Near(q.right, 106.0f + 16.0f));
	CHECK(Near(q.top, 58.0f - 16.0f) && Near(q.bottom, 58.0f + 16.0f));
	// A font scaled 1.5x on screen (quad 24 high for 16 px): the cell scales with it.
	q = Screen_Quad(Rect{ 0.0f, 0.0f, 9.0f, 24.0f }, 16);
	CHECK(Near(q.bottom - q.top, 48.0f) && Near(q.right - q.left, 48.0f));
	CHECK(Near(0.5f * (q.left + q.right), 4.5f));

	// Cell UVs cover exactly the character's cell.
	l = Atlas_Layout(16, 2);
	Rect uv = Cell_UV(l, 'A');
	CHECK(Near(uv.left, float(Cell_X(l, 'A')) / 1024.0f));
	CHECK(Near(uv.right - uv.left, 64.0f / 1024.0f));
	CHECK(Near(uv.bottom - uv.top, 64.0f / 1024.0f));

	// Point size: proportional to the wanted digit height, never below 4.
	CHECK(Point_Size_For(20, 14, 28) == 40);
	CHECK(Point_Size_For(20, 14, 26) == 37);
	CHECK(Point_Size_For(20, 0, 26) == 20);
	CHECK(Point_Size_For(20, 100, 1) == 4);

	// Glyph placement: centred in its cell, digits' middle on the cell's middle.
	CHECK(Glyph_X(l, 'A', 20) == Cell_X(l, 'A') + 22);
	CHECK(Line_Y(l, '0', 10, 35) == Cell_Y(l, '0') + 32 - 23);

	CHECK(Rim_Radius(1) == 1);
	CHECK(Rim_Radius(2) == 1);
	CHECK(Rim_Radius(4) == 2);

	// Glyph over its dark rim: full glyph is opaque white, rim alone opaque black, half glyph over full rim mid grey.
	Texel t = Over_Rim(1.0f, 1.0f);
	CHECK(Near(t.alpha, 1.0f) && Near(t.white, 1.0f));
	t = Over_Rim(0.0f, 1.0f);
	CHECK(Near(t.alpha, 1.0f) && Near(t.white, 0.0f));
	t = Over_Rim(0.5f, 1.0f);
	CHECK(Near(t.alpha, 1.0f) && Near(t.white, 0.5f));
	t = Over_Rim(0.5f, 0.0f);
	CHECK(Near(t.alpha, 0.5f) && Near(t.white, 1.0f));
	t = Over_Rim(0.0f, 0.0f);
	CHECK(Near(t.alpha, 0.0f));

	if (Failures != 0) {
		std::printf("%d failure(s)\n", Failures);
		return 1;
	}
	std::printf("SharpFontTests passed\n");
	return 0;
}
