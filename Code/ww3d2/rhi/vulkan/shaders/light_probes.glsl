#ifndef LIGHT_PROBES_GLSL
#define LIGHT_PROBES_GLSL
// Relit world light probes on GPUs without ray tracing (rhi_light_probes.h, vk_light_probes.cpp, plan Task 9). The buffer is
// the level's probes in the layout of Light_Probes_Gpu_Pack; Light_Probes_Irradiance mirrors Light_Probes_Gpu_Irradiance
// (and so the CPU Light_Probes_Irradiance and Sh_Irradiance) line by line: a change there goes here too. Included by ffp.frag;
// read only in pipelines made with RELIT_PROBES. Without probes the device binds a buffer whose brick count (word 7) is 0.

layout(set = 0, binding = 9, std430) readonly buffer LightProbes
{
	uint probe_words[];
};

const int LIGHT_PROBE_GPU_WORDS = 8;
const float LIGHT_PROBE_NORMAL_WEIGHT_FLOOR = 0.05;

float Probe_Sh_Channel(vec4 c, vec3 n)
{
	float l0 = c.x;
	if (!(l0 > 0.0)) {
		return 0.0;
	}
	float len = length(c.yzw);
	float r = min(1.0, len / l0);
	if (r <= 1e-6) {
		return 0.25 * l0;
	}
	float q = 0.5 * (1.0 + dot(c.yzw, n) / len);
	float p = 1.0 + 2.0 * r;
	float a = (1.0 - r) / (1.0 + r);
	return 0.25 * l0 * (a + (1.0 - a) * (p + 1.0) * pow(max(0.0, q), p));
}

// Irradiance at world position pos on a surface with unit world normal n; false (rgb 0, open 1) where no valid probe is near.
// open_share: how much sky the probes see (RhiLightProbe::Open).
bool Light_Probes_Irradiance(vec3 pos, vec3 n, out vec3 rgb, out float open_share)
{
	rgb = vec3(0.0);
	open_share = 1.0;
	if (probe_words.length() < 16 || probe_words[7] == 0u) {
		return false;
	}
	vec3 origin = vec3(uintBitsToFloat(probe_words[0]), uintBitsToFloat(probe_words[1]), uintBitsToFloat(probe_words[2]));
	vec3 spacing = vec3(vec2(uintBitsToFloat(probe_words[3])), uintBitsToFloat(probe_words[10]));
	ivec3 dims = ivec3(int(probe_words[4]), int(probe_words[5]), int(probe_words[6]));
	uint brick_at = probe_words[8];
	uint probe_at = probe_words[9];
	vec3 g = (pos - origin) / spacing;
	if (!all(greaterThan(spacing, vec3(0.0))) || any(greaterThanEqual(abs(g), vec3(1e8)))) {
		return false;
	}
	vec3 f = floor(g);
	ivec3 base = ivec3(f);
	vec3 frac = g - f;
	vec4 sum[3] = vec4[3](vec4(0.0), vec4(0.0), vec4(0.0));
	float weight = 0.0, open_sum = 0.0;
	for (int corner = 0; corner < 8; ++corner) {
		ivec3 o = ivec3(corner & 1, (corner >> 1) & 1, (corner >> 2) & 1);
		ivec3 idx = base + o;
		vec3 t = mix(1.0 - frac, frac, vec3(o));
		float w = t.x * t.y * t.z;
		if (w <= 0.0 || any(lessThan(idx, ivec3(0)))) {
			continue;
		}
		ivec3 b = idx / 4;
		if (any(greaterThanEqual(b, dims))) {
			continue;
		}
		int brick = int(probe_words[brick_at + uint((b.z * dims.y + b.y) * dims.x + b.x)]);
		if (brick < 0) {
			continue;
		}
		ivec3 l = idx % 4;
		uint at = probe_at + uint((brick * 64 + l.x + l.y * 4 + l.z * 16) * LIGHT_PROBE_GPU_WORDS);
		vec2 validity_lift = unpackHalf2x16(probe_words[at + 6u]);
		float validity = validity_lift.x;
		if (validity <= 0.0) {
			continue;
		}
		vec3 d = origin + vec3(idx) * spacing + vec3(0.0, 0.0, validity_lift.y) - pos;		// where the probe was baked (lift)
		float len = length(d);
		float facing = 1.0;
		if (len > 1e-4) {
			float s = 0.5 * (1.0 + dot(d, n) / len);
			facing = max(LIGHT_PROBE_NORMAL_WEIGHT_FLOOR, s * s);
		}
		w *= validity * facing;
		vec2 h0 = unpackHalf2x16(probe_words[at + 0u]), h1 = unpackHalf2x16(probe_words[at + 1u]);
		vec2 h2 = unpackHalf2x16(probe_words[at + 2u]), h3 = unpackHalf2x16(probe_words[at + 3u]);
		vec2 h4 = unpackHalf2x16(probe_words[at + 4u]), h5 = unpackHalf2x16(probe_words[at + 5u]);
		sum[0] += w * vec4(h0, h1);
		sum[1] += w * vec4(h2, h3);
		sum[2] += w * vec4(h4, h5);
		open_sum += w * unpackHalf2x16(probe_words[at + 7u]).x;
		weight += w;
	}
	if (weight <= 0.0) {
		return false;
	}
	open_share = open_sum / weight;
	rgb = vec3(Probe_Sh_Channel(sum[0] / weight, n), Probe_Sh_Channel(sum[1] / weight, n), Probe_Sh_Channel(sum[2] / weight, n));
	return true;
}

#endif
