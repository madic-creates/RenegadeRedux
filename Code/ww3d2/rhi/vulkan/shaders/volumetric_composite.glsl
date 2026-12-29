#ifndef VOLUMETRIC_COMPOSITE_GLSL
#define VOLUMETRIC_COMPOSITE_GLSL
// The volumetric fog's resolve (history) and upsample + composite runs, shared by rt_volumetric.comp (RT) and shadow_fog.comp
// (shadow maps, no ray queries). The includer declares the push constants pc (inverse_vp, eye, render, params as in
// rt_volumetric.comp), the bindings scene_depth, scene_color, half_fog and result, and the constants HAZE_SHARE,
// HISTORY_ALPHA, HISTORY_CLIP and YOUNG_FRAMES (0: no young blend).

// vk_volumetric_quality.h FOG_YOUNG_RADIUS and FOG_YOUNG_FALLOFF.
const int YOUNG_RADIUS = 3;
const float YOUNG_FALLOFF = 0.05;

// Second run: the half resolution fog between the nearest samples, those at another depth left out.
void apply_fog(ivec2 p)
{
	vec4 color = texelFetch(scene_color, p, 0);
	float max_distance = pc.params.w;
	float depth = texelFetch(scene_depth, p, 0).r;
	// The taps' view distances from their view depths (one dot product each) x this pixel's distance per unit view depth
	// (vk_volumetric_quality.h Fog_Tap_Distance; sky: along the ray at depth 0.5).
	vec4 row_w = vec4(pc.inverse_vp[0][3], pc.inverse_vp[1][3], pc.inverse_vp[2][3], pc.inverse_vp[3][3]);
	vec2 to_clip = vec2(2.0 / pc.render.x, -2.0 / pc.render.y);
	vec2 clip_base = vec2(-1.0, 1.0) - pc.render.zw * to_clip;
	vec4 clip = vec4(clip_base + vec2(p) * to_clip, depth >= 1.0 ? 0.5 : depth, 1.0);
	vec4 h = pc.inverse_vp * clip;
	float distance = length(h.xyz / h.w - pc.eye.xyz);
	float ray_scale = distance * h.w;
	float here = depth >= 1.0 ? max_distance : min(distance, max_distance);
	ivec2 last = (ivec2(pc.render.xy) - 1) / 2;
	vec2 at = vec2(p) * 0.5;
	ivec2 base = ivec2(floor(at + 0.5));
	vec4 sum = vec4(0.0);
	float total = 0.0;
	// (a soft 3 x 3 filter: it also averages the noise of the shared shadow rays)
	for (int k = 0; k < 9; ++k) {
		ivec2 q = clamp(base + ivec2(k % 3 - 1, k / 3 - 1), ivec2(0), last);
		float d = texelFetch(scene_depth, q * 2, 0).r;
		float inv_w = dot(row_w, vec4(clip_base + vec2(q * 2) * to_clip, d, 1.0));
		float there = d >= 1.0 ? max_distance : min(ray_scale / max(inv_w, 1e-9), max_distance);
		vec2 off = vec2(q) - at;
		float w = exp(-dot(off, off) * 0.9);
		w *= exp(-abs(there - here) / (here * 0.05 + 0.1)) + 1e-4;
		sum += texelFetch(half_fog, q, 0) * w;
		total += w;
	}
	vec4 medium = sum / total;
	// Ambient in-scatter: the level's fog colour, the colour its FFP fog fades to. A thick medium so
	// converges on what the game shows in its own fog instead of darkening the scene; the sun and the
	// lamps add shafts and halos on top (scaled by strength).
	// Without fog (black or no fog colour) the haze takes the pixel's own colour: it only adds light.
	vec3 fog = unpackUnorm4x8(floatBitsToUint(pc.params.z)).zyx;
	vec3 ambient_light = dot(fog, vec3(0.299, 0.587, 0.114)) > 0.02 ? fog : color.rgb;
	// The FFP fog already fades the distance, so only HAZE_SHARE of the ambient haze is added; the part of the scene
	// the medium takes away and the haze does not replace is kept (no darkening).
	float veiled = 1.0 - medium.a;
	imageStore(result, p, vec4(color.rgb * (1.0 - veiled * HAZE_SHARE) + medium.rgb + ambient_light * (veiled * HAZE_SHARE), color.a));
}

// Same as vk_volumetric_quality.h Fog_History_Match: the history texel saw the same surface (view depths), sky with sky.
bool history_match(float stored, float expected)
{
	if (stored < 0.0 || expected < 0.0) {
		return stored < 0.0 && expected < 0.0;
	}
	return abs(stored - expected) <= expected * 0.05 + 0.1;
}

