// Noise seed of a fire particle group (fire_group_seed.h): handed out in the order the groups first draw fire, not
// taken from the group's heap address, so two runs that draw the same fire get the same fireball pattern.

#include "fire_group_seed.h"

#include <iostream>
#include <set>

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
	// A group keeps its seed from frame to frame.
	{
		FireGroupSeeds seeds;
		FireGroupSeeds::Slot a, b;
		const unsigned first_a = seeds.Get(a);
		const unsigned first_b = seeds.Get(b);
		Check(seeds.Get(a) == first_a, "a group keeps its seed");
		Check(seeds.Get(b) == first_b, "the second group keeps its seed");
		Check(first_a != first_b, "two groups get different seeds");
	}
	// Two runs that draw the groups in the same order get the same seeds, wherever the groups live in memory.
	{
		FireGroupSeeds run1, run2;
		FireGroupSeeds::Slot x1, y1, x2, y2;
		const unsigned s1 = run1.Get(x1), t1 = run1.Get(y1);
		const unsigned s2 = run2.Get(x2), t2 = run2.Get(y2);
		Check(s1 == s2 && t1 == t2, "same draw order, same seeds");
	}
	// Restart (the capture harness, when the level is up): every group takes a new seed in the order it draws next,
	// so groups made while the menu and the level loaded (their number varies) do not shift the seeds.
	{
		FireGroupSeeds seeds;
		FireGroupSeeds::Slot menu1, menu2, level;
		seeds.Get(menu1);
		seeds.Get(menu2);
		seeds.Restart();
		FireGroupSeeds fresh;
		FireGroupSeeds::Slot level_fresh;
		Check(seeds.Get(level) == fresh.Get(level_fresh), "after a restart the first group gets the first seed");
		FireGroupSeeds::Slot again;
		seeds.Restart();
		seeds.Get(again);
		Check(seeds.Get(menu1) != seeds.Get(again), "an old group draws again after the restart: a new, different seed");
	}
	// Seeds stay in the range the shader uses (fire.y, 0..1023) and spread over it.
	{
		FireGroupSeeds seeds;
		std::set<unsigned> seen;
		bool in_range = true;
		for (int i = 0; i < 64; ++i) {
			FireGroupSeeds::Slot slot;
			const unsigned s = seeds.Get(slot);
			in_range = in_range && s < 1024u;
			seen.insert(s);
		}
		Check(in_range, "seeds below 1024");
		Check(seen.size() >= 60, "64 groups get (nearly) all different seeds");
	}

	if (Failures == 0) {
		std::cout << "fire group seed tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
