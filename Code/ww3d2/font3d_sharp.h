#pragma once

// Sharp HUD text (RhiEnhancement::SHARP_HUD_TEXT): the bitmap fonts of the HUD (FONT12x16.TGA, FONT6x8.TGA, ...; the
// ammunition, health, armour and score counters) are drawn from a glyph atlas that a TrueType font (Share Tech Mono,
// shipped with the setup in fonts/) rasterizes at the size the text has on screen, instead of the small original
// image scaled up. Layout stays the original's: every character keeps its advance and its quad's centre, so widths,
// right alignment, extents and wrapping do not change; only the picture inside the quad does.
//
// Pure layout arithmetic, portable and tested (tests/ww3d2/SharpFontTests.cpp); font3d.cpp builds the atlas with it.

#include <cmath>

namespace SharpFont {

// The TrueType font and the file the setup installs it as (relative to the game folder, its working directory).
constexpr const char *FACE_NAME = "Share Tech Mono";
constexpr const char *FILE_NAME = "fonts/ShareTechMono-Regular.ttf";	// forward slash: Windows and FreeType builds

constexpr int MAX_OVERSAMPLE = 4;			// 4x a 16 px font: 64 px glyphs, enough for 2160 lines at HUD scale 200 %
constexpr int GRID = 16;					// 16 x 16 cells: one per character code 0..255
constexpr float DIGIT_HEIGHT = 0.85f;		// height of the digits, in cell heights of the original font

// The original ammunition fonts have a dark rim around every glyph (readable on sky and sand); the atlas gets a thin
// one too, half an original font pixel (at least one atlas pixel): a full pixel made the thin green health digits
// heavy. Glyph coverage g and rim coverage r (both 0..1) over each other: white over black.
inline int Rim_Radius(int oversample) { return oversample / 2 < 1 ? 1 : oversample / 2; }
struct Texel {
	float alpha;	// coverage
	float white;	// grey level of the colour, 1 = white (the vertex colour tints it), 0 = black
};
inline Texel Over_Rim(float glyph, float rim)
{
	const float a = glyph + rim * (1.0f - glyph);
	return Texel{ a, a > 0.0f ? glyph / a : 0.0f };
}

// Atlas pixels per original font pixel: the screen pixels one font pixel covers, rounded up (so the atlas is never
// magnified, at most slightly minified), 1 when the text is not enlarged (then the original font is as sharp).
inline int Oversample(float screen_pixels_per_font_pixel)
{
	if (!(screen_pixels_per_font_pixel > 1.05f)) {
		return 1;
	}
	const int s = int(std::ceil(screen_pixels_per_font_pixel - 0.05f));
	return s < 1 ? 1 : (s > MAX_OVERSAMPLE ? MAX_OVERSAMPLE : s);
}

// Every character gets a square cell twice the original font height, so glyphs wider or taller than the original
// (a TrueType 'W', a descender) fit around the original quad's centre without touching their neighbours.
struct Layout {
	int cell;			// cell side in atlas pixels
	int width;			// atlas size, powers of two
	int height;
};

inline int Next_Pow2(int v)
{
	int p = 1;
	while (p < v) {
		p <<= 1;
	}
	return p;
}

inline Layout Atlas_Layout(int font_height, int oversample)
{
	Layout l;
	l.cell = 2 * font_height * oversample;
	l.width = Next_Pow2(GRID * l.cell);
	l.height = l.width;
	return l;
}

inline int Cell_X(const Layout &l, int code) { return (code & 0xFF) % GRID * l.cell; }
inline int Cell_Y(const Layout &l, int code) { return (code & 0xFF) / GRID * l.cell; }

struct Rect {
	float left, top, right, bottom;
};

// The screen quad of a character: the cell around the original quad's centre, at the original font's scale
// (screen units per font pixel = quad height / font height).
inline Rect Screen_Quad(const Rect &original, int font_height)
{
	const float unit = (original.bottom - original.top) / float(font_height);
	const float half = float(font_height) * unit;		// half the cell (2 font heights)
	const float cx = 0.5f * (original.left + original.right);
	const float cy = 0.5f * (original.top + original.bottom);
	return Rect{ cx - half, cy - half, cx + half, cy + half };
}

// Normalized UVs of a character's cell.
inline Rect Cell_UV(const Layout &l, int code)
{
	const float x = float(Cell_X(l, code)), y = float(Cell_Y(l, code));
	return Rect{ x / l.width, y / l.height, (x + l.cell) / l.width, (y + l.cell) / l.height };
}

// Point size search: the digit height a point size gives grows in proportion, so one measurement gives the size.
inline int Point_Size_For(int measured_point_size, int measured_digit_height, int wanted_digit_height)
{
	if (measured_digit_height <= 0) {
		return measured_point_size;
	}
	const int p = int(std::floor(float(measured_point_size) * wanted_digit_height / measured_digit_height + 0.5f));
	return p < 4 ? 4 : p;
}

// Where a rasterized glyph goes in its cell: centred horizontally, and vertically so the digits' middle is the
// cell's middle (digits are what the HUD counters show; letters share their baseline).
inline int Glyph_X(const Layout &l, int code, int glyph_width) { return Cell_X(l, code) + (l.cell - glyph_width) / 2; }
inline int Line_Y(const Layout &l, int code, int digit_top, int digit_bottom)
{
	return Cell_Y(l, code) + l.cell / 2 - (digit_top + digit_bottom + 1) / 2;
}

} // namespace SharpFont
