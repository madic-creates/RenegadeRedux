#pragma once

#include <cmath>
#include <cstdio>

// OPENW3D_CAPTURE_RECORD="start seconds [fps]": a scene for an outside recorder (OBS, tools/linux/split_video.py). The
// game keeps the harness's fixed time steps, so two runs simulate the same frames, but each frame waits for its place
// on the wall clock, so the recording runs at normal speed and with sound. After 'start' seconds of game time the game
// stands still behind a white screen (the marker the recordings are cut at), then plays 'seconds', then shows white again.
struct CaptureRecord
{
	float Start = 0.0f;
	float Seconds = 0.0f;
	int Fps = 60;
};

const double CAPTURE_RECORD_MARKER_SECONDS = 2.0;		// before the scene; also lets textures and history settle
const double CAPTURE_RECORD_END_SECONDS = 1.0;			// after it

inline bool Parse_Capture_Record(const char *text, CaptureRecord &record)
{
	record = CaptureRecord();
	if (text == nullptr) {
		return false;
	}
	float start = 0.0f, seconds = 0.0f;
	int fps = 60;
	const int n = sscanf(text, "%f %f %d", &start, &seconds, &fps);
	if (n < 2 || start < 0.0f || seconds <= 0.0f || fps < 10 || fps > 240) {
		return false;
	}
	record.Start = start;
	record.Seconds = seconds;
	record.Fps = fps;
	return true;
}

// Milliseconds that frame 'frame' (from 0) advances the game: whole ticks that add up to real time (17, 16, 17 at 60).
inline int Capture_Record_Ticks(int frame, int fps)
{
	const auto at = [fps](long long f) { return (f * 1000 + fps / 2) / fps; };
	return int(at((long long)frame + 1) - at(frame));
}

// The harness's test hooks count frames of 1/30 s: their frame number after 'frames' frames of the scene.
inline int Capture_Record_Hook_Frame(int frames, int fps)
{
	return int((long long)frames * 30 / fps);
}

inline int Capture_Record_Frames(float seconds, int fps)
{
	return int(std::lround(double(seconds) * fps));
}
