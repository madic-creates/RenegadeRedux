#pragma once

// Debug view of the data safe for OPENW3D_DATASAFE_LOG (GenericDataSafeClass::Debug_Verify). The safe keeps one XOR
// checksum over every encrypted handle and data word; a mismatch says only that something changed behind the safe's
// back. Debug_Verify therefore keeps a decrypted copy of every entry after each good check and, when the checksum
// fails, lists the entries that differ from that copy: one of them is the one that was overwritten (the others are
// values the game set through the safe since the last check). Portable, so the diff is tested natively.

#include <cstdint>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

struct DataSafeDebugEntry
{
	const void *Ptr = nullptr;					// entry address (swaps move contents between entries)
	int List = -1;								// safe list the entry was found in
	uint32_t Handle = 0;						// decrypted handle: list, id and type
	uint32_t Size = 0;							// entry header size field
	bool IsSlop = false;
	std::vector<uint32_t> Words;				// decrypted data words
};

using DataSafeDebugSnapshot = std::vector<DataSafeDebugEntry>;

enum class DataSafeDebugChange
{
	Added,			// in the new snapshot only
	Removed,		// in the old snapshot only
	Changed,		// same handle, other size, slop flag or data
	Duplicate,		// two entries with the same handle in one snapshot (the safe finds entries by handle)
};

struct DataSafeDebugDiff
{
	DataSafeDebugChange Kind;
	DataSafeDebugEntry Old;		// empty for Added
	DataSafeDebugEntry New;		// empty for Removed
};

// XOR checksum the safe keeps: ~key over every encrypted handle and data word. 'words_per_entry' is the size the
// security check uses (the first entry's size of each list); entries are passed encrypted.
inline uint32_t Data_Safe_Debug_Checksum(uint32_t simple_key, const std::vector<std::vector<uint32_t>> &encrypted_entries)
{
	uint32_t sum = ~simple_key;
	for (const auto &entry : encrypted_entries) {
		for (uint32_t word : entry) {
			sum ^= word;
		}
	}
	return sum;
}

// Entries of 'next' that differ from 'prev', matched by decrypted handle (a swap moves an entry to another address
// with its handle, so the address is not part of the match). Duplicate handles of 'next' are reported too.
inline std::vector<DataSafeDebugDiff> Diff_Data_Safe_Snapshots(const DataSafeDebugSnapshot &prev, const DataSafeDebugSnapshot &next)
{
	std::vector<DataSafeDebugDiff> diffs;
	std::map<uint32_t, const DataSafeDebugEntry *> old_by_handle;
	for (const DataSafeDebugEntry &entry : prev) {
		old_by_handle.emplace(entry.Handle, &entry);
	}
	std::map<uint32_t, const DataSafeDebugEntry *> new_by_handle;
	for (const DataSafeDebugEntry &entry : next) {
		auto inserted = new_by_handle.emplace(entry.Handle, &entry);
		if (!inserted.second) {
			diffs.push_back({DataSafeDebugChange::Duplicate, *inserted.first->second, entry});
			continue;
		}
		auto old = old_by_handle.find(entry.Handle);
		if (old == old_by_handle.end()) {
			diffs.push_back({DataSafeDebugChange::Added, {}, entry});
		} else if (old->second->Words != entry.Words || old->second->Size != entry.Size
				|| old->second->IsSlop != entry.IsSlop) {
			diffs.push_back({DataSafeDebugChange::Changed, *old->second, entry});
		}
	}
	for (const DataSafeDebugEntry &entry : prev) {
		if (new_by_handle.find(entry.Handle) == new_by_handle.end()) {
			diffs.push_back({DataSafeDebugChange::Removed, entry, {}});
		}
	}
	return diffs;
}

inline std::string Format_Data_Safe_Debug_Entry(const DataSafeDebugEntry &entry)
{
	char buffer[96];
	snprintf(buffer, sizeof(buffer), "%p list %d handle %08x size %u%s:", entry.Ptr, entry.List, unsigned(entry.Handle),
		unsigned(entry.Size), entry.IsSlop ? " slop" : "");
	std::string text = buffer;
	for (uint32_t word : entry.Words) {
		snprintf(buffer, sizeof(buffer), " %08x", unsigned(word));
		text += buffer;
	}
	return text;
}

inline const char *Data_Safe_Debug_Change_Name(DataSafeDebugChange kind)
{
	switch (kind) {
		case DataSafeDebugChange::Added: return "added";
		case DataSafeDebugChange::Removed: return "removed";
		case DataSafeDebugChange::Changed: return "changed";
		case DataSafeDebugChange::Duplicate: return "duplicate";
	}
	return "?";
}
