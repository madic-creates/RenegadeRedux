// Kept prelit / level instances that move (vk_rt_mover.h): a geometry with a new placement close to the last new one on
// RT_MOVING_RUN frames in a row moves, so its placements are not kept for the keep window (ghost shadows); copies of one
// mesh that come into view one per frame while the camera turns are spread out and stay kept.

#include "vk_rt_mover.h"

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
	using namespace vkrhi;

	// An elevator: a new placement 2 cm higher every frame.
	{
		RtMoverState s;
		int moving_at = -1;
		for (int f = 1; f <= 20 && moving_at < 0; ++f) {
			const float p[3] = { 10.0f, 5.0f, 0.02f * f };
			if (Rt_Mover_New_Placement(s, uint32_t(f), p, 3.0f)) {
				moving_at = f;
			}
		}
		Check(moving_at == RT_MOVING_RUN, "elevator moves after RT_MOVING_RUN frames");
		const float p[3] = { 10.0f, 5.0f, 9.0f };
		Check(Rt_Mover_New_Placement(s, 500, p, 3.0f), "moving sticks");
	}

	// A door turning about its hinge: the centre moves a little each frame.
	{
		RtMoverState s;
		bool moving = false;
		for (int f = 100; f < 100 + RT_MOVING_RUN; ++f) {
			const float p[3] = { 1.0f + 0.01f * f, 0.0f, 1.0f };
			moving = Rt_Mover_New_Placement(s, uint32_t(f), p, 1.2f);
		}
		Check(moving, "door moves");
	}

	// Lamp posts 20 m apart coming into view one per frame while the camera turns: kept.
	{
		RtMoverState s;
		bool moving = false;
		for (int f = 1; f <= 40; ++f) {
			const float p[3] = { 20.0f * f, 0.0f, 0.0f };
			moving = moving || Rt_Mover_New_Placement(s, uint32_t(f), p, 2.0f);
		}
		Check(!moving, "spread copies are not movers");
	}

	// Adjacent fence segments (4 m long, reach = half diagonal ~2 m) appearing one per frame: kept.
	{
		RtMoverState s;
		bool moving = false;
		for (int f = 1; f <= 40; ++f) {
			const float p[3] = { 4.0f * f, 0.0f, 0.0f };
			moving = moving || Rt_Mover_New_Placement(s, uint32_t(f), p, 2.05f);
		}
		Check(!moving, "adjacent copies are not movers");
	}

	// New placements with gaps between frames: the run starts over.
	{
		RtMoverState s;
		bool moving = false;
		for (int f = 1; f <= 60; f += 2) {
			const float p[3] = { 0.0f, 0.0f, 0.01f * f };
			moving = moving || Rt_Mover_New_Placement(s, uint32_t(f), p, 1.0f);
		}
		Check(!moving, "every other frame is no run");
	}

	// Several new placements in one frame (the first view of a room): the run counts frames, the first placement of the
	// frame is the one compared with the next frame's.
	{
		RtMoverState s;
		bool moving = false;
		for (int f = 1; f <= RT_MOVING_RUN - 1; ++f) {
			for (int copy = 0; copy < 5; ++copy) {
				const float p[3] = { 30.0f * copy, 0.0f, 0.01f * f };
				moving = moving || Rt_Mover_New_Placement(s, uint32_t(f), p, 1.0f);
			}
		}
		Check(!moving, "one frame short of the run");
		const float p[3] = { 0.0f, 0.0f, 0.01f * RT_MOVING_RUN };
		Check(Rt_Mover_New_Placement(s, uint32_t(RT_MOVING_RUN), p, 1.0f), "the first copy of each frame moved: a run");
	}

	// The same run length as the shadow map's kept casters (vk_shadowmap.cpp SHADOW_MOVING_RUN).
	Check(RT_MOVING_RUN == 8, "run of 8 frames");

	// Frame counter wrap.
	{
		RtMoverState s;
		bool moving = false;
		for (uint32_t i = 0; i < uint32_t(RT_MOVING_RUN); ++i) {
			const uint32_t f = 0xFFFFFFFCu + i;
			const float p[3] = { 0.0f, 0.0f, 0.01f * i };
			moving = Rt_Mover_New_Placement(s, f, p, 1.0f);
		}
		Check(moving, "run across the frame counter wrap");
	}

	if (Failures == 0) {
		std::cout << "RtMoverTests: all passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
