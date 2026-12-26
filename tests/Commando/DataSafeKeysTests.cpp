// Initial data safe keys (datasafekeys.h): different every run, never zero, never equal.

#include "datasafekeys.h"

#include <iostream>
#include <set>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAILED: " << what << "\n";
		++Failures;
	}
}

bool Valid(DataSafeKeys keys)
{
	return keys.Simple != 0 && keys.Handle != 0 && keys.Simple != keys.Handle;
}

} // namespace

int main()
{
	// The old constant keys came from a zero timer: entropy 0 must still give usable keys, not the old constants.
	const DataSafeKeys zero = Data_Safe_Keys_From_Entropy(0);
	Check(Valid(zero), "entropy 0 gives non zero, distinct keys");
	Check(!(zero.Simple == 0xaaaaaaaau && zero.Handle == 0x55555555u), "not the old constant keys");

	// Deterministic in the entropy, and neighbouring entropy values give unrelated keys.
	Check(Data_Safe_Keys_From_Entropy(42).Simple == Data_Safe_Keys_From_Entropy(42).Simple, "same entropy, same keys");
	std::set<uint32_t> handles;
	for (uint64_t e = 0; e < 1000; ++e) {
		const DataSafeKeys keys = Data_Safe_Keys_From_Entropy(e);
		Check(Valid(keys), "every entropy gives valid keys");
		handles.insert(keys.Handle);
	}
	Check(handles.size() == 1000, "1000 entropy values give 1000 handle keys");

	// Real keys: two makes (as two runs would) differ.
	const DataSafeKeys a = Make_Data_Safe_Keys();
	const DataSafeKeys b = Make_Data_Safe_Keys();
	Check(Valid(a) && Valid(b), "made keys are valid");
	Check(a.Handle != b.Handle && a.Simple != b.Simple, "two makes give different keys");

	return Failures == 0 ? 0 : 1;
}
