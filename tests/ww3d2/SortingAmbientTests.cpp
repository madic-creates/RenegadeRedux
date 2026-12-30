// Global ambient of sorted draws (sortingambient.h): each draw gets the ambient it was inserted with, not the one of the
// last light environment set before the flush, and the flush leaves the device's ambient as it was.

#include "sortingambient.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(const char *what, bool ok)
{
	if (!ok) {
		std::cerr << what << ": failed\n";
		++Failures;
	}
}

struct FakeDevice
{
	static inline unsigned Ambient = 0;
	static unsigned Get_Ambient() { return Ambient; }
	static void Set_Ambient(unsigned value) { Ambient = value; }
};

} // namespace

int main()
{
	constexpr unsigned WHITE = 0x00ffffff, GREY = 0x00747288, DARK = 0x00101010;

	// A mesh inserted under white, another under dark, then a light environment that no sorted mesh belongs to.
	FakeDevice::Ambient = WHITE;
	const unsigned first = FakeDevice::Get_Ambient();
	FakeDevice::Ambient = DARK;
	const unsigned second = FakeDevice::Get_Ambient();
	FakeDevice::Ambient = GREY;
	{
		SortingAmbientScope<FakeDevice> scope;
		scope.Apply(first);
		Check("first draw has its own ambient", FakeDevice::Ambient == WHITE);
		scope.Apply(second);
		Check("second draw has its own ambient", FakeDevice::Ambient == DARK);
		scope.Apply(first);
		Check("a later run of the first mesh has it again", FakeDevice::Ambient == WHITE);
	}
	Check("the flush restores the ambient", FakeDevice::Ambient == GREY);

	// Nothing set since the state cache was invalidated (device reset): the marker is no colour and never reaches the device.
	{
		SortingAmbientScope<FakeDevice> scope;
		scope.Apply(SORTING_AMBIENT_UNKNOWN);
		Check("an unknown ambient is not applied", FakeDevice::Ambient == GREY);
	}
	FakeDevice::Ambient = SORTING_AMBIENT_UNKNOWN;
	{
		SortingAmbientScope<FakeDevice> scope;
		scope.Apply(WHITE);
	}
	Check("an unknown ambient is not restored", FakeDevice::Ambient == WHITE);

	return Failures == 0 ? 0 : 1;
}
