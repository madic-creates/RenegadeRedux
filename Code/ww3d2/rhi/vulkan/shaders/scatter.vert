#version 460
#extension GL_GOOGLE_include_directive : require

// Ground clutter (RhiEnhancement::GROUND_CLUTTER, vk_scatter.cpp): one instance is a small rock (kind 0, a jittered
// icosahedron, 60 vertices) or a piece of rubble (kind 1, 36 vertices from the 8 corners of a box: a jittered box, a
// wedge or a chipped box, picked from the seed), made here from the instance's seed. Vertices are jittered by their
// number, so the faces that share a corner stay closed; every vertex knows its face's three corners, so the faces are
// flat-shaded. Sizes and shapes are mirrored in vk_scatter_place.h (Scatter_Instance_Scale, Scatter_Corner), whose tests
// hold every chunk within SCATTER_MAX_EXTENT across. The colour (ground picture, for rubble the wall's hue at the
// ground's brightness, times the ground's baked light: Scatter_Instance_Color) comes with the instance. Same Frame as grass.vert.
//
// Chip detail (td-d21756, vk_scatter_place.h): the instance names a tile of the detail atlas (normal w) and the ground's
// uv per metre (high byte of the seed); each face takes the grain of the rock it lies on, laid along the face from the
// instance's ground uv, and scatter.frag multiplies by it. shape.w = 0: no atlas yet, plain.
// Contact shadow (shape.z = 1, scatter_shadow.frag): 24 vertices, a flat spot of 8 triangles on the ground under the
// chip, pushed away from the sun by its height (Scatter_Contact_Shift).
// On displaced rock (td-3972f5, vk_displace.h Displace_Place_At): the instance carries the rock's smooth normal and reach at
// its place (in_rock, zero off rock), and the chip and its shadow move out along that normal by the relief there, as
// ffp_disp.tese moves the rock (same map, function and mip: rock_relief.glsl; Displace_Lift), so the rock does not bury them.

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec4 in_normal;
layout(location = 2) in vec2 in_uv;			// unused
layout(location = 3) in vec4 in_color;
layout(location = 4) in uvec2 in_random;	// rank in the cell's drawing order, seed
layout(location = 5) in vec4 in_rock;		// smooth normal of the rock under it, w its reach over MAX_ROCK_HEIGHT (0: no rock)

layout(set = 0, binding = 0, std140) uniform Frame
{
	mat4 view;			// D3D layout
	mat4 proj;
	vec4 eye;			// w = time
	vec4 previous;		// x = last frame's time, y = motion wanted, z = distance limit, w = full density distance
	vec4 screen;		// NDC offset, height of a pixel at 1 m
	vec4 fog_color;
	vec4 fog;			// start, end, density, mode (+ 4 by range)
	vec4 sun;			// towards the sun, w = 1 valid
};

layout(push_constant) uniform Push
{
	vec4 shape;			// size scale, kind (0 rock, 1 rubble), 1 = contact shadow, 1 = detail atlas bound
	vec4 tint;
	vec4 rock;			// displacement height (metres, 0 = not displaced), near share, far cut-off, pixels per segment (Scatter_Draw)
};

layout(set = 0, binding = 6) uniform sampler2D rock_relief;		// vk_rockmap.cpp, as ffp_disp.tese
#define ROCK_RELIEF_MAP rock_relief
#include "rock_relief.glsl"
const float MAX_ROCK_HEIGHT = 1.0;		// vk_displace.h DISPLACE_HEIGHT_MAX_CM (Displace_Pack_Place)

layout(location = 0) out vec4 out_color;	// w = fog factor
layout(location = 1) out vec3 out_normal;
layout(location = 2) out vec3 out_motion;
layout(location = 3) out float out_height;	// above the ground's plane
layout(location = 4) out vec3 out_to_eye;
layout(location = 5) out vec3 out_view_position;		// sun shadow map (grass.frag, scatter.frag)
layout(location = 6) out vec2 out_detail_uv;			// in the picture (scatter.frag); contact shadow: on the spot, -1..1
layout(location = 7) flat out int out_tile;				// detail atlas tile, -1 none
layout(location = 8) out float out_detail;				// how much of the detail shows (fades where texels get smaller than pixels)
layout(location = 9) out vec3 out_ground_normal;		// the ground's, whose sun is already in the colour (scatter.frag)

