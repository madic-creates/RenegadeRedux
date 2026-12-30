#version 450
#extension GL_GOOGLE_include_directive : require

// Direct3D 9 fixed-function pixel pipeline: texture stages (colour/alpha ops), specular add,
// fog and alpha test.

#include "ffp_common.glsl"
#include "crystal.glsl"
#include "cracks.glsl"
#include "skin.glsl"

layout(set = 0, binding = 1) uniform sampler2D tex0;
layout(set = 0, binding = 2) uniform sampler2D tex1;
layout(set = 0, binding = 3) uniform sampler2D normal_map;	// stage 0's generated normal map (stage_misc[0].z)
layout(set = 0, binding = 4) uniform sampler2D particle_depth;	// soft particles: the world depth before blended draws
layout(set = 0, binding = 7) uniform sampler2D material_map;	// stage 0's generated material map: R roughness, G metalness, B AO, A skin
layout(set = 0, binding = 8) uniform sampler2D detail_tile;	// close-range detail tile of stage 0's surface type (vk_detail.h)

layout(location = 0) in vec4 in_diffuse;
layout(location = 1) in vec4 in_specular;
layout(location = 2) in vec4 in_tex0;
layout(location = 3) in vec4 in_tex1;
layout(location = 4) in vec3 in_view_position;
layout(location = 5) in vec3 in_motion;
layout(location = 6) in vec3 in_vertex_view_normal;		// the vertex normal; for prelit meshes for surface detail only
// The normal the lighting paths see (bump, relit probes, materials, skin, glass, triplanar detail, shadows): none for a
// prelit mesh's detail-only normal (VS_DETAIL_NORMAL), so the baked look stays as it was. Surface detail reads
// in_vertex_view_normal.
#define in_view_normal ((vs_flags.x & VS_DETAIL_NORMAL) != 0 ? vec3(0.0) : in_vertex_view_normal)

layout(location = 0) out vec4 out_color;
// World pass only (second attachment, write-masked off for non-opaque draws): object motion for the
// motion-vector pass. Static geometry writes 0, so it also hides moving objects behind it.
layout(location = 1) out vec4 out_motion;
// World pass only: reactive mask for the upscalers (blended effects; MAX-blended, opaque draws write 0).
layout(location = 2) out vec4 out_reactive;

#include "shadow_map.glsl"

// Generated materials (vk_materials.h, vk_draw.cpp): the sun's specular highlight from the texture's roughness and metalness.
// Pipelines built without it (the option off) leave the whole path out, so the lean variant stays lean.
layout(constant_id = 1) const bool MATERIALS = false;
// Close-range detail tiles (vk_detail.h, vk_draw.cpp): off, the pipelines leave the path out.
layout(constant_id = 2) const bool DETAIL = false;
// Opaque draws into the HDR world image (vk_draw.cpp): alpha carries 1 - the emissive share of the colour, so the AO passes
// (ssao_apply.comp, rt_composite.comp) leave self-lit surfaces alone (vk_rt_defaults.h Ao_Share_Alpha). Blended draws keep
// the alpha under them (their pipelines blend alpha with ZERO, ONE).
layout(constant_id = 3) const bool AO_SHARE = false;
// Additive glow overlays in the HDR world image (vk_draw.cpp, vk_rt_defaults.h Ao_Overlay_Weight): 0 off, 1 the pipeline adds the
// colour as it is (SRCBLEND ONE), 2 it added colour x alpha (SRCBLEND SRCALPHA, turned into ONE: the shader multiplies). The alpha
// then carries the overlay's weight, blended ZERO, ONE_MINUS_SRC_ALPHA into the share under it: glows (particle_params.w 1) write
// it as it is (Ao_Overlay_Alpha), other additive effects (2) negated, raising the alpha (Ao_Effect_Alpha); 0 for draws not marked.
layout(constant_id = 4) const int ADD_SHARE = 0;
// Relit world without ray tracing (vk_light_probes.cpp, vk_relit_world.h Relit_Probe_Shade): prelit draws lit by the sun through
// the shadow maps and the level's irradiance probes (light_probes.glsl). Only with SHADOW_MAPS; pipelines without it (the
// option off, RT GPUs) leave the path out.
layout(constant_id = 5) const bool RELIT_PROBES = false;
// Parallax mapping (vk_parallax.h, parallax.glsl, vk_draw.cpp): the picture (stage 0's, or stage 1's on a lightmapped draw:
// wear_info.y) read where the eye ray meets the relief of the setup's height map (normal_map's alpha, parallax.x the depth);
// pipelines without it leave the path out.
layout(constant_id = 6) const bool PARALLAX = false;
// Surface wear (vk_wear.h, wear.glsl, vk_draw.cpp): grime in the cavities of static prelit world draws (wear.x the strength);
// pipelines without it leave the path out.
layout(constant_id = 7) const bool WEAR = false;

#include "light_probes.glsl"

// D3DTA_*
const int TA_DIFFUSE = 0;
const int TA_CURRENT = 1;
const int TA_TEXTURE = 2;
const int TA_TFACTOR = 3;
const int TA_SPECULAR = 4;
const int TA_TEMP = 5;
const int TA_COMPLEMENT = 0x10;
const int TA_ALPHAREPLICATE = 0x20;

vec4 g_current;
vec4 g_temp;
vec4 g_texture;
vec3 g_stage0_result = vec3(1.0);	// Relit world: stage 0's result (the bake of a lightmapped draw)
vec3 g_stage1_texture = vec3(1.0);	// and stage 1's picture (its albedo)

vec4 Arg(int arg)
{
	vec4 v;
	switch (arg & 0xF) {
		case TA_DIFFUSE: v = in_diffuse; break;
		case TA_CURRENT: v = g_current; break;
		case TA_TEXTURE: v = g_texture; break;
		case TA_TFACTOR: v = tfactor; break;
		case TA_SPECULAR: v = (vs_flags.x & VS_LIGHTING) != 0 ? vec4(in_specular.rgb, 0.0) : in_specular; break;	// (lit: .a is the emissive share)
		case TA_TEMP: v = g_temp; break;
		default: v = vec4(1.0); break;
	}
	if ((arg & TA_COMPLEMENT) != 0) v = 1.0 - v;
	if ((arg & TA_ALPHAREPLICATE) != 0) v = vec4(v.a);
	return v;
}

// One D3DTOP_* operation (on vec4; the caller picks rgb or a).
vec4 Op(int op, vec4 a1, vec4 a2, vec4 a0)
{
	switch (op) {
		case 2: return a1;											// SELECTARG1
		case 3: return a2;											// SELECTARG2
		case 4: return a1 * a2;										// MODULATE
		case 5: return a1 * a2 * 2.0;								// MODULATE2X
		case 6: return a1 * a2 * 4.0;								// MODULATE4X
		case 7: return a1 + a2;										// ADD
		case 8: return a1 + a2 - 0.5;								// ADDSIGNED
		case 9: return (a1 + a2 - 0.5) * 2.0;						// ADDSIGNED2X
		case 10: return a1 - a2;									// SUBTRACT
		case 11: return a1 + a2 - a1 * a2;							// ADDSMOOTH
		case 12: return mix(a2, a1, in_diffuse.a);					// BLENDDIFFUSEALPHA
		case 13: return mix(a2, a1, g_texture.a);					// BLENDTEXTUREALPHA
		case 14: return mix(a2, a1, tfactor.a);						// BLENDFACTORALPHA
		case 15: return a1 + a2 * (1.0 - g_texture.a);				// BLENDTEXTUREALPHAPM
		case 16: return mix(a2, a1, g_current.a);					// BLENDCURRENTALPHA
		case 17: return a1;											// PREMODULATE (approximation)
		case 18: return vec4(a1.rgb + a1.a * a2.rgb, a1.a);			// MODULATEALPHA_ADDCOLOR
		case 19: return vec4(a1.rgb * a2.rgb + a1.a, a1.a);			// MODULATECOLOR_ADDALPHA
		case 20: return vec4(a1.rgb + (1.0 - a1.a) * a2.rgb, a1.a);	// MODULATEINVALPHA_ADDCOLOR
		case 21: return vec4((1.0 - a1.rgb) * a2.rgb + a1.a, a1.a);	// MODULATEINVCOLOR_ADDALPHA
		case 24: {													// DOTPRODUCT3
			float d = clamp(dot(a1.rgb - 0.5, a2.rgb - 0.5) * 4.0, 0.0, 1.0);
			return vec4(d);
		}
		case 25: return a0 + a1 * a2;								// MULTIPLYADD
		case 26: return mix(a2, a1, a0);							// LERP
		default: return a1;
	}
}

vec2 Projected(vec4 coords, int flags)
{
	if ((flags & 256) != 0) {	// D3DTTFF_PROJECTED: divide by the last used component
		int count = flags & 0xFF;
		float q = count == 4 ? coords.w : count == 3 ? coords.z : coords.y;
		return coords.xy / q;
	}
	return coords.xy;
}

// D3D9 "vertex" fog as the reference driver evaluates it: per pixel, on the interpolated camera-space
// position (range or depth). Interpolating a per-vertex range fogs the inside of large triangles too much.
float Fog_Factor()
{
	if ((vs_flags.x & VS_FOG) == 0) {
		return 1.0;
	}
	float d = ((vs_flags.x & VS_RANGE_FOG) != 0) ? length(in_view_position) : abs(in_view_position.z);
	float fog = 1.0;
	if (vs_flags.y == 3) {			// D3DFOG_LINEAR
		fog = (fog_params.y - d) / max(fog_params.y - fog_params.x, 1e-6);
	} else if (vs_flags.y == 1) {	// D3DFOG_EXP
		fog = exp(-fog_params.z * d);
	} else if (vs_flags.y == 2) {	// D3DFOG_EXP2
		fog = exp(-(fog_params.z * d) * (fog_params.z * d));
	}
	return clamp(fog, 0.0, 1.0);
}

float Luma(vec3 c)
{
	return dot(c, vec3(0.299, 0.587, 0.114));
}

#ifndef LEAN
// Vehicle dirt (rhi_vehicle_dirt.h, vk_draw.cpp dirt*): value noise in the mesh's own space (CPU-skinned meshes: the
// vehicle's frame), so the dirt sticks to the hull and turns with a wheel. rt_reflect.comp has a copy (Rt_Dirt_*).
float Dirt_Hash(vec3 p)
{
	p = fract(p * 0.3183099 + vec3(0.71, 0.113, 0.419));
	p *= 17.0;
	return fract(p.x * p.y * p.z * (p.x + p.y + p.z));
}

float Dirt_Noise(vec3 x)
{
	vec3 i = floor(x);
	vec3 f = fract(x);
	f = f * f * (3.0 - 2.0 * f);
	return mix(mix(mix(Dirt_Hash(i), Dirt_Hash(i + vec3(1, 0, 0)), f.x), mix(Dirt_Hash(i + vec3(0, 1, 0)), Dirt_Hash(i + vec3(1, 1, 0)), f.x), f.y),
			   mix(mix(Dirt_Hash(i + vec3(0, 0, 1)), Dirt_Hash(i + vec3(1, 0, 1)), f.x), mix(Dirt_Hash(i + vec3(0, 1, 1)), Dirt_Hash(i + vec3(1, 1, 1)), f.x), f.y), f.z);
}

// The dirt's share of the picture at this pixel and its colour: the height gradient (Vehicle_Dirt_Gradient: full below dirt.y,
// gone at dirt.z metres above the ground contact, along the vehicle's up axis) frayed by blotches and speckles, darker wet
// mud in the lowest band (tyres, track links, the skirts' lower edge). On material draws less on smooth paint than on rough
// rubber and none on the glass texels of the map.
float Vehicle_Dirt(vec2 uv, out vec3 rgb)
{
	vec3 world = (inverse_view * vec4(in_view_position, 1.0)).xyz;
	vec3 local = (dirt_object * vec4(in_view_position, 1.0)).xyz;
	float h = dot(world - dirt_ground.xyz, dirt_up.xyz);
	float g = 1.0 - smoothstep(dirt.y, dirt.z, h);
	float blotch = Dirt_Noise(local * 2.6);
	float speck = Dirt_Noise(local * 11.0 + 31.0);
	float n = blotch * 0.65 + speck * 0.35;
	float share = smoothstep(0.15, 0.75, g + (n - 0.5) * 0.8) * dirt.x;
	if (MATERIALS && (material.z > 0.0 || material.y < 0.0)) {
		vec4 map = texture(material_map, uv);
		share *= mix(0.7, 1.1, map.r);
		if (material.y < 0.0) {
			share *= 1.0 - map.a;
		}
	}
	// the dark mud band climbs higher under rain (dirt_ground.w: the ground's wetness; VEHICLE_DIRT_MUD_BAND, _WET)
	float wet = 1.0 - smoothstep(0.05, 0.45 + 0.5 * dirt_ground.w, h + (speck - 0.5) * 0.3);
	rgb = dirt_color.w > 0.5 ? vec3(1.0, 0.0, 0.0) : dirt_color.rgb * mix(1.0, 0.55, wet) * mix(0.9, 1.1, blotch);
	if (dirt_color.w > 0.5) {
		share = max(share, 0.25);		// (debug: every dirt draw shows)
	}
	return (isnan(share) || isinf(share)) ? 0.0 : clamp(share, 0.0, 1.0);
}
#endif

