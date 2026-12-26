#pragma once

// Noise seed of a fire particle group (fireparticles.cpp, the shader's fire.y): which fireball pattern a group of
// fire particles shows. Handed out in the order the groups first draw fire, not taken from the group's heap address
// (that differs from run to run), so two runs that draw the same fire show the same pattern. Restart() (the capture
// harness, when the level is up) makes every group take a new seed in the order it draws next, so the groups made
// while the menu and the level loaded (their number varies) do not shift the seeds. Portable: the tests use it.

class FireGroupSeeds
{
public:
	// Kept by each group (PointGroupClass).
	struct Slot
	{
		unsigned Id = 0;
		unsigned Generation = 0;
	};

	// The group's seed, 0..1023; the first call (after a restart) gives it the next id.
	unsigned Get(Slot &slot)
	{
		if (slot.Generation != Generation) {
			slot.Id = ++Next;
			slot.Generation = Generation;
		}
		return (slot.Id * 2654435761u) >> 22;		// Fibonacci hashing: consecutive ids spread over 0..1023
	}

	void Restart()
	{
		++Generation;
		Next = 0;
	}

private:
	unsigned Generation = 1;
	unsigned Next = 0;
};
