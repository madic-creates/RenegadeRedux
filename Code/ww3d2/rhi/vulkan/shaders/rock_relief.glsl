// The rock relief height at a world place (rock.glsl Rock_Surface, without parallax and without the per-draw bedding):
// ffp_disp.tese displaces rock by it, scatter.vert lifts the ground clutter on that rock by it (td-3972f5), so both meet.
// The includer declares the relief map's sampler and defines ROCK_RELIEF_MAP as its name.

const float ROCK_TILE = 11.0;			// rock.glsl
const float ROCK_TEXELS = 2048.0;

// (ffp.frag)
float Hash_2(vec2 p)
{
	p = fract(p * vec2(0.1031, 0.1030));
	p += dot(p, p.yx + 33.33);
	return fract((p.x + p.y) * p.x);
}

float Value_Noise(vec2 p)
{
	vec2 c = floor(p), f = fract(p);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(Hash_2(c), Hash_2(c + vec2(1.0, 0.0)), f.x), mix(Hash_2(c + vec2(0.0, 1.0)), Hash_2(c + vec2(1.0, 1.0)), f.x), f.y);
}

float Relief(vec2 p, vec2 shift_a, vec2 shift_b, float mixed, float bedded, float lod)
{
	vec2 a = textureLod(ROCK_RELIEF_MAP, p / ROCK_TILE + shift_a, lod).rg;
	if (mixed > 0.001) {
		a = mix(a, textureLod(ROCK_RELIEF_MAP, p / ROCK_TILE + shift_b, lod).rg, mixed);
	}
	return mix(a.g, a.r, bedded);
}

// The relief height (0..1) at a world place seen along the smooth normal n (rock.glsl Rock_Surface, without parallax).
float Rock_Relief_Height(vec3 world, vec3 n, float lod)
{
	float region = Value_Noise(world.xy / 13.0 + world.z * 0.031) * 7.0;
	float index = floor(region), part = region - index;
	float mixed = smoothstep(0.42, 0.58, part);
	vec2 shift_a = vec2(Hash_2(vec2(index, 3.0)), (Hash_2(vec2(index, 9.0)) - 0.5) * 0.10);
	vec2 shift_b = vec2(Hash_2(vec2(index + 1.0, 3.0)), (Hash_2(vec2(index + 1.0, 9.0)) - 0.5) * 0.10);
	float lift = ((Value_Noise(world.xy / 24.0 + 5.0) - 0.5) * 2.6 + (Value_Noise(vec2(world.z / 15.0, 2.5)) - 0.5) * 5.0) / ROCK_TILE;
	shift_a.y += lift;
	shift_b.y += lift;
	float patches = Value_Noise(world.xy / 17.0 + vec2(world.z * 0.10, 31.0)) * 0.65 + Value_Noise(world.xy / 6.0 + vec2(7.0, world.z * 0.23)) * 0.35;
	float bedded = 0.35 * smoothstep(0.30, 0.65, patches);		// (one bedding for every draw: see above)

	vec3 weight = pow(abs(n), vec3(5.0)) + 1e-5;
	weight = max(weight / (weight.x + weight.y + weight.z) - 0.06, vec3(0.0));
	int first = weight.x >= weight.y && weight.x >= weight.z ? 0 : weight.y >= weight.z ? 1 : 2;
	int second = first == 0 ? (weight.y >= weight.z ? 1 : 2) : first == 1 ? (weight.x >= weight.z ? 0 : 2) : (weight.x >= weight.y ? 0 : 1);
	float share = weight[second] / max(weight[first] + weight[second], 1e-6);
	float h[2];
	for (int i = 0; i < 2; ++i) {
		int axis = i == 0 ? first : second;
		vec3 ax = axis == 0 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
		vec3 ay = axis == 2 ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
		vec2 shift = vec2(float(axis) * 0.37, 0.0);
		h[i] = Relief(vec2(dot(world, ax), dot(world, ay)), shift_a + shift, shift_b + shift, mixed, axis == 2 ? 0.0 : bedded, lod);
	}
	float blend = smoothstep(0.35, 0.65, clamp(share + (h[1] - h[0]) * min(share, 1.0 - share), 0.0, 1.0));
	return mix(h[0], h[1], blend);
}

// The relief's mip for a tessellated segment of 'segment' metres: no finer than the mesh can show, the same at both sides
// of an edge (ffp_disp.tese); the ground clutter takes the same, so its chips follow the surface the rock is drawn with.
float Rock_Relief_Lod(float segment)
{
	return clamp(log2(max(segment * ROCK_TEXELS / ROCK_TILE, 1.0)), 0.0, 10.0);
}