// Resolve: this frame's march (half_fog) blended into last frame's history (scene_color, same layout as result): per
// cell the left half rgb in-scatter, a transmittance; the right half r view depth (sky -1), g frames averaged.
void resolve_fog(ivec2 cell, bool history)
{
	ivec2 cells = (ivec2(pc.render.xy) + 1) / 2;
	if (cell.x >= cells.x || cell.y >= cells.y) {
		return;
	}
	vec4 current = texelFetch(half_fog, cell, 0);
	// This frame's 3 x 3 neighbourhood: mean and standard deviation, to clip the history (flashes, lights turned on).
	vec4 m1 = vec4(0.0), m2 = vec4(0.0);
	for (int k = 0; k < 9; ++k) {
		vec4 c = texelFetch(half_fog, clamp(cell + ivec2(k % 3 - 1, k / 3 - 1), ivec2(0), cells - 1), 0);
		m1 += c;
		m2 += c * c;
	}
	m1 /= 9.0;
	vec4 sigma = sqrt(max(m2 / 9.0 - m1 * m1, vec4(0.0)));
	// The cell's surface (the march's pixel) in clip space, its view depth.
	ivec2 p = cell * 2;
	float depth = texelFetch(scene_depth, p, 0).r;
	vec2 screen = vec2(p) - pc.render.zw;
	vec4 clip = vec4(2.0 * screen.x / pc.render.x - 1.0, 1.0 - 2.0 * screen.y / pc.render.y, min(depth, 1.0), 1.0);
	bool sky = depth >= 1.0;
	float view_depth = sky ? -1.0 : 1.0 / max(dot(pc.params, clip), 1e-9);
	vec4 old = vec4(0.0);
	float frames = 0.0;
	bool reused = false;
	vec4 previous = pc.inverse_vp * clip;	// last frame's clip position / this frame's view depth
	if (history && previous.w > 1e-9) {
		vec2 ndc = previous.xy / previous.w;
		// Last frame's cell coordinates (its march sampled pixel 2 x cell; this frame's jitter put back, last frame's unknown).
		vec2 at = (vec2((ndc.x + 1.0) * 0.5, (1.0 - ndc.y) * 0.5) * pc.render.xy + pc.render.zw) * 0.5;
		float expected = sky ? -1.0 : previous.w * view_depth;
		ivec2 base = ivec2(floor(at));
		vec2 f = at - vec2(base);
		vec4 sum = vec4(0.0);
		float frame_sum = 0.0, total = 0.0;
		for (int k = 0; k < 4; ++k) {
			ivec2 o = ivec2(k & 1, k >> 1);
			ivec2 q = base + o;
			if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, cells))) {
				continue;
			}
			vec4 info = texelFetch(scene_color, q + ivec2(cells.x, 0), 0);
			if (!history_match(info.r, expected)) {
				continue;
			}
			float w = (o.x == 1 ? f.x : 1.0 - f.x) * (o.y == 1 ? f.y : 1.0 - f.y);
			sum += texelFetch(scene_color, q, 0) * w;
			frame_sum += info.g * w;
			total += w;
		}
		if (total > 0.01) {
			old = clamp(sum / total, m1 - sigma * HISTORY_CLIP, m1 + sigma * HISTORY_CLIP);
			frames = frame_sum / total;
			reused = true;
		}
	}
	// A young history: this frame's march towards the depth-aware mean of its neighbours (vk_volumetric_quality.h
	// Fog_Young_Share, Fog_Young_Tap_Weight; neighbours on another surface left out as in the reprojection).
	float young = YOUNG_FRAMES > 0.0 ? clamp(1.0 - frames / YOUNG_FRAMES, 0.0, 1.0) : 0.0;
	if (young > 0.0) {
		vec4 spatial = vec4(0.0);
		float spatial_total = 0.0;
		for (int dy = -YOUNG_RADIUS; dy <= YOUNG_RADIUS; ++dy) {
			for (int dx = -YOUNG_RADIUS; dx <= YOUNG_RADIUS; ++dx) {
				ivec2 q = cell + ivec2(dx, dy);
				if (any(lessThan(q, ivec2(0))) || any(greaterThanEqual(q, cells))) {
					continue;
				}
				float q_depth = texelFetch(scene_depth, q * 2, 0).r;
				vec2 q_screen = vec2(q * 2) - pc.render.zw;
				vec4 q_clip = vec4(2.0 * q_screen.x / pc.render.x - 1.0, 1.0 - 2.0 * q_screen.y / pc.render.y, min(q_depth, 1.0), 1.0);
				float q_view = q_depth >= 1.0 ? -1.0 : 1.0 / max(dot(pc.params, q_clip), 1e-9);
				if (!history_match(q_view, view_depth)) {
					continue;
				}
				float w = exp(-YOUNG_FALLOFF * float(dx * dx + dy * dy));
				spatial += texelFetch(half_fog, q, 0) * w;
				spatial_total += w;
			}
		}
		current = mix(current, spatial / spatial_total, young);	// the centre always matches itself: total >= 1
	}
	vec4 result_fog = reused ? mix(old, current, max(HISTORY_ALPHA, 1.0 / (frames + 1.0))) : current;	// Fog_History_Weight
	frames = min(frames + 1.0, 1.0 / HISTORY_ALPHA);
	imageStore(result, cell, result_fog);
	imageStore(result, cell + ivec2(cells.x, 0), vec4(view_depth, frames, 0.0, 1.0));
}

#endif
