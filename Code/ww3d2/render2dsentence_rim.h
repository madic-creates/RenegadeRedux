#pragma once

// Dark 1 px rim around in-game sentence text (target names, chat, game and EVA messages, objectives; part of
// RhiEnhancement::SHARP_HUD_TEXT). Render2DSentenceClass draws the sentence's quads once more for each of the 8
// screen pixel neighbours in a dark colour, under the text. Font, sizes, layout and wrapping stay as they are; menus
// and dialogs do not ask for it (Render2DSentenceClass::Enable_Rim). OPENW3D_SENTENCE_RIM=0 turns only the rim off.
//
// Pure arithmetic, portable and tested (tests/ww3d2/SentenceRimTests.cpp).

#include <cstdint>

namespace SentenceRim {

struct Offset {
	int x;
	int y;
};

// On with SharpHudText unless this variable is 0 (before/after captures, players who prefer the plain look).
constexpr const char *ENV = "OPENW3D_SENTENCE_RIM";

// The 8 neighbours of a screen pixel.
constexpr int OFFSET_COUNT = 8;
constexpr Offset OFFSETS[OFFSET_COUNT] = {
	{ -1, -1 }, { 0, -1 }, { 1, -1 },
	{ -1,  0 },            { 1,  0 },
	{ -1,  1 }, { 0,  1 }, { 1,  1 },
};

// Black with the text's alpha: the glyph texels are white with coverage in alpha, so the vertex colour makes the rim.
// Fading text fades its rim with it.
inline uint32_t Rim_Color(uint32_t text_color) { return text_color & 0xFF000000u; }

// Only renderers that ask for it, with the option on, and only alpha-blended text (an additive sentence would add
// black, i.e. nothing, for eight times the quads).
inline bool Draws_Rim(bool option_on, bool rim_wanted, bool additive) { return option_on && rim_wanted && !additive; }

}	// namespace SentenceRim
