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
** One job at a time on a worker thread. Saving the pipeline cache (vkGetPipelineCacheData plus writing ~30 MB) took
** 15-20 ms on the render thread, one hitch in the first seconds of every map; it runs here instead. Start refuses
** while a job runs, so the caller simply tries again later. Header-only and free of Vulkan headers, so it is testable
** without the renderer (tests/ww3d2/BackgroundJobTests.cpp).
*/

#pragma once

#include <atomic>
#include <functional>
#include <thread>
#include <utility>

namespace vkrhi {

class BackgroundJob
{
public:
	BackgroundJob() = default;
	~BackgroundJob() { Wait(); }
	BackgroundJob(const BackgroundJob &) = delete;
	BackgroundJob &operator=(const BackgroundJob &) = delete;

	// True while the last started work has not returned yet.
	bool Busy() const { return Running.load(); }

	// Runs 'work' on a new thread. False (and 'work' is dropped) while the previous work still runs.
	bool Start(std::function<void()> work)
	{
		if (Busy()) {
			return false;
		}
		Wait();		// joins the finished previous thread
		Running = true;
		Thread = std::thread([this, work = std::move(work)]() {
			work();
			Running = false;
		});
		return true;
	}

	// Blocks until the work is done. Safe without any work.
	void Wait()
	{
		if (Thread.joinable()) {
			Thread.join();
		}
	}

private:
	std::thread Thread;
	std::atomic<bool> Running{ false };
};

} // namespace vkrhi
