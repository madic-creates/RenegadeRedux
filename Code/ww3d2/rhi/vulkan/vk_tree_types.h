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
** The pictures of tree and bush leaves and their trunks, by texture name (vk_trees.cpp). Header-only so it is testable
** without the renderer (tests/ww3d2/TreeTypesTests.cpp).
*/

#pragma once

#include <cstring>

namespace vkrhi {

struct TreeType
{
	const char *Name;		// start of the picture's file name
	int Copies;				// added sets of cards
	float Turn;				// degrees around the trunk from one set to the next (Tilt 0: a picture in two halves, turned alike)
	float Tilt;				// degrees, up or down at random
	float Droop;			// degrees, the added sets hang down
	float Size;				// of the first added set, towards Small for the last
	float Small;
	int Twigs;				// small copies of each card along it
	float Bend;				// out of the plane, share of the card's length
	float Inner;			// brightness in the middle of the crown
	float Through;			// light through the leaves
	float Sway;				// lean in a gust (metres per metre of height)
	float Branch;			// movement of the branch tips (share of their length)
	float Flutter;			// of the leaves (m)
	float Shade;			// how much of the sun a ray traced shadow takes away
	float Middle;			// height of the crown's middle, which the light falls off around (half heights above its foot)
	int Conifer;			// boughs in tiers, with needles (tree.frag): 1 with snow on them, 2 green
};

inline const TreeType TREE_TYPES[] = {
	// name          sets  turn   tilt   droop  size   small  twigs bend   inner  light  sway    branch  flutter shade middle conifer
	{ "leaf_grn.",   3,    37.0f, 16.0f, 0.0f,  0.95f, 0.70f, 3,    0.10f, 0.45f, 1.0f,  0.016f, 0.018f, 0.025f, 1.0f, 0.8f, 0 },
	{ "leaf_yello.", 3,    37.0f, 16.0f, 0.0f,  0.95f, 0.70f, 3,    0.10f, 0.45f, 1.0f,  0.016f, 0.018f, 0.025f, 1.0f, 0.8f, 0 },
	{ "leaf_ded.",   1,    37.0f, 12.0f, 0.0f,  0.90f, 0.90f, 1,    0.08f, 0.60f, 0.6f,  0.014f, 0.014f, 0.015f, 1.0f, 0.8f, 0 },
	{ "pine_green.",  1,    45.0f, 3.0f,  4.0f,  0.62f, 0.62f, 0,    0.03f, 0.35f, 0.5f,  0.012f, 0.012f, 0.010f, 0.6f, 0.2f, 2 },
	{ "pine_snow.",   1,    45.0f, 3.0f,  4.0f,  0.62f, 0.62f, 0,    0.03f, 0.35f, 0.3f,  0.012f, 0.012f, 0.010f, 0.6f, 0.2f, 1 },
	{ "08palm.",     2,    22.0f, 9.0f,  10.0f, 0.95f, 0.82f, 0,    0.05f, 1.00f, 1.0f,  0.022f, 0.045f, 0.020f, 0.45f, -0.4f, 0 },
	{ "l05_pine1.",  1,    40.0f, 8.0f,  20.0f, 0.90f, 0.80f, 2,    0.05f, 0.50f, 0.4f,  0.020f, 0.015f, 0.008f, 1.0f, 0.8f, 0 },
	{ "leaf_bush.",  2,    25.0f, 10.0f, 0.0f,  0.60f, 0.50f, 0,    0.08f, 0.50f, 1.0f,  0.030f, 0.015f, 0.015f, 1.0f, 0.8f, 0 },
	{ "fern.",       1,    25.0f, 8.0f,  0.0f,  0.65f, 0.65f, 0,    0.06f, 0.55f, 1.0f,  0.050f, 0.040f, 0.010f, 1.0f, 0.8f, 0 },
	{ "bush1.",      1,    36.0f, 4.0f,  0.0f,  0.70f, 0.70f, 0,    0.05f, 0.65f, 0.6f,  0.050f, 0.015f, 0.008f, 1.0f, 0.8f, 0 },
	{ "bush3.",      1,    36.0f, 4.0f,  0.0f,  0.70f, 0.70f, 0,    0.05f, 0.65f, 0.9f,  0.050f, 0.015f, 0.008f, 1.0f, 0.8f, 0 },
	{ "bush4",       0,    36.0f, 0.0f,  0.0f,  0.96f, 0.96f, 0,    0.00f, 0.60f, 0.3f,  0.050f, 0.000f, 0.008f, 1.0f, 0.8f, 0 },
	// The desert's tufts (M01): blades fanning out from the foot, so the light falls off around that. No added cards.
	{ "desergrass1.", 0,   0.0f,  8.0f,  0.0f,  1.00f, 1.00f, 0,    0.00f, 0.65f, 0.6f,  0.030f, 0.010f, 0.006f, 1.0f, 0.0f, 0 },
	// The dry bush of C&C_Canyon: bare twigs fanning out from the foot. No added cards, one looks through it as before.
	{ "bush2.",      0,    0.0f,  4.0f,  0.0f,  1.00f, 1.00f, 0,    0.00f, 0.65f, 0.4f,  0.030f, 0.010f, 0.004f, 1.0f, 0.0f, 0 },
	// The plumes on C&C_Canyon's tufts. Their stalks are solid triangles of the same mesh that stay put, so these do too.
	{ "desergrass2.", 0,   0.0f,  4.0f,  0.0f,  1.00f, 1.00f, 0,    0.00f, 1.00f, 0.6f,  0.000f, 0.000f, 0.000f, 1.0f, 0.0f, 0 },
};
// Trunks, and the bare twigs inside the large bush: they only sway, and only with leaves at the same place.
inline const char *const TREE_TRUNKS[] = { "bark_", "08palmbrk", "bush_dead." };

/*
** What a texture is, by its (lower case) file name: 1 + the index in TREE_TYPES for leaves, -1 for a trunk, 0 for anything else.
*/
inline int Tree_Kind_For_Name(const char *name)
{
	if (name == nullptr) {
		return 0;
	}
	for (const TreeType &type : TREE_TYPES) {
		if (std::strncmp(name, type.Name, std::strlen(type.Name)) == 0) {
			return int(&type - TREE_TYPES) + 1;
		}
	}
	for (const char *trunk : TREE_TRUNKS) {
		if (std::strncmp(name, trunk, std::strlen(trunk)) == 0) {
			return -1;
		}
	}
	return 0;
}

} // namespace vkrhi
