// New marks and the upscalers' history (rhi_trace_fresh.h): how long a mark asks for the current picture, how strongly,
// and that the passes which spare blended effects do not take a new mark for one.

#include "rhi_trace_fresh.h"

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

} // namespace

int main()
{
	// From the first drawn frame, for the given number of frames, then never again.
	Check(Trace_Is_Fresh(100.0f, 100.0f, 2.0f), "the first frame it is drawn in");
	Check(Trace_Is_Fresh(101.0f, 100.0f, 2.0f), "the second");
	Check(!Trace_Is_Fresh(102.0f, 100.0f, 2.0f), "not the third");
	Check(!Trace_Is_Fresh(100.0f, 100.0f, 0.0f), "0 frames: off");
	Check(TRACE_FRESH_FRAMES >= 1.0f && TRACE_FRESH_FRAMES <= 4.0f, "a few frames only: longer would leave the hole unsmoothed");

	// Only where the mark changes the picture.
	Check(Trace_Fresh_Mask(1.0f) == 0.0f, "an unchanged pixel keeps its history");
	Check(Trace_Fresh_Mask(0.99f) == 0.0f, "so does one changed by less than the eye sees");
	Check(Trace_Fresh_Mask(0.5f) == 1.0f, "a dark hole: the current picture");
	Check(Trace_Fresh_Mask(1.5f) == 1.0f, "and its bright rim");
	Check(Trace_Fresh_Mask(0.9f) > 0.0f && Trace_Fresh_Mask(0.9f) < 1.0f, "a soft edge between");

	// AO, contact shadows and rain spare blended effects by the same mask; a mark lies on the surface and is not spared.
	Check(Blended_Mask(0.9f, 0.9f, 0.0f) == 0.0f, "a new mark is no blended effect");
	Check(Blended_Mask(0.6f, 0.0f, 0.0f) == 0.6f, "smoke of the world draws writes r only");
	Check(Blended_Mask(0.6f, 0.6f, 0.6f) == 0.6f, "embers, sparks and mist write all channels");
	Check(Blended_Mask(0.9f, 0.5f, 0.0f) == 0.9f, "thicker smoke over a new mark counts");
	Check(Blended_Mask(0.0f, 0.0f, 0.0f) == 0.0f, "nothing there");

	// DLSS drops the history of these pixels.
	Check(New_Mark(1.0f, 1.0f, 0.0f), "a new hole");
	Check(!New_Mark(0.1f, 0.1f, 0.0f), "not its faint edge");
	Check(!New_Mark(0.0f, 0.0f, 0.0f), "not a plain surface");
	Check(!New_Mark(0.9f, 0.0f, 0.0f), "not smoke");
	Check(!New_Mark(0.9f, 0.9f, 0.9f), "not embers");

	if (Failures == 0) {
		std::cout << "trace fresh: ok\n";
	}
	return Failures == 0 ? 0 : 1;
}
