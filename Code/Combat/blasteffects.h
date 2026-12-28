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

/*
** The purely visual extras of an explosion (sparks, chunks, a ring of dust): what the renderer needs to know of
** it (RhiDevice::AddBlast); and the lingering smoke column of heavy ones (a client-side particle emitter, smoke_column.h).
** Nothing here touches the game: no game objects, no damage, no network traffic.
*/

#ifndef BLASTEFFECTS_H
#define BLASTEFFECTS_H

#include "vector3.h"

namespace BlastEffects
{
	// An explosion with this definition name and damage radius went off.
	void Add_Explosion(const Vector3 &pos, const char *explosion_name, float damage_radius);

	// Once per frame before the world is drawn: the game time.
	void Submit(void);

	// The level is unloaded: drop the lingering smoke columns.
	void Reset(void);

	// Program exit, before the renderer goes: drops the columns and the smoke prototype. Its texture holds the
	// render device, which would otherwise outlive the shutdown (leaked device, exit code 3).
	void Shutdown(void);
}

#endif
