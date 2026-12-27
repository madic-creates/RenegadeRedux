// Prebuild claims (vk_prebuild_claims.h): which prebuild entries a worker or the draw path has taken, so a draw never
// compiles a pipeline a worker is compiling at that moment, and a worker skips one the draw path already built.

#include "vk_prebuild_claims.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

vkrhi::PipelineManifestEntry Entry(const char *kind, std::vector<uint32_t> params)
{
	vkrhi::PipelineManifestEntry entry;
	entry.Kind = kind;
	entry.Params = params;
	return entry;
}

} // namespace

int main()
{
	using vkrhi::PrebuildClaims;

	const std::vector<vkrhi::PipelineManifestEntry> list = { Entry("ffp", { 1u, 2u }), Entry("rock", { 3u }),
		Entry("grass", { 4u, 5u }), Entry("shadow", { 6u }) };

	// No list: every draw builds on its own.
	PrebuildClaims claims;
	Expect(claims.Await(Entry("ffp", { 1u, 2u })) == PrebuildClaims::NOT_LISTED, "empty claims list nothing");

	claims.Reset(list);
	Expect(claims.Await(Entry("ffp", { 9u })) == PrebuildClaims::NOT_LISTED, "unknown entry is not listed");
	Expect(claims.Await(Entry("trees", { 1u, 2u })) == PrebuildClaims::NOT_LISTED, "kind is part of the identity");

	// A draw reaches an entry no worker picked yet: the draw takes it, the worker then skips it.
	Expect(claims.Await(Entry("rock", { 3u })) == PrebuildClaims::TAKEN, "draw takes a pending entry");
	Expect(!claims.Claim_For_Worker(1), "worker skips an entry the draw took");
	Expect(claims.Await(Entry("rock", { 3u })) == PrebuildClaims::NOT_LISTED, "a taken entry is the draw's own");

	// A worker finished an entry: the draw finds it done (the cache has it).
	Expect(claims.Claim_For_Worker(0), "worker claims a pending entry");
	Expect(!claims.Claim_For_Worker(0), "an entry is claimed once");
	claims.Finish(0);
	Expect(claims.Await(Entry("ffp", { 1u, 2u })) == PrebuildClaims::DONE, "draw finds a finished entry done");

	// A worker is compiling the entry: the draw waits until it finishes.
	Expect(claims.Claim_For_Worker(2), "worker claims the grass entry");
	std::atomic<bool> finished{ false };
	std::thread worker([&] {
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
		finished = true;
		claims.Finish(2);
	});
	const auto start = std::chrono::steady_clock::now();
	const PrebuildClaims::Outcome outcome = claims.Await(Entry("grass", { 4u, 5u }));
	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	worker.join();
	Expect(outcome == PrebuildClaims::WAITED, "draw waits for an in-flight entry");
	Expect(finished.load(), "the wait ends only after the worker finished");
	Expect(ms >= 20.0, "the wait really waited");

	// Out of range indices are ignored, a new list replaces the old one whole.
	Expect(!claims.Claim_For_Worker(99), "out of range index is never claimed");
	claims.Finish(99);
	claims.Reset({ Entry("fire", { 7u }) });
	Expect(claims.Await(Entry("shadow", { 6u })) == PrebuildClaims::NOT_LISTED, "reset drops the old list");
	Expect(claims.Claim_For_Worker(0), "reset entries start pending");
	claims.Reset({});
	Expect(claims.Await(Entry("fire", { 7u })) == PrebuildClaims::NOT_LISTED, "empty reset lists nothing");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "prebuild claims tests passed\n";
	return 0;
}
