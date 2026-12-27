// Clouds in the sky (vk_weather.cpp): drawn instead of the game's two scrolling cloud pictures, on the same flat dome,
// with the sky colours, cloud cover and gloominess of the level.
// fall[0] = 7, cover, gloominess, time (s); fall[1] = how far the air has moved (m), z: 0 = clouds by day, 1 = clouds by
// moonlight, 2 = the clear sky between them (the first of the two draws, under the sun's halo), w: noise seed;
// fall[2] = colour of the horizon; tfactor = colour of cloud the sun reaches, particle_ambient = cloud in its own shade
// (vk_clouds.h Cloud_Light: the sun's colour on the lit side, the sky's on the shaded one; both the sky's at night);
// bump_matrix[0] = the clear sky towards the sun, bump_matrix[1] = away from it (the old cloud pictures' tints).
#define CLOUD_NOISE tex1
#define CLOUD_BLUE normal_map		// the 64 x 64 blue noise tile (vk_clouds.h Cloud_Blue_Texels), bound for this draw only
#include "clouds.glsl"

const float CLOUD_GAP_FILL = 0.9;		// how much of the dome the clear-sky colour covers between the clouds
const float CLOUD_STEP_FILTER = 1.0;	// share of a step's length along the view that the noise is filtered over
const float CLOUD_JITTER = 1.0;			// per-pixel shift of the steps' start, in steps (vk_clouds.h CLOUD_MARCH_JITTER)
const float CLOUD_VEIL_BLUR = 3.5;		// mip levels the high streaks are blurred by beyond the pixel: soft bands, not thin lines
const float CLOUD_EDGE = 0.28;			// width of the band of the field over which a cloud's edge rises to full density
const float CLOUD_SELF_SHADE = 2.0;		// how fast the sun's light dims through the cloud above a step
const float CLOUD_BASE_LIT = 0.3;		// how much sun a cloud's thick base gets, seen from below

