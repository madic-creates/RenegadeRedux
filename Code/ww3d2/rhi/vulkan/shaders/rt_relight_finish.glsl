// The last step of relighting a pixel, shared by rt_relight_apply.comp and the surface detail only path of
// rt_relight.comp: 'lit' is the new colour of the world image's 'color' at p. Needs 'reactive' (set 0, binding 7).

// knee_floor: the roll-off starts at max(the old brightness, knee_floor); 0.5 everywhere but Relit world, whose absolute
// exposure would otherwise squash sunlit pixels more than shaded ones (RELIT_KNEE, rt_relight_apply.comp).
vec3 rt_relight_finish_knee(ivec2 p, vec3 color, vec3 lit, float knee_floor)
{
	// Glass, smoke and glows in front were not lit by the old bake: keep their share as it is. Their coverage is in the
	// alpha (accumulated over the layers, vk_rt_defaults.h Blended_Coverage / Blended_Spare); the mask in r keeps only the
	// largest layer, boosted for soft smoke, and spared walls behind thin smoke at their baked brightness.
	ivec2 covered = textureSize(reactive, 0);
	if (covered.x > 1 && all(lessThan(p, covered))) {
		lit = mix(lit, color, clamp(texelFetch(reactive, p, 0).a, 0.0, 1.0));
	}
	// Pale rock and concrete in the sun: roll the brightness the new light adds off below white.
	const vec3 LUMA = vec3(0.299, 0.587, 0.114);
	float before = dot(color, LUMA), after = dot(lit, LUMA), knee = max(before, knee_floor);
	if (after > knee) {
		lit *= (knee + 0.35 * (1.0 - exp(-(after - knee) / 0.35))) / after;
	}
	return lit;
}

vec3 rt_relight_finish(ivec2 p, vec3 color, vec3 lit)
{
	return rt_relight_finish_knee(p, color, lit, 0.5);
}
