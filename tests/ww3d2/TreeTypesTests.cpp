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
** Which pictures the tree renderer takes over (vk_tree_types.h). Leaf cards that are missing there are lit as solid, dynamically
** lit cards: crossed cards then block each other's ambient and bounce light and go nearly black.
*/

#include "vk_tree_types.h"

#include <cstring>
#include <iostream>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using namespace vkrhi;
	// Leaves: 1 + the row, whatever the file's extension.
	Expect(Tree_Kind_For_Name("leaf_grn.tga") == 1, "leaf_grn is the first row");
	Expect(Tree_Kind_For_Name("leaf_grn.dds") == 1, "leaf_grn.dds is the first row");
	Expect(Tree_Kind_For_Name("bush1.tga") > 0, "bush1 is a bush");
	Expect(Tree_Kind_For_Name("bush4a.tga") > 0 && Tree_Kind_For_Name("bush4a.tga") == Tree_Kind_For_Name("bush4b.tga"), "both halves of bush4 are one kind");
	// Trunks, and anything else.
	Expect(Tree_Kind_For_Name("bark_pine.tga") == -1, "bark is a trunk");
	Expect(Tree_Kind_For_Name("bush_dead.tga") == -1, "the bare twigs sway like a trunk");
	Expect(Tree_Kind_For_Name("l03_bushes.tga") == 0, "a ground picture is no tree");
	Expect(Tree_Kind_For_Name("cc_grass1.tga") == 0, "a grass ground is no tree");
	Expect(Tree_Kind_For_Name("") == 0 && Tree_Kind_For_Name(nullptr) == 0, "no name");
	// The desert tufts of the first mission (nearly black in its intro with ray tracing on): leaves, but as many cards as before.
	const int tuft = Tree_Kind_For_Name("desergrass1.tga");
	Expect(tuft > 0, "desergrass1 is foliage");
	if (tuft > 0) {
		const TreeType &type = TREE_TYPES[tuft - 1];
		Expect(type.Copies == 0 && type.Twigs == 0, "the tufts get no added cards");
		Expect(type.Conifer == 0, "the tufts have no needles");
	}
	return Failures == 0 ? 0 : 1;
}
