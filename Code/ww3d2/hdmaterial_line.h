#pragma once

// One line of Data\HD\materials\materials.txt (setup/hd/make_hd.py write_materials_index), after the stem and its tab:
// "roughness<TAB>metalness<TAB>ao<TAB>category[<TAB>skin[<TAB>glass]]". The skin share (HD version 12) is missing in older
// files: it then reads 0, so their maps (alpha 255 everywhere) are never taken for skin. The glass share (HD version 22,
// vk_glass.h) likewise reads 0 without the column. Header only: the tests use it.

#include <algorithm>
#include <cstdio>
#include <cstring>

struct HDMaterialLine
{
	float Roughness = 0.0f, Metalness = 0.0f, Ao = 0.0f;
	float Skin = 0.0f;		// share of skin texels (the map's alpha), 0 without the column
	float Glass = 0.0f;		// share of glass texels (the alpha of maps of pictures without skin), 0 without the column
};

inline bool Parse_HD_Material_Line(const char *fields, HDMaterialLine &out)
{
	float r, m, ao;
	if (fields == nullptr || sscanf(fields, "%f %f %f", &r, &m, &ao) != 3) {
		return false;
	}
	out = HDMaterialLine();
	out.Roughness = std::clamp(r, 0.0f, 1.0f);
	out.Metalness = std::clamp(m, 0.0f, 1.0f);
	out.Ao = std::clamp(ao, 0.0f, 1.0f);
	// The skin share follows the fourth tab (after the category).
	const char *p = fields;
	for (int tabs = 0; tabs < 4 && p != nullptr; ++tabs) {
		p = strchr(p, '\t');
		if (p != nullptr) {
			++p;
		}
	}
	float skin = 0.0f;
	if (p != nullptr && sscanf(p, "%f", &skin) == 1) {
		out.Skin = std::clamp(skin, 0.0f, 1.0f);
	}
	// The glass share follows the fifth tab (after the skin share).
	p = p != nullptr ? strchr(p, '\t') : nullptr;
	float glass = 0.0f;
	if (p != nullptr && sscanf(p + 1, "%f", &glass) == 1) {
		out.Glass = std::clamp(glass, 0.0f, 1.0f);
	}
	return true;
}
