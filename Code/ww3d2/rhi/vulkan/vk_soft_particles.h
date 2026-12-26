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
** Soft particles (vk_draw.cpp, ffp.frag): how a blended particle fades where it comes close to the geometry behind it.
** The world depth it fades against is a copy (ParticleDepth), made at the first such draw of a frame. Some particles
** come before the world's opaque draws (C&C_Field, blasts: right after the sky), so that copy holds the cleared depth;
** opaque draws after the copy mark it stale and the next particle copies again, a few times a frame at most.
** Header-only so it is testable without the renderer (tests/ww3d2/SoftParticleTests.cpp). Soft_Particle_Behind and
** Soft_Particle_Fade are the reference for Behind() and the fade in ffp.frag: keep them in step.
*/

#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace vkrhi {

// particle_params.y of the draw constants: what ffp.frag scales by the fade.
enum SoftParticleKind
{
	SOFT_PARTICLE_NONE = 0,
	SOFT_PARTICLE_FADE_ALPHA = 1,		// alpha blend
	SOFT_PARTICLE_FADE_COLOR = 2,		// additive or screen: a darker source adds less
};

// From the D3DBLEND source and destination factors. Screen (ONE, INVSRCCOLOR) is src + dst * (1 - src), so a faded
// source leaves dst as well; the C&C_Field fireballs use it.
inline SoftParticleKind Soft_Particle_Kind(unsigned src_blend, unsigned dst_blend)
{
	const unsigned ONE = 2, INVSRCCOLOR = 4, INVSRCALPHA = 6;	// D3DBLEND_*
	if (dst_blend == ONE) {
		return SOFT_PARTICLE_FADE_COLOR;
	}
	if (dst_blend == INVSRCALPHA) {
		return SOFT_PARTICLE_FADE_ALPHA;
	}
	if (dst_blend == INVSRCCOLOR && src_blend == ONE) {
		return SOFT_PARTICLE_FADE_COLOR;
	}
	return SOFT_PARTICLE_NONE;
}

// How far behind a fragment at view depth frag_z the opaque world is (m, along the view axis), from the depth buffer
// value d and the projection's p33, p34, p43 (D3D row-vector layout, p44 = 0): d = (z p33 + p43) / (z p34). Both
// handednesses: the game's camera is right-handed (p34 = -1, view z negative in front), a D3D one left-handed (p34 = 1).
inline float Soft_Particle_Behind(float d, float p33, float p34, float p43, float frag_z)
{
	float q = d * p34 - p33;
	if (std::fabs(q) < 1e-7f) {
		q = p34 < 0.0f ? 1e-7f : -1e-7f;		// (the far plane's side)
	}
	const float scene_z = p43 / q;
	return (scene_z - frag_z) * p34;
}

// 0 where the world is right at the fragment (or in front of it), 1 from 'distance' behind on.
inline float Soft_Particle_Fade(float behind, float distance)
{
	return std::min(std::max(behind / distance, 0.0f), 1.0f);
}

// Copies a frame at most: each one ends the render pass. Then the last copy stays.
const unsigned PARTICLE_DEPTH_MAX_COPIES = 4;

struct ParticleDepthState
{
	uint64_t Frame = ~0ull;		// frame of the last copy
	unsigned Copies = 0;		// copies in that frame
	bool Stale = false;			// world depth written since the last copy
};

inline bool Particle_Depth_Copied_This_Frame(const ParticleDepthState &state, uint64_t frame)
{
	return state.Frame == frame;
}

inline bool Particle_Depth_Copy_Needed(const ParticleDepthState &state, uint64_t frame)
{
	if (state.Frame != frame) {
		return true;
	}
	return state.Stale && state.Copies < PARTICLE_DEPTH_MAX_COPIES;
}

inline void Particle_Depth_Copied(ParticleDepthState &state, uint64_t frame)
{
	state.Copies = state.Frame == frame ? state.Copies + 1 : 1;
	state.Frame = frame;
	state.Stale = false;
}

// A draw that writes the world depth (Writes_Particle_Depth); only a write after this frame's copy matters.
inline void Particle_Depth_Note_Write(ParticleDepthState &state, uint64_t frame)
{
	if (state.Frame == frame) {
		state.Stale = true;
	}
}

// Does a draw write the depth the particles read: an opaque draw of the world pass into the scene depth, depth test
// and writes on? Blended draws that write depth (some alpha sprites of the blasts do) are no world to fade against.
inline bool Writes_Particle_Depth(bool world_redirect, bool scene_depth_target, bool z_enable, bool z_write, bool blended)
{
	return world_redirect && scene_depth_target && z_enable && z_write && !blended;
}

} // namespace vkrhi
