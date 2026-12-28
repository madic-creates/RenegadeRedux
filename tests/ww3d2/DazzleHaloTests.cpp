// Dazzle halo fan (dazzle_halo.h): the halo of a light glow is drawn as a round fan whose vertex colours fade it out
// smoothly towards its rim, so the halo pictures' flat outer ring (L05_halo: a faint plateau that ends at 90 % of the
// radius) no longer shows as a round disc with an edge.

#include "dazzle_halo.h"

#include <cmath>
#include <iostream>
#include <vector>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

// The radial profile of L05_halo.tga (red channel, 0..255) in steps of 5 % of the radius: a bright core with rays,
// then a flat ring of about 6.7 out to 90 %, then a drop to 0 at the rim.
const float L05_PROFILE[21] = { 209.2f, 215.2f, 140.9f, 85.3f, 58.2f, 42.3f, 31.6f, 26.7f, 22.2f, 17.4f, 15.7f,
								12.9f, 10.8f, 8.3f, 7.3f, 6.8f, 6.7f, 6.7f, 4.9f, 3.0f, 0.6f };

} // namespace

int main()
{
	// The window: full light at the centre, none at the rim, falling all the way.
	Check(Dazzle_Halo_Window(0.0f) == 1.0f, "full light at the centre");
	Check(Dazzle_Halo_Window(1.0f) == 0.0f, "no light at the rim");
	Check(Dazzle_Halo_Window(1.5f) == 0.0f, "no light outside the rim");
	bool falling = true;
	for (int i = 1; i <= 100; ++i) {
		falling = falling && Dazzle_Halo_Window(i / 100.0f) <= Dazzle_Halo_Window((i - 1) / 100.0f);
	}
	Check(falling, "the window falls from the centre to the rim");
	// The core keeps its light: the bright middle of the halo picture is the lamp's glow.
	Check(Dazzle_Halo_Window(0.2f) > 0.9f, "the core keeps over 90 % of its light");
	// It reaches the rim flat: no kink where the halo ends.
	Check(Dazzle_Halo_Window(0.95f) < 0.01f, "next to nothing left just inside the rim");

	// With the window the L05 plateau no longer ends in a step: from the plateau's end (90 %) to the rim at most a
	// fraction of one 8-bit level is left, where it was 6.7 levels.
	float step = 0.0f;
	for (int i = 18; i <= 20; ++i) {
		step = std::fmax(step, L05_PROFILE[i] * Dazzle_Halo_Window(i * 0.05f));
	}
	Check(L05_PROFILE[17] * Dazzle_Halo_Window(0.85f) < 0.5f, "the L05 ring is below half an 8-bit level at 85 %");
	Check(step < 0.5f, "no visible step at the L05 ring's end");
	// The light near the lamp stays: at 25 % of the radius most of the picture is kept.
	Check(L05_PROFILE[5] * Dazzle_Halo_Window(0.25f) > 0.8f * L05_PROFILE[5], "the glow near the lamp stays");

	// The fan: a centre vertex and rings of DAZZLE_HALO_SEGMENTS vertices out to the rim.
	Check(DAZZLE_HALO_VERTEX_COUNT == 1 + DAZZLE_HALO_RINGS * DAZZLE_HALO_SEGMENTS, "vertex count");
	Check(DAZZLE_HALO_TRIANGLE_COUNT == DAZZLE_HALO_SEGMENTS * (2 * DAZZLE_HALO_RINGS - 1), "triangle count");
	bool uv_inside = true;
	bool position_matches_uv = true;
	bool rim_dark = true;
	bool centre_ok = true;
	for (int i = 0; i < DAZZLE_HALO_VERTEX_COUNT; ++i) {
		DazzleHaloPoint p = Dazzle_Halo_Point(i);
		uv_inside = uv_inside && p.U >= 0.0f && p.U <= 1.0f && p.V >= 0.0f && p.V <= 1.0f;
		// The quad's corners: (a, b) = (1, -1) at uv (0, 0), (1, 1) at (1, 0), (-1, 1) at (1, 1), (-1, -1) at (0, 1).
		position_matches_uv = position_matches_uv && std::fabs(p.U - (p.B + 1.0f) * 0.5f) < 1e-5f &&
			std::fabs(p.V - (1.0f - p.A) * 0.5f) < 1e-5f;
		const float r = std::sqrt(p.A * p.A + p.B * p.B);
		if (i == 0) {
			centre_ok = r == 0.0f && p.Weight == 1.0f;
		}
		if (i >= 1 + (DAZZLE_HALO_RINGS - 1) * DAZZLE_HALO_SEGMENTS) {
			rim_dark = rim_dark && std::fabs(r - 1.0f) < 1e-5f && p.Weight == 0.0f;
		}
	}
	Check(uv_inside, "texture coordinates inside the picture");
	Check(position_matches_uv, "positions match the original quad's texture mapping");
	Check(rim_dark, "the outer ring lies on the rim and is dark");
	Check(centre_ok, "the centre vertex is the full light");

	std::vector<unsigned> indices(DAZZLE_HALO_TRIANGLE_COUNT * 3, 0xFFFFFFFFu);
	Dazzle_Halo_Indices(indices.data(), 100);
	bool in_range = true;
	bool no_degenerate = true;
	std::vector<int> used(DAZZLE_HALO_VERTEX_COUNT, 0);
	for (size_t t = 0; t < indices.size(); t += 3) {
		for (int k = 0; k < 3; ++k) {
			const unsigned index = indices[t + k];
			in_range = in_range && index >= 100 && index < 100u + DAZZLE_HALO_VERTEX_COUNT;
			if (index >= 100 && index < 100u + DAZZLE_HALO_VERTEX_COUNT) {
				used[index - 100] = 1;
			}
		}
		no_degenerate = no_degenerate && indices[t] != indices[t + 1] && indices[t] != indices[t + 2] &&
			indices[t + 1] != indices[t + 2];
	}
	bool all_used = true;
	for (int u : used) {
		all_used = all_used && u != 0;
	}
	Check(in_range, "indices start at the base and stay within the fan");
	Check(no_degenerate, "no degenerate triangles");
	Check(all_used, "every vertex is used");

	// The fan covers the disc once: the triangles' areas add up to the area of the inscribed polygon.
	double area = 0.0;
	for (size_t t = 0; t < indices.size(); t += 3) {
		DazzleHaloPoint a = Dazzle_Halo_Point(int(indices[t] - 100));
		DazzleHaloPoint b = Dazzle_Halo_Point(int(indices[t + 1] - 100));
		DazzleHaloPoint c = Dazzle_Halo_Point(int(indices[t + 2] - 100));
		area += std::fabs((b.A - a.A) * (c.B - a.B) - (c.A - a.A) * (b.B - a.B)) * 0.5;
	}
	const double polygon = 0.5 * DAZZLE_HALO_SEGMENTS * std::sin(2.0 * 3.14159265358979 / DAZZLE_HALO_SEGMENTS);
	Check(std::fabs(area - polygon) < 1e-3, "the fan covers the disc once");

	if (Failures == 0) {
		std::cout << "dazzle halo tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
