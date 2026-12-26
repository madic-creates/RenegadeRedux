#pragma once

// Initial keys of GenericDataSafeClass. The original derived them from TIMEGETTIME() and FreeRandom.Get_Int(0, 0xffffffff)
// while the safes are built during static init: the timer is still 0 there, and Get_Int(0, 0xffffffff) is Get_Int(0, -1),
// which swaps to Get_Int(-1, 0) = Get_Int(1) - 1 = -1 every time. Every run had SimpleKey aaaaaaaa and HandleKey 55555555.
// Shuffle re-keys SimpleKey later, but HandleKey is never changed, so it has to be unpredictable from the start.

#include <chrono>
#include <cstdint>
#include <random>

struct DataSafeKeys
{
	uint32_t Simple;
	uint32_t Handle;
};

// splitmix64 step: spreads every input bit over the whole output.
inline uint64_t Data_Safe_Mix(uint64_t x)
{
	x += 0x9E3779B97F4A7C15ull;
	x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull;
	x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
	return x ^ (x >> 31);
}

// Keys from an entropy value. Both are non zero (the safe treats a zeroed key as tampering, and Shuffle a zero
// SimpleKey as uninitialised) and they differ from each other.
inline DataSafeKeys Data_Safe_Keys_From_Entropy(uint64_t entropy)
{
	uint64_t state = entropy;
	DataSafeKeys keys = {0, 0};
	while (keys.Simple == 0 || keys.Handle == 0 || keys.Simple == keys.Handle) {
		state = Data_Safe_Mix(state);
		keys.Simple = uint32_t(state);
		keys.Handle = uint32_t(state >> 32);
	}
	return keys;
}

// Entropy of this process and moment: the OS random source, the high resolution clock and an address (ASLR). Any one
// of them alone is enough to make the keys differ between runs; random_device may be deterministic on some runtimes.
inline uint64_t Data_Safe_Entropy()
{
	uint64_t entropy = 0;
	try {
		std::random_device device;
		entropy = (uint64_t(device()) << 32) ^ device();
	} catch (...) {
	}
	entropy = Data_Safe_Mix(entropy ^ uint64_t(std::chrono::high_resolution_clock::now().time_since_epoch().count()));
	int local = 0;
	entropy = Data_Safe_Mix(entropy ^ uint64_t(reinterpret_cast<uintptr_t>(&local)));
	return entropy;
}

inline DataSafeKeys Make_Data_Safe_Keys()
{
	return Data_Safe_Keys_From_Entropy(Data_Safe_Entropy());
}
