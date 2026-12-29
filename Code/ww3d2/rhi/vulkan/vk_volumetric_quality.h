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
** March samples and shadow-ray stretches of the volumetric fog (rt_volumetric.comp STEPS and RAYS) per quality
** level, the near-player density ramp (NEAR_RAMP) and the haze share (HAZE_SHARE). Header-only so they are
** testable without the renderer (tests/ww3d2/VolumetricQualityTests.cpp).
*/

#pragma once

#include <cmath>

namespace vkrhi {

struct VolumetricQuality
{
	int Steps;		// march samples per half-resolution pixel
	int Rays;		// stretches of the march, each with one sun and one lamp shadow ray
};

// 1 low, 2 medium, 3 high; out of range clamps. Shadow rays are nearly all of the cost (sun about 60 %, lamps 40 %
// at the C&C_Field spawn), the light grid loop next to nothing. High had 12 stretches (one per sample) and cost
// 1.43 ms of march at DLSS 67 %; 6 cost 0.79 ms with the same picture (docs/BENCHMARK.md, "Volumetric fog").
inline VolumetricQuality Volumetric_Quality(int quality)
{
	if (quality <= 1) {
		return { 8, 2 };
	}
	if (quality == 2) {
		return { 12, 3 };
	}
	return { 12, 6 };
}

// The medium from the frame's world fog (Renegade uses linear fog: start / end in metres), the same for the RT fog
// (vk_volumetric.cpp) and the shadow-map fog (vk_shadow_fog.cpp). Thin: about 26 % extinction at the fog's end with the
// default scale 2, so the FFP fog still does most of the fading and the pass mostly adds light (shafts, lamp halos).
// Without fog: a faint untinted haze of haze x scale per metre to 250 m. use_fog_color: tint with the level's fog colour.
struct VolumetricMedium
{
	float Density;		// extinction per metre
	float MaxDistance;	// sky pixels march this far; surfaces beyond it are clamped
	bool UseFogColor;
};

inline VolumetricMedium Volumetric_Medium(bool fog_valid, float fog_start, float fog_end, float haze, float scale)
{
	VolumetricMedium medium;
	if (fog_valid && fog_end > fog_start && fog_end > 1.0f) {
		const float density = 0.3f * scale / fog_end;
		medium.Density = density < 0.0005f ? 0.0005f : (density > 0.2f ? 0.2f : density);
		medium.MaxDistance = fog_end < 500.0f ? fog_end : 500.0f;
		medium.UseFogColor = true;
	} else {
		medium.Density = haze * scale;
		medium.MaxDistance = 250.0f;
		medium.UseFogColor = false;
	}
	return medium;
}

// The medium is thinned near the player: density x 0 at the eye rising smoothly to x 1 at FOG_NEAR_RAMP_M, so the fog
// never veils a unit next to the player (readability, VU-04). rt_volumetric.comp does the same with smoothstep.
constexpr float FOG_NEAR_RAMP_M = 40.0f;

inline float Fog_Density_Near(float distance_m)
{
	if (distance_m <= 0.0f) {
		return 0.0f;
	}
	if (distance_m >= FOG_NEAR_RAMP_M) {
		return 1.0f;
	}
	const float t = distance_m / FOG_NEAR_RAMP_M;
	return t * t * (3.0f - 2.0f * t);
}

// Share of the ambient in-scatter (the level's fog colour over distance, the "haze") the composite adds. The FFP fog
// is already in the scene colour, so the full share fogged the distance twice; the sun and lamp in-scatter (shafts,
// halos) are not scaled.
constexpr float FOG_HAZE_SHARE = 0.6f;

// The light medium: what the sun and the level's lamps scatter towards the eye is integrated with its own, denser
// medium (its own transmittance, so the light stays bounded), while the scene is veiled only by the thin medium above.
// The thin medium alone (0.0013/m at C&C_Field, 0.0022/m at C&C_Glacier_Flying) scattered about 0.001 of an 8 m lamp
// and 0.003 of a 10 m wide shaft: no halos, no shafts.
//   - lamps: at one of the level's lights the medium is FOG_LAMP_HALO_DENSITY thicker, fading smoothly to none at
//     Fog_Lamp_Halo_Radius (halos; Fog_Lamp_Density);
//   - the sun: with the eye under cover (Fog_Shaft_Cover: most of the sky above it covered, the air around it not mostly
//     sunlit, rt_volumetric.comp), FOG_SHAFT_BOOST x thicker near the eye, back to the thin medium at twice the enclosure's
//     span, at most FOG_SHAFT_RANGE_M (Fog_Shaft_Span; light shafts in caves and halls; in the open and under a roof the sun
//     gets past unchanged), with a flatter, stronger phase (Fog_Sun_Phase).
constexpr float FOG_LAMP_HALO_DENSITY = 0.3f;	// per metre, at the lamp
// The halo medium fills a lamp's range up to this radius. The Field street lamps (range 2 to 8 m) keep their whole
// sphere; building lights with ranges of 20 m and more filled the air around the player with lit medium, a grey veil
// over whole views (C&C_Glacier_Flying next to the refineries).
constexpr float FOG_LAMP_HALO_RADIUS_M = 8.0f;
constexpr float FOG_SHAFT_BOOST = 20.0f;
constexpr float FOG_SHAFT_RANGE_M = 60.0f;

inline float Fog_Lamp_Halo_Radius(float range_m)
{
	return range_m < FOG_LAMP_HALO_RADIUS_M ? range_m : FOG_LAMP_HALO_RADIUS_M;
}

// The halo medium at distance_m from a lamp whose halo radius is radius_m: FOG_LAMP_HALO_DENSITY x (1 - (d / r)^2)^2,
// densest at the lamp, none at the radius. A flat sphere lit the air evenly once the eye was inside a lamp's sphere (a
// grey veil); with the fall-off the glow gathers around the lamp. Through the centre it integrates to 8/15 of a flat
// sphere of the same peak, hence the peak of 0.3/m (the flat sphere had 0.15/m).
inline float Fog_Lamp_Density(float veil, float distance_m, float radius_m)
{
	if (!(distance_m < radius_m)) {
		return veil;
	}
	const float q = 1.0f - (distance_m * distance_m) / (radius_m * radius_m);
	return veil + FOG_LAMP_HALO_DENSITY * q * q;
}

// A lamp's halo is seen from outside: its medium x this, none while the eye is within the halo radius, full from
// FOG_LAMP_EYE_FAR x the radius on (smoothstep). The light medium adds light and veils nothing, so with the eye inside
// a building's overlapping halos every view ray gathered about the full lamp light: walls washed out and speckled by the
// one shadow ray per stretch (C&C_Field weapons factory and refinery interiors). Street lamps seen from the street keep
// their halos.
constexpr float FOG_LAMP_EYE_FAR = 2.0f;

inline float Fog_Lamp_Eye_Fade(float eye_distance_m, float radius_m)
{
	const float span = radius_m * (FOG_LAMP_EYE_FAR - 1.0f);
	if (!(span > 0.0f)) {
		return eye_distance_m > radius_m ? 1.0f : 0.0f;
	}
	float t = (eye_distance_m - radius_m) / span;
	t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
	return t * t * (3.0f - 2.0f * t);
}

// Shafts need an enclosed space with openings (rt_volumetric.comp shaft_cover, estimated once per workgroup from 64 rays):
//   - cover: the share of cosine-weighted rays over the upper hemisphere from the eye (the sky overhead counts most) that hit
//     level geometry (static TLAS instances); at least FOG_SHAFT_COVER_MIN. Under the roof openings of the snow cave of
//     C&C_Glacier_Flying (snow_overhang_light) it lies between 0.70 and 0.85; an open alley between tall walls
//     (C&C_Field field_nod_shadow_corner) between 0.5 and 0.7, where uniform directions counted it as covered.
//   - lit: the share of points in the air around the eye (up to half FOG_SHAFT_RANGE_M, short of walls) that see the sun;
//     at most FOG_SHAFT_LIT_MAX. A roof that does not block the sun (an overhang, a cave roof missing from the RT scene)
//     lights nearly all of the boosted volume near the eye and washes the view grey (lit near 1). Under the big roof
//     openings of the snow cave the eye itself stands in sunlight (snow_overhang_light 0.62, snow_agt 0.50); there the
//     old test (a ray straight up hits and the eye is in the sun's shadow) found no cover and showed no shafts.
constexpr float FOG_SHAFT_COVER_MIN = 0.75f;
constexpr float FOG_SHAFT_LIT_MAX = 0.75f;
// With the eye in sunlight the boost starts at the veil at the eye and reaches its full value at this distance: every
// view ray starts in the sunlit column the eye stands in, so a boost right there veils the whole view.
constexpr float FOG_SHAFT_EYE_CLEAR_M = 10.0f;

inline bool Fog_Shaft_Cover(float cover, float lit)
{
	return cover >= FOG_SHAFT_COVER_MIN && lit <= FOG_SHAFT_LIT_MAX;
}

inline float Fog_Smoothstep(float edge0, float edge1, float x)
{
	float t = (x - edge0) / (edge1 - edge0);
	t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
	return t * t * (3.0f - 2.0f * t);
}

// The boost stays in the enclosure: full to Fog_Shaft_Span, a smooth fade to none at twice it. The span is
// FOG_SHAFT_ENCLOSURE x the mean distance at which the cover rays hit (rt_volumetric.comp shaft_cover), at most half
// FOG_SHAFT_RANGE_M. Under the terrain bridge at C&C_Field field_wf_exterior (hits about 2.7 m away) the eye counts as
// covered, and with the full span the moonlit land outside got the cave medium: a grey veil over the night sky. The snow
// caves of C&C_Glacier_Flying (Nod cave 11 m, the big hall 38 to 48 m) keep the full span, interiors 5 to 14 m.
constexpr float FOG_SHAFT_ENCLOSURE = 3.0f;

inline float Fog_Shaft_Span(float enclosure_m)
{
    const float span = FOG_SHAFT_ENCLOSURE * enclosure_m;
    return span < FOG_SHAFT_RANGE_M * 0.5f ? span : FOG_SHAFT_RANGE_M * 0.5f;
}

inline float Fog_Sun_Density(float veil, float distance_m, bool covered, bool eye_lit, float enclosure_m = 1e9f)
{
    const float span = Fog_Shaft_Span(enclosure_m);
    if (!covered || distance_m >= span * 2.0f) {
        return veil;
    }
    // Full boost to the span, then a smooth fade to none at twice it; with a sunlit eye a smooth rise from the eye.
    float fade = 1.0f - Fog_Smoothstep(span, span * 2.0f, distance_m);
    if (eye_lit) {
        fade *= Fog_Smoothstep(0.0f, FOG_SHAFT_EYE_CLEAR_M, distance_m);
    }
    return veil * (1.0f + (FOG_SHAFT_BOOST - 1.0f) * fade);
}

// The sun's phase. The thin medium keeps the forward peaked Henyey-Greenstein phase of the sun (FOG_SUN_G: glow around the
// sun, shafts brightest looked along towards it). The shaft medium (what Fog_Sun_Density adds above the veil under cover)
// scatters FOG_SHAFT_GAIN x a flatter phase (FOG_SHAFT_G): at g 0.4 and gain 1 a shaft seen from the side (sun nearly
// overhead, view level, about 95 degrees) got a quarter of what one looked along towards the sun got, and even an optically
// thick column stayed a faint lift over the shaded cave (the snow cave hall of C&C_Glacier_Flying, snow_agt). Ice and dust
// in a cave shaft stand in for that light: a stronger, broader lobe there, the open air and the lamps unchanged.
constexpr float FOG_SUN_G = 0.4f;
constexpr float FOG_SHAFT_G = 0.2f;
constexpr float FOG_SHAFT_GAIN = 3.0f;

// Henyey-Greenstein phase per steradian; cos_theta between the view ray and the direction towards the light.
inline float Fog_Phase_HG(float cos_theta, float g)
{
    const float g2 = g * g;
    float denom = 1.0f + g2 - 2.0f * g * cos_theta;
    denom = denom > 1e-4f ? denom : 1e-4f;
    return (1.0f - g2) / (4.0f * 3.14159265f * denom * std::sqrt(denom));
}

// What the light medium of density sun_density (Fog_Sun_Density, >= veil) scatters per unit, its phase weighted by the
// share of each medium: the veil with the sun's phase (sun_g), the rest x FOG_SHAFT_GAIN with FOG_SHAFT_G.
inline float Fog_Sun_Phase(float veil, float sun_density, float cos_theta, float sun_g)
{
    const float sun = Fog_Phase_HG(cos_theta, sun_g);
    if (!(sun_density > veil)) {
        return sun;
    }
    return (veil * sun + (sun_density - veil) * FOG_SHAFT_GAIN * Fog_Phase_HG(cos_theta, FOG_SHAFT_G)) / sun_density;
}

// Temporal accumulation of the half-resolution fog (rt_volumetric.comp, the resolve run): one lamp picked per march
// stretch and sample makes halos noisy (fireflies where many lights overlap), so each frame's march is blended into a
// history reprojected from the last frame. A fresh history (just disoccluded, first frame) takes the plain average of
// the frames so far, a full one FOG_HISTORY_ALPHA of the new frame (about 1 / alpha frames averaged).
constexpr float FOG_HISTORY_ALPHA = 0.04f;

// Weight of this frame's march, with 'frames' frames already in the history (0: none).
inline float Fog_History_Weight(float frames)
{
	const float average = 1.0f / (frames + 1.0f);
	return average > FOG_HISTORY_ALPHA ? average : FOG_HISTORY_ALPHA;
}

// A young history (the first frames after a camera cut, a disoccluded texel) averages only a few marches, so for about
// 1 / FOG_HISTORY_ALPHA frames the fog was grainy: capture stills 3 frames after the jump (snow_overhang_light, the lamp
// halos of field_obelisk) and in play after every respawn, scope or cut, while a held view settled smooth (td-b24d27). The
// resolve (volumetric_composite.glsl resolve_fog) therefore blends each frame's march towards the depth-aware mean of its
// (2 x FOG_YOUNG_RADIUS + 1)^2 half-resolution neighbours (weights Fog_Young_Tap_Weight, neighbours on another surface left
// out as in Fog_History_Match) by Fog_Young_Share of the frames already in the history: fully with none, none from
// FOG_YOUNG_FRAMES on. A full history pays nothing (the mean is skipped).
constexpr float FOG_YOUNG_FRAMES = 16.0f;
constexpr int FOG_YOUNG_RADIUS = 3;
constexpr float FOG_YOUNG_FALLOFF = 0.05f;	// tap weight exp(-falloff x (dx^2 + dy^2)), in half-resolution cells

inline float Fog_Young_Share(float frames, float young_frames = FOG_YOUNG_FRAMES)
{
	if (!(young_frames > 0.0f)) {
		return 0.0f;
	}
	const float share = 1.0f - frames / young_frames;
	return share < 0.0f ? 0.0f : (share > 1.0f ? 1.0f : share);
}

inline float Fog_Young_Tap_Weight(int dx, int dy)
{
	return std::exp(-FOG_YOUNG_FALLOFF * float(dx * dx + dy * dy));
}

// The whole history is reused only if it was written last frame and no camera cut (vk_rt_exposure.h Camera_Cut, counted in
// RtCameraCuts) came since. Sky texels match sky texels of any view (Fog_History_Match), so a cut kept the last view's fog
// in the sky: its lamp halos, and its frustum edges as straight lines across the sky (Field night sky after a respawn).
inline bool Fog_History_Reusable(bool valid, unsigned history_frame, unsigned frame, unsigned history_cuts, unsigned cuts)
{
	return valid && history_frame + 1u == frame && history_cuts == cuts;
}

// A history texel is reused only where it saw the same surface: the view depth stored with it and the one this frame's
// pixel had there within FOG_HISTORY_DEPTH_TOLERANCE (relative) + 0.1 m. Sky is stored as a negative depth: sky with sky.
constexpr float FOG_HISTORY_DEPTH_TOLERANCE = 0.05f;

// The history is clipped to this frame's 3 x 3 neighbourhood mean +- FOG_HISTORY_CLIP standard deviations (a flash or a
// light switched on shows within a few frames). Wide: the neighbourhood is noisy itself.
constexpr float FOG_HISTORY_CLIP = 2.0f;

inline bool Fog_History_Match(float stored_depth, float expected_depth)
{
	if (stored_depth < 0.0f || expected_depth < 0.0f) {
		return stored_depth < 0.0f && expected_depth < 0.0f;
	}
	const float difference = stored_depth > expected_depth ? stored_depth - expected_depth : expected_depth - stored_depth;
	return difference <= expected_depth * FOG_HISTORY_DEPTH_TOLERANCE + 0.1f;
}

// The upsample (rt_volumetric.comp apply_fog) compares the view distance of the pixel with those of its 9 half-resolution taps.
// Each tap's distance is its view depth (1 / inv_w, inv_w = row 4 of the inverse view-projection . clip, one dot product) times
// the pixel's own distance per unit view depth: within 2 pixels the ray length barely changes, far under the weight's 5 %
// tolerance, and it saves a full inverse view-projection, a divide and a square root per tap.
inline float Fog_Ray_Scale(float distance, float inv_w)
{
	return distance * inv_w;
}

// A tap's view distance, clamped to the march's max distance; sky (depth 1) is the max distance.
inline float Fog_Tap_Distance(float depth, float inv_w, float ray_scale, float max_distance)
{
	if (depth >= 1.0f) {
		return max_distance;
	}
	const float distance = ray_scale / (inv_w > 1e-9f ? inv_w : 1e-9f);
	return distance < max_distance ? distance : max_distance;
}

} // namespace vkrhi