const float G = 1.618034;
const vec3 ICO[12] = vec3[12](
	vec3(-1.0, G, 0.0), vec3(1.0, G, 0.0), vec3(-1.0, -G, 0.0), vec3(1.0, -G, 0.0),
	vec3(0.0, -1.0, G), vec3(0.0, 1.0, G), vec3(0.0, -1.0, -G), vec3(0.0, 1.0, -G),
	vec3(G, 0.0, -1.0), vec3(G, 0.0, 1.0), vec3(-G, 0.0, -1.0), vec3(-G, 0.0, 1.0));
const uint ICO_FACES[60] = uint[60](
	0u, 11u, 5u, 0u, 5u, 1u, 0u, 1u, 7u, 0u, 7u, 10u, 0u, 10u, 11u,
	1u, 5u, 9u, 5u, 11u, 4u, 11u, 10u, 2u, 10u, 7u, 6u, 7u, 1u, 8u,
	3u, 9u, 4u, 3u, 4u, 2u, 3u, 2u, 6u, 3u, 6u, 8u, 3u, 8u, 9u,
	4u, 9u, 5u, 2u, 4u, 11u, 6u, 2u, 10u, 8u, 6u, 7u, 9u, 8u, 1u);
const uint BOX_FACES[36] = uint[36](
	0u, 1u, 3u, 0u, 3u, 2u, 4u, 6u, 7u, 4u, 7u, 5u, 0u, 4u, 5u, 0u, 5u, 1u,
	2u, 3u, 7u, 2u, 7u, 6u, 0u, 2u, 6u, 0u, 6u, 4u, 1u, 5u, 7u, 1u, 7u, 3u);

uint hash(uint x)
{
	x ^= x >> 16;
	x *= 0x7feb352du;
	x ^= x >> 15;
	x *= 0x846ca68bu;
	x ^= x >> 16;
	return x;
}

float h01(uint x)
{
	return float(hash(x) >> 8) * (1.0 / 16777216.0);
}

// vk_scatter_place.h: SCATTER_MAX_EXTENT, SCATTER_ROCK_MIN_EXTENT, SCATTER_RUBBLE_MIN_EXTENT, SCATTER_BOX_CORNER,
// SCATTER_ROCK_RADIUS.
const float MAX_EXTENT = 0.25;
const float ROCK_MIN_EXTENT = 0.08;
const float RUBBLE_MIN_EXTENT = 0.10;
const float BOX_CORNER = 1.35;
const float ROCK_RADIUS = 1.25;
const float CONTACT_MAX_SHIFT = 0.6;		// SCATTER_CONTACT_MAX_SHIFT
const float DETAIL_SIZE = 256.0;			// SCATTER_DETAIL_SIZE
// At least this many texels per metre on a chip: ground pictures repeat every several metres, so at the ground's own
// scale a 25 cm chip spans one or two texels of its tile, a smooth blob. Finer, it shows the rock's grain.
const float DETAIL_MIN_TEXELS_PER_METRE = 128.0;

// A corner of the shape in its own space (about -1..1), jittered by the seed and its number (Scatter_Corner).
vec3 corner(uint v, uint seed, bool box, uint rubble)
{
	uint key = seed * 92821u + v * 131u;
	if (box) {
		vec3 p = vec3((v & 1u) != 0u ? 1.0 : -1.0, (v & 2u) != 0u ? 1.0 : -1.0, (v & 4u) != 0u ? 1.0 : -1.0);
		if (rubble == 1u && (v & 4u) != 0u) {
			p.x = 0.0;		// wedge: the top edge is a ridge
		}
		p += (vec3(h01(key + 1u), h01(key + 2u), h01(key + 3u)) - 0.5) * 0.7;
		if (rubble == 2u && v == (hash(seed + 43u) & 7u)) {
			p *= 0.3;		// chipped: one corner pushed in towards the middle
		}
		return p;
	}
	return normalize(ICO[v]) * (0.70 + 0.55 * h01(key + 1u));
}

