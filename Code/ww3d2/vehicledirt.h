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

// Vehicle dirt (rhi_vehicle_dirt.h): the ground contact of each vehicle this frame, reported by the game (VehicleGameObj) for
// its model, read by the mesh renderer (dx8renderer.cpp) for the model's draws. Keyed by the model; the model carries
// RenderObjClass::IS_DIRT_VEHICLE so other draws do not look. Entries not refreshed for a while are dropped (a vehicle that
// was removed without saying so). Only Measure, Set, Remove and Find touch the model; Forget only compares the pointer, so it
// is the one to use for a model that may have been freed.

#include "rhi/rhi_vehicle_dirt.h"

class RenderObjClass;

class VehicleDirtClass
{
public:
	// The contact of 'model' as it stands now: the lowest point of its visible meshes (Vehicle_Dirt_Counts_Mesh) below the
	// model's origin, its up axis and the height of those meshes. False without such meshes.
	static bool Measure(RenderObjClass *model, RhiVehicleDirt &dirt);
	// The vehicle 'model' stands on this contact now (sets the model's flag). Pinned: never dropped as stale (a capture
	// harness model that nothing refreshes).
	static void Set(RenderObjClass *model, const RhiVehicleDirt &dirt, bool pinned = false);
	// The live 'model' stays clean (clears its flag and drops its entry).
	static void Remove(RenderObjClass *model);
	// Drops the entry of 'model' without touching it (it may have been freed, e.g. by a script's model swap).
	static void Forget(const RenderObjClass *model);
	// The contact of a flagged model, nullptr if unknown.
	static const RhiVehicleDirt *Find(const RenderObjClass *model);
};
