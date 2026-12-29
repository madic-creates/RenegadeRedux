#pragma once

// One line of Data\HD\normals\normals.txt (setup/hd/make_hd.py write_normals_index, HD version 23): "stem<TAB>depth_cm<TAB>relief",
// one per texture with a generated height and normal map (<stem>_nrm.png: RGB tangent-space normal, A height; hd_height.py).
// depth_cm is the relief depth of the texture's material class (the parallax's depth, docs/specs/surface-detail.md), relief
// the height's standard deviation (a statistic only; 0 when the column is missing). Stems may hold spaces. Lines starting
// with '#', junk and depths of 0 or below (flat: no map) are no entry. Header only: the tests use it.

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <string>

// Upper limit of a texture's relief depth (cm): hd_height.DEPTH_CM tops out at 3 (rock); an edited file cannot ask more.
constexpr float HD_NORMAL_MAX_DEPTH_CM = 10.0f;

inline bool Parse_Hd_Normal_Line(const char *line, std::string *stem, float *depth_cm, float *relief)
{
	if (line == nullptr || line[0] == '#') {
		return false;
	}
	const char *tab = strchr(line, '\t');
	if (tab == nullptr || tab == line) {
		return false;
	}
	char *end = nullptr;
	const float depth = strtof(tab + 1, &end);
	if (end == tab + 1 || !std::isfinite(depth) || depth <= 0.0f) {
		return false;
	}
	float rel = 0.0f;
	if (*end == '\t') {
		char *rel_end = nullptr;
		const float r = strtof(end + 1, &rel_end);
		if (rel_end != end + 1 && std::isfinite(r)) {
			rel = std::max(r, 0.0f);
		}
	}
	if (stem != nullptr) {
		stem->assign(line, size_t(tab - line));
		std::transform(stem->begin(), stem->end(), stem->begin(), [](unsigned char c) { return char(std::tolower(c)); });
	}
	if (depth_cm != nullptr) {
		*depth_cm = std::min(depth, HD_NORMAL_MAX_DEPTH_CM);
	}
	if (relief != nullptr) {
		*relief = rel;
	}
	return true;
}
