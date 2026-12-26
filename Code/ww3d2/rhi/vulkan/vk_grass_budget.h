#pragma once

// Grass planting spread over frames (Device::Grass_Plant). A grassy surface is planted on the CPU when it is first
// drawn, which on C&C_Field is every area within the first frames after the load screen (about 21 ms in all, one
// mossrock patch 10 ms). So planting goes in steps: each frame gets GRASS_PLANT_BUDGET_MS of planting time
// (OPENW3D_GRASS_PLANT_MS, 0 = all at once), a surface carries on where it stopped in the next frame it is drawn, and
// is shown once it is complete. The random sequence carries over between steps, so the tufts are the same as when
// planted at once. Portable, no Vulkan: the tests use it.

#include <cstddef>
#include <cstdint>

namespace vkrhi {

constexpr double GRASS_PLANT_BUDGET_MS = 3.0;	// per frame, all surfaces together
constexpr uint32_t GRASS_PLANT_STEP = 512;		// work between looks at the clock: triangles plus tufts tried

// Before the next triangle, with 'work' done since the last look at the clock (the caller starts it again from 0 once
// it reaches GRASS_PLANT_STEP) and 'spent_ms' of the frame's planting time used: stop for this frame? Counting tufts
// matters: a large surface can have few triangles with hundreds of tufts each.
inline bool Grass_Plant_Pause(uint32_t work, double spent_ms, double budget_ms)
{
	return budget_ms > 0.0 && work >= GRASS_PLANT_STEP && spent_ms >= budget_ms;
}

// The budget in use. Render capture stills (RhiDevice::SetSpreadWorkAtOnce) plant at once: a view is captured a few
// frames after the camera jumped there, sooner than a spread planting of what came into view completes, and noise and
// jitter are tied to the frame number, so waiting longer would change every later view. An explicit
// OPENW3D_GRASS_PLANT_MS ('from_env') wins, to look at the spread planting in captures.
inline double Grass_Plant_Budget(double configured_ms, bool from_env, bool capture_stills)
{
	return capture_stills && !from_env ? 0.0 : configured_ms;
}

// May a surface not begun yet start planting in this frame?
inline bool Grass_Plant_May_Start(double spent_ms, double budget_ms)
{
	return !(budget_ms > 0.0) || spent_ms < budget_ms;
}

// Room for one more tuft: the cap counts tufts stored, those of other surfaces planted in part and this step's.
inline bool Grass_Tuft_Room(size_t stored, size_t partial, size_t in_step, size_t max)
{
	return stored + partial + in_step < max;
}

} // namespace vkrhi
