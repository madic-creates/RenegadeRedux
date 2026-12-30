// The paced scene of the capture harness for an outside recorder (capturerecord.h).

#include "capturerecord.h"

#include <iostream>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	CaptureRecord record;
	Expect(Parse_Capture_Record("0 73", record) && record.Start == 0.0f && record.Seconds == 73.0f && record.Fps == 60, "fps defaults to 60");
	Expect(Parse_Capture_Record("1.5 8 30", record) && record.Start == 1.5f && record.Seconds == 8.0f && record.Fps == 30, "all three");
	Expect(!Parse_Capture_Record(nullptr, record), "unset");
	Expect(!Parse_Capture_Record("5", record), "no length");
	Expect(!Parse_Capture_Record("0 0", record), "empty scene");
	Expect(!Parse_Capture_Record("-1 5", record), "negative start");
	Expect(!Parse_Capture_Record("0 5 0", record), "no frame rate");

	for (int fps : { 30, 60, 144 }) {
		int total = 0;
		for (int frame = 0; frame < fps * 73; ++frame) {
			const int ticks = Capture_Record_Ticks(frame, fps);
			Expect(ticks == 1000 / fps || ticks == 1000 / fps + 1, "ticks close to the frame time");
			total += ticks;
		}
		Expect(total == 73000, "ticks add up to real time");
	}

	Expect(Capture_Record_Hook_Frame(0, 60) == 0 && Capture_Record_Hook_Frame(1, 60) == 0 && Capture_Record_Hook_Frame(2, 60) == 1 &&
		Capture_Record_Hook_Frame(60, 60) == 30, "hooks count 1/30 s at 60 fps");
	Expect(Capture_Record_Hook_Frame(7, 30) == 7, "hooks count every frame at 30 fps");
	Expect(Capture_Record_Frames(1.5f, 60) == 90, "frames of a scene");
	return Failures == 0 ? 0 : 1;
}
