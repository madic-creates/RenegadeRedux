// Debug view of the data safe (datasafedebug.h): which entries changed behind the safe's back between two checks.

#include "datasafedebug.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAILED: " << what << "\n";
		++Failures;
	}
}

DataSafeDebugEntry Entry(const void *ptr, uint32_t handle, std::vector<uint32_t> words, bool slop = false)
{
	DataSafeDebugEntry entry;
	entry.Ptr = ptr;
	entry.List = int(handle >> 16);
	entry.Handle = handle;
	entry.Size = uint32_t(words.size() * 4);
	entry.IsSlop = slop;
	entry.Words = std::move(words);
	return entry;
}

} // namespace

int main()
{
	int a = 0, b = 0, c = 0;

	// Checksum: ~key over every word, as GenericDataSafeClass keeps it.
	Check(Data_Safe_Debug_Checksum(0x12345678u, {}) == ~0x12345678u, "empty safe checksum is ~key");
	Check(Data_Safe_Debug_Checksum(0u, {{1u, 2u}, {4u}}) == (~0u ^ 1u ^ 2u ^ 4u), "checksum xors every word");

	const DataSafeDebugSnapshot before = {Entry(&a, 0x00010100, {1, 2}), Entry(&b, 0x00010101, {3, 4}),
		Entry(&c, 0x00010102, {5, 6}, true)};

	// Unchanged safe, and a shuffle swap (contents move to the other address with their handle): no difference.
	Check(Diff_Data_Safe_Snapshots(before, before).empty(), "same snapshot has no diffs");
	const DataSafeDebugSnapshot swapped = {Entry(&b, 0x00010100, {1, 2}), Entry(&a, 0x00010101, {3, 4}),
		Entry(&c, 0x00010102, {5, 6}, true)};
	Check(Diff_Data_Safe_Snapshots(before, swapped).empty(), "swap is not a change");

	// A stomped data word, a stomped size field and a deleted entry.
	DataSafeDebugSnapshot stomped = before;
	stomped[1].Words[0] = 0xdeadbeef;
	stomped[2].Size = 0;
	stomped.erase(stomped.begin());
	stomped.push_back(Entry(&a, 0x00020100, {7, 8}));
	const auto diffs = Diff_Data_Safe_Snapshots(before, stomped);
	Check(diffs.size() == 4, "four diffs");
	int changed = 0, added = 0, removed = 0;
	for (const DataSafeDebugDiff &diff : diffs) {
		if (diff.Kind == DataSafeDebugChange::Changed) {
			++changed;
			Check(diff.Old.Handle == diff.New.Handle, "changed keeps the handle");
		}
		added += diff.Kind == DataSafeDebugChange::Added;
		if (diff.Kind == DataSafeDebugChange::Removed) {
			++removed;
			Check(diff.Old.Handle == 0x00010100, "removed is the erased entry");
		}
	}
	Check(changed == 2 && added == 1 && removed == 1, "kinds of the diffs");

	// Two entries with one handle: the safe would always find the first one.
	DataSafeDebugSnapshot duplicate = before;
	duplicate[2].Handle = duplicate[1].Handle;
	bool found_duplicate = false;
	for (const DataSafeDebugDiff &diff : Diff_Data_Safe_Snapshots(before, duplicate)) {
		found_duplicate |= diff.Kind == DataSafeDebugChange::Duplicate;
	}
	Check(found_duplicate, "duplicate handle is reported");

	const std::string text = Format_Data_Safe_Debug_Entry(Entry(&a, 0x00010100, {0xdeadbeef}));
	Check(text.find("handle 00010100") != std::string::npos && text.find("deadbeef") != std::string::npos,
		"formatted entry shows handle and words");

	return Failures == 0 ? 0 : 1;
}
