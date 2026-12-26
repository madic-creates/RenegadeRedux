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

// READ_MICRO_CHUNK_AS reads a micro chunk in the type it was stored as and assigns it to a wider variable. Level files
// store a light's group id as 32 bits; since GroupID became uintptr_t, READ_MICRO_CHUNK asked for 8 bytes, Read()
// refused to go past the 4-byte micro chunk and every light kept group 0: the buildings' power-off (red emergency)
// lights stayed on next to the normal ones (wwphys/lightphys.cpp).

#include "chunkio.h"
#include "ramfile.h"

#include <cstdint>
#include <iostream>

namespace {

enum { CHUNK_VARIABLES = 1, VARIABLE_GROUPID = 2, VARIABLE_OTHER = 3 };

int Write_Chunk(unsigned char *buffer, int size, uint32 group_id)
{
	RAMFileClass file(buffer, size);
	file.Open(FileClass::WRITE);
	ChunkSaveClass csave(&file);
	csave.Begin_Chunk(CHUNK_VARIABLES);
	WRITE_MICRO_CHUNK(csave, VARIABLE_GROUPID, group_id);
	const uint32 other = 77;
	WRITE_MICRO_CHUNK(csave, VARIABLE_OTHER, other);
	csave.End_Chunk();
	const int length = file.Tell();
	file.Close();
	return length;
}

} // namespace

int main()
{
	int failures = 0;
	unsigned char buffer[256] = {};
	const int length = Write_Chunk(buffer, sizeof(buffer), 1u);

	RAMFileClass file(buffer, length);
	file.Open(FileClass::READ);
	ChunkLoadClass cload(&file);
	uintptr_t group_id = 0;
	uint32 other = 0;
	if (!cload.Open_Chunk() || cload.Cur_Chunk_ID() != CHUNK_VARIABLES) {
		std::cerr << "chunk not found\n";
		return 1;
	}
	while (cload.Open_Micro_Chunk()) {
		switch (cload.Cur_Micro_Chunk_ID()) {
			READ_MICRO_CHUNK_AS(cload, VARIABLE_GROUPID, group_id, uint32);
			READ_MICRO_CHUNK(cload, VARIABLE_OTHER, other);
		}
		cload.Close_Micro_Chunk();
	}
	cload.Close_Chunk();
	file.Close();

	if (group_id != 1u) {
		std::cerr << "READ_MICRO_CHUNK_AS of a 32-bit group id into uintptr_t = " << group_id << ", expected 1\n";
		++failures;
	}
	if (other != 77u) {
		std::cerr << "the micro chunk after it = " << other << ", expected 77\n";
		++failures;
	}
	return failures == 0 ? 0 : 1;
}
