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

// A thread counts as running from Execute() on, not from the moment the system first schedules it.
// The level load relies on it: a loader thread that starts late must not read as a finished load.

#include "thread.h"

#include <atomic>
#include <iostream>

namespace {

class WaitThreadClass : public ThreadClass
{
public:
	WaitThreadClass() : ThreadClass("Wait thread"), Release(false), Done(false) {}

	std::atomic<bool> Release;
	std::atomic<bool> Done;

protected:
	void Thread_Function() override
	{
		while (!Release) {
			Switch_Thread();
		}
		Done = true;
	}
};

class LoopThreadClass : public ThreadClass
{
public:
	LoopThreadClass() : ThreadClass("Loop thread") {}

protected:
	void Thread_Function() override
	{
		while (mRunning) {
			Switch_Thread();
		}
	}
};

// Many starts, as the start of a thread is a matter of timing.
const int STARTS = 50;

bool Runs_From_Execute()
{
	for (int i = 0; i < STARTS; ++i) {
		WaitThreadClass thread;
		if (thread.Is_Running()) {
			std::cerr << "A thread that was never started reads as running.\n";
			return false;
		}

		thread.Execute();
		const bool running = thread.Is_Running();
		thread.Release = true;
		while (thread.Is_Running()) {
			ThreadClass::Switch_Thread();
		}
		const bool done = thread.Done;
		thread.Stop();

		if (!running) {
			std::cerr << "Start " << i << ": not running right after Execute().\n";
			return false;
		}
		if (!done) {
			std::cerr << "Start " << i << ": read as finished before the thread function was done.\n";
			return false;
		}
	}
	return true;
}

// Stop() before the thread's first instruction must still end it (a hang here ends in the test's timeout).
bool Stops_Right_After_Execute()
{
	for (int i = 0; i < STARTS; ++i) {
		LoopThreadClass thread;
		thread.Execute();
		thread.Stop();
		if (thread.Is_Running()) {
			std::cerr << "Start " << i << ": running after Stop().\n";
			return false;
		}
	}
	return true;
}

}

int main()
{
	return Runs_From_Execute() && Stops_Right_After_Execute() ? 0 : 1;
}
