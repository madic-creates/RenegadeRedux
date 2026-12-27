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

#pragma once

// An environment variable read once, at construction, and kept. For overrides that are looked up on a hot path:
// getenv walks the whole environment on every call, a few hundred entries under Proton, and the upscaler getters
// (Rhi_Get_Upscaler and the ones it feeds) ran several times per draw, about 1.2 ms per frame at Field
// (docs/BENCHMARK.md "Draw path: getenv in Get_Sampler"). Use as a function-local static: C++11 makes its
// construction thread-safe. The game never changes its own environment, so reading once loses nothing.

#include <cstdlib>
#include <string>

class RhiEnvOnce
{
public:
	explicit RhiEnvOnce(const char *name)
	{
		const char *value = getenv(name);
		Set = value != nullptr;
		if (Set) {
			Value = value;
		}
	}

	// The value at construction, or nullptr if the variable was not set then (as getenv).
	const char *Get(void) const { return Set ? Value.c_str() : nullptr; }

private:
	bool Set;
	std::string Value;
};