// Parallax mapping: the march reads normal_map's alpha with the triangle's own UV derivatives (the shifted UV jumps at the
// relief's edges; its screen derivatives would pick wrong mip levels there).
vec2 g_parallax_dx = vec2(0.0), g_parallax_dy = vec2(0.0);
#define PARALLAX_HEIGHT(at) textureGrad(normal_map, at, g_parallax_dx, g_parallax_dy).a
#include "parallax.glsl"
#include "wear.glsl"

// Where the eye ray meets the relief of the picture (stage 0's, or stage 1's on a lightmapped draw; vk_parallax.h). The triangle's own plane from the screen
// derivatives of the position (prelit meshes may carry no normals; the depth buffer keeps the flat triangle), the UV
// gradients in metres from it (Bump_Factor's cotangent frame divided by its determinant). 'shade' (parallax.y, no raster
// bump, a sun): relief_normal receives the setup's normal where the ray met the relief and self_shadow how much of the sun
// the relief itself keeps from it (0..1); main scales the colour by the relief's light over the flat face's.
vec2 Parallax_Pixel(vec2 uv, bool shade, out vec3 relief_normal, out vec3 face, out float self_shadow)
{
	vec3 p = in_view_position;
	vec3 dp1 = dFdx(p), dp2 = dFdy(p);
	vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
	g_parallax_dx = duv1;
	g_parallax_dy = duv2;
	relief_normal = vec3(0.0);
	self_shadow = 0.0;
	face = cross(dp1, dp2);
	if (dot(face, face) < 1e-24) {
		return uv;
	}
	face = normalize(face);
	if (dot(face, p) > 0.0) {
		face = -face;		// toward the eye (camera space: at the origin)
	}
	vec3 dp2perp = cross(dp2, face), dp1perp = cross(face, dp1);
	float det = dot(dp1, dp2perp);
	if (abs(det) < 1e-20) {
		return uv;
	}
	vec3 grad_u = (dp2perp * duv1.x + dp1perp * duv2.x) / det;
	vec3 grad_v = (dp2perp * duv1.y + dp1perp * duv2.y) / det;
	float eye_distance = length(p);
	vec3 ray = p / max(eye_distance, 1e-6);
	float cos_view = -dot(face, ray);
	float fade = Parallax_Fade(eye_distance, cos_view);
	if (!(fade > 0.0)) {
		return uv;
	}
	vec2 hit = Parallax_Uv(uv, Parallax_Span(vec2(dot(grad_u, ray), dot(grad_v, ray)), dot(face, ray), parallax.x, fade), Parallax_Steps(cos_view));
	if (any(isnan(hit)) || any(isinf(hit))) {
		return uv;
	}
	if (shade && dot(grad_u, grad_u) > 1e-20 && dot(grad_v, grad_v) > 1e-20) {
		vec4 map = textureGrad(normal_map, hit, duv1, duv2);
		vec3 m = map.xyz * 2.0 - 1.0;
		vec3 t = normalize(grad_u - face * dot(face, grad_u)), b = normalize(grad_v - face * dot(face, grad_v));
		relief_normal = normalize(t * m.x + b * m.y + face * max(m.z, 1e-3));
		vec3 l = normalize(parallax_sun.xyz);
		float sun_up = dot(face, l);
		if (sun_up > 0.05) {
			self_shadow = Parallax_Shadow(hit, map.a, Parallax_Span(vec2(dot(grad_u, l), dot(grad_v, l)), -sun_up, parallax.x, fade));
		}
	}
	return hit;
}

// The generated material map's texel: with parallax at the shifted UV, read with the triangle's own derivatives.
vec4 Material_Texel(vec2 uv, bool parallax_on)
{
	return parallax_on ? textureGrad(material_map, uv, g_parallax_dx, g_parallax_dy) : texture(material_map, uv);
}

// Generated normal maps: the vertex lighting's diffuse share recomputed per pixel with the smooth and the
// bumped normal (the draw's lights, as ffp.vert); the colour is scaled by their ratio. Tangents come from
// screen derivatives of position and UV (cotangent frame), so no tangent data is needed. With parallax the map is read at
// map_uv (where the eye ray met the relief) with uv's derivatives.
float Bump_Factor(vec2 uv, vec2 map_uv, bool parallax_on, out vec3 bumped_normal)
{
	vec3 p = in_view_position;
	vec3 n = normalize(in_view_normal);
	bumped_normal = n;
	vec3 dp1 = dFdx(p), dp2 = dFdy(p);
	vec2 duv1 = dFdx(uv), duv2 = dFdy(uv);
	vec3 dp2perp = cross(dp2, n), dp1perp = cross(n, dp1);
	vec3 t = dp2perp * duv1.x + dp1perp * duv2.x;
	vec3 b = dp2perp * duv1.y + dp1perp * duv2.y;
	float scale = max(dot(t, t), dot(b, b));
	if (scale < 1e-20) {
		return 1.0;
	}
	scale = inversesqrt(scale);
	vec3 m = (parallax_on ? textureGrad(normal_map, map_uv, duv1, duv2) : texture(normal_map, uv)).xyz * 2.0 - 1.0;
	vec3 bumped = normalize(t * scale * m.x + b * scale * m.y + n * m.z);
	bumped_normal = bumped;
	float smooth_light = 0.0, bumped_light = 0.0;
	float ambient = Luma(global_ambient.rgb) + Luma(mat_emissive.rgb) + 0.02;
	for (int i = 0; i < vs_flags.z; ++i) {
		Light light = lights[i];
		vec3 l;
		float attenuation = 1.0;
		int type = int(light.position.w);
		if (type == 3) {
			l = -light.direction.xyz;
		} else {
			vec3 delta = light.position.xyz - p;
			float d = length(delta);
			if (d > light.direction.w) {
				continue;
			}
			l = delta / max(d, 1e-6);
			attenuation = 1.0 / max(light.attenuation.x + light.attenuation.y * d + light.attenuation.z * d * d, 1e-6);
			if (type == 2) {
				float rho = dot(-l, light.direction.xyz);
				attenuation *= rho > light.spot.x ? 1.0 : (rho <= light.spot.y ? 0.0 :
					pow((rho - light.spot.y) / max(light.spot.x - light.spot.y, 1e-6), light.attenuation.w));
			}
		}
		float c = attenuation * Luma(light.diffuse.rgb);
		ambient += attenuation * Luma(light.ambient.rgb);
		smooth_light += c * max(dot(n, l), 0.0);
		bumped_light += c * max(dot(bumped, l), 0.0);
	}
	return clamp((bumped_light + ambient) / (smooth_light + ambient), 0.5, 1.6);
}

// Ground textures stretch one picture over many metres: up close its texels are as big as a hand. The same
// picture, much finer and turned, supplies the missing grain: its brightness against its own surroundings.
float Ground_Layer(vec2 uv, float scale, float angle, float texels)
{
	float c = cos(angle), s = sin(angle);
	vec2 fine = mat2(c, s, -s, c) * uv * scale;
	float near = textureQueryLod(tex0, uv).y + log2(scale);		// this layer's mip level: fades out before it blurs
	float strength = 1.0 - smoothstep(0.5, 3.0, near);
	if (strength <= 0.0) {
		return 1.0;
	}
	float around = Luma(textureLod(tex0, fine, max(texels - 4.5, 0.0)).rgb);
	float grain = Luma(texture(tex0, fine).rgb) / max(around, 0.03);
	return mix(1.0, clamp(grain, 0.45, 1.7), strength);
}

float Ground_Detail(vec2 uv)
{
	float texels = log2(float(textureSize(tex0, 0).x));
	float close = 1.0 - smoothstep(-0.5, 1.0, textureQueryLod(tex0, uv).y);		// only where the picture itself runs out
	float detail = Ground_Layer(uv, 5.3, 0.7, texels) * mix(1.0, Ground_Layer(uv, 21.7, 2.1, texels), 0.8);
	return mix(1.0, detail, motion_misc.w * mix(0.35, 1.0, close));
}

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

// Concrete, brick, metal: grain finer than the picture's texels, each octave gone before it would shimmer.
float Grain(vec2 uv)
{
	vec2 texel = uv * vec2(textureSize(tex0, 0));
	float width = max(length(dFdx(texel)), length(dFdy(texel)));		// texels per pixel
	float sum = 0.0;
	float size = 5.0, amount = 0.16;
	for (int k = 0; k < 4; ++k) {
		sum += (Value_Noise(texel / size + float(k) * 17.3) - 0.5) * amount * (1.0 - smoothstep(0.25, 0.6, width / size));
		size *= 0.42;
		amount *= 0.9;
	}
	return 1.0 - sum * motion_misc.w * 1.6;
}

// Close-range detail (vk_detail.h): the surface type's tile, mapped in world space on the plane the surface faces most
// (blended where it faces two), in two layers (coarse, and finer and turned against repetition), multiplied in as
// 2 x tile under the fade end. Explicit gradients: the planes are picked per pixel. Returns the colour factor.
vec3 Detail_Plane(vec2 p, vec2 dx, vec2 dy)
{
	const mat2 turn = mat2(0.8, 0.6, -0.6, 0.8);
	vec2 fine = turn * p * detail.z;
	vec3 coarse_texel = textureGrad(detail_tile, p, dx, dy).rgb;
	vec3 fine_texel = textureGrad(detail_tile, fine, turn * dx * detail.z, turn * dy * detail.z).rgb;
	return mix(coarse_texel, fine_texel, 0.4);
}

float g_detail_tile = 0.5;		// Detail_Factor: the tile's brightness at this pixel (0.5: no change)
float g_detail_blend = 0.0;		// Detail_Factor: Detail_Blend at this pixel

vec3 Detail_Factor()
{
	vec3 world = (inverse_view * vec4(in_view_position, 1.0)).xyz * detail.y;		// in tiles
	vec3 dx = dFdx(world), dy = dFdy(world);
	vec3 face = cross(dx, dy);
	vec3 n = dot(in_view_normal, in_view_normal) > 1e-8 ? (inverse_view * vec4(in_view_normal, 0.0)).xyz : face;
	vec3 w = abs(n) / max(length(n), 1e-6);
	w = w * w * w * w;
	w /= max(w.x + w.y + w.z, 1e-6);
	vec3 tile = vec3(0.0);
	if (w.z > 0.02) {
		tile += w.z * Detail_Plane(world.xy, dx.xy, dy.xy);
	}
	if (w.x > 0.02) {
		tile += w.x * Detail_Plane(world.yz, dx.yz, dy.yz);
	}
	if (w.y > 0.02) {
		tile += w.y * Detail_Plane(world.xz, dx.xz, dy.xz);
	}
	tile /= max(dot(w, vec3(greaterThan(w, vec3(0.02)))), 1e-6);
	float blend = 1.0 - smoothstep(0.0, 1.0, length(in_view_position) * detail.w);		// Detail_Blend
	vec3 factor = mix(vec3(1.0), 2.0 * tile, blend * detail.x);
	g_detail_tile = dot(tile, vec3(1.0 / 3.0));
	g_detail_blend = blend;
	return any(isnan(factor)) || any(isinf(factor)) ? vec3(1.0) : factor;
}

// Generated materials: GGX distribution times the height-correlated Smith visibility times f0, times N.L and the strength,
// capped. CPU reference and constants: vk_materials.h Material_Highlight (keep in step).
float Material_Highlight(vec3 n, vec3 v, vec3 l, float roughness, float f0, float strength, float fresnel)
{
	float nl = min(dot(n, l), 1.0), nv = min(dot(n, v), 1.0);
	if (nl <= 0.0 || nv <= 0.0 || strength <= 0.0) {
		return 0.0;
	}
	float r = clamp(roughness, 0.25, 1.0);		// MATERIAL_MIN_ROUGHNESS
	float a = max(r * r, 1e-3);
	float a2 = a * a;
	float nh = clamp(dot(n, normalize(l + v)), 0.0, 1.0);
	float dd = nh * nh * (a2 - 1.0) + 1.0;
	float d = a2 / (3.14159265 * dd * dd);
	float vd = nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2);
	float vh = clamp(dot(v, normalize(l + v)), 0.0, 1.0);
	float f = mix(f0, f0 + (1.0 - f0) * pow(1.0 - vh, 5.0), fresnel);
	return min(d * (0.5 / max(vd, 1e-5)) * max(f, 0.0) * nl * strength, 0.6);		// MATERIAL_MAX_HIGHLIGHT
}

