#version 460

// Traces (vk_traces.cpp): how a mark changes the surface under it, before the light of the frame is worked out.
// The result multiplies the picture (2 x source x destination), so light, shadow and colour of the ground stay.
// Second pass (embers): the glow of a fresh scorch mark, added.
// The first frames of a mark raise the upscalers' reactive mask where it changes the picture, or their history hides it for
// many frames (rhi_trace_fresh.h).
// Fresh holes in metal glint (rhi_metal_glint.h, extra.y = strength): their bare ring is brightened in the multiply.

struct Trace { vec4 start, end, start_side, end_side, start_normal, end_normal, look, state; };
layout(set = 0, binding = 0, std140) uniform Frame
{
	mat4 view;
	mat4 proj;
	vec4 eye;
	vec4 screen;
	vec4 render;
	vec4 fog;
	vec4 sun;
	ivec4 rings[4];
	vec4 reach[4];
	vec4 extra;
};
layout(set = 0, binding = 1, std430) readonly buffer Traces { Trace traces[]; };
layout(set = 0, binding = 2) uniform sampler2D scene_depth;
layout(set = 0, binding = 3) uniform sampler2D atlas;		// 4 x 4 tiles: normal xy, colour factor / 2, cover
layout(set = 0, binding = 4) uniform sampler2D object_motion;
layout(set = 0, binding = 5) uniform sampler2D grass_height;
layout(push_constant) uniform Push { int embers; } pc;

layout(location = 0) flat in int in_trace;
layout(location = 1) flat in vec4 in_start;
layout(location = 2) flat in vec4 in_end;
layout(location = 3) flat in float in_strength;

layout(location = 0) out vec4 out_color;
layout(location = 1) out vec4 out_reactive;		// marks: r and g alone (reactive_mask.glsl)

// Where a pixel's surface is, relative to the eye (world axes).
vec3 surface(ivec2 p)
{
	float d = texelFetch(scene_depth, p, 0).r;
	float q = d * proj[2][3] - proj[2][2];		// d = (z p22 + p32) / (z p23)
	float z = proj[3][2] / (abs(q) < 1e-7 ? (proj[2][3] < 0.0 ? 1e-7 : -1e-7) : q);
	vec2 s = vec2(p) - render.zw;
	vec2 ndc = vec2(2.0 * s.x / render.x - 1.0, 1.0 - 2.0 * s.y / render.y);
	float w = proj[2][3] * z;
	vec3 v = vec3((ndc.x * w - proj[2][0] * z) / proj[0][0], (ndc.y * w - proj[2][1] * z) / proj[1][1], z);
	return v * mat3(view);
}

float hash(vec3 p)
{
	p = fract(p * vec3(0.1031, 0.1030, 0.0973));
	p += dot(p, p.yzx + 33.33);
	return fract((p.x + p.y) * p.z);
}
float noise(vec3 p)
{
	vec3 i = floor(p), f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(mix(hash(i), hash(i + vec3(1,0,0)), f.x), mix(hash(i + vec3(0,1,0)), hash(i + vec3(1,1,0)), f.x), f.y),
		mix(mix(hash(i + vec3(0,0,1)), hash(i + vec3(1,0,1)), f.x), mix(hash(i + vec3(0,1,1)), hash(i + vec3(1,1,1)), f.x), f.y), f.z);
}

// The reactive mask of a new mark (Trace_Is_Fresh, Trace_Fresh_Mask in rhi_trace_fresh.h); factor: 1 = unchanged.
vec4 fresh_mask(vec3 factor, float first)
{
	vec3 change = abs(factor - 1.0);
	float f = extra.z - first < extra.w ? smoothstep(0.02, 0.15, max(change.r, max(change.g, change.b))) : 0.0;
	return vec4(f, f, 0.0, 0.0);
}

