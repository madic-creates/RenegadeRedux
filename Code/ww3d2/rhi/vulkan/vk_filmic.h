#pragma once

// Filmic tone mapping and per-level colour grading (RhiEnhancement::FILMIC, docs/RHI_DESIGN.md "Filmic tone mapping and
// colour grading"). The CPU reference of what hdr_tonemap.comp does with FILMIC on: exposure, Filmic_Curve on the brightest
// channel (hue kept), saturation, contrast around mid-grey, white balance, black floor. Portable, no Vulkan: the tests use it.

#include <cstddef>

namespace vkrhi {

// The curve f(x) = u / (u + E) with u = x (x + D): an ACES-style rational fit, f(0) = 0, rising everywhere, asymptote 1.
// D and E are solved so mid-grey keeps its brightness (f(0.18) = 0.18: the 2002 content is not darkened) and 1.0 maps to
// 0.8 (the old picture's white keeps head room for light above 1; contrast and white balance bring most of it back).
// hdr_tonemap.comp has the same two numbers.
constexpr float FILMIC_D = 0.179649f;
constexpr float FILMIC_E = 0.294912f;

constexpr float Filmic_Curve(float x)
{
	if (x <= 0.0f) {
		return 0.0f;
	}
	const float u = x * (x + FILMIC_D);
	return u / (u + FILMIC_E);
}

// The filmic pass is part of the HDR resolve: without HDR the LDR path stays exactly as before.
constexpr bool Filmic_Active(bool hdr_on, bool filmic_on)
{
	return hdr_on && filmic_on;
}

struct Grade
{
	float exposure;			// multiplies the HDR exposure
	float contrast;			// power around mid-grey 0.18: 0.18 * (c / 0.18)^contrast
	float saturation;		// 1 = unchanged, towards luma below
	float white_balance[3];	// rgb gains
	float black_floor;		// output = floor + (1 - floor) * c: deep, not crushed shadows (readability floor 0.02)
};

// Brief (docs/visual-audit.md finding 19): tame the lime grass and the orange sky, give the night real blacks without
// crushing them. Readability floor: black_floor >= 0.02 and saturation >= 0.75 for every grade (FilmicTests).
constexpr Grade DEFAULT_GRADE = { 1.0f, 1.10f, 0.85f, { 1.0f, 1.0f, 1.0f }, 0.02f };
constexpr Grade WARM_GRADE = { 1.0f, 1.10f, 0.85f, { 1.04f, 1.0f, 0.94f }, 0.02f };		// low sunset sun
constexpr Grade NIGHT_GRADE = { 1.0f, 1.15f, 0.80f, { 0.96f, 1.0f, 1.05f }, 0.03f };	// cooler, deep-not-crushed
constexpr Grade COOL_GRADE = { 1.0f, 1.10f, 0.85f, { 0.98f, 1.0f, 1.02f }, 0.02f };		// snow, neutral-cool

struct GradeEntry
{
	const char *map;	// map file name, matched case-insensitively (directory ignored)
	Grade grade;
};

inline constexpr GradeEntry LevelGrades[] = {
	{ "C&C_Islands.mix", WARM_GRADE },
	{ "C&C_Field.mix", NIGHT_GRADE },
	{ "C&C_City.mix", NIGHT_GRADE },
	{ "C&C_City_Flying.mix", NIGHT_GRADE },
	{ "C&C_Glacier_Flying.mix", COOL_GRADE },
};

namespace filmic_detail {

constexpr char Lower(char c)
{
	return c >= 'A' && c <= 'Z' ? char(c - 'A' + 'a') : c;
}

constexpr bool Same_Name(const char *a, const char *b)
{
	for (; *a != '\0' && *b != '\0'; ++a, ++b) {
		if (Lower(*a) != Lower(*b)) {
			return false;
		}
	}
	return *a == '\0' && *b == '\0';
}

} // namespace filmic_detail

// The grade of a level by its map file name ("C&C_Islands.mix", any case, any directory); unknown maps and nullptr get
// the default grade.
constexpr Grade Level_Grade(const char *map_name)
{
	if (map_name == nullptr) {
		return DEFAULT_GRADE;
	}
	const char *name = map_name;
	for (const char *p = map_name; *p != '\0'; ++p) {
		if (*p == '/' || *p == '\\') {
			name = p + 1;
		}
	}
	for (const GradeEntry &entry : LevelGrades) {
		if (filmic_detail::Same_Name(name, entry.map)) {
			return entry.grade;
		}
	}
	return DEFAULT_GRADE;
}

} // namespace vkrhi