// Glass reflection (vk_glass.h, keep in step): what the sky adds to a glass texel and the sun's glint, per the CPU reference.
float Glass_Fresnel(float nv)
{
	float m = 1.0 - clamp(nv, 0.0, 1.0);
	return 0.04 + 0.96 * m * m * m * m * m;		// GLASS_F0
}

vec3 Glass_Sky(float up)
{
	// fall[1] horizon colour, fall[2] zenith colour (vk_draw.cpp); below the horizon the darker ground (GLASS_GROUND 0.35,
	// GLASS_GROUND_FADE 4)
	return up >= 0.0 ? mix(fall[1].rgb, fall[2].rgb, sqrt(min(up, 1.0))) : mix(fall[1].rgb, fall[1].rgb * 0.35, min(-up * 4.0, 1.0));
}

float Glass_Glint(vec3 n, vec3 v, vec3 l, float roughness)
{
	float nl = min(dot(n, l), 1.0), nv = min(dot(n, v), 1.0);
	if (nl <= 0.0 || nv <= 0.0) {
		return 0.0;
	}
	float a = max(max(roughness, 0.08) * max(roughness, 0.08), 1e-3);		// GLASS_MIN_ROUGHNESS
	float a2 = a * a;
	float nh = clamp(dot(n, normalize(l + v)), 0.0, 1.0);
	float dd = nh * nh * (a2 - 1.0) + 1.0;
	float d = a2 / (3.14159265 * dd * dd);
	float vd = nl * sqrt(nv * nv * (1.0 - a2) + a2) + nv * sqrt(nl * nl * (1.0 - a2) + a2);
	return clamp(d * (0.5 / max(vd, 1e-5)) * Glass_Fresnel(nv) * nl, 0.0, 2.0);		// GLASS_MAX_GLINT
}

bool Alpha_Test(float alpha)
{
	float a = floor(alpha * 255.0 + 0.5);
	float ref = misc.y;
	switch (ps_flags.x) {
		case 1: return false;		// NEVER
		case 2: return a < ref;		// LESS
		case 3: return a == ref;	// EQUAL
		case 4: return a <= ref;	// LESSEQUAL
		case 5: return a > ref;		// GREATER
		case 6: return a != ref;	// NOTEQUAL
		case 7: return a >= ref;	// GREATEREQUAL
		default: return true;		// ALWAYS / off
	}
}

// Waterfalls (vk_water.cpp; fall[] in ffp_common.glsl). The game scrolls one picture over a sheet at one speed. Here
// streaks and clots of several sizes fall at their own speeds, together with the same picture drawn out along the
// fall, and decide where the sheet is white foam and where it is thin, see-through water.

// Streaks of 'size' metres (across, along), or their mean where they get finer than the pixels.
float Streaks(vec2 p, vec2 size, vec2 footprint, float seed)
{
	float finest = max(footprint.x / size.x, footprint.y / size.y);
	return mix(Value_Noise(p / size + seed), 0.5, smoothstep(0.35, 1.0, finest));
}

vec4 Fogged(vec4 color)
{
	if (ps_flags.y != 0) {
		color.rgb = mix(fog_color.rgb, color.rgb, Fog_Factor());
	}
	return color;
}

// How far behind this fragment the opaque world is (m, along the view axis). d = (z p22 + p32) / (z p23) in both
// handednesses: the game's camera is right-handed (p23 = -1, view z negative in front). Reference and tests:
// Soft_Particle_Behind in vk_soft_particles.h.
float Behind(void)
{
	float d = texelFetch(particle_depth, ivec2(gl_FragCoord.xy), 0).r;
	float q = d * proj[2][3] - proj[2][2];
	float scene_z = proj[3][2] / (abs(q) < 1e-7 ? (proj[2][3] < 0.0 ? 1e-7 : -1e-7) : q);
	return (scene_z - in_view_position.z) * proj[2][3];
}

// Lit particles without ray tracing (vk_particle_light.h, particle_params.z = 2): the sprite lit by the sun, relative to the
// look it was authored for. Each pixel gets an approximate normal from the alpha gradient (the puff's edges face sideways,
// its middle the camera): the side facing the sun brightens; the side away darkens where dense and glows where thin.
// Light above the authored look is added in the sun's colour (the game's smoke is dark soot). material_sun_color = the
// sun's colour. Reference and tests: Particle_Normal, Particle_Sun_Term, Particle_Shared_Light, Particle_Shared_Glow.
// share: the sun's share (Particle_Sun_Share without ray tracing; Particle_Rt_Pixel_Share with it, after the RT vertex light).
// main takes the alpha derivatives in uniform control flow (a branch on the draw constants), before any discard.
vec3 Particle_Raster_Lit(vec3 color, float density, vec2 alpha_d, float share)
{
	if (particle_sun.w < 0.5) {
		return color;
	}
	alpha_d = vec2(isnan(alpha_d.x) ? 0.0 : alpha_d.x, isnan(alpha_d.y) ? 0.0 : alpha_d.y);
	float g = length(alpha_d);
	float tilt = 0.8 * min(g / 0.03, 1.0);		// PARTICLE_NORMAL_TILT, PARTICLE_GRADIENT_FULL
	vec2 xy = g > 1e-6 ? vec2(-alpha_d.x, alpha_d.y) / g * tilt : vec2(0.0);
	vec3 n = vec3(xy, sqrt(max(1.0 - dot(xy, xy), 0.0)));		// view space, +z towards the camera
	vec3 to_sun = transpose(mat3(inverse_view)) * particle_sun.xyz;		// world -> view (rigid)
	float c = dot(n, to_sun) * inversesqrt(max(dot(to_sun, to_sun), 1e-8));
	c = isnan(c) ? 0.0 : clamp(c, -1.0, 1.0);
	float d = clamp(density, 0.0, 1.0);
	float front = max(c, 0.0), back = max(-c, 0.0);
	float body = 1.0 + 0.5 * front - d * (0.12 + 0.45 * back);		// PARTICLE_LIT_GAIN, PARTICLE_SELF_SHADE, PARTICLE_BACK_SHADE
	float term = clamp(body + (1.0 - d) * 1.0 * back * (0.5 + 0.5 * back), 0.0, 1.5);		// PARTICLE_RIM, PARTICLE_SUN_TERM_MAX
	if (!(share > 0.0)) {
		return color;
	}
	share = min(share, 1.0);
	float factor = clamp(1.0 + share * (term - 1.0), 0.25, 1.5);		// PARTICLE_LIGHT_MIN (Particle_Raster_Light)
	float glow = min(share * max(term - 1.0, 0.0) * 1.0, 0.35);		// PARTICLE_GLOW, PARTICLE_GLOW_MAX (Particle_Raster_Glow)
	return color * factor + material_sun_color.rgb * glow;
}

vec3 Fall_Light(vec3 baked)
{
	return max(baked, particle_ambient.rgb * 0.35);		// the bake leaves some vertices black
}

vec4 Fall_Sheet(void)
{
	bool creek = fall[0].x > 1.5;
	float time = fall[0].y;
	vec2 uv = in_tex0.xy - fall[2].zw;		// without the game's scrolling
	if (fall[0].z < 0.5) {
		uv = uv.yx;
	}
	vec2 p = vec2(uv.x * fall[1].z, uv.y * fall[0].w * fall[1].w);		// metres across, downstream
	vec2 footprint = vec2(length(vec2(dFdx(p.x), dFdy(p.x))), length(vec2(dFdx(p.y), dFdy(p.y))));
	float width = (fall[1].y - fall[1].x) * fall[1].z;
	float scale = clamp(width / 9.0, 0.4, 1.4);		// a spout's streaks are finer than a river's
	float speed = (creek ? 3.6 : 7.5) * mix(0.6, 1.0, clamp(scale, 0.0, 1.0));
	float stretch = creek ? 0.45 : 1.0;
	float z = (inverse_view * vec4(in_view_position, 1.0)).z;
	float above = z - fall[2].x;									// the pool
	float drop = clamp((fall[2].y - z) / max(fall[2].y - fall[2].x, 1.0), 0.0, 1.0);

	vec2 q = p;
	q.x += (Value_Noise(vec2(p.x * 0.6, (p.y - time * speed * 0.8) * 0.22) / scale) - 0.5) * 0.8 * scale;
	float sheet = Streaks(q - vec2(0.0, time * speed * 0.78), vec2(1.5, 9.0 * stretch) * scale, footprint, 3.1);
	vec2 strand_size = vec2(0.42, 4.2 * stretch) * scale;
	vec2 strand_at = q - vec2(0.0, time * speed);
	float strand = Streaks(strand_at, strand_size, footprint, 17.7);
	float thread = Streaks(q - vec2(0.0, time * speed * 1.28), vec2(0.13, 1.7 * stretch) * scale, footprint, 41.3);
	float clot = Streaks(q - vec2(0.0, time * speed * 1.1), vec2(0.34, 0.75) * scale, footprint, 71.9);

	// The game's own picture: its foam drawn out along the fall, twice.
	vec2 unit = vec2(fall[1].z, fall[1].w * fall[0].w);
	vec2 first = vec2(q.x, (q.y - time * speed) * (creek ? 0.8 : 0.5)) / unit;
	vec2 second = vec2(q.x * 1.7 + 3.1, (q.y - time * speed * 1.27) * (creek ? 1.1 : 0.8)) / unit;
	if (fall[0].z < 0.5) {
		first = first.yx;
		second = second.yx;
	}
	vec3 picture = texture(tex0, first).rgb * 0.55 + texture(tex0, second).rgb * 0.45;
	vec3 mean = textureLod(tex0, vec2(0.5), 16.0).rgb;
	float lace = clamp((Luma(picture) - Luma(mean)) * 2.2 + 0.5, 0.0, 1.0);

	float behind = Behind();
	float contact = creek ? 0.0 : 1.0 - smoothstep(0.1, 1.2, behind);					// water running over rock
	float splash = (1.0 - smoothstep(0.0, 2.6 * scale, above)) * smoothstep(-5.0, -2.5, above);				// about to hit the pool
	float f = lace * 0.40 + sheet * 0.16 + strand * 0.26 + thread * 0.26 + clot * 0.14;		// 0.6 on average
	f += (creek ? 0.13 + (lace - 0.5) * 0.3 : 0.06) + drop * 0.10 + contact * 0.24 + splash * 0.22;
	float foam = smoothstep(0.52, 0.98, f);

	// Relief: the strands catch the light on one side.
	float side = strand - Streaks(strand_at + vec2(0.1 * scale, 0.0), strand_size, footprint, 17.7);
	float relief = clamp(1.0 + side * 0.9 + (thread - 0.5) * 0.25, 0.6, 1.4);
	vec3 light = Fall_Light(in_diffuse.rgb);
	vec3 water = mean * vec3(0.68, 0.79, 0.81) * (0.75 + 0.5 * lace);
	vec3 white = mix(vec3(0.80, 0.86, 0.91), picture / max(Luma(picture), 0.05), 0.25);
	vec3 color = mix(water, white, foam) * light * relief;
	// Glints where the baked light says the sun gets there.
	if (particle_sun.w > 0.5) {
		float glint = thread * clot;
		color += light * light * smoothstep(0.5, 0.8, glint + side * 0.5) * 0.14;
	}

	// As see-through as the game's sheet on the whole: some falls hide a cave.
	float cover = textureLod(tex0, vec2(0.5), 16.0).a;
	float alpha = mix(clamp(cover * (creek ? 0.95 : 0.8) + (sheet - 0.5) * 0.35, 0.3, 0.95), 0.98, foam);
	if (!creek) {
		// Ragged sides instead of the picture's straight border.
		float from_side = min(uv.x - fall[1].x, fall[1].y - uv.x) * fall[1].z;
		float left = uv.x - fall[1].x < fall[1].y - uv.x ? 0.0 : 37.0;
		float rag = Value_Noise(vec2(left, (p.y - time * speed) / (2.6 * scale))) * 0.6 + Value_Noise(vec2(left + 9.0, (p.y - time * speed * 1.15) / (0.8 * scale))) * 0.4;
		float inset = rag * 1.3 * scale * mix(1.0, 0.35, splash);
		alpha *= smoothstep(inset * 0.5, inset + 0.55 * scale, from_side + (thread - 0.5) * 0.3 * scale);
	}
	alpha *= clamp(behind / 0.3, 0.0, 1.0);			// no hard line where rocks cut through
	alpha *= in_diffuse.a;
	return vec4(clamp(color, 0.0, 1.5), clamp(alpha, 0.0, 1.0));
}

