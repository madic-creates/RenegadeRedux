// Terrain mapping (ffp.frag compiled with ROCK, fall[0].x -3; vk_terrain.cpp, vk_terrain.h): ground pictures (sand, dirt,
// grass, snow) are laid on from above, so on a steep slope one texel is pulled over metres. Where the smooth normal is
// steep and the level's mapping really is stretched, the same picture is laid on from the two sides that see the place
// best, at the size it has on the draw's flat ground, by the place in the world; the change from the level's mapping to
// the sides follows the pictures' light and dark. A layer blended over the ground by the vertices' alpha gets an edge
// that follows its picture instead of a soft smear.
// Rock draws (rock.glsl) take the sides for their picture too where the terrain mapping is on: fall[2].z is the scale there.
// fall[0]: y strength (0..1), z texture units per metre on the flat ground (0: unknown, no sides), w 1 = a layer blended by
// the vertices' alpha. fall[1].x 1: OPENW3D_TERRAIN_DEBUG (ffp.frag paints the sides' share red, layers blue).

// vk_terrain.h Terrain_Smoothstep, Terrain_Steep, Terrain_Edge (keep in step).
const float TERRAIN_STEEP_FROM = 0.9, TERRAIN_STEEP_FULL = 0.6;
const float TERRAIN_STRETCH_FROM = 1.15, TERRAIN_STRETCH_FULL = 1.5;
const float TERRAIN_EDGE_BAND = 0.07, TERRAIN_EDGE_SPREAD = 2.5;

float Terrain_Steep(float normal_z, float stretch)
{
	return (1.0 - smoothstep(TERRAIN_STEEP_FULL, TERRAIN_STEEP_FROM, abs(normal_z))) * smoothstep(TERRAIN_STRETCH_FROM, TERRAIN_STRETCH_FULL, stretch);
}

float Terrain_Edge(float alpha, float height)
{
	float threshold = TERRAIN_EDGE_BAND + clamp(0.5 - height * TERRAIN_EDGE_SPREAD, 0.0, 1.0) * (1.0 - 2.0 * TERRAIN_EDGE_BAND);
	return smoothstep(threshold - TERRAIN_EDGE_BAND, threshold + TERRAIN_EDGE_BAND, alpha);
}

struct TerrainLook
{
	vec4 side;			// the picture laid on from the sides (rgb, a its alpha)
	float steep;		// how much of it shows instead of the level's mapping (with the edge)
	float edge;			// a layer's share at this pixel (1: not a layer)
};

// How far a texel stands out of its surroundings: its light against the picture's mean around it (-0.3..0.3).
float Terrain_Height(vec3 texel, vec2 uv, float top)
{
	vec3 around = textureLod(tex0, uv, max(top - 3.0, 0.0)).rgb;
	return clamp((Luma(texel) / max(Luma(around), 0.03) - 1.0) * 0.6, -0.3, 0.3);
}

// The picture laid on from the two sides that see the place best (x looks along the world's x axis: the picture on y, z; y
// along y: on x, z; up stays up), 'scale' texture units per metre; where they meet, the one whose texel stands out further
// wins. side_uv: where the side that shows most was read.
vec4 Terrain_Sides(vec3 world, vec3 wx, vec3 wy, vec3 n, float scale, float top, out vec2 side_uv)
{
	vec2 px = vec2(world.y, -world.z) * scale + vec2(0.37, 0.11), py = vec2(world.x, -world.z) * scale + vec2(0.71, 0.53);
	vec2 pxx = vec2(wx.y, -wx.z) * scale, pxy = vec2(wy.y, -wy.z) * scale;
	vec2 pyx = vec2(wx.x, -wx.z) * scale, pyy = vec2(wy.x, -wy.z) * scale;
	vec4 from_x = textureGrad(tex0, px, pxx, pxy), from_y = textureGrad(tex0, py, pyx, pyy);
	vec2 facing = pow(abs(n.xy), vec2(4.0));
	float share = facing.y / max(facing.x + facing.y, 1e-6);
	share = Terrain_Edge(share, (Terrain_Height(from_y.rgb, py, top) - Terrain_Height(from_x.rgb, px, top)) * 0.5);
	side_uv = share > 0.5 ? py : px;
	return mix(from_x, from_y, share);
}

