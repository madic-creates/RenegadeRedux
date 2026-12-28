// Dark rim around in-game sentence text (render2dsentence_rim.h): offsets, colour, when it is drawn.

#include "render2dsentence_rim.h"

#include <cstdio>
#include <set>
#include <string>
#include <utility>

static int Failures = 0;

#define CHECK(cond) \
	do { \
		if (!(cond)) { \
			std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #cond); \
			++Failures; \
		} \
	} while (0)

int main()
{
	using namespace SentenceRim;

	// One screen pixel all around: the 8 neighbours, each once, never the text's own place.
	std::set<std::pair<int, int>> seen;
	for (int i = 0; i < OFFSET_COUNT; i++) {
		const Offset o = OFFSETS[i];
		CHECK(o.x >= -1 && o.x <= 1 && o.y >= -1 && o.y <= 1);
		CHECK(!(o.x == 0 && o.y == 0));
		seen.insert({o.x, o.y});
	}
	CHECK(OFFSET_COUNT == 8);
	CHECK(seen.size() == 8);

	// Dark, with the text's alpha: fading text fades its rim, transparent text has none.
	CHECK(Rim_Color(0xFFFFFFFFu) == 0xFF000000u);
	CHECK(Rim_Color(0x80FF8040u) == 0x80000000u);
	CHECK(Rim_Color(0x00FFFFFFu) == 0x00000000u);
	CHECK((Rim_Color(0xFF00FF00u) & 0x00FFFFFFu) == 0);

	// Drawn only for renderers that ask for it (in-game HUD text), with the option on, on alpha-blended text: an
	// additive sentence adds black, i.e. nothing.
	CHECK(Draws_Rim(true, true, false));
	CHECK(!Draws_Rim(false, true, false));
	CHECK(!Draws_Rim(true, false, false));
	CHECK(!Draws_Rim(true, true, true));

	// Switched off on its own (before/after captures, players who prefer the plain look) with this variable = 0.
	CHECK(std::string(ENV) == "OPENW3D_SENTENCE_RIM");

	if (Failures == 0) {
		std::printf("sentence rim tests passed\n");
	}
	return Failures == 0 ? 0 : 1;
}
