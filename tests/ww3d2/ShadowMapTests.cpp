// Sun shadow maps for GPUs without ray tracing (vk_shadowmap.h): cascade splits, map size, when the pass runs, the cascade
// spheres and light matrices, and the readability floor shared with the RT sun shadows.

#include "vk_shadowmap.h"
#include "vk_relit_world.h"
#include "vk_rt_defaults.h"

#include <cmath>
#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

// D3D row vector times matrix (row-major m[16]).
void Transform(const float m[16], const float p[3], float out[4])
{
	for (int j = 0; j < 4; ++j) {
		out[j] = p[0] * m[0 * 4 + j] + p[1] * m[1 * 4 + j] + p[2] * m[2 * 4 + j] + m[3 * 4 + j];
	}
}

} // namespace

int main()
{
	using namespace vkrhi;

	// Practical split scheme: strictly increasing, the last one at the far end, the first cascade sharp near the player.
	float s[SHADOW_CASCADES] = {};
	Cascade_Splits(0.5f, 150.0f, 3, 0.7f, s);
	Check(s[0] > 0.5f && s[0] < s[1] && s[1] < s[2], "splits strictly increasing");
	Check(std::fabs(s[2] - 150.0f) < 1e-3f, "last split at the far end");
	Check(s[0] < 25.0f, "first cascade shorter than 25 m");
	float lin[2] = {};
	Cascade_Splits(1.0f, 101.0f, 2, 0.0f, lin);
	Check(std::fabs(lin[0] - 51.0f) < 1e-3f, "lambda 0 is the uniform split");
	float lg[2] = {};
	Cascade_Splits(1.0f, 100.0f, 2, 1.0f, lg);
	Check(std::fabs(lg[0] - 10.0f) < 1e-3f, "lambda 1 is the logarithmic split");

	// Map size from the render height.
	Check(Shadow_Map_Size(960) == 2048, "2048 at 960 rows (DLSS 67 % of 1440)");
	Check(Shadow_Map_Size(1080) == 2048, "2048 at 1080 rows");
	Check(Shadow_Map_Size(1440) == 4096, "4096 at 1440 rows");
	Check(Shadow_Map_Size(1) == 2048, "2048 at tiny sizes");
	Check(SHADOW_CASCADES == 3 && SHADOW_DISTANCE == 150.0f, "3 cascades over 150 m");

	// RT sun shadows win; without them the option decides.
	Check(Shadow_Maps_Active(true, false) == true, "shadow maps on without RT shadows");
	Check(Shadow_Maps_Active(true, true) == false, "no shadow maps while RT sun shadows run");
	Check(Shadow_Maps_Active(false, false) == false, "shadow maps off by the option");
	Check(Shadow_Maps_Active(false, true) == false, "shadow maps off by the option, RT on");

	// The bounding sphere of a frustum slice holds its near and far corners.
	{
		const float tx = 1.2f, ty = 0.5f;
		float depth = 0.0f, radius = 0.0f;
		Cascade_Sphere(2.0f, 20.0f, tx, ty, &depth, &radius);
		bool holds = true;
		for (float d : { 2.0f, 20.0f }) {
			const float corner = std::sqrt((d - depth) * (d - depth) + d * d * (tx * tx + ty * ty));
			holds = holds && corner <= radius * 1.0001f;
		}
		Check(holds, "cascade sphere holds the slice corners");
		Check(depth >= 2.0f && depth <= 20.0f, "cascade sphere centre inside the slice");
		float d2 = 0.0f, r2 = 0.0f;
		Cascade_Sphere(2.0f, 20.0f, tx, ty, &d2, &r2);
		Check(d2 == depth && r2 == radius, "cascade sphere stable for the same slice");
	}

	// Light matrix: the sphere fits the map, depth 0..1 with the sun side nearer, texel-snapped centre.
	{
		const float toward_sun[3] = { 0.3f, -0.2f, 0.93f };
		const float centre[3] = { 120.0f, -40.0f, 12.0f };
		const float radius = 30.0f;
		float m[16] = {};
		Shadow_Cascade_Matrix(centre, radius, toward_sun, 2048, SHADOW_CASTER_REACH, m);
		float c[4];
		Transform(m, centre, c);
		const float texel = 2.0f / 2048.0f;
		Check(std::fabs(c[0]) <= texel && std::fabs(c[1]) <= texel, "centre within a texel of the map middle");
		Check(c[2] > 0.0f && c[2] < 1.0f && std::fabs(c[3] - 1.0f) < 1e-6f, "centre depth inside 0..1, orthographic");
		const float len = std::sqrt(toward_sun[0] * toward_sun[0] + toward_sun[1] * toward_sun[1] + toward_sun[2] * toward_sun[2]);
		float up[3], down[3];
		for (int k = 0; k < 3; ++k) {
			up[k] = centre[k] + toward_sun[k] / len * (radius + SHADOW_CASTER_REACH * 0.99f);
			down[k] = centre[k] - toward_sun[k] / len * radius * 0.99f;
		}
		float u[4], d[4];
		Transform(m, up, u);
		Transform(m, down, d);
		Check(u[2] >= 0.0f && u[2] < c[2], "a caster toward the sun is nearer and still in range");
		Check(d[2] <= 1.0f && d[2] > c[2], "the sphere's far side is farther and in range");
		// A point on the sphere across the light direction stays on the map.
		const float across[3] = { centre[0] + radius * 0.99f, centre[1], centre[2] };
		float a[4];
		Transform(m, across, a);
		Check(std::fabs(a[0]) <= 1.0f && std::fabs(a[1]) <= 1.0f, "sphere edge on the map");
		// Moving the centre by less than a texel keeps the map still (no shimmering).
		const float moved[3] = { centre[0] + 0.001f, centre[1], centre[2] };
		float m2[16] = {};
		Shadow_Cascade_Matrix(moved, radius, toward_sun, 2048, SHADOW_CASTER_REACH, m2);
		float p0[4], p1[4];
		const float probe[3] = { 100.0f, -30.0f, 5.0f };
		Transform(m, probe, p0);
		Transform(m2, probe, p1);
		const float shift = std::fabs(p0[0] - p1[0]) + std::fabs(p0[1] - p1[1]);
		Check(shift < 1e-6f || std::fabs(shift - texel) < 1e-4f, "map moves in whole texels");
		// The sun straight overhead still gives a valid basis.
		const float zenith[3] = { 0.0f, 0.0f, 1.0f };
		float mz[16] = {};
		Shadow_Cascade_Matrix(centre, radius, zenith, 2048, SHADOW_CASTER_REACH, mz);
		bool finite = true;
		for (float v : mz) {
			finite = finite && std::isfinite(v);
		}
		Check(finite, "basis valid with the sun at the zenith");
		// Casters culled per layer by bounding sphere (kept static casters, tree crowns): inside, overlapping the edge, outside.
		Check(Shadow_Sphere_Reaches(m, centre, 1.0f), "caster at the cascade centre is drawn");
		const float beside[3] = { centre[0] + radius * 3.0f, centre[1] + radius * 3.0f, centre[2] };
		Check(!Shadow_Sphere_Reaches(m, beside, 1.0f), "caster far beside the cascade is culled");
		Check(Shadow_Sphere_Reaches(m, beside, radius * 4.0f), "large caster overlapping the cascade is drawn");
		const float behind[3] = { centre[0] - toward_sun[0] * radius * 4.0f, centre[1] - toward_sun[1] * radius * 4.0f, centre[2] - toward_sun[2] * radius * 4.0f };
		Check(!Shadow_Sphere_Reaches(m, behind, 1.0f), "caster beyond the far side (away from the sun) is culled");
	}

	// Same look as the RT sun shadows: the floor of a fully shadowed prelit pixel.
	Check(std::fabs(Shadow_Apply(0.0f, RT_SHADOW_STRENGTH) - 0.3f) < 1e-6f, "fully shadowed keeps the RT floor");
	Check(Shadow_Apply(1.0f, RT_SHADOW_STRENGTH) == 1.0f, "sunlit unchanged");
	// Lit surfaces lose the sun's share: S N.L / (S N.L + 1), never below the floor.
	Check(std::fabs(Shadow_Sun_Share(1.0f, 1.0f) - 0.5f) < 1e-6f, "sun as bright as the rest: half");
	Check(Shadow_Sun_Share(0.0f, 1.0f) == 0.0f, "no sun share without sun");
	Check(Shadow_Sun_Share(4.0f, 0.0f) == 0.0f, "facing away: no sun share");
	Check(Shadow_Lit_Factor(Shadow_Sun_Share(100.0f, 1.0f), 0.0f) >= RT_SHADOW_FLOOR, "lit floor holds");
	Check(Shadow_Lit_Factor(0.5f, 1.0f) == 1.0f, "lit and sunlit unchanged");

	// Prelit receivers: outdoors (no static caster above) every caster shades them, since the bake has no sun shadows of the
	// buildings; under a roof only dynamic casters do, where the static geometry leaves the sun (the bake already has the shade).
	Check(Shadow_Prelit_Blocked(0.0f, 1.0f, 1.0f) == 1.0f, "outdoors: a building's shadow counts");
	Check(Shadow_Prelit_Blocked(0.0f, 1.0f, 0.0f) == 0.0f, "under a roof: static shade is in the bake");
	Check(Shadow_Prelit_Blocked(1.0f, 0.0f, 0.0f) == 1.0f, "under a roof: a dynamic caster in the sun counts");
	Check(Shadow_Prelit_Blocked(0.0f, 0.0f, 0.0f) == 0.0f, "under a roof: dynamic caster inside the static shade adds nothing");
	Check(Shadow_Prelit_Blocked(1.0f, 1.0f, 0.5f) == 0.0f, "sunlit stays unblocked");
	Check(SHADOW_ROOF_MARGIN >= 0.5f && SHADOW_ROOF_MARGIN <= 2.0f, "roof margin between half a metre and two");

	Check(Shadow_Outdoor_Facing(1.0f) == 1.0f, "ground faces up: outdoors");
	Check(Shadow_Outdoor_Facing(0.0f) == 0.0f, "walls are not");
	Check(Shadow_Outdoor_Facing(-1.0f) == 0.0f, "ceilings are not");

	// Prelit factor (ffp.frag and the grass and scatter shaders): never below the floor.
	Check(std::fabs(Shadow_Prelit_Factor(1.0f, RT_SHADOW_STRENGTH, RT_SHADOW_FLOOR) - std::max(1.0f - RT_SHADOW_STRENGTH, RT_SHADOW_FLOOR)) < 1e-6f, "fully blocked: strength or floor");
	Check(Shadow_Prelit_Factor(1.0f, 1.0f, RT_SHADOW_FLOOR) == RT_SHADOW_FLOOR, "full strength stops at the floor");
	Check(Shadow_Prelit_Factor(0.0f, RT_SHADOW_STRENGTH, RT_SHADOW_FLOOR) == 1.0f, "unblocked unchanged");

	// Day: the sun shadow removes the sun's share of the bake, not the sky's, so grass in a building's shadow reads as deep but
	// open shade (Islands Nod refinery: 0.15 of the sunlit grass at full strength, RT 0.5), never the floor.
	{
		const float day_shade = Shadow_Prelit_Factor(1.0f, Shadow_Prelit_Strength(false), RT_SHADOW_FLOOR);
		Check(SHADOW_DAY_PRELIT_SHARE > 0.0f && SHADOW_DAY_PRELIT_SHARE < 1.0f, "day: a share of the RT strength");
		Check(Shadow_Prelit_Strength(false) < RT_SHADOW_STRENGTH, "day: less than the full RT strength");
		Check(day_shade > RT_SHADOW_FLOOR + 0.1f, "day: a fully blocked bake keeps the sky light, well above the floor");
		Check(day_shade <= 0.75f, "day: a building's shadow stays clearly visible (on screen 0.44 of the sunlit grass at 0.72)");
		Check(Shadow_Prelit_Strength(false, SHADOW_NIGHT_PRELIT_SHARE, 1.0f) == RT_SHADOW_STRENGTH, "day share 1: the old full strength");
		Check(Shadow_Prelit_Strength(false, SHADOW_NIGHT_PRELIT_SHARE, 2.0f) == RT_SHADOW_STRENGTH && Shadow_Prelit_Strength(false, SHADOW_NIGHT_PRELIT_SHARE, -1.0f) == 0.0f, "day share clamped to 0..1");
		Check(Shadow_Prelit_Strength(true, SHADOW_NIGHT_PRELIT_SHARE, 0.0f) == Shadow_Prelit_Strength(true), "the day share leaves the night alone");
	}

	// Night (the light is the moon's): the bake under a street lamp is mostly lamp light and ambient, so the moon's shadow takes
	// only a share of it.
	Check(Shadow_Prelit_Strength(true) > 0.0f && Shadow_Prelit_Strength(true) < RT_SHADOW_STRENGTH * 0.5f, "night: the moon shades the bake by less than half the sun's strength");
	Check(Shadow_Prelit_Factor(1.0f, Shadow_Prelit_Strength(true), RT_SHADOW_FLOOR) > 0.6f, "night: fully blocked bake keeps most of its lamp light");
	Check(Shadow_Prelit_Factor(1.0f, Shadow_Prelit_Strength(true), RT_SHADOW_FLOOR) < 0.85f, "night: a moon shadow stays visible");
	Check(Shadow_Prelit_Strength(true, 1.0f) == RT_SHADOW_STRENGTH, "night share 1: the old full strength");
	Check(Shadow_Prelit_Strength(true, 2.0f) == RT_SHADOW_STRENGTH && Shadow_Prelit_Strength(true, -1.0f) == 0.0f, "night share clamped to 0..1");
	Check(Shadow_Prelit_Strength(false, 0.0f) == Shadow_Prelit_Strength(false), "the night share leaves the day alone");

	// Grass and scatter rubble lie on the ground and carry its baked colour: they take a wall's shadow as up-facing prelit
	// receivers, like the ground under them (before, they stayed bright in it).
	{
		const float in_wall_shadow = Shadow_Prelit_Factor(Shadow_Prelit_Blocked(0.0f, 1.0f, Shadow_Outdoor_Facing(1.0f)), RT_SHADOW_STRENGTH, RT_SHADOW_FLOOR);
		const float in_sun = Shadow_Prelit_Factor(Shadow_Prelit_Blocked(1.0f, 1.0f, Shadow_Outdoor_Facing(1.0f)), RT_SHADOW_STRENGTH, RT_SHADOW_FLOOR);
		Check(in_wall_shadow < in_sun && in_sun == 1.0f, "grass in a wall's shadow is darker than in the sun");
	}
	Check(Shadow_Clutter_Receives(true, true, true), "clutter samples the map when it is valid and this frame's state is ready");
	Check(!Shadow_Clutter_Receives(false, true, true), "not with the pass off (RT shadows run, or the option is off)");
	Check(!Shadow_Clutter_Receives(true, false, true), "not without last frame's map");
	Check(!Shadow_Clutter_Receives(true, true, false), "not without this frame's state for the world camera");

	// Sun ratio encoding (ps_flags.w bits 8..31).
	Check(std::fabs(Shadow_Decode_Ratio(Shadow_Encode_Ratio(1.75f)) - 1.75f) < 1.0f / 256.0f, "sun ratio round trip");
	Check(Shadow_Encode_Ratio(-1.0f) == 0, "negative ratio encodes as 0");
	Check(Shadow_Decode_Ratio(Shadow_Encode_Ratio(1e9f)) <= SHADOW_RATIO_MAX, "huge ratio capped");

	// Relit world on non-RT GPUs (plan Task 9): the shares are unchanged (Relit world off keeps today's prelit shadow), and
	// where the probes shade a pixel the prelit share is not applied to it: the shadow map shades the sun term only.
	Check(Shadow_Prelit_Strength(false) == RT_SHADOW_STRENGTH * SHADOW_DAY_PRELIT_SHARE, "day share unchanged");
	Check(Shadow_Prelit_Strength(true) == RT_SHADOW_STRENGTH * SHADOW_NIGHT_PRELIT_SHARE, "night share unchanged");
	{
		vkrhi::RelitProbePixel p = {};
		p.scene = { 0.3f, 0.3f, 0.3f };
		p.bake = { 0.6f, 0.6f, 0.6f };
		p.sun = { 1.0f, 1.0f, 1.0f };
		p.n_dot_l = 1.0f;
		p.sun_visible = 0.0f;
		p.probe = { 0.3f, 0.3f, 0.3f };
		p.tint = { 1.0f, 1.0f, 1.0f };
		p.gain = 1.0f;
		const float factor = Shadow_Prelit_Factor(1.0f, Shadow_Prelit_Strength(false), 0.3f);
		p.prelit_shadow = factor;
		p.blend = 0.0f;
		Check(std::fabs(vkrhi::Relit_Probe_Shade(p).r - 0.3f * factor) < 1e-6f, "Relit world off (blend 0): today's prelit share");
		p.blend = 1.0f;
		const float relit = vkrhi::Relit_Probe_Shade(p).r;
		p.prelit_shadow = 1.0f;
		Check(std::fabs(vkrhi::Relit_Probe_Shade(p).r - relit) < 1e-7f && std::fabs(relit - 0.15f) < 1e-5f,
			"Relit world on: the prelit share is not applied, the shadow removes the sun term only");
	}

	if (Failures != 0) {
		std::cerr << Failures << " check(s) failed\n";
		return 1;
	}
	std::cout << "ShadowMapTests: all checks passed\n";
	return 0;
}