TerrainLook Terrain_Surface(vec2 uv)
{
	TerrainLook look;
	look.side = vec4(0.0);
	look.steep = 0.0;
	look.edge = 1.0;
	vec3 world = (inverse_view * vec4(in_view_position, 1.0)).xyz;
	vec3 wx = dFdx(world), wy = dFdy(world);
	vec2 ux = dFdx(uv), uy = dFdy(uv);
	vec3 flat_normal = cross(wx, wy);
	float length_2 = dot(flat_normal, flat_normal);
	flat_normal = length_2 > 1e-24 ? flat_normal * inversesqrt(length_2) : vec3(0.0, 0.0, 1.0);
	vec3 smoothed = (inverse_view * vec4(in_rock_normal.xyz, 0.0)).xyz;
	length_2 = dot(smoothed, smoothed);
	vec3 n = length_2 > 1e-4 ? smoothed * inversesqrt(length_2) : flat_normal;
	float top = log2(float(max(textureSize(tex0, 0).x, textureSize(tex0, 0).y)));
	vec3 picture = textureGrad(tex0, uv, ux, uy).rgb;
	float base_height = Terrain_Height(picture, uv, top);

	// How stretched the level's mapping is here: the longer axis of a texel on the surface over the shorter one.
	vec2 size = vec2(textureSize(tex0, 0));
	vec3 t = wx - flat_normal * dot(wx, flat_normal);
	t = dot(t, t) > 1e-20 ? normalize(t) : normalize(cross(flat_normal, vec3(0.3, 0.5, 0.81)));
	vec3 b = cross(flat_normal, t);
	float m00 = dot(wx, t), m10 = dot(wy, t), m11 = dot(wy, b), m01 = dot(wx, b), det = m00 * m11 - m01 * m10;
	float stretch = 1.0;
	if (abs(det) > 1e-14) {
		vec2 gu = (ux * m11 - uy * m01) / det * size, gv = (uy * m00 - ux * m10) / det * size;		// texels per metre along t and b
		float sum = dot(gu, gu) + dot(gv, gv), area = abs(gu.x * gv.y - gu.y * gv.x);
		float root = sqrt(max(sum * sum * 0.25 - area * area, 0.0));
		stretch = clamp(sqrt((sum * 0.5 + root) / max(sum * 0.5 - root, 1e-9)), 1.0, 64.0);
	} else {
		stretch = 64.0;		// (a face seen exactly along the picture: all one texel)
	}
	float scale = fall[0].z;
	float steep = scale > 0.0 ? Terrain_Steep(n.z, stretch) * clamp(fall[0].y, 0.0, 1.0) : 0.0;

	if (steep > 0.001) {
		vec2 side_uv;
		look.side = Terrain_Sides(world, wx, wy, n, scale, top, side_uv);
		// From the level's mapping to the sides: the change follows the pictures.
		look.steep = Terrain_Edge(steep, Terrain_Height(look.side.rgb, side_uv, top) - base_height);
	}

	if (fall[0].w > 0.5) {
		// The layer's edge: its texels that stand out stay longer, plus a slow waviness so it does not run along the triangles.
		vec3 shown = mix(picture, look.side.rgb, look.steep);
		float wavy = (Value_Noise(world.xy / 3.1 + world.z * 0.07) - 0.5) * 0.14 + (Value_Noise(world.xy / 0.9 + 17.0) - 0.5) * 0.06;
		look.edge = Terrain_Edge(clamp(in_diffuse.a, 0.0, 1.0), Terrain_Height(shown, uv, top) + wavy);
	}
	if (any(isnan(look.side)) || isnan(look.steep) || isnan(look.edge)) {
		look.side = vec4(0.0);
		look.steep = 0.0;
		look.edge = 1.0;
	}
	return look;
}
