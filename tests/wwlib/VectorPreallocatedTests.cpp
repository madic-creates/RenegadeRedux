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

// A DynamicVectorClass that starts in a caller's buffer (Render2DClass, Render2DSentenceClass) can only outgrow
// it through Uninitialized_Add: Add refuses once the buffer is full. Render2DSentenceClass used Add for its
// renderers, so a sentence with more than 16 text surfaces (the message window on M11) dropped the extra
// renderers: their text was never drawn and their textures held the render device at exit.

#include "vector.h"

#include <iostream>

namespace {

struct Entry {
	int Value;
	bool operator== (const Entry &) { return false; }
	bool operator!= (const Entry &) { return true; }
};

bool Check_Uninitialized_Add_Grows(void)
{
	Entry buffer[4];
	DynamicVectorClass<Entry> vector(4, buffer);
	for (int i = 0; i < 40; ++i) {
		Entry *slot = vector.Uninitialized_Add();
		if (slot == nullptr) {
			std::cerr << "Uninitialized_Add failed at element " << i << " of a vector on a 4 entry buffer.\n";
			return false;
		}
		slot->Value = i;
	}
	if (vector.Count() != 40) {
		std::cerr << "expected 40 elements, got " << vector.Count() << ".\n";
		return false;
	}
	for (int i = 0; i < 40; ++i) {
		if (vector[i].Value != i) {
			std::cerr << "element " << i << " is " << vector[i].Value << " after growing out of the buffer.\n";
			return false;
		}
	}
	return true;
}

bool Check_Add_Stops_At_Buffer(void)
{
	// The trap the sentence fell into: documented here so a change to Add shows up.
	Entry buffer[4];
	DynamicVectorClass<Entry> vector(4, buffer);
	for (int i = 0; i < 4; ++i) {
		if (!vector.Add(Entry{i})) {
			std::cerr << "Add failed inside the buffer at element " << i << ".\n";
			return false;
		}
	}
	if (vector.Add(Entry{4})) {
		std::cerr << "Add now grows a vector on a caller buffer: Render2DSentenceClass may go back to Add.\n";
		return false;
	}
	return true;
}

} // namespace

int main()
{
	bool ok = true;
	ok = Check_Uninitialized_Add_Grows() && ok;
	ok = Check_Add_Stops_At_Buffer() && ok;
	return ok ? 0 : 1;
}
