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

// Seed() puts a generator back to the state of a fresh one with that seed, however many numbers
// it gave before. The render capture harness relies on it to reseed the effect generators every
// frame, so particles and blasts come out the same in every run.

#include "random.h"

#include <iostream>
#include <vector>

namespace {

template<class T>
std::vector<int> Draw(T &generator, int count)
{
	std::vector<int> values;
	for (int i = 0; i < count; ++i) {
		values.push_back(generator());
	}
	return values;
}

template<class T>
bool Check(const char *name)
{
	T fresh(1234);
	const std::vector<int> expected = Draw(fresh, 1000);	// past Random4Class's 624-word refill

	T used(99);
	Draw(used, 777);
	used.Seed(1234);
	if (Draw(used, 1000) != expected) {
		std::cerr << name << ": Seed() does not restart the sequence of a fresh generator.\n";
		return false;
	}

	used.Seed(1235);
	if (Draw(used, 1000) == expected) {
		std::cerr << name << ": a different seed gives the same sequence.\n";
		return false;
	}
	return true;
}

} // namespace

int main()
{
	bool ok = true;
	ok = Check<Random2Class>("Random2Class") && ok;
	ok = Check<Random3Class>("Random3Class") && ok;
	ok = Check<Random4Class>("Random4Class") && ok;
	return ok ? 0 : 1;
}
