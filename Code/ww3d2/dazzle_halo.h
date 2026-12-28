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
** The halo of a dazzle (dazzle.cpp, the glow around lamps, vehicle and blink lights) as a round fan with a soft rim.
**
** The halo is a picture drawn additively at a fixed size on screen. The one most lights use, L05_halo.tga, is a bright
** core with rays inside a faint flat ring that ends at 90 % of its radius; SunHalo.tga falls in a straight line to 0.
** Drawn as one quad that ring showed as a round disc with a visible edge around every such light, the brighter the
** darker the scene around it was lifted. Drawn as this fan, the vertex colours carry Dazzle_Halo_Window: the core keeps
** its light, the rest fades out smoothly and is gone before the rim, so no picture shows an edge. Pure (no engine
** types), tested in tests/ww3d2/DazzleHaloTests.cpp.
**
** A fan point (a, b) is a position in the halo quad's frame, the quad's corners being (a, b) = (1, -1) at texture
** coordinates (0, 0), (1, 1) at (1, 0), (-1, 1) at (1, 1) and (-1, -1) at (0, 1): the screen position is
** centre + halo_dxt * a + halo_dyt * b, as for the original quad.
*/

#ifndef DAZZLE_HALO_H
#define DAZZLE_HALO_H

#include <cmath>

// Rings out to the rim, and points per ring. The colours are interpolated linearly between rings: 8 rings keep that
// polygonal falloff below what an 8-bit picture can show; 32 points keep the rim round at any halo size.
constexpr int DAZZLE_HALO_RINGS = 8;
constexpr int DAZZLE_HALO_SEGMENTS = 32;
constexpr int DAZZLE_HALO_VERTEX_COUNT = 1 + DAZZLE_HALO_RINGS * DAZZLE_HALO_SEGMENTS;
// The inner ring's triangles around the centre, then two per segment between each pair of rings.
constexpr int DAZZLE_HALO_TRIANGLE_COUNT = DAZZLE_HALO_SEGMENTS * (2 * DAZZLE_HALO_RINGS - 1);

// The window starts falling here and is 0 from DAZZLE_HALO_WINDOW_OUTER on (fractions of the halo's radius).
constexpr float DAZZLE_HALO_WINDOW_INNER = 0.15f;
constexpr float DAZZLE_HALO_WINDOW_OUTER = 0.95f;

// The share of the halo picture's light kept at radius r (0 the centre, 1 the rim): 1 in the core, then a smoothstep
// down to 0, flat at both ends, so the halo neither ends in an edge nor shows a kink where it starts to fade.
inline float Dazzle_Halo_Window(float r)
{
	float t = (r - DAZZLE_HALO_WINDOW_INNER) / (DAZZLE_HALO_WINDOW_OUTER - DAZZLE_HALO_WINDOW_INNER);
	t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
	return 1.0f - t * t * (3.0f - 2.0f * t);
}

struct DazzleHaloPoint
{
	float A, B;		// position in the halo quad's frame (see above)
	float U, V;		// texture coordinates
	float Weight;	// Dazzle_Halo_Window at this point
};

// Point 'index' of the fan: 0 the centre, then ring by ring from the inside, DAZZLE_HALO_SEGMENTS points each.
inline DazzleHaloPoint Dazzle_Halo_Point(int index)
{
	DazzleHaloPoint p = { 0.0f, 0.0f, 0.5f, 0.5f, 1.0f };
	if (index <= 0) {
		return p;
	}
	const int ring = 1 + (index - 1) / DAZZLE_HALO_SEGMENTS;
	const int segment = (index - 1) % DAZZLE_HALO_SEGMENTS;
	const float r = float(ring) / float(DAZZLE_HALO_RINGS);
	const float angle = 6.28318530717958647692f * float(segment) / float(DAZZLE_HALO_SEGMENTS);
	p.A = r * std::cos(angle);
	p.B = r * std::sin(angle);
	p.U = 0.5f + 0.5f * p.B;
	p.V = 0.5f - 0.5f * p.A;
	p.Weight = Dazzle_Halo_Window(r);
	return p;
}

// The fan's triangle list (DAZZLE_HALO_TRIANGLE_COUNT * 3 indices), its points starting at vertex 'base'.
template <typename IndexType>
inline void Dazzle_Halo_Indices(IndexType *out, unsigned base)
{
	const auto point = [base](int ring, int segment) {
		segment %= DAZZLE_HALO_SEGMENTS;
		return IndexType(ring == 0 ? base : base + 1 + (ring - 1) * DAZZLE_HALO_SEGMENTS + segment);
	};
	for (int s = 0; s < DAZZLE_HALO_SEGMENTS; ++s) {
		*out++ = point(0, 0);
		*out++ = point(1, s);
		*out++ = point(1, s + 1);
	}
	for (int ring = 1; ring < DAZZLE_HALO_RINGS; ++ring) {
		for (int s = 0; s < DAZZLE_HALO_SEGMENTS; ++s) {
			*out++ = point(ring, s);
			*out++ = point(ring + 1, s);
			*out++ = point(ring + 1, s + 1);
			*out++ = point(ring, s);
			*out++ = point(ring + 1, s + 1);
			*out++ = point(ring, s + 1);
		}
	}
}

#endif
