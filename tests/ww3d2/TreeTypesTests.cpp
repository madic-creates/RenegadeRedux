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
	// Canyon's dry bush: as many cards as before, looking through it stays as easy.
	const int bush = Tree_Kind_For_Name("bush2.tga");
	Expect(bush > 0, "bush2 is foliage");
	if (bush > 0) {
		Expect(TREE_TYPES[bush - 1].Copies == 0 && TREE_TYPES[bush - 1].Twigs == 0, "bush2 gets no added cards");
	}
	// The plumes on Canyon's tufts. Their solid stalks do not move, so they must not either.
	const int plume = Tree_Kind_For_Name("desergrass2.tga");
	Expect(plume > 0 && plume != tuft, "desergrass2 is foliage of its own kind");
	if (plume > 0) {
		const TreeType &type = TREE_TYPES[plume - 1];
		Expect(type.Copies == 0 && type.Twigs == 0, "the plumes get no added cards");
		Expect(type.Sway == 0.0f && type.Branch == 0.0f && type.Flutter == 0.0f && type.Bend == 0.0f, "the plumes stay on their stalks");
	}
	// Solid bodies with a few spines, which are lit well as they are; and blended cards, which AO and bounce light do not touch.
	Expect(Tree_Kind_For_Name("cactus.tga") == 0 && Tree_Kind_For_Name("cactusd.tga") == 0, "a cactus is no tree");
	Expect(Tree_Kind_For_Name("dsp_deadbush.tga") == 0, "the blended dead bush is no tree");
	return Failures == 0 ? 0 : 1;
}