// Lasting impact craters (kind 16, rhi_crater.h): the ground's height in half sizes at r (1 = edge of the mark), as
// Crater_Height there.
float crater_height(float r)
{
	if (r >= 1.0) {
		return 0.0;
	}
	float x = min(r / 0.55, 1.0);
	float bowl = -0.15 * (1.0 - x * x) * (1.0 - x * x);
	float d = (r - 0.55) / 0.13;
	float rim = 0.055 / (1.0 + d * d);
	float t = clamp((r - 0.7) / 0.3, 0.0, 1.0);
	return (bowl + rim) * (1.0 - t * t * (3.0 - 2.0 * t));
}

// The crater at q (across, along; half sizes): an uneven outline and lumps of thrown-out earth on and beyond the rim.
float crater_radius(vec2 q, float seed)
{
	float a = atan(q.y, q.x);
	vec2 c = vec2(cos(a), sin(a));
	float wobble = 1.0 + 0.20 * (noise(vec3(c * 1.6, seed * 7.0)) - 0.5) + 0.08 * (noise(vec3(c * 4.5, seed * 7.0 + 3.0)) - 0.5);
	return length(q) / wobble;
}
float crater_ground(vec2 q, float seed, float detail)
{
	float r = crater_radius(q, seed);
	float lumps = (noise(vec3(q * 7.0, seed * 13.0)) - 0.5) * 0.7 + (noise(vec3(q * 19.0, seed * 5.0)) - 0.5) * 0.3 * detail;
	float thrown = smoothstep(0.3, 0.55, r) * (1.0 - smoothstep(0.8, 1.0, r));
	return crater_height(r) + lumps * (0.006 + 0.022 * thrown);
}

