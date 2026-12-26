// One-job worker thread (vk_background_job.h): the pipeline cache and manifest are saved on it, off the render thread.

#include "vk_background_job.h"

#include <atomic>
#include <chrono>
#include <iostream>
#include <thread>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using vkrhi::BackgroundJob;

	// Idle at first; a started job runs off the calling thread.
	{
		BackgroundJob job;
		Expect(!job.Busy(), "a new job is idle");
		const std::thread::id caller = std::this_thread::get_id();
		std::thread::id ran_on;
		Expect(job.Start([&] { ran_on = std::this_thread::get_id(); }), "an idle job starts");
		job.Wait();
		Expect(ran_on != std::thread::id() && ran_on != caller, "the work ran on another thread");
		Expect(!job.Busy(), "idle again after Wait");
	}

	// While one runs, Start refuses (the caller retries later) and leaves the running one alone.
	{
		BackgroundJob job;
		std::atomic<bool> release{ false };
		std::atomic<int> runs{ 0 };
		Expect(job.Start([&] { while (!release) std::this_thread::yield(); ++runs; }), "first start");
		Expect(job.Busy(), "busy while the work runs");
		Expect(!job.Start([&] { runs += 100; }), "second start is refused while busy");
		release = true;
		job.Wait();
		Expect(runs == 1, "only the first work ran");
	}

	// Done but not yet joined: Busy turns false by itself and the next Start joins the old thread first.
	{
		BackgroundJob job;
		std::atomic<int> runs{ 0 };
		Expect(job.Start([&] { ++runs; }), "start");
		for (int i = 0; i < 2000 && job.Busy(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
		Expect(!job.Busy(), "finished work is not busy without Wait");
		Expect(job.Start([&] { ++runs; }), "restart after finishing");
		job.Wait();
		Expect(runs == 2, "both ran");
	}

	// Wait without a job, twice, and the destructor joining a running job are all safe.
	{
		BackgroundJob job;
		job.Wait();
		job.Wait();
		std::atomic<bool> done{ false };
		{
			BackgroundJob scoped;
			scoped.Start([&] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); done = true; });
		}
		Expect(done, "the destructor waits for the work");
	}

	if (Failures == 0) std::cout << "all background job tests passed\n";
	return Failures == 0 ? 0 : 1;
}
