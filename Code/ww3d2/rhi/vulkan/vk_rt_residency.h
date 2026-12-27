/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#pragma once

/*
** How long the RT scene keeps what the camera stopped drawing (vk_raytrace.cpp): prelit and level instances stay in the
** TLAS after their last draw (a roof overhead, a building behind the player still cast shadows), and static BLASes nobody
** used are freed after a while. The kept sun shadow map casters (vk_shadowmap.cpp), the kept tree crowns (vk_trees.cpp)
** and the geometry name cache (vk_geometry.cpp) use the same window (Device::Keep_Expired).
**
** Both windows are in seconds, not frames: 600 frames were 2.5 s at 240 fps and 20 s at 30 fps, so high frame rates lost
** off-screen casters (shadow pop when turning round) and rebuilt their BLASes after every look around. While the heap that
** holds the BLASes runs close to its budget, the short window applies, so the kept geometry gives memory back.
**
** OPENW3D_RT_KEEP_SECONDS=s: the window in seconds (default RT_KEEP_SECONDS). 0: the frame windows from before
** (600 frames, for A/B runs).
*/

#include <cstdint>
#include <cstdlib>

namespace vkrhi {

constexpr double RT_KEEP_SECONDS = 15.0;		// a prelit instance after its last draw, an unused static BLAS after its last use
constexpr double RT_KEEP_PRESSURE_SECONDS = 2.5;	// the same while the BLAS heap is near its budget
constexpr double RT_KEEP_PRESSURE_FRACTION = 0.9;	// "near": usage at or above this share of the budget
constexpr uint32_t RT_KEEP_FRAMES = 600;		// OPENW3D_RT_KEEP_SECONDS=0

struct RtKeepPolicy
{
	bool Frames = false;		// the frame windows from before
	double Seconds = RT_KEEP_SECONDS;
};

inline RtKeepPolicy Rt_Keep_Policy(const char *env)
{
	RtKeepPolicy policy;
	if (env != nullptr && *env != 0) {
		const double seconds = atof(env);
		if (seconds <= 0.0) {
			policy.Frames = true;
		} else {
			policy.Seconds = seconds;
		}
	}
	return policy;
}

// The heap is near its budget (VmaBudget usage and budget in bytes; no budget known: never).
inline bool Rt_Keep_Pressure(uint64_t usage, uint64_t budget)
{
	return budget > 0 && double(usage) >= RT_KEEP_PRESSURE_FRACTION * double(budget);
}

// Window in seconds for the current state: the short one under memory pressure, never longer than the chosen one.
inline double Rt_Keep_Window(const RtKeepPolicy &policy, bool pressure)
{
	return pressure && policy.Seconds > RT_KEEP_PRESSURE_SECONDS ? RT_KEEP_PRESSURE_SECONDS : policy.Seconds;
}

// Has something last used at (last_frame, last_seconds) expired at (frame, seconds)?
inline bool Rt_Keep_Expired(const RtKeepPolicy &policy, bool pressure, uint32_t frame, uint32_t last_frame, double seconds, double last_seconds)
{
	if (policy.Frames) {
		return frame - last_frame > RT_KEEP_FRAMES;
	}
	return seconds - last_seconds > Rt_Keep_Window(policy, pressure);
}

} // namespace vkrhi
