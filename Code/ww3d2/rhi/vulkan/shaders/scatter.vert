#version 460

// Ground clutter (RhiEnhancement::GROUND_CLUTTER, vk_scatter.cpp): one instance is a small rock (kind 0, a jittered
// icosahedron, 60 vertices) or a piece of rubble (kind 1, 36 vertices from the 8 corners of a box: a jittered box, a
// wedge or a chipped box, picked from the seed), made here from the instance's seed. Vertices are jittered by their
// number, so the faces that share a corner stay closed; every vertex knows its face's three corners, so the faces are
// flat-shaded. Sizes and shapes are mirrored in vk_scatter_place.h (Scatter_Instance_Scale, Scatter_Corner), whose tests
// hold every chunk within SCATTER_MAX_EXTENT across. The colour (ground picture, for rubble the wall's hue at the
// ground's brightness, times the ground's baked light: Scatter_Instance_Color) comes with the instance. Same Frame as grass.vert.

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec4 in_normal;
layout(location = 2) in vec2 in_uv;			// unused
layout(location = 3) in vec4 in_color;
layout(location = 4) in uvec2 in_random;	// rank in the cell's drawing order, seed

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
	vec4 shape;			// size scale, kind (0 rock, 1 rubble)
	vec4 tint;
};

layout(location = 0) out vec4 out_color;	// w = fog factor
layout(location = 1) out vec3 out_normal;
layout(location = 2) out vec3 out_motion;
layout(location = 3) out float out_height;	// above the ground's plane
layout(location = 4) out vec3 out_to_eye;
layout(location = 5) out vec3 out_view_position;		// sun shadow map (grass.frag, scatter.frag)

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

	// Distance: the last ones of a cell go first (as grass.vert), the rest shrink away before the limit.
	float distance = length(in_position - eye.xyz);
	float keep = distance <= previous.w ? 1.0 : pow(previous.w / distance, 1.2);
	keep *= 1.0 - smoothstep(previous.z * 0.7, previous.z, distance);
	float rank = float(in_random.x) / 65535.0;
	float grow = clamp((keep * 1.15 - rank) / 0.15, 0.0, 1.0);
	if (grow <= 0.0) {
		return;
	}

	uint seed = hash(in_random.y * 2654435761u ^ floatBitsToUint(in_position.x) ^ (floatBitsToUint(in_position.y) * 3u));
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
	vec3 root = in_position - n * scale.z * (box ? 0.25 : 0.35);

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
	out_height = max(dot(point - in_position, n), 0.004);
	out_to_eye = eye.xyz - point;
}