vec4 Sky_Clouds(void)
{
	mat3 to_world = mat3(inverse_view);
	vec3 dir = normalize(to_world * in_view_position);
	vec3 eye = inverse_view[3].xyz;
	float cover = clamp(fall[0].y, 0.0, 1.0), gloom = clamp(fall[0].z, 0.0, 1.0), time = fall[0].w;
	if (dir.z <= 0.0 || cover <= 0.001) {
		return vec4(0.0);
	}
	vec3 to_sun = particle_sun.w > 0.5 ? particle_sun.xyz : vec3(0.3, 0.3, 0.9);
	float toward = dot(dir, to_sun);
	if (fall[1].z > 1.5) {
		// The clear sky, by day: the dome alone is a flat grey-blue that the old cloud pictures tinted; without them it would
		// show as grey-blue blotches on an orange sky. Drawn in place of the first picture, so the sun's halo, which the
		// engine draws next, still glows through (drawn over by the clouds, it was washed out).
		vec3 clear = mix(bump_matrix[1].rgb, bump_matrix[0].rgb, clamp(toward * 0.5 + 0.5, 0.0, 1.0));
		float gap = CLOUD_GAP_FILL * smoothstep(0.0, 0.15, cover);
		clear = mix(fall[2].rgb, clear, smoothstep(0.02, 0.30, dir.z) * 0.75 + 0.25 * smoothstep(0.0, 0.10, dir.z));		// (the haze at the horizon, as the clouds below)
		return vec4(max(clear, vec3(0.0)), clamp(gap * smoothstep(0.012, 0.13, dir.z), 0.0, 1.0));
	}
	vec2 moved = fall[1].xy;
	bool moon = fall[1].z > 0.5;
	vec2 slant = Cloud_Slant(to_sun);
	float threshold = Cloud_Threshold(cover);
	float up = sqrt(dir.z * dir.z + 0.0035);		// the layer bends down to the horizon
	float below = max(CLOUD_BASE - eye.z, 120.0);
	vec2 along = dir.xy / up;
	float pixel = 2.0 / max(abs(proj[1][1]) * float(stage_misc[1].w), 1.0);		// radians

	// Lit side: brighter still looking towards the sun (light scattered forward). Shade side: the sky's colour, a little of
	// the horizon's (no grey-blue blotches on an orange sky). An overcast sky lights both alike.
	vec3 lit = tfactor.rgb, shade = particle_ambient.rgb;
	vec3 bright = lit * (0.88 + 0.18 * clamp(toward, 0.0, 1.0)) * (1.0 - 0.05 * gloom);
	bright = mix(bright, mix(shade, lit, 0.5), 0.6 * gloom * smoothstep(0.5, 1.0, cover));
	vec3 dark = mix(shade * mix(0.92, 1.0, gloom), fall[2].rgb, 0.08);

	float closed = smoothstep(0.6, 1.0, cover);

	// Low clouds: a few steps through the layer, each with a look towards the sun.
	// Each pixel's start moves over a whole step, from blue noise (vk_clouds.h Cloud_March_Start), and on by the golden
	// ratio every frame with a temporal upscaler (fall[1].w). Nine steps undersample the layer: with a fifth of a step of
	// interleaved gradient noise each cloud edge showed nine times, stacked (horizontal streaks), and a whole step of that
	// noise showed its diagonal hatch. Blue noise leaves a fine, even grain that the upscaler averages.
	const int STEPS = 9;
	float blue = (floor(texelFetch(CLOUD_BLUE, ivec2(gl_FragCoord.xy) & 63, 0).r * 255.0 + 0.5) + 0.5) / 256.0;
	float dither = fract(blue + 0.61803399 * fall[1].w);
	float start = dither * CLOUD_JITTER;
	float stride = CLOUD_THICK / float(STEPS);
	float path = min(1.0 / up, 4.0) * stride;
	float transmit = 1.0;
	vec3 light = vec3(0.0);
	for (int i = 0; i < STEPS; ++i) {
		float h = (float(i) + start) / float(STEPS);
		float away = below + h * CLOUD_THICK;
		vec2 q = eye.xy + along * away - moved;
		// The noise is filtered over what a step covers along the view, not only over the pixel: with 9 steps through the
		// layer, finer grain than a step's length showed again in every step, shifted, as horizontal echoes (streaks).
		float footprint = max(away / up * pixel / up, stride * length(along) * CLOUD_STEP_FILTER);
		float field = Cloud_Field(q, h * CLOUD_THICK, time, footprint, 1.0) - threshold;
		// A soft edge: density rises over a wide band of the field, smoothly, so the outlines are not hard and noisy.
		float density = smoothstep(0.0, CLOUD_EDGE, field - h * h * 0.55) * smoothstep(0.0, 0.12, h);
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
		float sunlit = exp(-between * 0.035 * CLOUD_SELF_SHADE) * 0.75 + exp(-between * 0.009 * CLOUD_SELF_SHADE) * 0.25;
		// Seen from below, a cloud's base lies in its own shade (the sun reaches the flanks and the tops): dark bellies,
		// lit edges, so that the clouds stand out against a bright sky instead of melting into it.
		sunlit *= mix(CLOUD_BASE_LIT, 1.0, smoothstep(0.0, 0.7, h) * (1.0 - smoothstep(0.1, 0.6, field)));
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
	// Blurred beyond the pixel: their finest lines, parallel in the world, met in perspective as sharp rays (stripes).
	float lod = Cloud_Lod(1500.0 * pixel / (up * up), 2600.0) + CLOUD_VEIL_BLUR;
	float veil = textureLod(CLOUD_NOISE, streak / vec2(7900.0, 2600.0), lod).b * 0.65 + textureLod(CLOUD_NOISE, streak / vec2(2900.0, 1170.0) + 0.37, lod + 1.2).b * 0.35;
	veil = smoothstep(0.52, 1.0, veil) * 0.42 * smoothstep(0.0, 0.15, cover);
	veil = max(veil, 0.8 * gloom * smoothstep(0.4, 0.9, cover));		// an even grey behind the gaps
	light += mix(bright, fall[2].rgb, 0.25) * veil * transmit;
	alpha += veil * transmit;

	// (The gaps: the clear sky of the first draw above, and at night the dome and its stars.)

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
