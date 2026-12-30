#ifndef FFP_COMMON_GLSL
#define FFP_COMMON_GLSL
// Shared declarations of the fixed-function emulation shaders (ffp.vert / ffp.frag).
// Must match vkrhi::DrawConstants in vk_draw.cpp (std140).
//
// Matrices are uploaded in D3D memory order (row-major, row vectors). Read as GLSL column-major
// matrices, D3D's "v * M" becomes "M * v".

struct Light
{
	vec4 diffuse;
	vec4 specular;
	vec4 ambient;
	vec4 position;		// camera space xyz, w = D3DLIGHTTYPE (1 point, 2 spot, 3 directional)
	vec4 direction;		// camera space xyz (normalised), w = range
	vec4 attenuation;	// a0, a1, a2, falloff
	vec4 spot;			// cos(theta / 2), cos(phi / 2), 0, 0
};

layout(set = 0, binding = 0, std140) uniform DrawState
{
	mat4 world_view;
	mat4 proj;
	mat4 normal_matrix;		// inverse transpose of world_view (upper 3x3)
	mat4 tex_matrix[2];

	vec4 mat_diffuse;
	vec4 mat_ambient;
	vec4 mat_specular;
	vec4 mat_emissive;
	vec4 global_ambient;
	vec4 fog_params;		// start, end, density, 0
	vec4 fog_color;
	vec4 tfactor;
	vec4 misc;				// specular power, alpha ref (0..255), pixel offset x, pixel offset y (NDC)
	vec4 bump_matrix[2];	// m00, m01, m10, m11
	vec4 bump_luminance[2];	// scale, offset

	ivec4 vs_flags;			// x: VS_* bits, y: fog vertex mode, z: light count, w: 1 = a thing that moves or has moved (vk_traces.cpp)
	ivec4 mat_sources;		// ambient, diffuse, specular, emissive (D3DMCS_*)
	ivec4 tex_gen[2];		// coord index, TCI mode (>> 16), transform flags (D3DTTFF_*), input component count
	ivec4 stage_color[2];	// op, arg1, arg2, arg0
	ivec4 stage_alpha[2];	// op, arg1, arg2, arg0
	ivec4 stage_misc[2];	// result arg, texture bound, [0] generated normal map bound / [1] smooth silhouettes, [1] viewport height
	ivec4 ps_flags;			// x: alpha func (0 = test off), y: fog on, z: specular add, w: bit 0 debug draw, higher bits sun shadow receiver (vk_shadowmap.h)

	Light lights[4];

	mat4 motion_delta;		// object space -> world-space motion since last frame (previous - current)
	vec4 motion_misc;		// x: reactive mode (0 none, 1 alpha, 2 additive), y: reactive scale, z: 1 = take violet out of the baked light,
							// w: strength of the fine ground detail

	// Soft / lit particles (vk_draw.cpp)
	mat4 inverse_view;		// camera space -> world (D3D layout)
	vec4 particle_sun;		// world direction towards the sun, w = 1 valid
	vec4 particle_params;	// x: soft fade distance (m, 0 off), y: 1 fade alpha / 2 fade colour, z: 1 lit (ray traced, ffp_particle.vert) / 2 lit without RT (ffp.frag), w: 0
	vec4 particle_ambient;	// rgb sky light (global ambient); w RT lit particles: glow strength (OPENW3D_PARTICLE_GLOW)

	// Waterfalls (vk_water.cpp): x: 0 none, 1 fall, 2 steep creek, 3 mist, 4 foam on the pool; y: time (s), z: 1 = flows along v (else u), w: 1 = that
	// coordinate grows downstream, -1 = shrinks | range across, metres per unit across and along | z of the pool, z of the top, texture scroll
	// Tiberium: x = 5: a crystal mesh (y = 1: crystal all over, 0: where its picture is green), 6: the ground it grows on (y = 1: soil, dried out and cracked; z = 1: tex1 is the
	// ground around the field, at uv = fall[1].xy * world.xy + fall[2].x, .zw and .y for v; w = 1: normal_map is TibMap; fall[2].z: strength of the
	// crystals' sun shadows on the soil, vk_tib_shadow.h); inverse_view and particle_sun are valid.
	// Raster water (vk_water_raster.h, ffp.frag Water_Raster): x = 9; y time (s), z 1 = particle_depth valid + 2 = alpha blended, w strength | horizon colour,
	// clarity (m) | sky colour, wave strength; inverse_view and particle_sun are valid, material_sun_color carries the sun's colour (w 1 = night).
	// Rock (rock.glsl): fall[0] and fall[1] as rock.glsl says; fall[2].x the displacement height in metres on displaced rock draws (ffp_disp.tese).
	vec4 fall[3];

	// Generated materials (vk_materials.h, ffp.frag MATERIALS; roughness and metalness per pixel from material_map): x roughness
	// scale, y skin strength (> 0, vk_skin.h) or glass strength (< 0, vk_glass.h: fall[1] / fall[2] then carry the horizon and
	// zenith colours, fall[1].w 1 when rt_reflect.comp traces the glass texels, inverse_view is valid), z strength (0: no highlight),
	// w Fresnel weight (glass on a blended draw, vk_glass.h Glass_Blend_Mode: -1 SRCALPHA / INVSRCALPHA, -2 ONE / SRCALPHA)
	vec4 material;
	vec4 material_sun;			// camera-space direction towards the sun
	vec4 material_sun_color;	// rgb sun colour, w sky reflection strength

	// Close-range detail tile (vk_detail.h, ffp.frag DETAIL; detail_tile): x strength (0: none), y tiles per metre, z scale
	// of the fine layer, w 1 / fade end (m); inverse_view is valid when x > 0
	vec4 detail;
	// Additive sheen of dark polished floors (vk_detail.h Detail_Sheen, ffp.frag): x amount (0: none), yzw 0
	vec4 detail_sheen;

	// Wet sand along shores (vk_shore.h, ffp.frag Shore_Wet): x strength (0: off), y time (s), z debug view, w reach of the band from the water (m) | the water bodies' levels (world z) |
	// their boxes (lo x, lo y, hi x, hi y) | rgb sky colour | world direction towards the sun, w 1 valid | rgb sun colour;
	// inverse_view is valid when shore.x > 0
	vec4 shore;
	vec4 shore_level;
	vec4 shore_box[4];
	vec4 shore_sky;
	vec4 shore_sun;
	vec4 shore_sun_color;
	vec4 shore_map;			// the shore's distance map (particle_depth, vk_shore.h): origin x, y, 1 / its size in x, y (m); z 0: none

	// Vehicle dirt (rhi_vehicle_dirt.h, ffp.frag Vehicle_Dirt): x strength at the ground (0: off), y full below (m), z fade end (m), w roughness of the
	// dirt (wet mud: glossier) | world place of the vehicle's ground contact, w the ground's wetness | its world up axis | rgb dirt colour, w 1 = debug view (share in red) | camera space -> the noise's space (the mesh's own, CPU-skinned meshes the vehicle's; rigid);
	// inverse_view is valid when dirt.x > 0
	vec4 dirt;
	vec4 dirt_ground;
	vec4 dirt_up;
	vec4 dirt_color;
	mat4 dirt_object;

	// Relit world without ray tracing (vk_relit_world.h Relit_Probe_Shade, ffp.frag RELIT_PROBES): x the draw's bake (0 not
	// relit, 1 vertex colour, 2 the lightmap stage 0, 3 a lightmap pass of PrelitMode 1, drawn as the new light: Relit_Probe_Pass_Factor), y the level's blend, z its gain, w OPENW3D_RELIT_DEBUG | world direction
	// towards the sun, w 1 + the probe floor (Relit_Night_Probe_Floor, by day Relit_Room_Probe_Floor) when valid, 0 not | rgb sun colour x the direct term's strength (Relit_Night_Probe_Moon at night, 1 by day), w the least share of the probe light left without the moon the bake holds (Relit_Night_Probe_Keep at night, 1 by day) | rgb night
	// tint (Relit_Night_Tint, 1 by day), w the probe light's bound x bake (Relit_Night_Probe_Bake at night, 0 = none; negative by day: -Relit_Room_Probe_Bake, bound and floor only in rooms); inverse_view is valid when
	// relit.x > 0
	vec4 relit;
	vec4 relit_sun;
	vec4 relit_sun_color;
	vec4 relit_tint;

	// Parallax mapping (vk_parallax.h, parallax.glsl, ffp.frag PARALLAX): x relief depth (m, the setting applied; 0: none),
	// y 1 = shade the relief toward the sun and its self-shadow (draws without the raster bump, while the RT relight does not
	// bump), z the sun's strength, w the ambient's | camera-space direction towards the sun, w 1 valid
	vec4 parallax;
	vec4 parallax_sun;

	// Surface wear (vk_wear.h, wear.glsl, ffp.frag WEAR): x strength (0..2; 0 none), y 1 = the picture's height map is in
	// normal_map, z 1 = the material map's AO applies, w 1 = debug paint | x the stage of the picture (0, 1 lightmapped), y the
	// parallax's picture stage (0, 1 lightmapped: its UV moves, the lightmap's stays)
	vec4 wear;
	vec4 wear_info;
};

// vs_flags.x bits
const int VS_LIGHTING = 1;
const int VS_NORMALIZE = 2;
const int VS_LOCAL_VIEWER = 4;
const int VS_SPECULAR = 8;
const int VS_COLOR_VERTEX = 16;
const int VS_RANGE_FOG = 32;
const int VS_HAS_NORMAL = 64;
const int VS_HAS_DIFFUSE = 128;
const int VS_HAS_SPECULAR = 256;
const int VS_FOG = 512;
const int VS_DETAIL_NORMAL = 1024;	// the normal is for surface detail only (prelit meshes): no lighting, no texgen
const int VS_DETAIL_NORMAL_DEBUG = 2048;	// paint the detail normal (OPENW3D_DETAIL_NORMAL_DEBUG=1, ffp.frag)

#endif
