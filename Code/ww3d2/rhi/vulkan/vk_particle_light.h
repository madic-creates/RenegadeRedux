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
** Lit particles without ray tracing (VU-17): with soft particles on and no ray queries, alpha-blended smoke sprites
** are lit in ffp.frag by the sun, without shadows. Each pixel gets an approximate normal from the alpha gradient (the
** puff's edges face sideways): the side facing the sun brightens, the side away darkens where the sprite is dense and
** glows where it is thin (the sun shining through). Light above the authored look is also added in the sun's colour,
** so the game's dark soot shows it. With ray queries ffp_particle.vert lights them
** instead (sun shadow ray, the level's lights). Header-only so it is testable without the renderer
** (tests/ww3d2/ParticleLightTests.cpp). Particle_Sun_Term, Particle_Normal, Particle_Raster_Light and Particle_Raster_Glow are the reference for
** Particle_Raster_Lit in ffp.frag (with Particle_Normal): keep them in step.
*/

#pragma once

#include <algorithm>
#include <cmath>

namespace vkrhi {

const float PARTICLE_SUN_TERM_MAX = 1.5f;		// the same cap as the RT particle light
const float PARTICLE_LIGHT_MIN = 0.25f;			// darkest a sprite gets (the RT particle light's floor)
const float PARTICLE_LIT_GAIN = 0.5f;			// side facing the sun: brighter than authored
const float PARTICLE_SELF_SHADE = 0.12f;		// a dense sprite shades itself a little whatever the angle
const float PARTICLE_BACK_SHADE = 0.45f;		// dense sprite, side away from the sun: darker
const float PARTICLE_RIM = 1.0f;				// thin sprite, side away from the sun: light through it (a bright rim)
const float PARTICLE_NORMAL_TILT = 0.8f;		// how far the alpha gradient tilts the sprite's normal from the camera axis
const float PARTICLE_GRADIENT_FULL = 0.03f;		// alpha change per pixel from which the tilt is full

// The sun's share of a smoke sprite's light relative to the look it was authored for (1). n_dot_l_approx: cosine
// between the sprite's approximate normal at the pixel (Particle_Normal) and the direction towards the sun: 1 = the
// side facing the sun, -1 = facing away (the sun behind it). density: the pixel's alpha (0 thin .. 1 opaque).
// In 0..PARTICLE_SUN_TERM_MAX; thin is never darker than dense at the same angle.
inline float Particle_Sun_Term(float n_dot_l_approx, float density)
{
	float c = n_dot_l_approx == n_dot_l_approx ? std::min(std::max(n_dot_l_approx, -1.0f), 1.0f) : 0.0f;		// (NaN: side-lit)
	float d = density == density ? std::min(std::max(density, 0.0f), 1.0f) : 1.0f;
	const float front = std::max(c, 0.0f), back = std::max(-c, 0.0f);
	const float body = 1.0f + PARTICLE_LIT_GAIN * front - d * (PARTICLE_SELF_SHADE + PARTICLE_BACK_SHADE * back);
	const float rim = (1.0f - d) * PARTICLE_RIM * back * (0.5f + 0.5f * back);		// peaked where the sun is right behind
	return std::min(std::max(body + rim, 0.0f), PARTICLE_SUN_TERM_MAX);
}

// The sprite's approximate normal at a pixel, in view space (right-handed, +z towards the camera, +y up), from the
// screen-space derivatives of its alpha (dFdx, dFdy; screen y down): it leans outwards, from dense to thin, so the
// edges of a puff face sideways and its middle faces the camera. Writes the unit normal to n[3].
inline void Particle_Normal(float alpha_dx, float alpha_dy, float n[3])
{
	float gx = alpha_dx == alpha_dx ? alpha_dx : 0.0f, gy = alpha_dy == alpha_dy ? alpha_dy : 0.0f;
	const float g = std::sqrt(gx * gx + gy * gy);
	const float tilt = PARTICLE_NORMAL_TILT * std::min(g / PARTICLE_GRADIENT_FULL, 1.0f);
	float x = 0.0f, y = 0.0f;
	if (g > 1e-6f) {
		x = -gx / g * tilt;		// outwards: against the gradient
		y = gy / g * tilt;		// (screen y down, view y up)
	}
	const float z = std::sqrt(std::max(1.0f - x * x - y * y, 0.0f));
	n[0] = x;
	n[1] = y;
	n[2] = z;
}

const float PARTICLE_SUN_SHARE = 0.7f;			// the sun's share of a sprite's authored light in full sun
const float PARTICLE_FULL_SUN_LUMA = 0.45f;		// sun colour luma from which the share is full (C&C_Field 0.52, Islands about 0.8)

// The sun's share of a sprite's authored light: PARTICLE_SUN_SHARE in full sun, smaller for a dim sun, 0 with none (or NaN).
inline float Particle_Sun_Share(float sun_luma)
{
	return sun_luma > 0.0f ? PARTICLE_SUN_SHARE * std::min(sun_luma / PARTICLE_FULL_SUN_LUMA, 1.0f) : 0.0f;
}

// The factor on the sprite's colour for a sun share (0..1): the authored look (1) with the share scaled by the sun term.
inline float Particle_Shared_Light(float share, float sun_term)
{
	if (!(share > 0.0f) || !(sun_term == sun_term)) {
		return 1.0f;
	}
	return std::min(std::max(1.0f + std::min(share, 1.0f) * (sun_term - 1.0f), PARTICLE_LIGHT_MIN), PARTICLE_SUN_TERM_MAX);
}

// The factor on the sprite's colour: the authored look (1) with the sun's share scaled by its term. sun_luma: luma of the
// level's sun colour; a dim sun gets a smaller share. The device's global ambient is no measure of the sky here (W3D keeps
// D3DRS_AMBIENT white and puts the ambient in its lights), so the share is a constant. No sun: unchanged.
inline float Particle_Raster_Light(float sun_luma, float sun_term)
{
	return Particle_Shared_Light(Particle_Sun_Share(sun_luma), sun_term);
}

const float PARTICLE_GLOW = 1.0f;				// sun light added per unit of term above 1 (scaled by the share)
const float PARTICLE_GLOW_MAX = 0.35f;			// most sun colour added to a pixel

// Sun light scattered towards the eye for a sun share (0..1), added to the sprite's colour times the sun's colour: the part
// of the term above the authored look, capped. 0 where the term is at most 1, and with share 0.
inline float Particle_Shared_Glow(float share, float sun_term)
{
	if (!(share > 0.0f) || !(sun_term > 1.0f)) {
		return 0.0f;
	}
	return std::min(std::min(share, 1.0f) * (std::min(sun_term, PARTICLE_SUN_TERM_MAX) - 1.0f) * PARTICLE_GLOW, PARTICLE_GLOW_MAX);
}

// Sun light scattered towards the eye, added to the sprite's colour times the sun's colour: the part of the term above
// the authored look. The game's smoke is dark soot, which a factor alone barely changes; this lights its sunny edges and
// back-lit rim in the sun's colour. 0 where the term is at most 1, and with no sun.
inline float Particle_Raster_Glow(float sun_luma, float sun_term)
{
	return Particle_Shared_Glow(Particle_Sun_Share(sun_luma), sun_term);
}

// RT particle light (ffp_particle.vert, keep in step): the luma that light at a sprite is measured against (the authored
// look). In full sun the sun is PARTICLE_SUN_SHARE of it; a dim sun or none keeps the full sun's reference, so the level's
// lights count the same at night.
inline float Particle_Rt_Reference_Luma(float sun_luma)
{
	const float s = sun_luma == sun_luma ? sun_luma : 0.0f;
	return std::max(s, PARTICLE_FULL_SUN_LUMA) / PARTICLE_SUN_SHARE;
}

// RT particle light: the factor on a sprite's colour. sun_visible: 1 if the shadow ray towards the sun missed, 0 if it hit;
// local_luma: luma of the level's lights at the sprite. The sun's share (as Particle_Raster_Light) goes in shadow, the rest
// (the sky) stays; the device's global ambient is no measure of the sky (W3D keeps D3DRS_AMBIENT white). Unshadowed in full
// sun with no lamps: 1. In PARTICLE_LIGHT_MIN..PARTICLE_SUN_TERM_MAX; NaN inputs count as no sun, sunlit, no lamps.
inline float Particle_Rt_Base(float sun_luma, float sun_visible, float local_luma)
{
	const float sun = sun_luma > 0.0f ? sun_luma : 0.0f;
	const float v = sun_visible == sun_visible ? std::min(std::max(sun_visible, 0.0f), 1.0f) : 1.0f;
	const float local = local_luma > 0.0f ? local_luma : 0.0f;
	const float share = Particle_Sun_Share(sun);
	const float base = 1.0f - share * (1.0f - v) + local / Particle_Rt_Reference_Luma(sun);
	return std::min(std::max(base, PARTICLE_LIGHT_MIN), PARTICLE_SUN_TERM_MAX);
}

// RT particle light, per pixel (ffp.frag, particle_params.z = 1, keep in step): ffp_particle.vert scales the colour per
// vertex (Particle_Rt_Base: shadow ray, lamps, flashes) but that factor is about 1 for sunlit smoke, and the game's smoke is
// black soot: it stayed a black void with ray tracing on (C&C_Field blasts). So ffp.frag also applies the raster path's
// per-pixel sun term and glow (Particle_Shared_Light, Particle_Shared_Glow) with this share: the sun's share where the
// vertex's shadow ray reached the sun (sun_visible 0..1, interpolated), times the glow strength (OPENW3D_PARTICLE_GLOW,
// default 1, 0 = off). In 0..1; NaN inputs give 0.
inline float Particle_Rt_Pixel_Share(float sun_luma, float sun_visible, float strength)
{
	const float v = sun_visible == sun_visible ? std::min(std::max(sun_visible, 0.0f), 1.0f) : 0.0f;
	const float k = strength > 0.0f ? strength : 0.0f;
	return std::min(Particle_Sun_Share(sun_luma) * v * k, 1.0f);
}

const float PARTICLE_GLOW_STRENGTH_MAX = 3.0f;		// OPENW3D_PARTICLE_GLOW is clamped to 0..this

enum ParticleLightMode
{
	PARTICLE_LIGHT_NONE = 0,
	PARTICLE_LIGHT_RT = 1,			// ffp_particle.vert (particle_params.z = 1)
	PARTICLE_LIGHT_RASTER = 2,		// ffp.frag Particle_Raster_Lit (particle_params.z = 2)
};

// Which lighting soft particles get. light_allowed: OPENW3D_PARTICLE_LIGHT is not 0.
inline ParticleLightMode Particle_Light_Mode(bool soft_particles, bool has_ray_query, bool light_allowed)
{
	if (!soft_particles || !light_allowed) {
		return PARTICLE_LIGHT_NONE;
	}
	return has_ray_query ? PARTICLE_LIGHT_RT : PARTICLE_LIGHT_RASTER;
}

// The view matrix (D3D, 16 floats) whose camera space a particle draw's vertices end up in, for the lit particles'
// camera -> world (ffp_particle.vert: the sun's shadow ray, the light grid; ffp.frag: the sun in view space). W3D's
// point groups (pointgr.cpp: every particle emitter) move their points to camera space themselves and draw with an
// identity view: their camera is the frame's world camera. With the draw's identity view taken as the camera, the
// shadow rays started at camera-space coordinates read as world ones (under the map: impact dust black on a sunlit
// wall) and the raster light took the world sun direction for a view-space one. Any other view is a camera of its own.
inline const float *Particle_Camera_View(const float view[16], const float world_view[16], bool have_world_camera)
{
	if (!have_world_camera) {
		return view;
	}
	for (int i = 0; i < 16; ++i) {
		if (view[i] != ((i % 5) == 0 ? 1.0f : 0.0f)) {
			return view;
		}
	}
	return world_view;
}

} // namespace vkrhi
