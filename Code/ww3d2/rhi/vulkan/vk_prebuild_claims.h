/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** Prebuild claims: who builds each entry of a level load's pipeline prebuild list (Device::Start_Pipeline_Prebuild,
** vk_draw.cpp). With a cold cache the first in-game frame can need a pipeline a prebuild worker picked and is still
** compiling (100-400 ms); without this the draw path compiled it a second time on the render thread. Now the draw
** waits for the worker (the pipeline is then a cache hit, ~0.1 ms), and an entry the draw path reached before any
** worker picked it is the draw's: the workers skip it instead of compiling it after the fact.
** Header-only and free of Vulkan headers (tests/ww3d2/PrebuildClaimsTests.cpp).
*/

#pragma once

#include "vk_pipeline_manifest.h"

#include <condition_variable>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace vkrhi {

class PrebuildClaims
{
public:
	enum Outcome {
		NOT_LISTED,		// not in the list, or already the draw path's: build it
		TAKEN,			// no worker had picked it: the draw path builds it, the workers skip it
		WAITED,			// a worker was compiling it: waited until it finished (now a cache hit)
		DONE,			// a worker finished it before (a cache hit)
	};

	// A new prebuild list, every entry pending. Only while no worker runs (the old ones were joined).
	void Reset(const std::vector<PipelineManifestEntry> &list)
	{
		std::lock_guard<std::mutex> lock(Mutex);
		Index.clear();
		States.assign(list.size(), PENDING);
		for (size_t i = 0; i < list.size(); ++i) {
			Index.emplace(std::make_pair(list[i].Kind, list[i].Params), i);
		}
	}

	// A worker's turn at entry 'index': true if it should build it (nobody else did or does).
	bool Claim_For_Worker(size_t index)
	{
		std::lock_guard<std::mutex> lock(Mutex);
		if (index >= States.size() || States[index] != PENDING) return false;
		States[index] = BUILDING;
		return true;
	}

	// The worker that claimed 'index' is done with it (built or failed): wakes the draws waiting for it.
	void Finish(size_t index)
	{
		{
			std::lock_guard<std::mutex> lock(Mutex);
			if (index >= States.size() || States[index] != BUILDING) return;
			States[index] = FINISHED;
		}
		Done.notify_all();
	}

	// The draw path is about to build 'entry': waits if a worker is compiling it right now.
	Outcome Await(const PipelineManifestEntry &entry)
	{
		std::unique_lock<std::mutex> lock(Mutex);
		const auto found = Index.find(std::make_pair(entry.Kind, entry.Params));
		if (found == Index.end()) return NOT_LISTED;
		const size_t index = found->second;
		switch (States[index]) {
		case PENDING:
			States[index] = DRAW;
			return TAKEN;
		case BUILDING:
			Done.wait(lock, [&] { return States[index] != BUILDING; });
			return WAITED;
		case FINISHED:
			return DONE;
		default:
			return NOT_LISTED;
		}
	}

private:
	enum State : uint8_t { PENDING, BUILDING, FINISHED, DRAW };

	std::mutex Mutex;
	std::condition_variable Done;
	std::map<std::pair<std::string, std::vector<uint32_t>>, size_t> Index;
	std::vector<uint8_t> States;
};

} // namespace vkrhi