void main()
{
	ivec2 pixel = ivec2(gl_FragCoord.xy);
	vec3 p = surface(pixel);
	float distance = length(p);
	float grass = extra.x > 0.5 ? texelFetch(grass_height, pixel, 0).r : 0.0;
	if (screen.w > 0.5 && grass <= 0.0) {
		float moved = texelFetch(object_motion, pixel, 0).a;
		if (moved > 0.6 && moved < 0.9) {
			discard;
		}
	}
	p.z -= max(grass, 0.0);		// blades take the mark of the ground they stand on

	Trace t = traces[in_trace];
	float from_start = dot(in_start.xyz, p) + in_start.w, from_end = dot(in_end.xyz, p) + in_end.w;
	if (from_start < 0.0 || from_end <= 0.0) {
		discard;
	}
	float along = from_start / max(from_start + from_end, 1e-6);
	vec3 normal = normalize(mix(t.start_normal.xyz, t.end_normal.xyz, along));
	vec3 side = mix(t.start_side.xyz, t.end_side.xyz, along);
	vec3 d = p - (mix(t.start.xyz, t.end.xyz, along) - eye.xyz);
	float u = dot(d, side) / (max(dot(side, side), 1e-4) * t.start.w);
	float up = dot(d, normal);
	float thick = t.end.w + distance * 0.002;
	if (abs(u) >= 1.0 || abs(up) >= thick) {
		discard;
	}
	int kind = int(t.look.x + 0.5);
	float strength = in_strength * mix(t.start_normal.w, t.end_normal.w, along) * (1.0 - smoothstep(0.7, 1.0, abs(up) / thick));

	// The surface must face as the mark does: not around a corner, not on the far side of a thin wall.
	vec3 to_eye = -p / max(distance, 1e-4);
	if (grass <= 0.0) {
		vec3 q = surface(pixel);
		vec3 r = surface(pixel + ivec2(1, 0)) - q, l = q - surface(pixel - ivec2(1, 0));
		vec3 b = surface(pixel + ivec2(0, 1)) - q, a = q - surface(pixel - ivec2(0, 1));
		vec3 n = cross(dot(r, r) < dot(l, l) ? r : l, dot(b, b) < dot(a, a) ? b : a);
		float size = length(n);
		if (size > 1e-12) {
			n /= size;
			float facing = dot(n, normal) * (dot(n, to_eye) < 0.0 ? -1.0 : 1.0);
			// Craters only on what lies like the ground under them: not up the foot of a wall.
			// (Crater_Facing_Fade in rhi_crater.h.)
			strength *= mix(kind == 16 ? smoothstep(0.9, 0.985, facing) : smoothstep(0.25, 0.6, facing), 1.0, smoothstep(40.0, 80.0, distance));
		}
	}
	if (kind == 16) {
		// Only the ground it was made on: what rises above its plane (a ramp, a building base) keeps its look
		// (Crater_Plane_Fade in rhi_crater.h).
		float full = 0.055 * t.start.w + 0.04;
		strength *= 1.0 - smoothstep(full, full + 0.12, up);
	}
	if (strength <= 0.003) {
		discard;
	}

	if (kind == 16) {		// crater: no picture, the ground is shaded as if it had the crater's shape
		if (pc.embers != 0) {
			discard;
		}
		float seed = t.state.y;
		vec2 q = vec2(t.look.w > 0.5 ? -u : u, along * 2.0 - 1.0);
		vec3 cworld = p + eye.xyz;
		float pixel_size = distance * screen.z / max(t.start.w, 0.05);		// one pixel in half sizes
		float detail = 1.0 - smoothstep(0.02, 0.06, pixel_size);
		float e = max(0.012, pixel_size);
		float h = crater_ground(q, seed, detail);
		vec2 slope = vec2(crater_ground(q + vec2(e, 0.0), seed, detail) - crater_ground(q - vec2(e, 0.0), seed, detail),
			crater_ground(q + vec2(0.0, e), seed, detail) - crater_ground(q - vec2(0.0, e), seed, detail)) / (2.0 * e);
		float r = crater_radius(q, seed);
		vec3 x = normalize(side) * (t.look.w > 0.5 ? -1.0 : 1.0);
		vec3 y = normalize(t.end.xyz - t.start.xyz);
		vec3 bent = normalize(normal - (x * slope.x + y * slope.y) * 2.2);		// shallow: the light is drawn out a little
		float facing = sun.w > 0.5 ? dot(normal, sun.xyz) : 0.0;
		vec3 light = normalize(mix(vec3(0.35, 0.2, 0.9) + to_eye * 0.3, sun.xyz, smoothstep(0.0, 0.15, facing)));
		const float ambient = 0.25;
		float flat_light = max(dot(normal, light), 0.0) + ambient;
		float relief = clamp((max(dot(bent, light), 0.0) + ambient) / flat_light, 0.25, 2.2);
		// The rim's shadow in the bowl: a few steps toward the light over the crater's shape.
		vec2 toward = vec2(dot(light, x), dot(light, y));
		float rise = dot(light, normal), across = length(toward), shade = 0.0;
		if (across > 0.05) {
			toward /= across;
			for (int i = 1; i <= 6; ++i) {
				float s = 0.07 * float(i);
				float above = crater_ground(q + toward * s, seed, 0.0) - (h + s * rise / across);
				shade = max(shade, smoothstep(0.0, 0.02, above));
			}
		}
		relief *= 1.0 - 0.6 * shade * smoothstep(0.0, 0.1, rise);
		// Churned earth: dark in the bowl, mottled clods over the rim; the colour of the ground beyond.
		float mottle = noise(cworld * 3.1 + seed * 11.0) * 0.6 + noise(cworld * 11.0) * 0.4 * detail;
		float inside = 1.0 - smoothstep(0.45, 0.62, r);
		float clods = smoothstep(0.55, 0.75, noise(cworld * 5.3 + seed * 3.0));
		vec3 earth = mix(vec3(0.66, 0.61, 0.55) + 0.24 * mottle - 0.22 * clods, vec3(0.40, 0.37, 0.34) + 0.16 * mottle, inside);
		earth *= mix(0.72, 1.0, smoothstep(0.0, 0.5, r));		// deeper is darker
		float crest = (r - 0.55) / 0.07;
		earth *= 1.0 + 0.22 * exp(-crest * crest);		// fresh earth on the crest of the rim
		float cover = 1.0 - smoothstep(0.78, 1.0, r);
		vec3 crater = mix(vec3(1.0), earth, cover) * mix(1.0, relief, 1.0 - smoothstep(0.92, 1.0, r));
		if (grass > 0.0) {
			crater = mix(crater, vec3(1.0), 0.25);
		}
		float cclear = 1.0;
		float cdepth = fog.w >= 4.0 ? distance : abs((mat3(view) * p).z);
		int cmode = int(fog.w + 0.5) & 3;
		if (cmode == 3) cclear = (fog.y - cdepth) / max(fog.y - fog.x, 1e-6);
		else if (cmode == 1) cclear = exp(-fog.z * cdepth);
		else if (cmode == 2) cclear = exp(-(fog.z * cdepth) * (fog.z * cdepth));
		cclear = clamp(cclear, 0.0, 1.0);
		out_color = vec4(clamp(mix(vec3(1.0), crater, strength * cclear), 0.0, 2.0) * 0.5, 1.0);
		out_reactive = fresh_mask(out_color.rgb * 2.0, t.state.z);
		return;
	}

	// The tile: tracks repeat in the middle half of theirs.
	bool strip = kind <= 1 || kind == 15;
	float v = mix(t.start_side.w, t.end_side.w, along);
	vec2 uv = vec2((t.look.w > 0.5 ? -u : u) * 0.5 + 0.5, strip ? 0.25 + 0.5 * fract(v) : 1.0 - along);
	float texels = distance * screen.z / (2.0 * t.start.w / 256.0);
	float lod = clamp(log2(max(texels / sqrt(max(abs(dot(normal, to_eye)), 0.06)), 1e-3)) - 0.6, 0.0, 5.0);
	float inset = 0.5 * exp2(lod) / 256.0;
	uv = (clamp(uv, vec2(inset), vec2(1.0 - inset)) + vec2(kind & 3, kind >> 2)) * 0.25;
	vec4 m = textureLod(atlas, uv, lod);
	vec2 bend = (m.xy * 2.0 - 1.0) * 1.0;
	if (abs(bend.x) < 0.008) bend.x = 0.0;
	if (abs(bend.y) < 0.008) bend.y = 0.0;
	float cover = m.w;
	vec3 factor = vec3(m.z * 2.0);
	vec3 world = p + eye.xyz;

	float clear = 1.0;
	float depth = fog.w >= 4.0 ? distance : abs((mat3(view) * p).z);
	int mode = int(fog.w + 0.5) & 3;
	if (mode == 3) clear = (fog.y - depth) / max(fog.y - fog.x, 1e-6);
	else if (mode == 1) clear = exp(-fog.z * depth);
	else if (mode == 2) clear = exp(-(fog.z * depth) * (fog.z * depth));
	clear = clamp(clear, 0.0, 1.0);

	float fine = 0.5;
	if (kind == 3 || kind == 4) {		// large: finer soot and ash than its tile has
		fine = mix(noise(world * 23.0) * 0.6 + noise(world * 61.0) * 0.4, 0.5, smoothstep(0.01, 0.05, distance * screen.z));
		factor *= 0.84 + 0.32 * fine;
		// Singed: the pale outer zone of the picture turns brown.
		float f = m.z * 2.0;
		float singe = smoothstep(0.70, 0.80, f) * (1.0 - smoothstep(0.90, 0.98, f)) * (1.0 - smoothstep(0.55, 0.8, cover));
		factor *= mix(vec3(1.0), vec3(1.0, 0.86, 0.70), singe);
	}
	if (kind == 12 || kind == 13) {		// small pits are lost in the distance
		strength *= 1.0 - smoothstep(12.0, 30.0, distance);
	}
	if (kind <= 1) {		// the ground gives way here more, there less
		float give = mix(noise(world * 2.3) * 0.5 + noise(world * 11.0) * 0.5, 0.5, smoothstep(0.02, 0.10, distance * screen.z));
		strength *= 0.45 + 0.75 * smoothstep(0.15, 0.75, give);
		factor *= 0.94 + 0.12 * noise(world * 45.0);
	}
	if (pc.embers != 0) {
		float age = eye.w - t.state.x;
		float spots = noise(world * 14.0 + 3.1) * 0.55 + noise(world * 37.0) * 0.45;
		float cool = age / 16.0;
		float scatter = hash(floor(world * 6.0) + t.state.y * 17.0);		// here and there, not only in the middle
		float glow = smoothstep(0.66 + 0.20 * cool, 0.80 + 0.16 * cool, spots) * smoothstep(kind == 4 ? 0.75 : 0.35, kind == 4 ? 0.95 : 0.7, cover) * step(0.55, scatter) * 0.75;
		glow *= (1.0 - cool) * (0.75 + 0.25 * sin(eye.w * (3.0 + 5.0 * hash(floor(world * 9.0))) + 40.0 * spots));
		glow = clamp(glow * strength * clear, 0.0, 1.0);
		if (glow < 0.004) {
			discard;
		}
		out_color = vec4(mix(vec3(0.55, 0.06, 0.005), vec3(1.0, 0.42, 0.08), glow) * glow, 0.0);
		out_reactive = vec4(glow * 0.9);
		return;
	}

	// Pressed or burnt ground takes a little of its own colour.
	int ground = int(t.look.y + 0.5);
	if (kind == 12 || kind == 13) {		// in the ground's own colour: mud and gravel a little darker, snow bluish
		factor = pow(factor, vec3(ground == 3 || ground == 0 ? 1.4 : 1.0));
		if (ground == 5) {
			factor *= vec3(0.94, 0.99, 1.07);
		}
	} else if (kind <= 2) {
		vec3 tint = ground == 1 ? vec3(1.02, 0.97, 0.90) : ground == 5 ? vec3(0.93, 1.0, 1.08) : ground == 4 ? vec3(1.05, 0.92, 0.80) : vec3(1.0, 0.96, 0.91);
		factor = mix(pow(factor, vec3(ground == 1 ? 1.35 : 1.0)), vec3(1.0), ground == 5 ? 0.30 : 0.0) * tint;
	}
	vec3 result = mix(vec3(1.0), factor, cover);
	float top = 2.0;		// the multiply's top

	// Relief: the light on the bent surface against that on the flat one.
	if (grass <= 0.0) {
		vec3 x = normalize(side) * (t.look.w > 0.5 ? -1.0 : 1.0);
		vec3 y = normalize(t.end.xyz - t.start.xyz);
		vec3 bent = normalize(normal + (x * bend.x + y * bend.y) * 1.2);
		float facing = sun.w > 0.5 ? dot(normal, sun.xyz) : 0.0;
		// Without the sun: light from above and a little from the eye.
		vec3 light = normalize(mix(vec3(0.25, 0.15, 0.95) + to_eye * 0.35, sun.xyz, smoothstep(0.0, 0.15, facing)));
		const float ambient = 0.30;
		float flat_light = max(dot(normal, light), 0.0) + ambient, bent_light = max(dot(bent, light), 0.0) + ambient;
		result *= clamp(bent_light / flat_light, 0.45, 1.7);
		// Fresh holes in metal: the bare metal torn free of paint catches the light (rhi_metal_glint.h, which this
		// mirrors). Scratches break the highlight into streaks; in a shadow the multiply has nothing to brighten.
		if ((kind == 8 || kind == 9) && extra.y > 0.0) {
			float fresh = 1.0 - smoothstep(40.0, 150.0, eye.w - t.state.x);
			float bare = smoothstep(0.50, 0.64, m.z) * clamp(cover, 0.0, 1.0);
			if (fresh * bare > 0.0) {
				vec3 h = normalize(light + to_eye);
				float lit = smoothstep(0.0, 0.2, dot(normal, light));
				float scratches = 0.55 + 0.9 * noise(world * vec3(140.0, 140.0, 140.0) + t.state.y * 31.0);
				float glint = 0.55 * (0.4 + 0.6 * lit) + 3.0 * lit * pow(max(dot(bent, h), 0.0), 28.0) * scratches;
				result *= 1.0 + extra.y * bare * fresh * glint;
				top = 4.0;
			}
		}
	} else {
		result = mix(result, vec3(1.0), 0.25);
	}
	out_color = vec4(clamp(mix(vec3(1.0), result, strength * clear), 0.0, top) * 0.5, 1.0);
	out_reactive = fresh_mask(out_color.rgb * 2.0, t.state.z);
}
