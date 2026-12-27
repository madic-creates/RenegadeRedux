/*
**	Command & Conquer Renegade(tm)
**	Copyright 2025 Electronic Arts Inc.
**
**	This program is free software: you can redistribute it and/or modify
**	it under the terms of the GNU General Public License as published by
**	the Free Software Foundation, either version 3 of the License, or
**	(at your option) any later version.
**
**	This program is distributed in the hope that it will be useful,
**	but WITHOUT ANY WARRANTY; without even the implied warranty of
**	MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
**	GNU General Public License for more details.
**
**	You should have received a copy of the GNU General Public License
**	along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

// LOD polygon budget of PhysicsSceneClass::Optimize_LODs (OpenW3D). Header only, so the tests need no engine.

#ifndef LOD_BUDGET_H
#define LOD_BUDGET_H

#include <cstdlib>

// The cost limit handed to PredictiveLODOptimizerClass::Optimize_LODs: the polygon budget times the visible
// area of the draw distance (scale^2) times the probe scale; max LOD detail lifts the limit.
inline float Lod_Budget_Cost(int budget, float draw_distance_scale, float budget_scale, bool max_lod)
{
	if (max_lod) {
		return 1.0e9f;
	}
	return float(budget) * draw_distance_scale * draw_distance_scale * budget_scale;
}

// OPENW3D_LOD_BUDGET_SCALE (geometry probe, experimental): multiplies both LOD budgets. Unset, unusable or
// not positive means 1; clamped to 0.01..100.
inline float Lod_Budget_Scale_From_Text(const char *text)
{
	if (text == nullptr || *text == 0) {
		return 1.0f;
	}
	char *end = nullptr;
	const float value = float(strtod(text, &end));
	if (end == text || !(value > 0.0f)) {
		return 1.0f;
	}
	if (value < 0.01f) return 0.01f;
	if (value > 100.0f) return 100.0f;
	return value;
}

// OPENW3D_LOD_LOG: 0 off (unset or unusable), 1 the averages every 300 frames, 2 also each LOD change of a dynamic
// object with several LODs and, on each camera move, their LOD level, distance and screen size. Clamped to 0..2.
inline int Lod_Log_Level_From_Text(const char *text)
{
	if (text == nullptr || *text == 0) {
		return 0;
	}
	const int level = atoi(text);
	if (level < 0) return 0;
	if (level > 2) return 2;
	return level;
}

// LOD state of the objects of one Optimize_LODs pass (OPENW3D_LOD_LOG).
struct LodStats
{
	int Objects = 0;		// objects processed
	int MultiLod = 0;		// of them with more than one LOD
	int Reduced = 0;		// of them below their top LOD
	float Cost = 0.0f;		// sum of the current LODs' costs (polygons)

	void Add(int lod_level, int lod_count, float cost)
	{
		++Objects;
		Cost += cost;
		if (lod_count > 1) {
			++MultiLod;
			if (lod_level < lod_count - 1) {
				++Reduced;
			}
		}
	}
};

#endif