void main()
{
	const bool box = shape.y > 0.5;
	const uint face = uint(gl_VertexIndex) / 3u;
	const uint k = uint(gl_VertexIndex) % 3u;

	gl_Position = vec4(2.0, 2.0, 2.0, 1.0);		// nothing: outside the view
	out_color = vec4(0.0);
	out_normal = vec3(0.0, 0.0, 1.0);
	out_motion = vec3(0.0);
	out_height = 0.0;
	out_to_eye = vec3(0.0, 0.0, 1.0);
	out_view_position = vec3(0.0);
	out_detail_uv = vec2(0.0);
	out_tile = -1;
	out_detail = 0.0;
	out_ground_normal = vec3(0.0, 0.0, 1.0);
	const bool contact = shape.z > 0.5;
	if (contact && face >= 8u) {
		return;
	}

	// Distance: the last ones of a cell go first (as grass.vert), the rest shrink away before the limit.
	float distance = length(in_position - eye.xyz);
	float keep = distance <= previous.w ? 1.0 : pow(previous.w / distance, 1.2);
	keep *= 1.0 - smoothstep(previous.z * 0.7, previous.z, distance);
	float rank = float(in_random.x) / 65535.0;
	float grow = clamp((keep * 1.15 - rank) / 0.15, 0.0, 1.0);
	if (grow <= 0.0) {
		return;
	}

	// Out with the displaced rock under it (vk_displace.h Displace_Lift; ffp_disp.tese).
	vec3 ground = in_position;
	if (rock.x > 0.0 && in_rock.w > 0.0 && dot(in_rock.xyz, in_rock.xyz) > 1e-4) {
		vec3 rock_normal = normalize(in_rock.xyz);
		float reach = min(min(in_rock.w * MAX_ROCK_HEIGHT, rock.x), distance * rock.y);
		float fade = 1.0 - smoothstep(rock.z * 0.55, rock.z * 0.9, distance);
		float slope = 1.0 - smoothstep(0.55, 0.8, abs(rock_normal.z));
		float most = reach * fade * slope;
		if (most > 0.0) {
			// The segment the rock is tessellated into here (screen.z: a pixel's height at 1 m), so the same mip.
			float lod = Rock_Relief_Lod(distance * rock.w * screen.z);
			ground += rock_normal * (Rock_Relief_Height(in_position, rock_normal, lod) * most);
		}
	}

	uint seed = hash((in_random.y & 0xFFu) * 2654435761u ^ floatBitsToUint(in_position.x) ^ (floatBitsToUint(in_position.y) * 3u));
	uint rubble = hash(seed + 41u) % 3u;		// SCATTER_RUBBLE_SHAPES
	// Scatter_Instance_Scale: the aspect from the seed, sized so the bound of its extent is between the kind's smallest and
	// MAX_EXTENT, mostly near the cap and now and then a smaller one.
	float r = h01(seed);
	vec3 scale = vec3(0.8 + 0.4 * h01(seed + 11u), 0.6 + 0.4 * h01(seed + 12u), box ? 0.60 + 0.50 * h01(seed + 13u) : 0.45 + 0.35 * h01(seed + 13u));
	float bound = box ? 2.0 * BOX_CORNER * length(scale) : 2.0 * ROCK_RADIUS * max(scale.x, max(scale.y, scale.z));
	float low = box ? RUBBLE_MIN_EXTENT : ROCK_MIN_EXTENT;
	scale *= shape.x * (MAX_EXTENT - (MAX_EXTENT - low) * r * r) / bound * grow;

	// Frame on the ground: up along its normal, a random turn about it, rubble tilted a little.
	vec3 n = normalize(in_normal.xyz);
	if (n.z < 0.0) {
		n = -n;
	}
	vec3 t = normalize(abs(n.x) < 0.9 ? cross(n, vec3(1.0, 0.0, 0.0)) : cross(n, vec3(0.0, 1.0, 0.0)));
	vec3 b = cross(n, t);
	float yaw = h01(seed + 21u) * 6.2831853;
	vec3 x_axis = t * cos(yaw) + b * sin(yaw);
	vec3 y_axis = cross(n, x_axis);
	vec3 up = n;
	if (box) {
		float tilt = (h01(seed + 22u) - 0.5) * 0.9;
		up = normalize(n * cos(tilt) + x_axis * sin(tilt));
		x_axis = normalize(cross(y_axis, up));
	}
	// Bedded: about a third under the ground.
	vec3 root = ground - n * scale.z * (box ? 0.25 : 0.35);

	if (contact) {
		// The spot: as wide as the chip and a bit, on the ground's plane, a centimetre up and a little towards the eye.
		float radius = max(scale.x, scale.y) * (box ? BOX_CORNER : 1.0) * 1.35;
		float top = scale.z * (box ? BOX_CORNER - 0.25 : 1.0 - 0.35);
		vec2 shift = vec2(0.0);
		if (sun.w > 0.5 && sun.z > 0.05) {
			shift = -sun.xy / sun.z * top;
			float length_shift = length(shift);
			float limit = radius * CONTACT_MAX_SHIFT;
			if (length_shift > limit) {
				shift *= limit / length_shift;
			}
		}
		vec3 middle = ground + vec3(shift, 0.0);
		middle -= n * dot(middle - ground, n);		// back onto the ground's plane
		float angle = (float(face) + (k == 1u ? 0.0 : 1.0)) * (6.2831853 / 8.0);
		vec2 local = k == 0u ? vec2(0.0) : vec2(cos(angle), sin(angle));
		vec3 point = middle + (t * local.x + b * local.y) * radius + n * 0.01;
		point += normalize(eye.xyz - point) * 0.03;
		vec3 view_position = (view * vec4(point, 1.0)).xyz;
		float d = fog.w >= 4.0 ? length(view_position) : abs(view_position.z);
		int mode = int(fog.w + 0.5) & 3;
		float clear = 1.0;
		if (mode == 3) {
			clear = (fog.y - d) / max(fog.y - fog.x, 1e-6);
		} else if (mode == 1) {
			clear = exp(-fog.z * d);
		} else if (mode == 2) {
			clear = exp(-(fog.z * d) * (fog.z * d));
		}
		gl_Position = proj * vec4(view_position, 1.0);
		gl_Position.xy += screen.xy * gl_Position.w;
		out_color = vec4(0.0, 0.0, 0.0, clamp(clear, 0.0, 1.0));
		out_detail_uv = local;
		return;
	}

	vec3 corners[3];
	uint ids[3];
	for (uint c = 0u; c < 3u; ++c) {
		ids[c] = box ? BOX_FACES[face * 3u + c] : ICO_FACES[face * 3u + c];
		vec3 l = corner(ids[c], seed, box, rubble) * scale;
		corners[c] = root + x_axis * l.x + y_axis * l.y + up * l.z;
	}
	vec3 face_normal = normalize(cross(corners[1] - corners[0], corners[2] - corners[0]) + vec3(0.0, 0.0, 1e-7));
	vec3 middle = (corners[0] + corners[1] + corners[2]) / 3.0;
	if (dot(face_normal, middle - root) < 0.0) {
		face_normal = -face_normal;
	}
	vec3 point = corners[k];

	// Colour: each one a little lighter or darker; rubble a little greyer than the picture it fell from.
	vec3 base = in_color.rgb * (0.85 + 0.35 * h01(seed + 31u));
	if (box) {
		base = mix(base, vec3(dot(base, vec3(0.333))), 0.25);
	}

	vec3 view_position = (view * vec4(point, 1.0)).xyz;
	float d = fog.w >= 4.0 ? length(view_position) : abs(view_position.z);
	int mode = int(fog.w + 0.5) & 3;
	float clear = 1.0;
	if (mode == 3) {
		clear = (fog.y - d) / max(fog.y - fog.x, 1e-6);
	} else if (mode == 1) {
		clear = exp(-fog.z * d);
	} else if (mode == 2) {
		clear = exp(-(fog.z * d) * (fog.z * d));
	}

	gl_Position = proj * vec4(view_position, 1.0);
	out_view_position = view_position;
	gl_Position.xy += screen.xy * gl_Position.w;
	out_color = vec4(base, clamp(clear, 0.0, 1.0));
	out_normal = face_normal;
	out_height = max(dot(point - ground, n), 0.004);
	out_to_eye = eye.xyz - point;
	out_ground_normal = n;

	// Detail: the rock's grain laid along the face, from the ground's uv where the chip lies.
	float uv_scale = (in_random.y >> 8) == 0u ? 0.0 : exp2((float(in_random.y >> 8) - 128.0) / 16.0);		// Scatter_Unpack_Uv_Scale
	int tile = int(round(in_normal.w * 127.0));
	if (shape.w > 0.5 && uv_scale > 0.0 && tile >= 0) {
		vec3 fa = normalize(cross(face_normal, abs(face_normal.z) < 0.9 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0)));
		vec3 fb = cross(face_normal, fa);
		vec3 offset = point - root;
		uv_scale = max(uv_scale, DETAIL_MIN_TEXELS_PER_METRE / DETAIL_SIZE);
		out_detail_uv = in_uv + uv_scale * vec2(dot(offset, fa), dot(offset, fb));
		out_tile = tile;
		// Texels per pixel at this distance (screen.z: a pixel's height at 1 m): the grain fades out before it shimmers.
		float texels = uv_scale * DETAIL_SIZE * screen.z * abs(view_position.z);
		out_detail = 1.0 - smoothstep(1.5, 4.0, texels);
	}
}
