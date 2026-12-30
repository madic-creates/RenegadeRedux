#pragma once

#include <cstdio>
#include <cstring>

// OPENW3D_CAPTURE_FADE="r g b opacity[;r g b opacity...]": a script screen fade (Set_Screen_Fade_Color and _Opacity) over
// the captured views, one entry per view in order, starting over after the last. All values 0 to 1.
struct CaptureFade
{
	float Red = 0.0f;
	float Green = 0.0f;
	float Blue = 0.0f;
	float Opacity = 0.0f;
};

// False when the text is not set or the view's entry is not four numbers.
inline bool Parse_Capture_Fade(const char *text, int view, CaptureFade &fade)
{
	fade = CaptureFade();
	if (text == nullptr || view < 0) {
		return false;
	}
	int count = 1;
	for (const char *c = text; *c != 0; ++c) {
		count += *c == ';' ? 1 : 0;
	}
	for (int skip = view % count; skip > 0; --skip) {
		text = strchr(text, ';') + 1;
	}
	CaptureFade read;
	if (sscanf(text, "%f %f %f %f", &read.Red, &read.Green, &read.Blue, &read.Opacity) != 4) {
		return false;
	}
	fade = read;
	return true;
}
