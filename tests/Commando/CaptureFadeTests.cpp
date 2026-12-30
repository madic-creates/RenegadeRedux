// The script screen fades of the capture harness (capturefade.h).

#include "capturefade.h"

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

bool Is(const CaptureFade &fade, float r, float g, float b, float opacity)
{
	return fade.Red == r && fade.Green == g && fade.Blue == b && fade.Opacity == opacity;
}

} // namespace

int main()
{
	CaptureFade fade;
	Expect(!Parse_Capture_Fade(nullptr, 0, fade), "unset");
	Expect(!Parse_Capture_Fade("", 0, fade), "empty");
	Expect(!Parse_Capture_Fade("1 1 1", 0, fade) && Is(fade, 0, 0, 0, 0), "three numbers");
	Expect(Parse_Capture_Fade("1 1 1 1", 0, fade) && Is(fade, 1, 1, 1, 1), "one entry");
	Expect(Parse_Capture_Fade("1 1 1 1", 5, fade) && Is(fade, 1, 1, 1, 1), "one entry serves every view");

	const char *three = "1 1 1 1;1 0 0 0.5;0 0 0 0";
	Expect(Parse_Capture_Fade(three, 1, fade) && Is(fade, 1, 0, 0, 0.5f), "second view");
	Expect(Parse_Capture_Fade(three, 2, fade) && Is(fade, 0, 0, 0, 0), "third view");
	Expect(Parse_Capture_Fade(three, 4, fade) && Is(fade, 1, 0, 0, 0.5f), "starts over after the last");
	Expect(!Parse_Capture_Fade("1 1 1 1;0 0", 1, fade), "a bad entry fails for its view only");
	return Failures == 0 ? 0 : 1;
}
