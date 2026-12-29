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

#include "vehicledirt.h"
#include "rendobj.h"
#include "ww3d.h"

#include <float.h>
#include <algorithm>
#include <vector>

namespace {

struct DirtEntry
{
	const RenderObjClass *Model;
	RhiVehicleDirt Dirt;
	unsigned int Time;		// WW3D::Get_Sync_Time of the last Set
	bool Pinned;
};

std::vector<DirtEntry> Entries;
const unsigned int STALE_MS = 3000;

} // namespace

bool VehicleDirtClass::Measure(RenderObjClass *model, RhiVehicleDirt &dirt)
{
	if (model == nullptr) {
		return false;
	}
	model->Update_Sub_Object_Transforms();		// (after a move this frame the boxes of the sub-objects are still the old ones)
	float lowest = FLT_MAX, highest = -FLT_MAX;
	for (int s = 0; s < model->Get_Num_Sub_Objects(); ++s) {
		RenderObjClass *sub = model->Get_Sub_Object(s);
		if (sub == nullptr) {
			continue;
		}
		if (sub->Class_ID() == RenderObjClass::CLASSID_MESH && !sub->Is_Hidden() && Vehicle_Dirt_Counts_Mesh(sub->Get_Name())) {
			const AABoxClass &box = sub->Get_Bounding_Box();
			lowest = std::min(lowest, box.Center.Z - box.Extent.Z);
			highest = std::max(highest, box.Center.Z + box.Extent.Z);
		}
		sub->Release_Ref();
	}
	if (lowest == FLT_MAX) {
		return false;
	}
	const Matrix3D &tm = model->Get_Transform();
	const Vector3 origin = tm.Get_Translation();
	Vector3 up = tm.Get_Z_Vector();
	up.Normalize();
	dirt.Ground[0] = origin.X;
	dirt.Ground[1] = origin.Y;
	dirt.Ground[2] = lowest;
	dirt.Up[0] = up.X;
	dirt.Up[1] = up.Y;
	dirt.Up[2] = up.Z;
	dirt.Height = highest - lowest;
	return true;
}

void VehicleDirtClass::Set(RenderObjClass *model, const RhiVehicleDirt &dirt, bool pinned)
{
	if (model == nullptr) {
		return;
	}
	const unsigned int now = WW3D::Get_Sync_Time();
	model->Set_Dirt_Vehicle(true);
	for (size_t i = 0; i < Entries.size(); ) {
		if (Entries[i].Model != model && !Entries[i].Pinned && now - Entries[i].Time > STALE_MS) {
			Entries[i] = Entries.back();
			Entries.pop_back();
		} else {
			++i;
		}
	}
	DirtEntry *found = nullptr;
	for (DirtEntry &entry : Entries) {
		if (entry.Model == model) {
			found = &entry;
		}
	}
	if (found == nullptr) {
		Entries.push_back(DirtEntry());
		found = &Entries.back();
		found->Model = model;
	}
	found->Dirt = dirt;
	found->Time = now;
	found->Pinned = pinned;
}

void VehicleDirtClass::Remove(RenderObjClass *model)
{
	if (model == nullptr) {
		return;
	}
	model->Set_Dirt_Vehicle(false);
	for (size_t i = 0; i < Entries.size(); ++i) {
		if (Entries[i].Model == model) {
			Entries[i] = Entries.back();
			Entries.pop_back();
			return;
		}
	}
}

const RhiVehicleDirt *VehicleDirtClass::Find(const RenderObjClass *model)
{
	if (model == nullptr || !model->Is_Dirt_Vehicle()) {
		return nullptr;
	}
	for (const DirtEntry &entry : Entries) {
		if (entry.Model == model) {
			return &entry.Dirt;
		}
	}
	return nullptr;
}
