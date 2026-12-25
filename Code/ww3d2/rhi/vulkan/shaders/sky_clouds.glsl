// Clouds in the sky (vk_weather.cpp): drawn instead of the game's two scrolling cloud pictures, on the same flat dome,
// with the sky colours, cloud cover and gloominess of the level.
// fall[0] = 7, cover, gloominess, time (s); fall[1] = how far the air has moved (m), z: 1 = moonlight, w: noise seed;
// fall[2] = colour of the horizon; tfactor = colour of cloud the sun reaches, particle_ambient = cloud in its own shade
// (vk_clouds.h Cloud_Light: the sun's colour on the lit side, the sky's on the shaded one; both the sky's at night);
// bump_matrix[0] = the clear sky towards the sun, bump_matrix[1] = away from it (the old cloud pictures' tints).
#define CLOUD_NOISE tex1
#include "clouds.glsl"

const float CLOUD_GAP_FILL = 0.9;		// how much of the dome the clear-sky colour covers between the clouds

vec4 Sky_Clouds(void)
{
	mat3 to_world = mat3(inverse_view);
	vec3 dir = normalize(to_world * in_view_position);
	vec3 eye = inverse_view[3].xyz;
	float cover = clamp(fall[0].y, 0.0, 1.0), gloom = clamp(fall[0].z, 0.0, 1.0), time = fall[0].w;
	if (dir.z <= 0.0 || cover <= 0.001) {
		return vec4(0.0);
	}
	vec2 moved = fall[1].xy;
	bool moon = fall[1].z > 0.5;
	vec3 to_sun = particle_sun.w > 0.5 ? particle_sun.xyz : vec3(0.3, 0.3, 0.9);
	vec2 slant = Cloud_Slant(to_sun);
	float threshold = Cloud_Threshold(cover);
	float up = sqrt(dir.z * dir.z + 0.0035);		// the layer bends down to the horizon
	float below = max(CLOUD_BASE - eye.z, 120.0);
	vec2 along = dir.xy / up;
	float pixel = 2.0 / max(abs(proj[1][1]) * float(stage_misc[1].w), 1.0);		// radians

	float toward = dot(dir, to_sun);
	// Lit side: brighter still looking towards the sun (light scattered forward). Shade side: the sky's colour, a little of
	// the horizon's (no grey-blue blotches on an orange sky). An overcast sky lights both alike.
	vec3 lit = tfactor.rgb, shade = particle_ambient.rgb;
	vec3 bright = lit * (0.88 + 0.18 * clamp(toward, 0.0, 1.0)) * (1.0 - 0.05 * gloom);
	bright = mix(bright, mix(shade, lit, 0.5), 0.6 * gloom * smoothstep(0.5, 1.0, cover));
	vec3 dark = mix(shade * mix(0.92, 1.0, gloom), fall[2].rgb, 0.2);

	float closed = smoothstep(0.6, 1.0, cover);

	// Low clouds: a few steps through the layer, each with a look towards the sun.
	// Each pixel's start moved by at most half a step: a full step of per-pixel jitter showed as a diagonal hatch
	// at the cloud edges (the noise of interleaved gradient noise that the upscaler does not average away on the sky).
	const int STEPS = 9;
	float dither = fract(52.9829189 * fract(dot(gl_FragCoord.xy + 5.588238 * fall[1].w, vec2(0.06711056, 0.00583715))));
	float start = 0.5 + (dither - 0.5) * 0.5;
	float stride = CLOUD_THICK / float(STEPS);
	float path = min(1.0 / up, 4.0) * stride;
	float transmit = 1.0;
	vec3 light = vec3(0.0);
	for (int i = 0; i < STEPS; ++i) {
		float h = (float(i) + start) / float(STEPS);
		float away = below + h * CLOUD_THICK;
		vec2 q = eye.xy + along * away - moved;
		float footprint = max(away / up * pixel / up, stride * length(along) * 0.15);
		float field = Cloud_Field(q, h * CLOUD_THICK, time, footprint, 1.0) - threshold;
		// A soft edge: density rises over a wide band of the field, smoothly, so the outlines are not hard and noisy.
		float density = smoothstep(0.0, 0.42, field - h * h * 0.55) * smoothstep(0.0, 0.12, h);
		if (density <= 0.0) {
			continue;
		}
		// What lies between here and the sun. Not by moonlight: there the lit and the shaded side have the same colour
		// (vk_clouds.h), so the three looks would cost most of the shader for nothing.
		float between = 0.0, sunward = field;
		for (int k = 1; k <= (moon ? 0 : 3); ++k) {
			float rise = float(k * k) * 14.0;
			float hk = h + rise / CLOUD_THICK;
			if (hk < 1.0) {
				float f = Cloud_Field(q + slant * rise, hk * CLOUD_THICK, time, footprint + rise * 0.35, 0.0) - threshold;
				sunward = k == 2 ? f : sunward;
				between += clamp((f - hk * hk * 0.55) / 0.26, 0.0, 1.0) * float(2 * k - 1) * 14.0;
			}
		}
		float sunlit = exp(-between * 0.035) * 0.75 + exp(-between * 0.009) * 0.25;
		sunlit *= 1.0 - 0.75 * gloom * smoothstep(0.5, 1.0, cover);
		// From below, thick cloud is darker than thin cloud.
		float thin = exp(-max(field - 0.10, 0.0) * 1.7);
		vec3 here = mix(dark * mix(mix(0.90, 0.88, gloom), 1.18, thin), bright, sunlit);
		// A closed cover is not flat: broad banks with dark bellies and lighter gaps, their billows lit from one side, and
		// a bright patch where the sun is.
		float belly = smoothstep(0.35, 1.25, field);
		float banks = mix(1.22, 0.80, belly) + clamp((field - sunward) * 0.6, -0.14, 0.14) + 0.12 * pow(max(toward, 0.0), 5.0) * (1.0 - 0.6 * belly);
		here *= mix(1.0, banks * mix(1.05, 1.16, smoothstep(0.75, 1.0, gloom)), closed);		// (as bright on average as the old pictures)
		// Thin edges before the sun glow.
		float rim = pow(max(toward, 0.0), 24.0) * exp(-between * 0.05) * (1.0 - gloom * 0.8);
		here += bright * rim * 0.45;
		float through = exp(-density * path * 0.055);
		light += here * transmit * (1.0 - through);
		transmit *= through;
		if (transmit < 0.02) {
			break;
		}
	}
	float alpha = 1.0 - transmit;

	// High streaks above them.
	vec2 q = eye.xy + along * 1500.0 - moved * 1.6;
	vec2 streak = vec2(0.94 * q.x + 0.34 * q.y, 0.94 * q.y - 0.34 * q.x);
	float lod = Cloud_Lod(1500.0 * pixel / (up * up), 2600.0);
	float veil = textureLod(CLOUD_NOISE, streak / vec2(7900.0, 2600.0), lod).b * 0.65 + textureLod(CLOUD_NOISE, streak / vec2(2900.0, 1170.0) + 0.37, lod + 1.2).b * 0.35;
	veil = smoothstep(0.52, 1.0, veil) * 0.42 * smoothstep(0.0, 0.15, cover);
	veil = max(veil, 0.8 * gloom * smoothstep(0.4, 0.9, cover));		// an even grey behind the gaps
	light += mix(bright, fall[2].rgb, 0.25) * veil * transmit;
	alpha += veil * transmit;

	// The gaps: by day the clear sky of the level (the dome alone is a flat grey-blue that the old cloud pictures tinted;
	// without them the gaps would be grey-blue blotches on an orange sky). At night the dome and its stars show through.
	vec3 clear = mix(bump_matrix[1].rgb, bump_matrix[0].rgb, clamp(toward * 0.5 + 0.5, 0.0, 1.0));
	float gap = (1.0 - alpha) * CLOUD_GAP_FILL * smoothstep(0.0, 0.15, cover) * (1.0 - fall[1].z);
	light += clear * gap;
	alpha += gap;

	// Into the haze at the horizon.
	vec3 color = alpha > 1e-4 ? light / alpha : bright;
	color = mix(fall[2].rgb, color, smoothstep(0.02, 0.30, dir.z) * 0.75 + 0.25 * smoothstep(0.0, 0.10, dir.z));
	alpha *= smoothstep(0.012, 0.13, dir.z);
	color += (dither - 0.5) / 255.0;		// no bands
	if (any(isnan(color)) || any(isinf(color)) || isnan(alpha)) {
		return vec4(0.0);
	}
	return vec4(max(color, vec3(0.0)), clamp(alpha, 0.0, 1.0));
}
