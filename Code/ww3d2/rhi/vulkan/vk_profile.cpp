/*
**	Command & Conquer Renegade(tm)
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

/*
** OPENW3D_RT_PROFILE=1: GPU time of each ray traced pass, averaged over 60 frames, in _vulkan.log;
** =2: the steps of the larger passes too ("relight rays", "relight filter", ...).
** Either level also times the world raster (all draws of the world phase, Begin_World_Frame to Rt_End_World): logged after the
** total as "world raster", not counted in it.
*/

#include "vk_device.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

namespace vkrhi {

static const uint32_t RT_MARKS = 48;

static int Profile_Level(void)
{
	static const int level = getenv("OPENW3D_RT_PROFILE") != nullptr ? std::max(atoi(getenv("OPENW3D_RT_PROFILE")), 1) : 0;
	return level;
}

bool Device::Rt_Mark_Pool(void)
{
	if (RtMarkPool == VK_NULL_HANDLE) {
		VkQueryPoolCreateInfo info = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
		info.queryType = VK_QUERY_TYPE_TIMESTAMP;
		info.queryCount = (RT_MARKS + 1) * FRAME_COUNT;
		if (vkCreateQueryPool(Dev, &info, nullptr, &RtMarkPool) != VK_SUCCESS) {
			RtMarkPool = VK_NULL_HANDLE;
		}
	}
	return RtMarkPool != VK_NULL_HANDLE;
}

// Start of the world raster: after the scene targets are cleared, before the first world draw.
void Device::Rt_Mark_World(VkCommandBuffer cmd)
{
	if (Profile_Level() < 1 || !RtEnabled || !Rt_Mark_Pool()) {
		return;
	}
	const uint32_t query = RT_MARKS * FRAME_COUNT + FrameIndex;
	vkCmdResetQueryPool(cmd, RtMarkPool, query, 1);
	vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, RtMarkPool, query);
	RtWorldMarked[FrameIndex] = true;
}

// name nullptr: the start of the frame's passes; otherwise the end of the pass 'name' ('step': of a step inside a pass).
void Device::Rt_Mark(VkCommandBuffer cmd, const char *name, bool step)
{
	if (Profile_Level() < (step ? 2 : 1) || !Rt_Mark_Pool()) {
		return;
	}
	std::vector<const char *> &marks = RtMarks[FrameIndex];
	if (name == nullptr) {
		static std::map<std::string, double> sums;
		static double world_sum = 0.0;
		static int world_frames = 0;
		static int frames = 0;
		uint64_t ticks[RT_MARKS] = {};
		if (marks.size() > 1 && vkGetQueryPoolResults(Dev, RtMarkPool, RT_MARKS * FrameIndex, uint32_t(marks.size()), sizeof(ticks), ticks,
			sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
			for (size_t i = 1; i < marks.size(); ++i) {
				sums[marks[i]] += ticks[i] > ticks[i - 1] ? double(ticks[i] - ticks[i - 1]) * RtTimestampPeriod * 1e-6 : 0.0;
			}
			// The slot's previous frame ended its world raster with its "start" mark (ticks[0]).
			uint64_t world_start = 0;
			if (RtWorldReadable[FrameIndex] && vkGetQueryPoolResults(Dev, RtMarkPool, RT_MARKS * FRAME_COUNT + FrameIndex, 1, sizeof(world_start),
				&world_start, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) {
				world_sum += ticks[0] > world_start ? double(ticks[0] - world_start) * RtTimestampPeriod * 1e-6 : 0.0;
				++world_frames;
			}
			if (++frames == 60) {
				std::string line;
				double total = 0.0;
				for (const auto &pass : sums) {
					char text[64];
					snprintf(text, sizeof(text), "%s %.2f, ", pass.first.c_str(), pass.second / frames);
					line += text;
					total += pass.second / frames;
				}
				char world[48] = "";
				if (world_frames > 0) {
					snprintf(world, sizeof(world), ", world raster %.2f", world_sum / world_frames);
				}
				Log("RT profile (ms): %stotal %.2f%s (%ux%u)%c", line.c_str(), total, world, SceneColor.Width, SceneColor.Height, 10);
				sums.clear();
				frames = 0;
				world_sum = 0.0;
				world_frames = 0;
			}
		}
		RtWorldReadable[FrameIndex] = RtWorldMarked[FrameIndex];
		RtWorldMarked[FrameIndex] = false;
		marks.clear();
		vkCmdResetQueryPool(cmd, RtMarkPool, RT_MARKS * FrameIndex, RT_MARKS);
	} else if (marks.empty() || marks.size() >= RT_MARKS) {
		return;
	}
	vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, RtMarkPool, RT_MARKS * FrameIndex + uint32_t(marks.size()));
	marks.push_back(name != nullptr ? name : "start");
}

} // namespace vkrhi