vec4 Fall_Mist(void)
{
	float r2 = dot(in_tex0.xy, in_tex0.xy);
	float time = fall[0].y;
	vec2 n = in_tex0.xy * 1.3 + in_tex0.z;
	float noise = Value_Noise(n * 1.2 - vec2(0.0, time * 0.35)) * 0.6 + Value_Noise(n * 2.9 + vec2(7.0, -time * 0.6)) * 0.4;
	float body = clamp(1.0 - r2, 0.0, 1.0);
	float alpha = in_diffuse.a * body * body * smoothstep(0.15, 0.85, noise + body * 0.25) * 1.5;
	alpha *= clamp(Behind() / 1.2, 0.0, 1.0);
	return Fogged(vec4(Fall_Light(in_diffuse.rgb) * vec3(0.88, 0.93, 0.97), clamp(alpha, 0.0, 1.0)));
}

vec4 Fall_Foam(void)
{
	float time = fall[0].y;
	vec2 p = in_tex0.xy, half_size = in_tex0.zw;
	vec2 r = p / max(half_size, vec2(0.01));
	float mask = 1.0 - smoothstep(0.25, 1.0, length(r));
	vec2 drift = vec2(p.x - sign(p.x) * time * 0.25, p.y - time * 0.9);		// carried away from the fall
	float footprint = max(length(dFdx(p)), length(dFdy(p)));
	float noise = Streaks(drift, vec2(0.9), vec2(footprint), 5.0) * 0.5 + Streaks(drift * mat2(0.8, 0.6, -0.6, 0.8) + time * 0.2, vec2(0.33), vec2(footprint), 11.0) * 0.3 +
		Streaks(drift, vec2(0.12), vec2(footprint), 23.0) * 0.2;
	float foam = smoothstep(0.62, 0.95, noise + mask * 0.5) * smoothstep(0.0, 0.2, mask);
	return Fogged(vec4(Fall_Light(in_diffuse.rgb) * vec3(0.86, 0.92, 0.96), foam * 0.8));
}

// Raster water (vk_water_raster.h; special material 9, vk_draw.cpp) where rt_water.comp does not run: the same waves,
// Fresnel and glint as that pass, the reflected sky from the sky's colours instead of a mirror ray, and the depth behind
// the surface (the soft particles' depth copy) instead of a refraction ray for the shallows and the shore foam.
// fall[0]: y time (s), z 1 = depth known + 2 = alpha blended, w strength; fall[1]: horizon colour, clarity (m);
// fall[2]: sky colour, wave strength; material_sun_color: sun colour, w 1 = night. Keep in step with vk_water_raster.h.
vec2 Water_Slope(vec2 x, float time, float distance)
{
	const vec2 dirs[6] = vec2[6](vec2(0.94, 0.34), vec2(0.62, -0.78), vec2(-0.37, 0.93), vec2(0.17, 0.98), vec2(0.86, -0.51), vec2(-0.71, -0.70));
	const float lengths[6] = float[6](9.0, 6.3, 4.1, 2.7, 1.1, 0.7);
	const float heights[6] = float[6](0.10, 0.07, 0.045, 0.03, 0.008, 0.005);
	vec2 slope = vec2(0.0);
	for (int i = 0; i < 6; ++i) {
		float k = 6.2831853 / lengths[i];
		float speed = sqrt(9.81 / k);
		float fade = clamp(1.0 - distance / (lengths[i] * 12.0), 0.0, 1.0);		// short waves go first (aliasing)
		float phase = k * dot(dirs[i], x) - speed * k * time;
		slope += dirs[i] * (heights[i] * k * cos(phase) * fade);
	}
	return slope * fall[2].w / (1.0 + distance / 60.0);		// (far swells would band the reflected sky)
}

// The swash of the shore foam: its reach advances and recedes with a slow period, the phase drifting along the shore
// (rt_water.comp shore_swash, keep in step).
float Shore_Swash(vec2 xy, float time)
{
	float phase = Value_Noise(xy * 0.08) * 6.2831853 + Value_Noise(xy * 0.31 + 17.0) * 1.5;
	return 0.5 + 0.5 * cos(6.2831853 * time / 8.0 + phase);		// period 8 s
}

vec4 Water_Raster(vec4 base, float sun_shadow)
{
	float time = fall[0].y;
	bool have_depth = mod(fall[0].z, 2.0) > 0.5;
	bool blended = fall[0].z > 1.5;
	vec3 world = (inverse_view * vec4(in_view_position, 1.0)).xyz;
	// Steep triangles of a water surface (a creek's falls) keep their own look (Water_Flat_Triangle).
	vec3 face = cross(dFdx(world), dFdy(world));
	if (!(abs(face.z) > 0.87 * length(face))) {
		return base;
	}
	vec3 eye = (inverse_view * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec3 to_surface = world - eye;
	float distance = length(to_surface);
	vec3 view_dir = to_surface / max(distance, 1e-4);
	vec2 slope = Water_Slope(world.xy, time, distance);
	vec3 normal = normalize(vec3(-slope, 1.0));
	float cosine = clamp(dot(-view_dir, normal), 0.0, 1.0);
	float m = 1.0 - cosine;
	float fresnel = 0.02 + 0.98 * m * m * m * m * m;		// Water_Fresnel

	// The sky in the waves: horizon colour low, the sky's colour higher up.
	vec3 direction = reflect(view_dir, normal);
	direction.z = max(direction.z, 0.02);
	direction = normalize(direction);
	vec3 reflection = mix(fall[1].rgb, fall[2].rgb, sqrt(clamp(direction.z, 0.0, 1.0)));

	// How deep the water is along the vertical, from the depth behind the surface (Behind is along the view axis).
	float depth = 1e6;
	if (have_depth) {
		float along = abs(normalize(in_view_position).z);
		depth = max(Behind(), 0.0) / max(along, 0.05) * max(-view_dir.z, 0.0);
	}
	float clarity = fall[1].w;
	float transmit = clarity > 0.0 ? exp(-depth / clarity) : 0.0;		// Water_Transmittance
	vec3 deep = base.rgb * vec3(0.50, 0.68, 0.72);		// the game's water colour, deeper and blue-green
	vec3 body;
	float alpha = 1.0;
	if (blended) {
		// The ground behind shows through the shallows by the blend.
		body = deep;
		alpha = 1.0 - transmit * (1.0 - fresnel);
	} else {
		body = mix(deep, base.rgb * 1.15, transmit);		// opaque: the shallows keep the picture's own light colour
	}
	vec3 water = mix(body, reflection, fresnel * 0.8);		// (the sky's colour stands in for a mirror: not all of it)

	// Shore foam (Shore_Foam), broken up by drifting noise; its reach follows the swash (Shore_Swash).
	float reach = 1.5 * mix(0.55, 1.15, Shore_Swash(world.xy, time));
	if (have_depth && depth < reach) {
		float t = clamp(depth / reach, 0.0, 1.0);
		float edge = 1.0 - t * t * (3.0 - 2.0 * t);
		float n = Value_Noise(world.xy * 2.2 + vec2(time * 0.35, -time * 0.21)) * 0.6 + Value_Noise(world.xy * 6.1 - vec2(time * 0.5, time * 0.4)) * 0.4;
		float foam = smoothstep(0.55, 0.75, n + edge * 0.6) * edge;
		vec3 light = particle_sun.w > 0.5 && material_sun_color.w < 0.5 ? vec3(0.65) + material_sun_color.rgb * 0.35 : vec3(0.35);
		water = mix(water, light * mix(0.6, 1.0, sun_shadow), foam * 0.8);
		alpha = max(alpha, foam * 0.8);
	}

	// The sun's glint, where the sun shadow maps (if on) leave the sun.
	if (particle_sun.w > 0.5) {
		vec3 sun = normalize(particle_sun.xyz);
		float c = max(dot(direction, sun), 0.0);
		float spec = pow(c, 600.0) * 6.0 + pow(c, 60.0) * 0.15;
		vec3 glint = material_sun_color.rgb * spec * fresnel * 4.0 * sun_shadow;
		water += glint;
		alpha = max(alpha, clamp(Luma(glint), 0.0, 1.0));
	}
	vec4 result = vec4(water, blended ? alpha : base.a);
	result = mix(base, result, clamp(fall[0].w, 0.0, 1.0));
	return any(isnan(result)) || any(isinf(result)) ? base : result;
}

// Wet sand along shores (vk_shore.h, keep in step; docs/RHI_DESIGN.md "Shoreline: wet sand band"): level ground within a few
// metres of the water, measured across the ground (the distance map in particle_depth: ground under a body's level is water),
// is darker and glossier. The band's inner edge reaches further up the beach and back with the swash of the shore foam
// (Shore_Swash, the same phase along the shore), its top edge is ragged. Not up a cliff (SHORE_DISTANCE_MAX_HEIGHT above the
// nearest body's level), not on walls and dock sides. The sky's colour stands in for the reflection, plus the sun's glint.
vec3 Shore_Wet(vec3 color, float sun_shadow)
{
	vec3 world = (inverse_view * vec4(in_view_position, 1.0)).xyz;
	vec3 face = cross(dFdx(world), dFdy(world));		// (uniform control flow: shore.x is per draw)
	float face_length = length(face);
	float level_ground = face_length > 1e-12 ? smoothstep(0.75, 0.9, abs(face.z) / face_length) : 0.0;
	float height = 1e9;
	for (int i = 0; i < 4; ++i) {
		vec4 box = shore_box[i];
		if (all(greaterThanEqual(world.xy, box.xy - 20.0)) && all(lessThanEqual(world.xy, box.zw + 20.0))) {		// SHORE_MARGIN + SHORE_MAP_RANGE
			float h = world.z - shore_level[i];
			height = abs(h) < abs(height) ? h : height;
		}
	}
	float distance = shore_map.z > 0.0 ? texture(particle_depth, (world.xy - shore_map.xy) * shore_map.zw).r * 16.0 : 99.0;		// SHORE_MAP_RANGE
	if (shore.z > 2.5) {		// OPENW3D_SHORE_WET_DEBUG=3: the map (red < 1 m, yellow < 4 m, white < 8 m), dim above the height limit
		return vec3(distance < 1.0 ? 1.0 : 0.0, distance < 4.0 ? 1.0 : 0.0, distance < 8.0 ? 1.0 : 0.0) * (height < 1.6 ? 1.0 : 0.3);
	}
	if (distance > 8.0 || height > 1.6 || height < -3.0 || level_ground <= 0.0) {		// SHORE_DISTANCE_MAX_HEIGHT + fade
		return shore.z > 0.5 ? color * 0.5 : color;
	}
	float swash = Shore_Swash(world.xy, shore.y);
	float ragged = Value_Noise(world.xy * 1.7) - 0.5;
	// Shore_Distance_Wetness: SHORE_WET_DISTANCE (shore.w) +- SHORE_SWASH_DISTANCE, a ragged edge, fading over SHORE_DISTANCE_FADE;
	// within SHORE_ALWAYS_WET wet whatever the swash.
	float reach = shore.w + 1.0 * (2.0 * swash - 1.0) + ragged * 0.8 + (Value_Noise(world.xy * 0.45 + 5.0) - 0.5) * 1.0;
	float wet = max(smoothstep(0.0, 1.0, (reach - distance) / 1.0), smoothstep(0.0, 1.0, 1.5 + 1.0 - distance + ragged * 0.6));
	wet *= 1.0 - smoothstep(1.2, 1.6, height);		// SHORE_DISTANCE_MAX_HEIGHT
	float amount = clamp(wet * level_ground * shore.x, 0.0, 1.0);
	if (shore.z > 0.5) {		// OPENW3D_SHORE_WET_DEBUG=1: the wetness in red
		return mix(color * 0.5, vec3(1.0, 0.0, 0.0), amount);
	}
	if (amount <= 0.001) {
		return color;
	}
	float lum = Luma(color);
	vec3 result = color * mix(1.0, 0.62, amount);		// Shore_Darken (SHORE_DARKEN)
	// Gloss: the sky at grazing angles, the sun's glint where the sun reaches.
	vec3 eye = (inverse_view * vec4(0.0, 0.0, 0.0, 1.0)).xyz;
	vec3 v = normalize(world - eye);
	float grazing = pow(1.0 - clamp(-v.z, 0.0, 1.0), 5.0);
	result = mix(result, shore_sky.rgb * clamp(0.25 + lum * 2.0, 0.0, 1.0), amount * (0.03 + 0.30 * grazing));
	if (shore_sun.w > 0.5) {
		vec3 r = reflect(v, vec3(0.0, 0.0, 1.0));
		float glint = pow(max(dot(r, normalize(shore_sun.xyz)), 0.0), 60.0) * (0.05 + 0.6 * grazing);
		result += shore_sun_color.rgb * glint * amount * sun_shadow;
	}
	return any(isnan(result)) || any(isinf(result)) ? color : result;
}

// The level's own tiberium crystals: a few large triangles with a painted picture. The picture says where the
// crystal is bright (and, on "tiber_02", what is crystal at all: green); each triangle is cut into smaller facets.
vec4 Crystal_Mesh(void)
{
	vec3 world = (inverse_view * vec4(in_view_position, 1.0)).xyz;
	vec3 to_eye = normalize((inverse_view * vec4(-in_view_position, 0.0)).xyz);
	vec3 n = cross(dFdx(world), dFdy(world));
	float length_2 = dot(n, n);
	n = length_2 > 1e-24 ? n * inversesqrt(length_2) : to_eye;
	if (dot(n, to_eye) < 0.0) {
		n = -n;
	}
	// Facets: the nearest of a few points scattered around, each with its own tilt; a line between two of them.
	const float size = 0.19;
	vec3 at = world / size, c = floor(at);
	float first = 1e9, second = 1e9;
	vec3 tilt = vec3(0.0);
	for (int i = 0; i < 27; ++i) {
		vec3 cell = c + vec3(i % 3, (i / 3) % 3, i / 9) - 1.0;
		vec3 r = vec3(Crystal_Hash(cell + 3.0), Crystal_Hash(cell + 59.0), Crystal_Hash(cell + 113.0));
		vec3 delta = (cell + r - at) * vec3(1.0, 1.0, 0.13);		// tall and narrow
		float d = dot(delta, delta);
		if (d < first) {
			second = first;
			first = d;
			tilt = (r * 2.0 - 1.0) * vec3(1.0, 1.0, 0.6);
		} else if (d < second) {
			second = d;
		}
	}
	float footprint = length(fwidth(world)) / size;
	float fine = 1.0 - smoothstep(0.15, 0.6, footprint);
	vec3 facet = normalize(n + tilt * 0.42 * fine);
	if (dot(facet, to_eye) < 0.02) {
		facet = n;
	}
	float line = (1.0 - smoothstep(0.0, 1.6, (sqrt(second) - sqrt(first)) / max(footprint, 1e-4))) * fine;
	vec3 picture = texture(tex0, in_tex0.xy).rgb;
	vec3 broad = textureLod(tex0, in_tex0.xy, log2(float(textureSize(tex0, 0).x)) - 4.0).rgb;
	float bright = clamp(0.22 + Luma(broad) * 1.0 + (Luma(picture) - Luma(broad)) * 0.4, 0.0, 1.0);
	float green = fall[0].y > 0.5 ? 1.0 : smoothstep(0.35, 0.8, (picture.g - (picture.r + picture.b) * 0.5) / max(Luma(picture), 0.04));
	vec3 crystal = Crystal_Shade(facet, to_eye, world, 0.26, bright, line * 0.16, in_diffuse.rgb, particle_sun, fog_color.rgb, tilt.x * 0.3);
	return vec4(crystal, green);
}

// One crack: 'd' metres from its middle, which lies towards 'e'; 'width' half its width, 'depth' how deep (m); 'eye' the way
// the view moves over the ground per metre it goes down. x: open (share of the pixel), y: its bottom seen, z: its walls
// seen, w: the raised edge beside it.
vec4 Crack_Profile(float d, vec2 e, float width, float depth, vec2 eye, float pixel)
{
	if (width < 0.0015) {
		return vec4(0.0);
	}
	float share = min(1.0, 2.0 * width / pixel);
	float open = (1.0 - smoothstep(max(width - pixel * 0.7, 0.0), width + pixel * 0.7, d)) * share;
	// Looking in at a slant, the near edge hides the bottom and the far wall shows.
	float deep = abs(d - dot(e, eye) * depth);
	float bottom = 1.0 - smoothstep(width * 0.15, max(width * 1.05, width * 0.15 + pixel), deep);
	bottom = mix(bottom, 0.5, clamp(pixel / width - 1.0, 0.0, 1.0));
	float rim = smoothstep(width * 0.9, width + 0.015, d) * (1.0 - smoothstep(width + 0.015, width + 0.05 + width * 1.5, d));
	return vec4(open, open * bottom, open * (1.0 - bottom), rim);
}

// Dried-out tiberium soil: the picture of the ground around the field (tex1), laid the same way, a little darker, dry
// and cracked, with the light of the crystal clusters standing on it. rgb what the light falls on; 'glow' gives light.
vec3 Cracked_Soil(out vec3 glow, out float field)
{
	vec3 world = (inverse_view * vec4(in_view_position, 1.0)).xyz;
	vec3 n = cross(dFdx(world), dFdy(world));
	float length_2 = dot(n, n);
	n = length_2 > 1e-24 ? n * inversesqrt(length_2) : vec3(0.0, 0.0, 1.0);
	// On the ground plane; steep banks from the side.
	bool flat_ground = abs(n.z) > 0.45;
	vec3 ax = flat_ground || abs(n.x) <= abs(n.y) ? vec3(1.0, 0.0, 0.0) : vec3(0.0, 1.0, 0.0);
	vec3 ay = flat_ground ? vec3(0.0, 1.0, 0.0) : vec3(0.0, 0.0, 1.0);
	vec2 p = vec2(dot(world, ax), dot(world, ay));
	vec2 px = dFdx(p), py = dFdy(p);
	float long_side = max(length(px), length(py)), short_side = min(length(px), length(py));
	float pixel = max(max(sqrt(long_side * short_side) * 1.2, long_side * 0.4), 1e-5);		// metres

	vec2 uv = vec2(dot(fall[1].xy, p) + fall[2].x, dot(fall[1].zw, p) + fall[2].y);
	vec2 ux = vec2(dot(fall[1].xy, px), dot(fall[1].zw, px)), uy = vec2(dot(fall[1].xy, py), dot(fall[1].zw, py));
	bool known = fall[0].z > 0.5;
	vec3 around = known ? textureGrad(tex1, uv, ux, uy).rgb : vec3(0.46, 0.39, 0.30);
	vec3 mean = known ? textureLod(tex1, uv, max(log2(float(textureSize(tex1, 0).x)) - 2.0, 0.0)).rgb : around;

	field = 1.0;
	vec2 q = Crack_Warp(p);
	TibGround ground = TibGround(0.0, 0.0, 0.0, vec2(1.0, 0.0), 9.0, 0.0);
	float sun_block = 0.0;
	if (fall[0].w > 0.5 && flat_ground) {
		float ragged = Crack_Noise(p * 1.3 + 70.0) * 0.65 + Crack_Noise(p * 4.1 + 15.0) * 0.35;
		field = smoothstep(0.02, 0.75, Tib_Field(normal_map, p) + (ragged - 0.5) * 0.35);
		ground = Tib_Clusters(normal_map, p, q);
		// The crystals' sun shadows (vk_tib_shadow.h), fading out where the far clusters thin out (tiberium.vert).
		if (fall[2].z > 0.0 && particle_sun.w > 0.5) {
			sun_block = Tib_Shadow(normal_map, p, particle_sun.xyz) * (1.0 - smoothstep(45.0, 80.0, length(in_view_position)));
		}
	}
	vec3 ray = -normalize((inverse_view * vec4(-in_view_position, 0.0)).xyz);		// from the eye
	vec3 az = cross(ax, ay);
	vec2 slant = vec2(dot(ray, ax), dot(ray, ay)) / max(abs(dot(ray, az)), 0.40);

	// One network: the borders of the mud plates, the finer pieces these break into, and the cracks out of the
	// clusters' feet. Near a cluster they are wide, deep and lit from inside, further away narrow, dry and dark.
	float heat = ground.heat;
	vec4 plate = Crack_Border(q / CRACK_PLATE);
	float far = smoothstep(0.10, 0.45, pixel / CRACK_PLATE);
	float width = mix(0.005, 0.018, smoothstep(0.25, 0.80, Crack_Noise(p * 0.9 + 3.3))) + 0.024 * heat * heat;
	vec4 crack = Crack_Profile(plate.z * CRACK_PLATE, plate.xy, width, width * 1.1, slant, pixel);
	vec2 tilt = plate.xy * crack.w;				// edges curl up: their outer side falls towards the crack
	if (ground.root < 1.0) {
		vec4 root = Crack_Profile(ground.root, ground.to_root, ground.root_width, ground.root_width * 1.2, slant, pixel);
		tilt = mix(tilt, ground.to_root * root.w, step(crack.w, root.w));
		crack = max(crack, root);
	}
	float near = 1.0 - smoothstep(0.08, 0.35, pixel / CRACK_PIECE), tone = plate.w;
	if (near > 0.0) {
		vec4 piece = Crack_Border((q + 11.3) / CRACK_PIECE);
		float fine_width = 0.0055 * smoothstep(0.30, 0.60, Crack_Noise(p * 1.1 + 51.0)) + 0.0095 * smoothstep(0.15, 0.9, heat);	// not every plate is breaking up
		vec4 fine = Crack_Profile(piece.z * CRACK_PIECE, piece.xy, fine_width, fine_width * 1.2, slant, pixel) * near;
		tilt += piece.xy * fine.w * 0.6 * (1.0 - crack.w);
		crack.xyz = max(crack.xyz, fine.xyz);
		crack.w = max(crack.w, fine.w * 0.6);
		tone = mix(tone, piece.w, 0.4 * near);
	}
	tilt *= 1.0 - far;
	crack = mix(crack, vec4(0.05, 0.02, 0.03, 0.0), far);
	float open = clamp(crack.x, 0.0, 1.0);

	// Dry: the picture with less colour and contrast, warmer, darker.
	vec3 dry = mix(around, mean, 0.15);
	dry = mix(dry, Luma(dry) * vec3(1.10, 0.99, 0.82), 0.45) * 0.80 * mix(0.90, 1.10, tone);
	vec3 to_sun = particle_sun.w > 0.5 ? particle_sun.xyz : vec3(0.45, 0.30, 0.84);
	float relief = (1.0 + 0.20 * crack.w) * clamp(1.0 + dot(tilt, vec2(dot(to_sun, ax), dot(to_sun, ay))) * 0.75, 0.45, 1.6);
	dry *= relief * mix(1.0, 0.14, open);
	// A greenish cast inside, and from afar, where single clusters no longer show.
	float afar = smoothstep(25.0, 90.0, length(in_view_position));
	dry = mix(dry, Luma(dry) * vec3(0.80, 1.22, 0.62), 0.18 + 0.34 * afar);
	dry *= mix(1.0, 0.16, ground.shade);
	dry *= 1.0 - clamp(fall[2].z, 0.0, 1.0) * sun_block;		// the light pools and the cracks' glow (added later) stay
	vec3 soil = mix(around, dry, field);

	// The level's baked light is strongly green over the fields: the ground shows it only a little.
	vec3 light = max(in_diffuse.rgb, vec3(0.02));
	soil *= mix(vec3(1.0), clamp(Luma(light) / light, 0.3, 2.5), 0.7 * field);
	soil *= min(1.0, 0.66 / Luma(light));		// and it was made brighter than around it, for a dark picture

	// Light out of the cracks: their bottom, less on the walls, a little on the edges above.
	float lit = heat * (0.35 + 0.65 * heat);
	float inside = (crack.y * 1.35 + crack.z * 0.14) * lit * (1.0 - ground.shade * 0.5);
	inside += crack.w * (1.0 - open) * lit * 0.16;
	// The pools lie on the plates: grain, relief and cracks stay in them.
	float grain = clamp(Luma(around) / max(Luma(mean), 0.05), 0.5, 1.6);
	float pool = ground.pool * (1.0 - ground.shade * 0.7) * mix(0.55, 1.0, grain - 0.3) * relief * (1.0 - open * 0.92) * 0.95;
	glow = (mix(vec3(0.14, 0.74, 0.20), vec3(0.66, 1.00, 0.62), clamp(inside * 0.8, 0.0, 1.0)) * inside +
		mix(vec3(0.20, 0.72, 0.22), vec3(0.72, 1.00, 0.66), clamp(pool * 0.9, 0.0, 1.0)) * pool) * field;
	if (any(isnan(soil)) || any(isinf(soil)) || any(isnan(glow)) || any(isinf(glow)) || isnan(field)) {
		field = 0.0;
		glow = vec3(0.0);
		return vec3(0.35, 0.30, 0.23);
	}
	glow = min(glow, vec3(1.6));
	return soil;
}

// Tiberium ground that is not soil (the meteorite on Complex): the green veins give a soft light to the soil around them.
vec3 Tiberium_Ground(vec3 color)
{
	float top = log2(float(textureSize(tex0, 0).x));
	vec3 near = textureLod(tex0, in_tex0.xy, max(top - 6.0, 0.0)).rgb, wide = textureLod(tex0, in_tex0.xy, max(top - 4.4, 0.0)).rgb;
	float vein = max(near.g - max(near.r, near.b), 0.0) * 0.6 + max(wide.g - max(wide.r, wide.b), 0.0) * 0.8;
	// The painted specks are as bright as the crystals themselves: deeper green, so that those stand out.
	float speck = clamp((color.g - max(color.r, color.b)) * 1.6, 0.0, 1.0);
	color *= mix(vec3(1.0), vec3(0.36, 0.50, 0.46), speck);
	return color + vec3(0.015, 0.20, 0.035) * smoothstep(0.02, 0.5, vein);
}

#ifdef ROCK
layout(location = 7) in vec4 in_rock_normal;		// smooth (vk_rocks.cpp, vk_terrain.cpp)
// The surface's picture for terrain.glsl and rock.glsl (fall[2].w, vk_rock_layer.h Rock_Picture_Stage): stage 0's, or stage
// 1's on a lightmapped draw (PrelitMode 2: stage 0 is the lightmap). Uniform per draw, set in main before either reads it.
bool rock_picture1 = false;
vec3 rock_bake = vec3(1.0);		// the baked light on the draw: the vertex colour, times the lightmap on a lightmapped draw
vec4 Picture_Lod(vec2 uv, float lod)
{
	return rock_picture1 ? textureLod(tex1, uv, lod) : textureLod(tex0, uv, lod);
}
vec4 Picture_Grad(vec2 uv, vec2 dx, vec2 dy)
{
	return rock_picture1 ? textureGrad(tex1, uv, dx, dy) : textureGrad(tex0, uv, dx, dy);
}
ivec2 Picture_Size()
{
	return rock_picture1 ? textureSize(tex1, 0) : textureSize(tex0, 0);
}
float Picture_Query_Lod(vec2 uv)
{
	float lod0 = textureQueryLod(tex0, uv).y, lod1 = textureQueryLod(tex1, uv).y;		// (both outside the branch: implicit derivatives)
	return rock_picture1 ? lod1 : lod0;
}
#include "terrain.glsl"
#include "rock.glsl"
#endif
#include "sky_clouds.glsl"

// vk_relit_world.h Relit_Luma, Relit_Saturation, Relit_Chroma_Clamp, Relit_World_Light, Relit_Probe_Light, Relit_Probe_Shade,
// Relit_Knee_Rolloff
// (line by line; a change there goes here too). RELIT_RATIO_MAX 8, RELIT_BAKE_FLOOR 0.04, RELIT_CHROMA_MAX 2,
// RELIT_GAIN_MIN / MAX 0.125 / 8.
float Relit_Saturation(vec3 c)
{
	float high = max(max(c.r, c.g), c.b), low = min(min(c.r, c.g), c.b);
	return high > 1e-6 ? (high - low) / high : 0.0;
}

vec3 Relit_Chroma_Clamp(vec3 albedo, float texture_saturation)
{
	albedo = max(albedo, vec3(0.0));
	float limit = clamp(2.0 * texture_saturation, 0.0, 1.0);
	float high = max(max(albedo.r, albedo.g), albedo.b), low = min(min(albedo.r, albedo.g), albedo.b);
	if (high <= 1e-6 || high - low <= limit * high) {
		return albedo;
	}
	float luma = dot(albedo, vec3(0.299, 0.587, 0.114));
	float k = limit * luma / ((high - low) - limit * (high - luma));
	return vec3(luma) + (albedo - vec3(luma)) * k;
}

// The relit colour of a prelit pixel; 'shaded' says whether it replaced today's (false where no valid probe is near: the
// pixel keeps today's colour and its sun shadow).
vec3 Relit_Probe_Pixel(vec3 scene, float prelit_shadow, vec3 stage0_texture, out bool shaded)
{
	shaded = false;
	bool pass_factor = relit.x > 2.5;		// Relit_Probe_Pass_Factor: 'scene' is the lightmap alone, a white picture
	bool lightmap = relit.x > 1.5;
	vec3 bake = lightmap ? g_stage0_result : in_diffuse.rgb;
	float saturation = pass_factor ? 1.0 : lightmap ? Relit_Saturation(g_stage1_texture) : (stage_misc[0].y != 0 ? Relit_Saturation(stage0_texture) : 1.0);
	vec3 n = dot(in_view_normal, in_view_normal) > 1e-8 ? normalize(in_view_normal) : g_shadow_face;
	if (dot(n, -in_view_position) < 0.0) {
		n = -n;
	}
	vec3 world_n = normalize((inverse_view * vec4(n, 0.0)).xyz);
	vec3 world_p = (inverse_view * vec4(in_view_position, 1.0)).xyz;
	vec3 probe;
	float open_share;
	if (!Light_Probes_Irradiance(world_p, world_n, probe, open_share) || any(isnan(probe)) || any(isinf(probe))) {
		return scene;
	}
	float n_dot_l = relit_sun.w > 0.5 ? dot(world_n, relit_sun.xyz) : 0.0;
	float gain = clamp(relit.z, 0.125, 8.0);
	probe = max(probe, vec3(0.0));
	// At night the probe light is at most relit_tint.w x the bake (luminance; Relit_Night_Sky_Factor, 0 = no bound).
	const vec3 LUMA = vec3(0.299, 0.587, 0.114);
	// It is at least floor x the bake, the gap in the bake's colour, untinted (Relit_Night_Probe_Floor; relit_sun.w = 1 + floor).
	float bake_luma = max(dot(bake, LUMA), 0.0);
	// By day (relit_tint.w negative) both count only in rooms: Relit_Room_Share, RELIT_ROOM_OPEN_LOW 0.08, HIGH 0.2.
	float room = relit_tint.w < 0.0 ? 1.0 - smoothstep(0.08, 0.2, open_share) : 1.0;
	float bound_bake = abs(relit_tint.w);
	float bound = bound_bake > 0.0 ? mix(1.0, min(bound_bake * bake_luma / max(dot(probe, LUMA), 1e-4), 1.0), room) : 1.0;
	float probe_floor = clamp(relit_sun.w - 1.0, 0.0, 1.0) * room;
	float fill = bake_luma > 1e-6 ? max(probe_floor * bake_luma - dot(probe, LUMA) * bound, 0.0) / bake_luma : 0.0;
	// The night tint on the moon only: the probes' sky was tinted in the bake (Relit_Probe_Bake_Sky), their lamps keep their colour.
	// The night bake already holds the moon where the pixel sees it or an outdoor shadow blocks it (not under a roof): that is
	// taken off the probe light, down to relit_sun_color.w of it (1 by day).
	vec3 sun = max(relit_sun_color.rgb, vec3(0.0)) * max(relit_tint.rgb, vec3(0.0)) * max(n_dot_l, 0.0);
	vec3 rest_light = probe * bound + max(bake, vec3(0.0)) * fill;
	float visible = clamp(g_sun_visible, 0.0, 1.0);
	float held = min(visible + max(g_sun_blocked, 0.0), 1.0);
	float rest = max(1.0 - dot(sun, LUMA) * held / max(dot(rest_light, LUMA), 1e-4), clamp(relit_sun_color.w, 0.0, 1.0));
	vec3 light = (sun * visible + rest_light * rest) * gain;
	// Relit_World_Light
	vec3 floored = max(bake, vec3(0.04));
	vec3 ratio = clamp(light / floored, vec3(0.0), vec3(8.0));
	vec3 albedo = Relit_Chroma_Clamp(scene / floored, saturation);
	vec3 relit_rgb = albedo * floored * ratio;
	if (relit.w > 0.5) {		// OPENW3D_RELIT_DEBUG: 1 albedo, 2 new light x gain, 3 bake (both half scale, as rt_relight_apply.comp)
		relit_rgb = relit.w < 1.5 ? albedo : 0.5 * (relit.w < 2.5 ? light : bake);
		shaded = true;
		return relit_rgb;
	}
	if (any(isnan(relit_rgb)) || any(isinf(relit_rgb))) {
		return scene;
	}
	shaded = true;
	vec3 today = scene * prelit_shadow;
	float blend = clamp(relit.y, 0.0, 1.0);
	vec3 lit = mix(today, relit_rgb, blend);
	// Relit_Knee_Rolloff (rt_relight_finish.glsl): roll brightened pixels off above max(today's brightness, 0.5 .. RELIT_KNEE 0.8).
	float assumed = pass_factor ? 0.5 : 1.0;		// (RELIT_PASS_ALBEDO: the framebuffer's albedo is not known here)
	float before = dot(today, LUMA) * assumed, after = dot(lit, LUMA) * assumed, knee = max(before, mix(0.5, 0.8, blend));
	if (after > knee) {
		lit *= (knee + 0.35 * (1.0 - exp(-(after - knee) / 0.35))) / after;
	}
	return lit;
}

void main()
{
	float kind = fall[0].x;				// special material (vk_draw.cpp): sky, falls, crystal, cracked soil, tiberium ground, sun behind clouds
	float soft = particle_params.x;		// soft particles
	float raster_lit = particle_params.z;	// lit particle (Particle_Raster_Lit): 2 without ray tracing, 1 with it (after ffp_particle.vert)
#ifdef LEAN
	// Lean build for plain draws (vk_draw.cpp picks it when fall[0].x == 0, particle_params.x <= 0 and particle_params.z <= 0): the compiler drops the
	// special-material and soft-particle paths, so the module needs far fewer registers (64 -> 36 on an RTX 5060 Ti).
	kind = 0.0;
	soft = 0.0;
	raster_lit = 0.0;
#endif
	float ground_mode = motion_misc.w;	// ground detail (> 0) or grain (< 0)
	bool bumped = stage_misc[0].z != 0;	// generated normal map
	if (kind > 6.5 && kind < 7.5) {
		out_color = Sky_Clouds();
		out_motion = vec4(0.0);
		out_reactive = vec4(0.0);
		return;
	}
	vec4 slope_water = vec4(0.0);
	float slope = 0.0;			// creeks: how much of the fall's look, by how steep the surface is
	if (kind > 1.5 && kind < 2.5) {
		float up = dot(in_view_normal, vec3(inverse_view[0][2], inverse_view[1][2], inverse_view[2][2])) / max(length(in_view_normal), 1e-4);
		slope = 1.0 - smoothstep(0.70, 0.93, abs(up));
		slope_water = Fall_Sheet();
		if (any(isnan(slope_water)) || any(isinf(slope_water)) || isnan(slope)) {
			slope = 0.0;
			slope_water = vec4(0.0);
		}
	} else if (kind > 0.5 && kind < 4.5) {
		vec4 water = kind < 1.5 ? Fogged(Fall_Sheet()) : kind < 3.5 ? Fall_Mist() : Fall_Foam();
		if (any(isnan(water)) || any(isinf(water))) {
			water = vec4(0.0);
		}
		out_color = water;
		out_motion = vec4(0.0);
		out_reactive = vec4(clamp(water.a * motion_misc.y, 0.0, 1.0));
		return;
	}
	if ((ps_flags.w & 1) != 0) {	// debug draw (higher bits: shadow_map.glsl)
		out_color = vec4(1.0, 0.0, 1.0, 1.0);
		out_motion = vec4(0.0);
		out_reactive = vec4(0.0);
		return;
	}
	if ((vs_flags.x & VS_DETAIL_NORMAL_DEBUG) != 0) {	// OPENW3D_DETAIL_NORMAL_DEBUG: a prelit draw's detail normal, magenta if zero
		bool have = dot(in_vertex_view_normal, in_vertex_view_normal) > 1e-8;
		vec3 world_n = have ? normalize((inverse_view * vec4(in_vertex_view_normal, 0.0)).xyz) : vec3(0.0);
		out_color = have ? vec4(world_n * 0.5 + 0.5, 1.0) : vec4(1.0, 0.0, 1.0, 1.0);
		out_motion = vec4(0.0);
		out_reactive = vec4(0.0);
		return;
	}
	// Before any branching: derivatives need the whole quad.
	// Parallax mapping (uniform per draw: the derivatives are valid): where the picture is read. Its stage (wear_info.y): 0, or
	// 1 on a lightmapped draw, whose lightmap (stage 0) keeps its UV. parallax0: stage 0's picture moves (the bump, the material
	// map and the albedo read there).
	vec2 stage0_uv = Projected(in_tex0, tex_gen[0].z);
	bool parallax_on = PARALLAX && parallax.x > 0.0;
	int parallax_stage = PARALLAX ? int(wear_info.y + 0.5) : 0;
	bool parallax0 = parallax_on && parallax_stage == 0;
	vec2 parallax_uv = parallax_stage == 0 ? stage0_uv : Projected(in_tex1, tex_gen[1].z);
	vec3 parallax_normal = vec3(0.0), parallax_face = vec3(0.0);
	float parallax_shadow = 0.0;
	if (parallax_on) {
		parallax_uv = Parallax_Pixel(parallax_uv, parallax.y > 0.5 && parallax_sun.w > 0.5 && !bumped, parallax_normal, parallax_face, parallax_shadow);
	}
	// Surface wear (uniform per draw: the derivatives are valid): grime where the picture's height lies below its local mean
	// and where the material map's AO lies below its own (both means a coarser mip level). Applied to the picture the bake
	// multiplies (wear_info.x) in the stages.
	bool wear_on = WEAR && wear.x > 0.0;
	int wear_stage = int(wear_info.x + 0.5);
	float wear_grime = 0.0, wear_signed = 0.0;		// the cavities alone (roughness), with the lift (albedo)
	if (wear_on) {
		vec2 wear_flat = wear_stage == 0 ? stage0_uv : Projected(in_tex1, tex_gen[1].z);
		vec2 wuv = parallax_on && parallax_stage == wear_stage ? parallax_uv : wear_flat;
		vec2 wdx = dFdx(wear_flat), wdy = dFdy(wear_flat);
		vec2 mdx = wdx * WEAR_GRIME_MEAN_SCALE, mdy = wdy * WEAR_GRIME_MEAN_SCALE;
		float depth_below = 0.0;
		if (wear.y > 0.5) {
			depth_below = textureGrad(normal_map, wuv, mdx, mdy).a - textureGrad(normal_map, wuv, wdx, wdy).a;
		}
		float ao = 1.0, ao_mean = 1.0;
		if (MATERIALS && wear.z > 0.5) {
			ao = textureGrad(material_map, wuv, wdx, wdy).b;
			ao_mean = textureGrad(material_map, wuv, mdx, mdy).b;
		}
		wear_grime = Wear_Grime(depth_below, ao, ao_mean);
		// On a dark bake (the vertex colours, times the lightmap of a lightmapped draw) the raised parts brighten as the cavities
		// darken: the wall keeps its mean, and a dark unit before it its contrast.
		vec3 wear_bake = in_diffuse.rgb * (wear_stage == 0 ? vec3(1.0) : texture(tex0, stage0_uv).rgb);
		wear_signed = Wear_Signed(depth_below, ao, ao_mean, Wear_Lift(Luma(wear_bake)));
	}
	vec3 bumped_normal = vec3(0.0);
	float bump = bumped ? Bump_Factor(stage0_uv, parallax0 ? parallax_uv : stage0_uv, parallax0, bumped_normal) : 1.0;
	vec3 material_face = MATERIALS ? cross(dFdx(in_view_position), dFdy(in_view_position)) : vec3(0.0);
	float sun_shadow = SHADOW_MAPS ? Shadow_Factor() : 1.0;
	if (dot(parallax_normal, parallax_normal) > 0.5) {
		// The relief's light toward the sun over the flat face's (the bake knows neither), with its self-shadow; the sun as far
		// as the shadow maps let it here. Clamped as Bump_Factor.
		vec3 l = normalize(parallax_sun.xyz);
		float sun = parallax.z * (SHADOW_MAPS ? sun_shadow : 1.0);
		float ambient = max(parallax.w, 0.02);
		float relief_light = ambient + sun * max(dot(parallax_normal, l), 0.0) * (1.0 - PARALLAX_SHADOW * parallax_shadow);
		float flat_light = ambient + sun * max(dot(parallax_face, l), 0.0);
		float ratio = clamp(relief_light / flat_light, 0.5, 1.6);
		if (!isnan(ratio)) {
			bump *= ratio;
		}
	}
	bool crystal = kind > 4.5 && kind < 5.5;
	vec4 crystal_color = crystal ? Crystal_Mesh() : vec4(0.0);
	float ground = ground_mode > 0.0 ? Ground_Detail(Projected(in_tex0, tex_gen[0].z)) :
		ground_mode < 0.0 ? Grain(Projected(in_tex0, tex_gen[0].z)) : 1.0;
	vec3 detail_factor = DETAIL && detail.x > 0.0 ? Detail_Factor() : vec3(1.0);
	g_current = in_diffuse;
	g_temp = vec4(0.0);
	// Vehicle dirt (uniform per draw: the derivatives are valid). Its share and colour; the picture of stage 0 takes it.
	float dirt_share = 0.0;
	vec3 dirt_rgb = vec3(0.0);
#ifndef LEAN
	if (dirt.x > 0.0) {
		dirt_share = Vehicle_Dirt(Projected(in_tex0, tex_gen[0].z), dirt_rgb);
	}
#endif
	vec3 albedo = vec3(1.0);		// stage 0's picture (generated materials)
	vec2 albedo_uv = vec2(0.0);		// where it was read (the material map is read there too)
	vec2 bump_offset = vec2(0.0);
	float luminance = 1.0;

	bool cracked = kind > 5.5 && kind < 6.5 && fall[0].y > 0.5;
	vec3 soil_glow = vec3(0.0);
	float soil_field = 0.0;
	vec3 soil = cracked ? Cracked_Soil(soil_glow, soil_field) : vec3(0.0);

#ifdef ROCK
	// fall[0].x -3: terrain mapping (terrain.glsl), else rock (rock.glsl). (Uniform per draw: the derivatives are valid.)
	bool terrain_mode = fall[0].x < -2.5;
	rock_picture1 = fall[2].w > 0.5;
	int picture_stage = rock_picture1 ? 1 : 0;
	vec2 picture_uv = rock_picture1 ? Projected(in_tex1, tex_gen[1].z) : Projected(in_tex0, tex_gen[0].z);
	vec4 lightmap_texel = texture(tex0, Projected(in_tex0, tex_gen[0].z));
	rock_bake = rock_picture1 ? in_diffuse.rgb * lightmap_texel.rgb : in_diffuse.rgb;
	Rock rock;
	TerrainLook terrain;
	if (terrain_mode) {
		terrain = Terrain_Surface(picture_uv);
		bump = mix(bump, 1.0, terrain.steep);		// (the generated normal map follows the stretched mapping)
	} else {
		rock = Rock_Surface(picture_uv);
	}
#endif

	for (int stage = 0; stage < 2; ++stage) {
		ivec4 color = stage_color[stage];
		ivec4 alpha = stage_alpha[stage];
		if (color.x <= 1) {		// D3DTOP_DISABLE ends the cascade
			break;
		}

		vec4 coords = stage == 0 ? in_tex0 : in_tex1;
		bool moved = parallax_on && stage == parallax_stage;
		vec2 uv = (moved ? parallax_uv : Projected(coords, tex_gen[stage].z)) + bump_offset;
		if (stage_misc[stage].y != 0) {
			g_texture = stage == 0 ? (moved ? textureGrad(tex0, uv, g_parallax_dx, g_parallax_dy) : texture(tex0, uv)) :
				(moved ? textureGrad(tex1, uv, g_parallax_dx, g_parallax_dy) : texture(tex1, uv));
			if (wear_on && stage == wear_stage) {
				g_texture.rgb = Wear_Albedo(g_texture.rgb, wear_signed, wear.x);
				if (wear.w > 0.5) {		// OPENW3D_WEAR_DEBUG: the grime green
					g_texture.rgb = mix(g_texture.rgb * 0.5, vec3(0.0, 1.0, 0.0), wear_grime);
				}
			}
			if (stage == 0) {
				g_texture.rgb = mix(g_texture.rgb, dirt_rgb, dirt_share);
				albedo = g_texture.rgb;
				albedo_uv = uv;
			}
			if (stage == 0 && cracked) {
				g_texture.rgb = soil;
			} else if (stage == 0 && ground_mode != 0.0) {
				g_texture.rgb *= ground;
			}
			if (stage == 0) {
				g_texture.rgb *= detail_factor;
			}
#ifdef ROCK
			// (on the picture's stage: a lightmapped draw's stage 0 is its lightmap, which multiplies as before)
			if (stage == picture_stage && fall[0].x > -1.5) {
				g_texture.rgb = rock.color;
			}
			if (stage == picture_stage && terrain_mode) {
				g_texture = mix(g_texture, vec4(terrain.side.rgb * (stage == 0 ? detail_factor : vec3(1.0)), terrain.side.a), terrain.steep);
			}
#endif
		} else {
			g_texture = vec4(0.0, 0.0, 0.0, 1.0);
		}

		if (color.x == 22 || color.x == 23) {
			// BUMPENVMAP(LUMINANCE): this stage's texture perturbs the next stage's coordinates.
			vec4 m = bump_matrix[stage];
			vec2 duv = g_texture.xy;
			bump_offset = vec2(m.x * duv.x + m.z * duv.y, m.y * duv.x + m.w * duv.y);
			if (color.x == 23) {
				luminance = clamp(g_texture.z * bump_luminance[stage].x + bump_luminance[stage].y, 0.0, 1.0);
			}
			continue;
		}
		bump_offset = vec2(0.0);

		vec4 result_color = Op(color.x, Arg(color.y), Arg(color.z), Arg(color.w));
		vec4 result_alpha = alpha.x <= 1 ? g_current : Op(alpha.x, Arg(alpha.y), Arg(alpha.z), Arg(alpha.w));
		vec4 result = clamp(vec4(result_color.rgb, color.x == 24 ? result_color.a : result_alpha.a), 0.0, 1.0);
		if (RELIT_PROBES) {
			if (stage == 0) {
				g_stage0_result = result.rgb;
			} else {
				g_stage1_texture = g_texture.rgb;
			}
		}
		if (stage_misc[stage].x == TA_TEMP) {
			g_temp = result;
		} else {
			g_current = result;
		}
	}

	vec4 color = g_current;
	color.rgb *= luminance * bump;
	// Emissive share of the colour (AO_SHARE): lit draws carry it per vertex in in_specular.a; unlit draws of lamp and screen
	// pictures (particle_params.w, vk_draw.cpp) are all their own light.
	float emissive_share = (vs_flags.x & VS_LIGHTING) != 0 ? clamp(in_specular.a, 0.0, 1.0) : (particle_params.w > 0.5 ? 1.0 : 0.0);
#ifdef ROCK
	if (terrain_mode) {
		// A layer: its share by the vertices' alpha becomes the edge (the picture's own alpha stays in it).
		if (fall[0].w > 0.5) {
			color.a = in_diffuse.a > 0.002 ? clamp(color.a * terrain.edge / in_diffuse.a, 0.0, 1.0) : color.a;
		}
		if (fall[1].x > 0.5) {		// OPENW3D_TERRAIN_DEBUG: the sides' share red, layers blue
			color.rgb = mix(color.rgb, fall[0].w > 0.5 ? vec3(0.0, 0.2, 1.0) : vec3(1.0, 0.0, 0.0), fall[0].w > 0.5 ? 0.5 : terrain.steep * 0.8);
		}
	} else {
		color = vec4(color.rgb * rock.light, rock.alpha < 1.0 ? rock.alpha : color.a);
	}
#endif
	// Relit world without RT: the prelit colour relit by the sun (through the shadow maps) and the probes; today's prelit
	// shadow share then applies only to the blend's bake side (Relit_Probe_Shade), so the later sun_shadow multiply is skipped.
	bool relit_shaded = false;
	if (RELIT_PROBES && SHADOW_MAPS && relit.x > 0.5) {
		color.rgb = Relit_Probe_Pixel(color.rgb, sun_shadow, albedo, relit_shaded);
	}
	if (MATERIALS && material.y > 0.0) {
		// Skin shading (skin.glsl, vk_skin.h): where the material map's alpha says skin, the light the texel got is softened and
		// reddened (any light: sun, lamps, the baked ambient), and with a sun (material_sun, 0 without) its light scatters past
		// the edge of the sunlit side in the colour of skin. Before the specular add and the sun highlight: they stay sharp.
		float skin = Material_Texel(albedo_uv, parallax0).a * material.y;
		vec3 sun_scatter = vec3(0.0);
		if (dot(material_sun.xyz, material_sun.xyz) > 0.25) {
			vec3 n = dot(bumped_normal, bumped_normal) > 0.5 ? bumped_normal :
				dot(in_view_normal, in_view_normal) > 1e-8 ? normalize(in_view_normal) : normalize(material_face);
			if (dot(n, -in_view_position) < 0.0) {
				n = -n;
			}
			sun_scatter = material_sun_color.rgb * Skin_Sun_Scatter(dot(n, normalize(material_sun.xyz)));
		}
		vec3 shaded = Skin_Shade(color.rgb, albedo, skin, sun_scatter);
		if (!any(isnan(shaded)) && !any(isinf(shaded))) {
			color.rgb = shaded;
		}
	}
	if (ps_flags.z != 0) {
		color.rgb = clamp(color.rgb + in_specular.rgb, 0.0, 1.0);
	}
	if (MATERIALS && material.z > 0.0) {
		// The sun's highlight. Normal: the generated normal map's, else the vertex normal, else the face (prelit meshes may
		// carry none). Where the sun reaches is not known for the baked light: the light the pixel got (its colour over its
		// picture) stands in, so the shaded side of a building stays matte; sun shadow maps and the RT passes darken it more.
		// Roughness, metalness and AO of this texel (setup/hd/hd_materials.py): smooth paint and bare metal panels shine,
		// grime, rust, seams and cavities stay matte.
		vec4 texel_map = Material_Texel(albedo_uv, parallax0);
		vec3 texel_material = texel_map.rgb;
		// glass texels (material.y < 0, the map's alpha): the glass block below gives their glint and sky instead
		float not_glass = material.y < 0.0 ? 1.0 - texel_map.a : 1.0;
		float roughness = mix(texel_material.r * material.x, dirt.w, dirt_share);		// (the dirt is matte)
		float metalness = texel_material.g * (1.0 - dirt_share);
		if (wear_on && wear_stage == 0) {
			roughness = clamp(roughness + WEAR_GRIME_ROUGHEN * wear_grime * wear.x, 0.0, 1.0);		// (surface wear: grime is matte)
		}
		vec3 v = normalize(-in_view_position);
		vec3 n = dot(bumped_normal, bumped_normal) > 0.5 ? bumped_normal :
			dot(in_view_normal, in_view_normal) > 1e-8 ? normalize(in_view_normal) : normalize(material_face);
		if (dot(n, v) < 0.0) {
			n = -n;
		}
		float albedo_luma = Luma(albedo);
		float light = Luma(color.rgb) / max(albedo_luma, 0.04);
		float sunlit = smoothstep(0.3, 0.75, light);
		float f0 = mix(0.04, albedo_luma, metalness);		// Material_F0
		vec3 tint = mix(vec3(1.0), min(albedo / max(albedo_luma, 0.04), vec3(2.0)), metalness);		// metal: coloured
		float highlight = Material_Highlight(n, v, normalize(material_sun.xyz), roughness, f0, material.z, material.w) * sunlit * texel_material.b;
		// The sky in it (split-sum approximation of the pre-filtered environment, Karis 2014): metal and polished floors take on
		// the sky's colour, scaled by the light the pixel got so dark corners do not glow.
		float r = clamp(roughness, 0.25, 1.0);
		vec4 r4 = r * vec4(-1.0, -0.0275, -0.572, 0.022) + vec4(1.0, 0.0425, 1.04, -0.04);
		float nv = clamp(dot(n, v), 0.0, 1.0);
		float a004 = min(r4.x * r4.x, exp2(-9.28 * nv)) * r4.x + r4.y;
		vec2 ab = vec2(-1.04, 1.04) * a004 + r4.zw;
		vec3 sky = max(particle_ambient.rgb, fog_color.rgb * 0.5);
		vec3 reflected = sky * (f0 * ab.x + ab.y) * clamp(light, 0.0, 1.0) * material_sun_color.w * texel_material.b;
		if (!isnan(highlight) && !isinf(highlight) && !any(isnan(reflected))) {
			color.rgb += clamp((material_sun_color.rgb * highlight + reflected) * tint, 0.0, 0.6) * not_glass;		// Material_Added, MATERIAL_MAX_ADDED
		}
	}
	if (DETAIL && detail_sheen.x > 0.0) {
		// Dark polished floors: the tile as an additive sheen on the lit colour (vk_detail.h Detail_Sheen, keep in step), so it
		// shows where the light is dim; whole from DETAIL_SHEEN_FULL_LIGHT (0.3) of light on, none on unlit pixels.
		float light = Luma(color.rgb) / max(Luma(albedo), 0.04);
		float sheen = detail_sheen.x * (2.0 * g_detail_tile - 1.0) * g_detail_blend * smoothstep(0.0, 0.3, light);
		if (!isnan(sheen) && !isinf(sheen)) {
			color.rgb = max(color.rgb + vec3(sheen), vec3(0.0));
		}
	}
	if (shore.x > 0.0) {
		color.rgb = Shore_Wet(color.rgb, sun_shadow);
	}
	if (!relit_shaded) {
		color.rgb *= sun_shadow;
	}
	if (MATERIALS && material.y < 0.0) {
		// Glass reflection (vk_glass.h, docs/RHI_DESIGN.md "Glass reflection"): glass texels (the map's alpha, HD version 22)
		// reflect the sky by the reflected direction's elevation (world space: inverse_view) with the Schlick rise, show that
		// much less of their picture, and catch the sun in a sharp glint (shadowed by the sun shadow maps). The sky is
		// dimmed where the pixel's own light is dim (indoors, baked dark: its vertex light). Not by the map's AO: that is a
		// cavity guessed from brightness, and a dark pane inside bright paint reads as a deep one.
		vec4 glass_map = Material_Texel(albedo_uv, parallax0);
		float glass = glass_map.a;
		if (glass > 0.004) {
			float strength = -material.y;
			// (a pane is flat: not the generated normal map, whose relief is the painted interior behind it)
			vec3 v = normalize(-in_view_position);
			vec3 n = dot(in_view_normal, in_view_normal) > 1e-8 ? normalize(in_view_normal) : normalize(material_face);
			if (dot(n, v) < 0.0) {
				n = -n;
			}
			float nv = clamp(dot(n, v), 0.0, 1.0);
			float fresnel = Glass_Fresnel(nv);
			vec3 r = mat3(inverse_view) * reflect(-v, n);
			float up = r.z / max(length(r), 1e-4);
			float gloss = (1.0 - glass_map.r) * (1.0 - glass_map.r);
			float place = clamp(Luma(in_diffuse.rgb) * 2.0, 0.3, 1.0);
			vec3 reflection = min(Glass_Sky(up) * 6.0 * fresnel * gloss * glass * place * strength, vec3(0.85));		// GLASS_SKY_BRIGHTNESS, GLASS_MAX_ADDED
			if (fall[1].w > 0.5) {
				reflection = vec3(0.0);		// the RT reflection pass traces this texel (rt_reflect.comp glass)
			}
			float glint = 0.0;
			if (dot(material_sun.xyz, material_sun.xyz) > 0.25) {
				glint = Glass_Glint(n, v, normalize(material_sun.xyz), glass_map.r) * glass * strength * sun_shadow;
			}
			vec3 added = reflection + material_sun_color.rgb * glint;
			if (material.w < -1.5) {
				// Glass drawn ONE / SRCALPHA (the 'windows' of the Humvee and the Nod truck; vk_glass.h Glass_Transmit_Colour,
				// Glass_Transmit_Alpha): its alpha is the background's share. The pane reflects s of picture and background away
				// and adds the reflection at full strength.
				float s = fresnel * glass;
				vec4 transmitted = vec4(color.rgb * (1.0 - s) + added, clamp(color.a, 0.0, 1.0) * (1.0 - s));
				if (!any(isnan(transmitted)) && !any(isinf(transmitted))) {
					color = transmitted;
				}
			} else if (material.w < 0.0) {
				// Glass drawn SRCALPHA / INVSRCALPHA (vk_glass.h Glass_Blend_Alpha, Glass_Blend_Colour): the pane reflects the
				// share s of the light from behind away, so the alpha rises to 1 - (1 - a)(1 - s) (at least to the brightest
				// channel it carries, never above 1), and the colour carries the picture's a (1 - s) plus what is added,
				// divided by the raised alpha. Otherwise the low alpha would scale the reflection down until it hardly shows.
				float s = fresnel * glass;
				float a = clamp(color.a, 0.0, 1.0);
				vec3 carried = color.rgb * (a * (1.0 - s)) + added;
				float raised = min(max(1.0 - (1.0 - a) * (1.0 - s), max(carried.r, max(carried.g, carried.b))), 1.0);
				if (raised > 1e-4 && !any(isnan(carried)) && !any(isinf(carried))) {
					color = vec4(carried / raised, raised);
				}
			} else {
				vec3 glassy = color.rgb * (1.0 - fresnel * glass) + added;
				if (!any(isnan(glassy)) && !any(isinf(glassy))) {
					color.rgb = glassy;
				}
			}
		}
	}
	slope_water.a = max(slope_water.a, color.a * 0.97);
	color = mix(color, slope_water, slope);
	if (crystal) {
		color.rgb = mix(color.rgb, crystal_color.rgb, crystal_color.a);
	} else if (cracked) {
		float soil_before = Luma(color.rgb);
		color.rgb = max(color.rgb, color.rgb + soil_glow * max(vec3(1.0) - color.rgb * 0.85, vec3(0.12)));		// (in the sun there is less room above the ground)
		float soil_after = Luma(color.rgb);
		emissive_share = soil_after > 1e-4 ? clamp((emissive_share * soil_before + soil_after - soil_before) / soil_after, 0.0, 1.0) : emissive_share;
	} else if (kind > 8.5 && kind < 9.5) {
		color = Water_Raster(color, sun_shadow);
	} else if (kind > 7.5) {
		color.rgb *= fall[0].y;		// the sun behind clouds (vk_weather.cpp)
	} else if (kind > 5.5) {
		color.rgb = Tiberium_Ground(color.rgb);
	}
	if (raster_lit > 0.5) {		// (uniform: the derivatives are valid)
		vec2 alpha_d = vec2(dFdx(color.a), dFdy(color.a));
		float share = 0.7 * min(max(Luma(material_sun_color.rgb), 0.0) / 0.45, 1.0);		// Particle_Sun_Share (PARTICLE_SUN_SHARE, PARTICLE_FULL_SUN_LUMA)
		if (raster_lit < 1.5) {
			// RT: the vertex stage already lit the colour (Particle_Rt_Base); the sun term per pixel where its shadow ray
			// reached the sun (in_specular.a), times the glow strength (particle_ambient.w). Particle_Rt_Pixel_Share.
			share *= clamp(in_specular.a, 0.0, 1.0) * max(particle_ambient.w, 0.0);
		}
		color.rgb = Particle_Raster_Lit(color.rgb, color.a, alpha_d, share);		// before the fog
	}
	if (ps_flags.y != 0) {
		color.rgb = mix(fog_color.rgb, color.rgb, Fog_Factor());
	}
	if (ps_flags.x != 0 && !Alpha_Test(color.a)) {
		discard;
	}
	if (RELIT_PROBES && relit.x > 2.5) {
		color *= 0.5;		// (vk_draw.cpp RelitPassDraw: blended 2 x source x framebuffer)
	}
	// Soft particles: fade where the particle comes close to the geometry behind it.
	if (soft > 0.0) {
		float fade = clamp(Behind() / particle_params.x, 0.0, 1.0);		// (Soft_Particle_Fade)
		if (particle_params.y > 1.5) {
			color.rgb *= fade;
		} else {
			color.a *= fade;
		}
	}
	out_color = color;
	if (AO_SHARE) {
		out_color.a = 1.0 - emissive_share;		// (vk_rt_defaults.h Ao_Share_Alpha; alpha test and blending are done with it)
	}
	if (ADD_SHARE != 0) {
		if (ADD_SHARE == 2) {
			out_color.rgb *= out_color.a;
		}
		out_color.a = particle_params.w > 0.5 ? clamp(max(out_color.r, max(out_color.g, out_color.b)) * 0.9, 0.0, 1.0) : 0.0;	// (Ao_Overlay_Weight)
		if (particle_params.w > 1.5) {
			out_color.a = -out_color.a;		// (Ao_Effect_Alpha: alpha x (1 + weight); float target, no clamp)
		}
	}
	out_motion = vec4(in_motion, vs_flags.w != 0 ? 0.75 : 1.0);		// (0.75: a thing that moves, no traces on it)
#ifdef ROCK
	if (!terrain_mode && rock.lit_later) {
		out_motion = vec4(rock.normal, 2.0 + clamp(rock.sun, 0.0, 1.0));		// rt_relight.comp; motion.comp knows it stands still
	}
#endif
	float reactive = 0.0;
	float coverage = -1.0;		// the reactive image's alpha (vk_rt_defaults.h Blended_Coverage); -1: the same as the mask
	if (motion_misc.x == 1.0) {
		coverage = color.a;
		// Soft smoke is many thin layers and the mask keeps the largest (MAX blend), far below their coverage: the RT
		// relighting (rt_relight_finish.glsl) then rescaled the smoke with the building behind it (a slab with the
		// building's outline, C&C_Field blasts). Its thin layers count 4x.
		reactive = soft > 0.0 && particle_params.y < 1.5 ? min(color.a * 4.0, 1.0) : color.a;
	} else if (motion_misc.x == 2.0) {
		reactive = max(color.r, max(color.g, color.b));
	} else if (cracked) {
		reactive = clamp(Luma(soil_glow), 0.0, 0.5);		// the glow does not follow the relit ground
	} else if (crystal) {
		reactive = crystal_color.a * 0.45;		// glints; and its own light does not follow the relit ground
	}
	// r: the upscalers' mask (MAX blend). a: coverage for the RT relighting, blended ONE, ONE_MINUS_SRC_ALPHA (vk_draw.cpp).
	out_reactive = vec4(vec3(clamp(reactive * motion_misc.y, 0.0, 1.0)), clamp(coverage < 0.0 ? reactive : coverage, 0.0, 1.0));
}
