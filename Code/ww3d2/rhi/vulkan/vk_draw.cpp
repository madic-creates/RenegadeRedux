/*
** Command & Conquer Renegade(tm)
** Copyright 2026 OpenW3D Contributors.
**
** This program is free software: you can redistribute it and/or modify
** it under the terms of the GNU General Public License as published by
** the Free Software Foundation, either version 3 of the License, or
** (at your option) any later version.
**
** This program is distributed in the hope that it will be useful,
** but WITHOUT ANY WARRANTY; without even the implied warranty of
** MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
** GNU General Public License for more details.
**
** You should have received a copy of the GNU General Public License
** along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

/*
** Vulkan backend draw path: Direct3D 9 fixed-function state -> pipeline + dynamic state +
** shader constants (shaders/ffp.vert, shaders/ffp.frag).
**
** Per draw, the used vertex range, the indices and a DrawConstants block are copied into the
** frame's ring buffer (exactly D3D9's "the buffer contents at draw time" semantics), and the
** constants and textures are bound with push descriptors.
**
** Pipelines are keyed on what Vulkan can't change dynamically: vertex layout, topology, blending,
** colour write mask, fill mode and attachment formats. Depth, stencil, culling, depth bias,
** viewport and scissor are dynamic state.
*/

#include "vk_boundary.h"
#include "vk_device.h"
#include "vk_pipeline_manifest.h"
#include "vk_glass.h"
#include "vk_materials.h"
#include "vk_parallax.h"
#include "vk_skin.h"
#include "vk_particle_light.h"
#include "vk_tessellation.h"
#include "vk_tib_shadow.h"
#include "vk_wear.h"

#include "ffp_vert.h"
#include "ffp_frag.h"
#include "ffp_lean_frag.h"
#include "ffp_pn_tesc.h"
#include "ffp_pn_tese.h"
#include "ffp_disp_tesc.h"
#include "ffp_disp_tese.h"
#include "ffp_particle_vert.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <windows.h>
#include <cmath>
#include <iterator>
#include <vector>
#include <cstddef>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

namespace {

/*
** Constants block (std140, matches shaders/ffp_common.glsl)
*/
struct Vec4 { float x, y, z, w; };
struct IVec4 { int32_t x, y, z, w; };

struct LightConstants
{
	Vec4 diffuse;
	Vec4 specular;
	Vec4 ambient;
	Vec4 position;
	Vec4 direction;
	Vec4 attenuation;
	Vec4 spot;
};

struct DrawConstants
{
	D3DMATRIX world_view;
	D3DMATRIX proj;
	D3DMATRIX normal_matrix;
	D3DMATRIX tex_matrix[2];

	Vec4 mat_diffuse;
	Vec4 mat_ambient;
	Vec4 mat_specular;
	Vec4 mat_emissive;
	Vec4 global_ambient;
	Vec4 fog_params;
	Vec4 fog_color;
	Vec4 tfactor;
	Vec4 misc;
	Vec4 bump_matrix[2];
	Vec4 bump_luminance[2];

	IVec4 vs_flags;
	IVec4 mat_sources;
	IVec4 tex_gen[2];
	IVec4 stage_color[2];
	IVec4 stage_alpha[2];
	IVec4 stage_misc[2];
	IVec4 ps_flags;

	LightConstants lights[4];

	D3DMATRIX motion_delta;		// object space -> world-space motion (previous - current)
	Vec4 motion_misc;

	D3DMATRIX inverse_view;		// soft / lit particles
	Vec4 particle_sun;
	Vec4 particle_params;
	Vec4 particle_ambient;

	Vec4 fall[3];				// waterfalls (vk_water.cpp)

	Vec4 material;				// generated material (ffp.frag MATERIALS): roughness scale, skin strength (0 off, vk_skin.h) or -glass strength, strength (0 off), Fresnel weight (-1, -2: blended glass)
	Vec4 material_sun;			// camera-space direction towards the sun, 0
	Vec4 material_sun_color;	// rgb sun colour (SetSunColor), 0

	Vec4 detail;				// close-range detail tile (vk_detail.h, ffp.frag DETAIL): strength (0 off), tiles per metre, fine scale, 1 / fade end
	Vec4 detail_sheen;			// additive sheen of dark polished floors (vk_detail.h Detail_Sheen): amount (0 none), 0, 0, 0

	// Wet sand along shores (vk_shore.h, ffp.frag Shore_Wet): strength (0 off), time (s), debug view, reach of the band from the water (m) | the water bodies' levels (world z,
	// SHORE_NO_LEVEL unused) | their boxes (lo x, lo y, hi x, hi y) | rgb sky colour | world direction towards the sun, w 1 valid |
	// rgb sun colour; inverse_view is valid when shore.x > 0
	Vec4 shore;
	Vec4 shore_level;
	Vec4 shore_box[SHORE_MAX_BODIES];
	Vec4 shore_sky;
	Vec4 shore_sun;
	Vec4 shore_sun_color;
	Vec4 shore_map;				// the distance map (particle_depth): origin x, y, 1 / its size in x, y (metres); 0: none

	// Vehicle dirt (rhi_vehicle_dirt.h, ffp.frag Vehicle_Dirt): strength at the ground (0 off), full below (m), fade end (m),
	// roughness of the dirt | world place of the ground contact | the vehicle's world up axis | rgb dirt colour | camera space
	// -> the mesh's space; inverse_view is valid when dirt.x > 0
	Vec4 dirt;
	Vec4 dirt_ground;
	Vec4 dirt_up;
	Vec4 dirt_color;
	D3DMATRIX dirt_object;		// camera space -> the mesh's own space (its noise moves with the mesh, a wheel's turns with it)

	// Relit world without ray tracing (vk_relit_world.h Relit_Probe_Shade, ffp.frag RELIT_PROBES): bake (0 not relit, 1 vertex
	// colour, 2 lightmap), blend, gain, debug view | world direction towards the sun, w 1 valid | rgb sun colour | rgb night
	// tint; inverse_view is valid when relit.x > 0
	Vec4 relit;
	Vec4 relit_sun;
	Vec4 relit_sun_color;
	Vec4 relit_tint;
	// Parallax mapping (vk_parallax.h, ffp.frag PARALLAX): x relief depth (m; 0 none), y 1 = shade (sun ratio and
	// self-shadow), z sun strength, w ambient | camera-space direction towards the sun, w 1 valid
	Vec4 parallax;
	Vec4 parallax_sun;
	// Surface wear (vk_wear.h, ffp.frag WEAR): x strength (0..2; 0 none), y 1 = the picture's height map is in normal_map, z 1 =
	// the material map's AO applies, w 1 = debug paint (OPENW3D_WEAR_DEBUG) | x the stage of the picture (0, 1 lightmapped),
	// y the parallax's picture stage (0, 1 lightmapped; parallax above)
	Vec4 wear;
	Vec4 wear_info;
};
static_assert(sizeof(DrawConstants) == 64 * 5 + 16 * 13 + 16 * 11 + 112 * 4 + 64 + 16 + 64 + 48 + 48 + 48 + 16 + 16 + 16 * 10 + 16 * 4 + 64 + 16 * 4 + 16 * 2 + 16 * 2, "DrawConstants must match the std140 layout");

// Inverse of a rigid (rotation + translation) D3D row-vector matrix.
D3DMATRIX Rigid_Inverse(const D3DMATRIX &m)
{
	D3DMATRIX r = {};
	for (int i = 0; i < 3; ++i) {
		for (int j = 0; j < 3; ++j) {
			r.m[i][j] = m.m[j][i];
		}
	}
	for (int j = 0; j < 3; ++j) {
		r.m[3][j] = -(m.m[3][0] * r.m[0][j] + m.m[3][1] * r.m[1][j] + m.m[3][2] * r.m[2][j]);
	}
	r.m[3][3] = 1.0f;
	return r;
}

enum
{
	VS_LIGHTING = 1,
	VS_NORMALIZE = 2,
	VS_LOCAL_VIEWER = 4,
	VS_SPECULAR = 8,
	VS_COLOR_VERTEX = 16,
	VS_RANGE_FOG = 32,
	VS_HAS_NORMAL = 64,
	VS_HAS_DIFFUSE = 128,
	VS_HAS_SPECULAR = 256,
	VS_FOG = 512,
	VS_DETAIL_NORMAL = 1024,	// the normal is for surface detail only (Device::DrawDetailNormal)
	VS_DETAIL_NORMAL_DEBUG = 2048,	// OPENW3D_DETAIL_NORMAL_DEBUG=1: ffp.frag paints the detail normal (world xyz as rgb)
};

inline float As_Float(DWORD value)
{
	float f;
	memcpy(&f, &value, 4);
	return f;
}

inline Vec4 To_Vec4(const D3DCOLORVALUE &c) { return { c.r, c.g, c.b, c.a }; }

inline Vec4 To_Vec4(D3DCOLOR c)
{
	return { ((c >> 16) & 255) / 255.0f, ((c >> 8) & 255) / 255.0f, (c & 255) / 255.0f, (c >> 24) / 255.0f };
}

D3DMATRIX Multiply(const D3DMATRIX &a, const D3DMATRIX &b)
{
	D3DMATRIX r;
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 4; ++j) {
			r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
		}
	}
	return r;
}

// Inverse transpose of the upper 3x3 (for normals), as a 4x4 in D3D layout.
D3DMATRIX Normal_Matrix(const D3DMATRIX &m)
{
	const float a = m._11, b = m._12, c = m._13;
	const float d = m._21, e = m._22, f = m._23;
	const float g = m._31, h = m._32, i = m._33;
	const float A = e * i - f * h, B = -(d * i - f * g), C = d * h - e * g;
	const float det = a * A + b * B + c * C;
	const float s = std::fabs(det) > 1e-20f ? 1.0f / det : 0.0f;
	// inverse = adjugate / det; inverse transpose = cofactor matrix / det
	D3DMATRIX r = {};
	r._11 = A * s;                   r._12 = B * s;                   r._13 = C * s;
	r._21 = -(b * i - c * h) * s;    r._22 = (a * i - c * g) * s;     r._23 = -(a * h - b * g) * s;
	r._31 = (b * f - c * e) * s;     r._32 = -(a * f - c * d) * s;    r._33 = (a * e - b * d) * s;
	r._44 = 1.0f;
	return r;
}

Vec4 Transform_Point(const D3DVECTOR &p, const D3DMATRIX &m)
{
	return { p.x * m._11 + p.y * m._21 + p.z * m._31 + m._41,
			 p.x * m._12 + p.y * m._22 + p.z * m._32 + m._42,
			 p.x * m._13 + p.y * m._23 + p.z * m._33 + m._43, 1.0f };
}

Vec4 Transform_Direction(const D3DVECTOR &d, const D3DMATRIX &m)
{
	Vec4 r = { d.x * m._11 + d.y * m._21 + d.z * m._31,
			   d.x * m._12 + d.y * m._22 + d.z * m._32,
			   d.x * m._13 + d.y * m._23 + d.z * m._33, 0.0f };
	const float len = std::sqrt(r.x * r.x + r.y * r.y + r.z * r.z);
	if (len > 1e-20f) {
		r.x /= len; r.y /= len; r.z /= len;
	}
	return r;
}

/*
** D3D -> Vulkan enums
*/
VkBlendFactor Blend_Factor(DWORD blend)
{
	switch (blend) {
		case D3DBLEND_ZERO: return VK_BLEND_FACTOR_ZERO;
		case D3DBLEND_ONE: return VK_BLEND_FACTOR_ONE;
		case D3DBLEND_SRCCOLOR: return VK_BLEND_FACTOR_SRC_COLOR;
		case D3DBLEND_INVSRCCOLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
		case D3DBLEND_SRCALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
		case D3DBLEND_INVSRCALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		case D3DBLEND_DESTALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
		case D3DBLEND_INVDESTALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
		case D3DBLEND_DESTCOLOR: return VK_BLEND_FACTOR_DST_COLOR;
		case D3DBLEND_INVDESTCOLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
		case D3DBLEND_SRCALPHASAT: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
		case D3DBLEND_BLENDFACTOR: return VK_BLEND_FACTOR_CONSTANT_COLOR;
		case D3DBLEND_INVBLENDFACTOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
		default: return VK_BLEND_FACTOR_ONE;
	}
}

VkBlendOp Blend_Op(DWORD op)
{
	switch (op) {
		case D3DBLENDOP_SUBTRACT: return VK_BLEND_OP_SUBTRACT;
		case D3DBLENDOP_REVSUBTRACT: return VK_BLEND_OP_REVERSE_SUBTRACT;
		case D3DBLENDOP_MIN: return VK_BLEND_OP_MIN;
		case D3DBLENDOP_MAX: return VK_BLEND_OP_MAX;
		default: return VK_BLEND_OP_ADD;
	}
}

VkCompareOp Compare_Op(DWORD func)
{
	return (func >= D3DCMP_NEVER && func <= D3DCMP_ALWAYS) ? VkCompareOp(func - 1) : VK_COMPARE_OP_ALWAYS;
}

VkStencilOp Stencil_Op(DWORD op)
{
	return (op >= D3DSTENCILOP_KEEP && op <= D3DSTENCILOP_DECR) ? VkStencilOp(op - 1) : VK_STENCIL_OP_KEEP;
}

VkSamplerAddressMode Address_Mode(DWORD mode)
{
	switch (mode) {
		case D3DTADDRESS_MIRROR: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
		case D3DTADDRESS_CLAMP: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		case D3DTADDRESS_BORDER: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
		case D3DTADDRESS_MIRRORONCE: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
		default: return VK_SAMPLER_ADDRESS_MODE_REPEAT;
	}
}

VkPrimitiveTopology Topology(D3DPRIMITIVETYPE type)
{
	switch (type) {
		case D3DPT_POINTLIST: return VK_PRIMITIVE_TOPOLOGY_POINT_LIST;
		case D3DPT_LINELIST: return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
		case D3DPT_LINESTRIP: return VK_PRIMITIVE_TOPOLOGY_LINE_STRIP;
		case D3DPT_TRIANGLESTRIP: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
		case D3DPT_TRIANGLEFAN: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_FAN;
		default: return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	}
}

UINT Index_Count(D3DPRIMITIVETYPE type, UINT primitives)
{
	switch (type) {
		case D3DPT_POINTLIST: return primitives;
		case D3DPT_LINELIST: return primitives * 2;
		case D3DPT_LINESTRIP: return primitives + 1;
		case D3DPT_TRIANGLESTRIP:
		case D3DPT_TRIANGLEFAN: return primitives + 2;
		default: return primitives * 3;
	}
}

/*
** FVF -> vertex input
*/
struct VertexLayout
{
	VkVertexInputAttributeDescription Attributes[8];
	uint32_t AttributeCount = 0;
	int TexCoordCounts[8] = {};
	bool HasNormal = false;
	bool HasDiffuse = false;
	bool HasSpecular = false;
};

// Default attribute values (binding 1, stride 0) for components the vertex format lacks.
struct DefaultAttributeData
{
	float Normal[3];
	uint32_t Diffuse;
	uint32_t Specular;
	float Tex[4];
};

VertexLayout Decode_FVF(DWORD fvf)
{
	VertexLayout layout;
	uint32_t offset = 0;
	auto add = [&](uint32_t location, VkFormat format, uint32_t size) {
		layout.Attributes[layout.AttributeCount++] = { location, 0, format, offset };
		offset += size;
	};

	switch (fvf & D3DFVF_POSITION_MASK) {
		case D3DFVF_XYZRHW: add(0, VK_FORMAT_R32G32B32_SFLOAT, 16); break;
		case D3DFVF_XYZB1: add(0, VK_FORMAT_R32G32B32_SFLOAT, 16); break;
		case D3DFVF_XYZB2: add(0, VK_FORMAT_R32G32B32_SFLOAT, 20); break;
		case D3DFVF_XYZB3: add(0, VK_FORMAT_R32G32B32_SFLOAT, 24); break;
		case D3DFVF_XYZB4: add(0, VK_FORMAT_R32G32B32_SFLOAT, 28); break;
		case D3DFVF_XYZB5: add(0, VK_FORMAT_R32G32B32_SFLOAT, 32); break;
		default: add(0, VK_FORMAT_R32G32B32_SFLOAT, 12); break;
	}
	if (fvf & D3DFVF_NORMAL) { add(1, VK_FORMAT_R32G32B32_SFLOAT, 12); layout.HasNormal = true; }
	if (fvf & D3DFVF_PSIZE) { offset += 4; }
	if (fvf & D3DFVF_DIFFUSE) { add(2, VK_FORMAT_B8G8R8A8_UNORM, 4); layout.HasDiffuse = true; }
	if (fvf & D3DFVF_SPECULAR) { add(3, VK_FORMAT_B8G8R8A8_UNORM, 4); layout.HasSpecular = true; }

	const int tex_count = int((fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
	for (int i = 0; i < tex_count; ++i) {
		const unsigned size_code = (fvf >> (16 + i * 2)) & 3;
		const int count = size_code == D3DFVF_TEXTUREFORMAT1 ? 1 : size_code == D3DFVF_TEXTUREFORMAT3 ? 3 :
			size_code == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
		layout.TexCoordCounts[i] = count;
		if (i < 4) {
			const VkFormat format = count == 1 ? VK_FORMAT_R32_SFLOAT : count == 2 ? VK_FORMAT_R32G32_SFLOAT :
				count == 3 ? VK_FORMAT_R32G32B32_SFLOAT : VK_FORMAT_R32G32B32A32_SFLOAT;
			add(4 + i, format, uint32_t(count) * 4);
		} else {
			offset += uint32_t(count) * 4;
		}
	}
	return layout;
}

// OPENW3D_VK_DEBUG_DRAW=1: no culling, no depth test, every fragment magenta.
bool Debug_Draw(void)
{
	static const bool enabled = [] {
		const char *value = getenv("OPENW3D_VK_DEBUG_DRAW");
		return value != nullptr && value[0] == '1';
	}();
	return enabled;
}

uint64_t Hash(uint64_t h, uint64_t value)
{
	h ^= value + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
	return h;
}

} // namespace

/*
** Setup
*/
// Pipeline cache on disk: graphics pipelines are built on first use of each state combination,
// which costs a few milliseconds each. Saving the driver's cache makes later sessions skip that.
// File: %LOCALAPPDATA%\OpenW3D\vk_pipeline_cache.bin (OPENW3D_PIPELINE_CACHE=0 disables it).
static bool Pipeline_Cache_Enabled(void)
{
	const char *env = getenv("OPENW3D_PIPELINE_CACHE");
	return !(env && atoi(env) == 0);
}

static std::string Pipeline_Cache_Path(void)
{
	char base[MAX_PATH] = {};
	DWORD len = GetEnvironmentVariableA("LOCALAPPDATA", base, MAX_PATH);
	if (len == 0 || len >= MAX_PATH) {
		return std::string();
	}
	std::string dir = std::string(base) + "/OpenW3D";
	CreateDirectoryA(dir.c_str(), nullptr);
	return dir + "/vk_pipeline_cache.bin";
}

static std::vector<uint8_t> Load_Pipeline_Cache(const VkPhysicalDeviceProperties &props)
{
	std::vector<uint8_t> data;
	std::string path = Pipeline_Cache_Path();
	if (path.empty()) return data;
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) return data;
	fseek(f, 0, SEEK_END);
	long size = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (size > 32 && size < 256 * 1024 * 1024) {
		data.resize((size_t)size);
		if (fread(data.data(), 1, data.size(), f) != data.size()) data.clear();
	}
	fclose(f);
	// Header (VkPipelineCacheHeaderVersionOne): length, version, vendor, device, UUID.
	// Drivers must ignore mismatched data, but check anyway so a GPU or driver change starts clean.
	if (data.size() >= 32) {
		uint32_t header[4];
		memcpy(header, data.data(), sizeof(header));
		if (header[1] != VK_PIPELINE_CACHE_HEADER_VERSION_ONE || header[2] != props.vendorID
			|| header[3] != props.deviceID || memcmp(data.data() + 16, props.pipelineCacheUUID, VK_UUID_SIZE) != 0) {
			data.clear();
		}
	}
	return data;
}

// 'builds' and 'build_ms' only go into the log line (copies: this may run on PipelineSaveJob).
void Device::Save_Pipeline_Cache(unsigned builds, double build_ms, bool worker)
{
	if (!PipelineCache || !Pipeline_Cache_Enabled()) return;
	const auto start = std::chrono::steady_clock::now();
	size_t size = 0;
	VkResult r = vkGetPipelineCacheData(Dev, PipelineCache, &size, nullptr);
	if (r != VK_SUCCESS || size == 0) {
		Log("Pipeline cache: no data to save (result %d, size %zu)%c", (int)r, size, 10);
		return;
	}
	std::vector<uint8_t> data(size);
	r = vkGetPipelineCacheData(Dev, PipelineCache, &size, data.data());
	if (r != VK_SUCCESS) {
		Log("Pipeline cache: reading data failed (result %d)%c", (int)r, 10);
		return;
	}
	std::string path = Pipeline_Cache_Path();
	if (path.empty()) {
		Log("Pipeline cache: LOCALAPPDATA not set, not saved%c", 10);
		return;
	}
	// Write to a temporary file first so a crash mid-write never leaves a torn cache.
	std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (!f) {
		Log("Pipeline cache: cannot write %s%c", tmp.c_str(), 10);
		return;
	}
	bool ok = fwrite(data.data(), 1, size, f) == size;
	ok = (fclose(f) == 0) && ok;
	if (ok && MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		PipelineCacheSize = size;
		Log("Pipeline cache saved: %zu KB in %.1f ms (%s), %u pipelines built this session in %.1f ms%c", size / 1024,
			std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count(),
			worker ? "worker" : "render thread", builds, build_ms, 10);
	} else {
		Log("Pipeline cache: writing %s failed (error %lu)%c", path.c_str(), GetLastError(), 10);
		DeleteFileA(tmp.c_str());
	}
}

// OPENW3D_PIPELINE_MANIFEST_OWN=0 (test switch): the player's own manifest is neither read nor written, as in the
// first session after install, without touching the player's file.
static std::string Pipeline_Manifest_Path(void)
{
	const char *own = getenv("OPENW3D_PIPELINE_MANIFEST_OWN");
	if (own != nullptr && atoi(own) == 0) return std::string();
	std::string path = Pipeline_Cache_Path();
	if (path.empty()) return path;
	return path.substr(0, path.rfind('/') + 1) + "vk_pipeline_manifest.txt";
}

static bool Pipeline_Prebuild_Enabled(void)
{
	const char *value = getenv("OPENW3D_PIPELINE_PREBUILD");
	return value == nullptr || atoi(value) != 0;
}

static bool Pipeline_Prebuild_Wait_Enabled(void)
{
	const char *value = getenv("OPENW3D_PIPELINE_PREBUILD_WAIT");
	return value == nullptr || atoi(value) != 0;
}

static bool Pipeline_Prebuild_Trace_Enabled(void)
{
	const char *value = getenv("OPENW3D_PIPELINE_PREBUILD_TRACE");
	return value != nullptr && atoi(value) != 0;
}

// OPENW3D_PIPELINE_PREBUILD_ORDER=0 (test switch): prebuild the level's entries in build order, not by compile cost
// (vkrhi::Order_By_Compile_Cost).
static bool Pipeline_Prebuild_Order_Enabled(void)
{
	const char *value = getenv("OPENW3D_PIPELINE_PREBUILD_ORDER");
	return value == nullptr || atoi(value) != 0;
}

// Prebuild workers: vkrhi::Prebuild_Thread_Count. OPENW3D_PIPELINE_PREBUILD_THREADS=<n> (test switch) sets the count, 1-16.
static unsigned Pipeline_Prebuild_Threads(void)
{
	const char *value = getenv("OPENW3D_PIPELINE_PREBUILD_THREADS");
	if (value != nullptr && atoi(value) > 0) return std::min(unsigned(atoi(value)), 16u);
	return vkrhi::Prebuild_Thread_Count(std::thread::hardware_concurrency());
}

// CPU time of the calling thread in ms (user + kernel; the OS counts it in ticks, ~1-16 ms).
static double Thread_Cpu_Ms(void)
{
	FILETIME created, exited, kernel, user;
	if (!GetThreadTimes(GetCurrentThread(), &created, &exited, &kernel, &user)) return 0.0;
	const uint64_t k = (uint64_t(kernel.dwHighDateTime) << 32) | kernel.dwLowDateTime;
	const uint64_t u = (uint64_t(user.dwHighDateTime) << 32) | user.dwLowDateTime;
	return double(k + u) / 10000.0;
}

// What the trace calls an entry: the FFP kinds split by fragment shader, as Create_Graphics_Pipeline logs them.
static const char *Prebuild_Trace_Kind(const vkrhi::PipelineManifestEntry &entry)
{
	vkrhi::FfpPipelineDesc desc = {};
	if (!vkrhi::Ffp_From_Manifest_Entry(entry, desc)) return entry.Kind.c_str();
	if (desc.Flags & vkrhi::FFP_ROCK) return "rock";
	return (desc.Flags & vkrhi::FFP_LEAN) ? "ffp lean" : "ffp";
}

// The default manifest shipped in the game folder (setup/installer/files): what capture runs of every map with the
// default settings built, so the first session after install prebuilds too. OPENW3D_PIPELINE_MANIFEST_SHIPPED=<file>
// (test switch) reads another file instead.
static std::string Shipped_Pipeline_Manifest_Path(void)
{
	const char *other = getenv("OPENW3D_PIPELINE_MANIFEST_SHIPPED");
	if (other != nullptr && other[0] != '\0') return std::string(other);
	char exe[MAX_PATH] = {};
	const DWORD len = GetModuleFileNameA(nullptr, exe, MAX_PATH);
	if (len == 0 || len >= MAX_PATH) return std::string();
	std::string dir(exe);
	const size_t slash = dir.find_last_of("\\/");
	dir = slash == std::string::npos ? std::string(".") : dir.substr(0, slash);
	return dir + "/vk_pipeline_manifest_default.txt";
}

// OPENW3D_PIPELINE_MANIFEST_OUT=<file>: also write the entries this session built, and only those, to that file
// (rrtest.py default-manifest makes the shipped manifest from these).
static std::string Session_Pipeline_Manifest_Path(void)
{
	const char *value = getenv("OPENW3D_PIPELINE_MANIFEST_OUT");
	return value ? std::string(value) : std::string();
}

// Reads 'path' into 'manifest'. Another version or garbage leaves it empty; a missing file leaves it as it was.
static void Load_Pipeline_Manifest(const std::string &path, vkrhi::PipelineManifest &manifest)
{
	FILE *f = path.empty() ? nullptr : fopen(path.c_str(), "rb");
	if (!f) return;
	std::string text;
	char buffer[4096];
	size_t got;
	while ((got = fread(buffer, 1, sizeof(buffer), f)) > 0 && text.size() < 1024 * 1024) {
		text.append(buffer, got);
	}
	fclose(f);
	manifest.Parse(text);
}

// Writes via a temporary file and a rename, so a crash mid-write never leaves a torn manifest.
static bool Write_Pipeline_Manifest(const std::string &path, const vkrhi::PipelineManifest &manifest)
{
	const std::string text = manifest.Format();
	std::string tmp = path + ".tmp";
	FILE *f = fopen(tmp.c_str(), "wb");
	if (!f) {
		Log("Pipeline manifest: cannot write %s%c", tmp.c_str(), 10);
		return false;
	}
	bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
	ok = (fclose(f) == 0) && ok;
	if (ok && MoveFileExA(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) {
		return true;
	}
	Log("Pipeline manifest: writing %s failed (error %lu)%c", path.c_str(), GetLastError(), 10);
	DeleteFileA(tmp.c_str());
	return false;
}

void Device::Note_Manifest_Entry(const vkrhi::PipelineManifestEntry &entry)
{
	Manifest.Add(entry);
	SessionManifest.Add(entry);
}

// False only if a write was tried and failed (no path to write to is not a failure).
static bool Write_Session_Manifest(const vkrhi::PipelineManifest &manifest)
{
	const std::string path = Session_Pipeline_Manifest_Path();
	if (path.empty()) return true;
	if (!Write_Pipeline_Manifest(path, manifest)) return false;
	Log("Pipeline manifest: %zu entries of this session written to %s%c", manifest.Entries().size(), path.c_str(), 10);
	return true;
}

static bool Write_Main_Manifest(const vkrhi::PipelineManifest &manifest)
{
	const std::string path = Pipeline_Manifest_Path();
	if (path.empty()) return true;
	if (!Write_Pipeline_Manifest(path, manifest)) return false;
	Log("Pipeline manifest saved: %zu entries%c", manifest.Entries().size(), 10);
	return true;
}

void Device::Save_Pipeline_Manifest(void)
{
	Wait_Pipeline_Save();
	if (SessionManifest.Dirty() && Write_Session_Manifest(SessionManifest)) SessionManifest.Clear_Dirty();
	if (Manifest.Dirty() && Write_Main_Manifest(Manifest)) Manifest.Clear_Dirty();
}

void Device::Start_Pipeline_Save(void)
{
	if (!PipelineSavePending || PipelineSaveJob.Busy()) return;
	Wait_Pipeline_Save();
	PipelineSavePending = false;
	// The job writes copies, so the draw path can keep adding entries meanwhile.
	const vkrhi::PipelineManifest session = SessionManifest, manifest = Manifest;
	SessionManifest.Clear_Dirty();
	Manifest.Clear_Dirty();
	const unsigned builds = PipelineBuilds;
	const double build_ms = PipelineBuildMs;
	PipelineSaveJob.Start([this, session, manifest, builds, build_ms]() {
		Save_Pipeline_Cache(builds, build_ms, true);
		if (session.Dirty() && !Write_Session_Manifest(session)) SessionManifestWriteFailed = true;
		if (manifest.Dirty() && !Write_Main_Manifest(manifest)) ManifestWriteFailed = true;
	});
}

void Device::Wait_Pipeline_Save(void)
{
	PipelineSaveJob.Wait();
	if (SessionManifestWriteFailed.exchange(false)) SessionManifest.Mark_Dirty();
	if (ManifestWriteFailed.exchange(false)) Manifest.Mark_Dirty();
}

// A level started loading: build every manifest pipeline into PipelineCache on worker threads while the loading screen
// is up, the shipped entries tagged with this level (PrebuildLevel) first, so its draws later find them there (a cache hit is ~0.1 ms instead of 100-400 ms of compiling). The pipelines
// are destroyed again at once: the workers never touch Pipelines, the draw path's own map.
void Device::Start_Pipeline_Prebuild(void)
{
	PrebuildList.clear();
	PrebuildClaimed.Reset(PrebuildList);
	PrebuildDrawWait = Pipeline_Prebuild_Wait_Enabled();
	if (!Pipeline_Prebuild_Enabled()) {
		return;
	}
	size_t level_entries = 0;
	PrebuildList = vkrhi::Prebuild_Entries(Manifest, ShippedManifest, PrebuildLevel.c_str(), &level_entries);
	if (PrebuildList.empty() || PipelineCache == VK_NULL_HANDLE) {
		PrebuildList.clear();
		return;
	}
	const unsigned count = std::min<unsigned>(Pipeline_Prebuild_Threads(), unsigned(PrebuildList.size()));
	const bool by_cost = Pipeline_Prebuild_Order_Enabled();
	if (by_cost) {
		vkrhi::Order_By_Compile_Cost(PrebuildList, level_entries, count);	// long compiles of the level start sooner
	}
	PrebuildClaimed.Reset(PrebuildList);
	PrebuildDrawWaits = PrebuildDrawTaken = 0;
	PrebuildDrawWaitMs = 0.0;
	PrebuildTrace = Pipeline_Prebuild_Trace_Enabled();
	PrebuildNext = PrebuildBuilt = PrebuildFailed = 0;
	PrebuildCpuUs = 0;
	PrebuildCancel = false;
	PrebuildRunning = count;
	PrebuildStart = std::chrono::steady_clock::now();
	Log("Pipeline prebuild: %zu manifest entries, %zu of them shipped for %s first (%s), on %u threads (frame %llu)%c",
		PrebuildList.size(), level_entries, PrebuildLevel.c_str(), by_cost ? "by compile cost" : "in build order", count,
		(unsigned long long)FrameNumber, 10);
	for (unsigned i = 0; i < count; ++i) {
		PrebuildThreads.emplace_back(&Device::Prebuild_Worker, this);
	}
}

void Device::Prebuild_Worker(void)
{
	for (;;) {
		const unsigned index = PrebuildNext++;
		if (index >= PrebuildList.size() || PrebuildCancel) {
			break;
		}
		if (!PrebuildClaimed.Claim_For_Worker(index)) {
			continue;		// the draw path got to it first and builds it itself
		}
		const auto start = std::chrono::steady_clock::now();
		const double cpu_start = PrebuildTrace ? Thread_Cpu_Ms() : 0.0;
		VkPipeline pipeline = VK_NULL_HANDLE;
		if (Build_Manifest_Pipeline(PrebuildList[index], &pipeline) == VK_SUCCESS && pipeline != VK_NULL_HANDLE) {
			vkDestroyPipeline(Dev, pipeline, nullptr);
			++PrebuildBuilt;
		} else {
			++PrebuildFailed;		// unknown kind, or its shader or layout is off this session
		}
		PrebuildClaimed.Finish(index);		// (after the destroy: the pipeline is in PipelineCache by now)
		const auto end = std::chrono::steady_clock::now();
		PrebuildCpuUs += uint64_t(std::chrono::duration<double, std::micro>(end - start).count());
		if (PrebuildTrace) {
			Log("Pipeline prebuild trace: entry %u %s start %.1f end %.1f ms, thread CPU %.0f ms%c", index,
				Prebuild_Trace_Kind(PrebuildList[index]), std::chrono::duration<double, std::milli>(start - PrebuildStart).count(),
				std::chrono::duration<double, std::milli>(end - PrebuildStart).count(), Thread_Cpu_Ms() - cpu_start, 10);
		}
	}
	--PrebuildRunning;
}

// A draw is about to build the pipeline 'entry' describes. If a prebuild worker is compiling it right now, waiting for
// it costs the rest of that compile instead of a second full one on the render thread; the build then hits the cache.
void Device::Await_Prebuild(const vkrhi::PipelineManifestEntry &entry)
{
	if (!PrebuildDrawWait) {
		return;
	}
	const auto start = std::chrono::steady_clock::now();
	const vkrhi::PrebuildClaims::Outcome outcome = PrebuildClaimed.Await(entry);
	if (outcome == vkrhi::PrebuildClaims::WAITED) {
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
		++PrebuildDrawWaits;
		PrebuildDrawWaitMs += ms;
		Log("Pipeline prebuild: draw waited %.1f ms for a worker's %s pipeline (frame %llu)%c", ms, entry.Kind.c_str(),
			(unsigned long long)FrameNumber, 10);
		if (PrebuildTrace) {
			Log("Pipeline prebuild trace: the wait started at %.1f ms%c", std::chrono::duration<double, std::milli>(start - PrebuildStart).count(), 10);
		}
	} else if (outcome == vkrhi::PrebuildClaims::TAKEN) {
		++PrebuildDrawTaken;
	}
}

void Device::Finish_Pipeline_Prebuild(bool wait)
{
	if (PrebuildThreads.empty() || (!wait && PrebuildRunning != 0)) {
		return;
	}
	if (wait) {
		PrebuildCancel = true;
	}
	for (std::thread &thread : PrebuildThreads) {
		thread.join();
	}
	PrebuildThreads.clear();
	Log("Pipeline prebuild: %u built, %u skipped in %.1f ms (%.1f ms on the workers, frame %llu)%s; draws waited for %u (%.1f ms), built %u the workers had not reached%c",
		PrebuildBuilt.load(), PrebuildFailed.load(),
		std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - PrebuildStart).count(),
		PrebuildCpuUs.load() / 1000.0, (unsigned long long)FrameNumber, PrebuildCancel ? ", cancelled" : "",
		PrebuildDrawWaits, PrebuildDrawWaitMs, PrebuildDrawTaken, 10);
	// Save if the workers compiled anything new, so the next session starts warm even if it never draws these.
	size_t size = 0;
	if (!PrebuildCancel && PrebuildBuilt != 0 && vkGetPipelineCacheData(Dev, PipelineCache, &size, nullptr) == VK_SUCCESS
		&& size != PipelineCacheSize) {
		PipelineSavePending = true;		// Present starts it on PipelineSaveJob
	}
}

bool Device::Create_Draw_Resources(void)
{
	VkPhysicalDeviceProperties props;
	vkGetPhysicalDeviceProperties(Ctx->Physical, &props);
	UniformAlignment = std::max<VkDeviceSize>(16, props.limits.minUniformBufferOffsetAlignment);

	VkDescriptorSetLayoutBinding bindings[10] = {};
	bindings[0] = { 0, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT |
		VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, nullptr };
	bindings[1] = { 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
	bindings[2] = { 2, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
	bindings[3] = { 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, nullptr };	// stage 0's normal map (the rock relief: also ffp_disp.tese)
	bindings[4] = { 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };	// soft particles: depth copy
	bindings[5] = { 5, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };	// sun shadow map (vk_shadowmap.cpp)
	bindings[6] = { 6, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };			// its ShadowState
	bindings[7] = { 7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };	// stage 0's material map (vk_materials.h)
	bindings[8] = { 8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };	// close-range detail tile (vk_detail.h)
	bindings[9] = { 9, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };			// Relit world light probes (vk_light_probes.cpp)
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 10;
	set_info.pBindings = bindings;
	if (vkCreateDescriptorSetLayout(Dev, &set_info, nullptr, &SetLayout) != VK_SUCCESS) {
		return false;
	}
	VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	layout_info.setLayoutCount = 1;
	layout_info.pSetLayouts = &SetLayout;
	if (vkCreatePipelineLayout(Dev, &layout_info, nullptr, &PipelineLayout) != VK_SUCCESS) {
		return false;
	}

	VkShaderModuleCreateInfo module_info = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
	module_info.codeSize = sizeof(ffp_vert_spv);
	module_info.pCode = ffp_vert_spv;
	vkCreateShaderModule(Dev, &module_info, nullptr, &VertexShader);
	module_info.codeSize = sizeof(ffp_frag_spv);
	module_info.pCode = ffp_frag_spv;
	vkCreateShaderModule(Dev, &module_info, nullptr, &FragmentShader);
	// Plain draws (no special material, no soft fade) get ffp.frag built without those paths: far fewer registers.
	// OPENW3D_FFP_LEAN=0: every draw uses the full module.
	const char *lean = getenv("OPENW3D_FFP_LEAN");
	if (lean == nullptr || atoi(lean) != 0) {
		module_info.codeSize = sizeof(ffp_lean_frag_spv);
		module_info.pCode = ffp_lean_frag_spv;
		vkCreateShaderModule(Dev, &module_info, nullptr, &LeanFragmentShader);
	}
	Log("FFP fragment shader: %s%c", LeanFragmentShader != VK_NULL_HANDLE ? "lean variant for plain draws" : "full module for every draw (OPENW3D_FFP_LEAN=0)", 10);
	if (TessellationOn) {		// without tessellation shaders no PN module or pipeline exists (vk_tessellation.h)
		module_info.codeSize = sizeof(ffp_pn_tesc_spv);
		module_info.pCode = ffp_pn_tesc_spv;
		vkCreateShaderModule(Dev, &module_info, nullptr, &PnControlShader);
		module_info.codeSize = sizeof(ffp_pn_tese_spv);
		module_info.pCode = ffp_pn_tese_spv;
		vkCreateShaderModule(Dev, &module_info, nullptr, &PnEvalShader);
	}
	// Rock displacement (vk_displace.h): the modules exist whenever tessellation does, so the option can be switched on
	// live; the draws use them only while it is effective (Read_Option_Flags, Displace_Effective).
	if (TessellationOn) {
		module_info.codeSize = sizeof(ffp_disp_tesc_spv);
		module_info.pCode = ffp_disp_tesc_spv;
		vkCreateShaderModule(Dev, &module_info, nullptr, &DispControlShader);
		module_info.codeSize = sizeof(ffp_disp_tese_spv);
		module_info.pCode = ffp_disp_tese_spv;
		vkCreateShaderModule(Dev, &module_info, nullptr, &DispEvalShader);
	}
	if (DispControlShader == VK_NULL_HANDLE || DispEvalShader == VK_NULL_HANDLE) {
		if (DispControlShader) vkDestroyShaderModule(Dev, DispControlShader, nullptr);
		if (DispEvalShader) vkDestroyShaderModule(Dev, DispEvalShader, nullptr);
		DispControlShader = DispEvalShader = VK_NULL_HANDLE;
	}
	if (vkrhi::Displace_Failed(Enhancement_Wanted(RhiEnhancement::ROCK_DISPLACEMENT), DispControlShader != VK_NULL_HANDLE)) {
		// As Smooth silhouettes: off for this run, so turning it on in the options reports it as failed; the INI keeps it.
		Rhi_Set_Enhancement(RhiEnhancement::ROCK_DISPLACEMENT, false);
		Log("Rock displacement could not be turned on: no tessellation shaders%c", 10);
	}
	if (vkrhi::Smooth_Silhouettes_Failed(Enhancement_Wanted(RhiEnhancement::SMOOTH_SILHOUETTES), TessellationOn)) {
		// Off for this run, so turning it on in the options reports it as failed (Apply_Options); the INI keeps the choice.
		Rhi_Set_Enhancement(RhiEnhancement::SMOOTH_SILHOUETTES, false);
		Log("Smooth silhouettes could not be turned on: no tessellation shaders%c", 10);
	}
	Read_Option_Flags();		// (vk_options.cpp) smooth silhouettes, filmic, bump maps, soft particles; the RT part once its resources exist
	Log("Smooth silhouettes (PN triangles): %s%c", SmoothSilhouettes ? "on" : "off", 10);
	Log("Rock displacement: %s (%d cm, needs Bump maps: %s)%c", Displace.On ? "on" : "off", Displace_Height_Now(),
		BumpStrength > 0.0f ? "on" : "off", 10);

	VkPipelineCacheCreateInfo cache_info = { VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO };
	std::vector<uint8_t> cache_data;
	if (Pipeline_Cache_Enabled()) {
		cache_data = Load_Pipeline_Cache(Ctx->Properties);
	}
	cache_info.initialDataSize = cache_data.size();
	cache_info.pInitialData = cache_data.empty() ? nullptr : cache_data.data();
	if (vkCreatePipelineCache(Dev, &cache_info, nullptr, &PipelineCache) != VK_SUCCESS && !cache_data.empty()) {
		cache_info.initialDataSize = 0;
		cache_info.pInitialData = nullptr;
		vkCreatePipelineCache(Dev, &cache_info, nullptr, &PipelineCache);
		cache_data.clear();
	}
	Log("Pipeline cache: %s (%zu KB)%c", cache_data.empty() ? "empty" : "loaded from disk", cache_data.size() / 1024, 10);
	size_t cache_size = 0;
	vkGetPipelineCacheData(Dev, PipelineCache, &cache_size, nullptr);
	PipelineCacheSize = cache_size;
	PipelineBuilds = PipelineBuildsSeen = PipelineBuildsSaved = PipelineQuietFrames = 0;
	PipelineBuildMs = 0.0;
	Load_Pipeline_Manifest(Pipeline_Manifest_Path(), Manifest);
	Load_Pipeline_Manifest(Shipped_Pipeline_Manifest_Path(), ShippedManifest);
	Log("Pipeline manifest: %zu entries, %zu shipped (%zu prebuild entries)%s%c", Manifest.Entries().size(),
		ShippedManifest.Entries().size(), vkrhi::Prebuild_Entries(Manifest, ShippedManifest).size(),
		Pipeline_Prebuild_Enabled() ? "" : " (prebuild off, OPENW3D_PIPELINE_PREBUILD=0)", 10);
	PrebuildLevel.clear();

	// Default attributes (read with stride 0 for components the vertex format lacks).
	{
		VkBufferCreateInfo buffer_info = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		buffer_info.size = sizeof(DefaultAttributeData);
		buffer_info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT;
		VmaAllocationCreateInfo alloc = {};
		alloc.usage = VMA_MEMORY_USAGE_AUTO;
		alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo info;
		if (vmaCreateBuffer(Allocator, &buffer_info, &alloc, &DefaultAttributes, &DefaultAttributesAllocation, &info) != VK_SUCCESS) {
			return false;
		}
		DefaultAttributeData data = { { 0.0f, 0.0f, 0.0f }, 0xFFFFFFFFu, 0x00000000u, { 0.0f, 0.0f, 0.0f, 1.0f } };
		memcpy(info.pMappedData, &data, sizeof(data));
		vmaFlushAllocation(Allocator, DefaultAttributesAllocation, 0, VK_WHOLE_SIZE);
	}

	// Per-frame rings. OPENW3D_RING_MEMORY=host puts them in host memory, where a PC without Resizable BAR may
	// end up once the small BAR heap is full (a proxy for measuring that case).
	const bool ring_host = Ring_Prefer_Host(getenv("OPENW3D_RING_MEMORY"));
	for (Frame &frame : Frames) {
		VkBufferCreateInfo buffer_info = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		buffer_info.size = RING_SIZE;
		buffer_info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT |
			VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT;	// (scatter's indirect draws)
		VmaAllocationCreateInfo alloc = {};
		alloc.usage = ring_host ? VMA_MEMORY_USAGE_AUTO_PREFER_HOST : VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
		alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo info;
		if (vmaCreateBuffer(Allocator, &buffer_info, &alloc, &frame.Ring, &frame.RingAllocation, &info) != VK_SUCCESS) {
			Log("Ring buffer allocation failed\n");
			return false;
		}
		frame.RingPtr = static_cast<uint8_t *>(info.pMappedData);
		frame.RingUsed = 0;
	}

	// 1x1 texture bound to unused stages (descriptors must be valid).
	if (!Create_Image(DummyTexture, VK_FORMAT_B8G8R8A8_UNORM, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		return false;
	}
	const uint32_t white = 0xFFFFFFFFu;
	Upload_Level(DummyTexture, 0, D3DFMT_A8R8G8B8, reinterpret_cast<const uint8_t *>(&white), 4, 1, 1);
	if (!Create_Image(FlatNormal, VK_FORMAT_B8G8R8A8_UNORM, 1, 1, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		return false;
	}
	const uint32_t flat = 0xFF8080FFu;
	Upload_Level(FlatNormal, 0, D3DFMT_A8R8G8B8, reinterpret_cast<const uint8_t *>(&flat), 4, 1, 1);
	// (BumpStrength, GroundDetail and SoftParticles were read by Read_Option_Flags above, Read_Surface_Flags)
	Log("Generated normal maps: strength %.2f%c", BumpStrength, 10);
	Create_Clouds();		// (vk_weather.cpp; before the RT resources, whose weather pass casts their shadows)
	if (!Create_Rt_Resources()) {
		Log("RT: resources could not be created; ray tracing off%c", 10);
	}
	if (!Create_Shadow_Resources()) {		// (after the RT resources: RT sun shadows win)
		return false;
	}
	Create_Particle_Lighting();
	Create_Grass_Resources();
	Create_Tree_Resources();
	Create_Traces();
	Create_Rock_Resources();
	Create_Terrain_Resources();
	Log("Soft particles: %s, lit: %s, glow %.2f%c", SoftParticles ? "on" : "off", LitParticles ? "on" : RasterLitParticles ? "raster (no ray queries)" : "off",
		LitParticles ? ParticleGlowStrength : 0.0f, 10);
	if (!Create_Upscale_Resources()) {
		return false;
	}
	if (!Create_Hdr_Resources()) {
		return false;
	}
	if (!Create_Post_Resources()) {
		return false;
	}
	AppliedOptions = Rhi_Current_Option_State();		// what a live apply compares with (vk_options.cpp)
	// Where the rings and staging buffers landed, with the heap budgets after the feature resources above.
	for (unsigned i = 0; i < FRAME_COUNT; ++i) {
		char what[32];
		snprintf(what, sizeof(what), "frame ring %u", i);
		Log_Memory_Placement(what, Frames[i].RingAllocation);
		snprintf(what, sizeof(what), "staging %u", i);
		Log_Memory_Placement(what, Frames[i].StagingAllocation);
	}
	return true;
}

void Device::Destroy_Draw_Resources(void)
{
	Log_Static_Placement("so far (resources rebuilt or exit)");
	Finish_Pipeline_Prebuild(true);
	Save_Pipeline_Manifest();
	for (auto &entry : Pipelines) {
		vkDestroyPipeline(Dev, entry.second, nullptr);
	}
	Pipelines.clear();
	ParticleLitPipelineKeys.clear();
	Release_Relit_Probe_Buffer(false);		// (made again from RelitProbeWords on the next draw)
	for (auto &entry : Samplers) {
		vkDestroySampler(Dev, entry.second, nullptr);
	}
	Samplers.clear();
	for (Frame &frame : Frames) {
		if (frame.Ring) {
			vmaDestroyBuffer(Allocator, frame.Ring, frame.RingAllocation);
			frame.Ring = VK_NULL_HANDLE;
		}
	}
	Destroy_Image_Deferred(SceneColor);
	Destroy_Image_Deferred(SceneDepth);
	Destroy_Image_Deferred(ObjectMotion);
	Destroy_Image_Deferred(Reactive);
	Destroy_Detail_Tiles();
	Destroy_Rt_Resources();
	Destroy_Shadow_Resources();
	Destroy_Post_Resources();
	Destroy_Hdr_Resources();
	Destroy_Upscale_Resources();
	Destroy_Particle_Lighting();
	Destroy_Tree_Resources();
	Destroy_Grass_Resources();
	Destroy_Traces();
	if (ParticleDepth.Image) {
		if (ParticleDepth.View) vkDestroyImageView(Dev, ParticleDepth.View, nullptr);
		Destroy_Vma_Image(ParticleDepth.Image, ParticleDepth.Allocation);
		ParticleDepth = GpuImage();
	}
	if (FlatNormal.Image) {
		if (FlatNormal.View) vkDestroyImageView(Dev, FlatNormal.View, nullptr);
		Destroy_Vma_Image(FlatNormal.Image, FlatNormal.Allocation);
		FlatNormal = GpuImage();
	}
	if (DummyTexture.Image) {
		if (DummyTexture.View) vkDestroyImageView(Dev, DummyTexture.View, nullptr);
		Destroy_Vma_Image(DummyTexture.Image, DummyTexture.Allocation);
		DummyTexture = GpuImage();
	}
	if (DefaultAttributes) {
		vmaDestroyBuffer(Allocator, DefaultAttributes, DefaultAttributesAllocation);
		DefaultAttributes = VK_NULL_HANDLE;
	}
	if (PipelineCache) {
		Wait_Pipeline_Save();
		Save_Pipeline_Cache(PipelineBuilds, PipelineBuildMs, false);
		PipelineSavePending = false;
		vkDestroyPipelineCache(Dev, PipelineCache, nullptr);
		PipelineCache = VK_NULL_HANDLE;
	}
	if (VertexShader) vkDestroyShaderModule(Dev, VertexShader, nullptr);
	Destroy_Rock_Resources();
	Destroy_Terrain_Resources();
	if (FragmentShader) vkDestroyShaderModule(Dev, FragmentShader, nullptr);
	if (LeanFragmentShader) vkDestroyShaderModule(Dev, LeanFragmentShader, nullptr);
	LeanFragmentShader = VK_NULL_HANDLE;
	if (PnControlShader) vkDestroyShaderModule(Dev, PnControlShader, nullptr);
	if (PnEvalShader) vkDestroyShaderModule(Dev, PnEvalShader, nullptr);
	PnControlShader = PnEvalShader = VK_NULL_HANDLE;
	if (DispControlShader) vkDestroyShaderModule(Dev, DispControlShader, nullptr);
	if (DispEvalShader) vkDestroyShaderModule(Dev, DispEvalShader, nullptr);
	DispControlShader = DispEvalShader = VK_NULL_HANDLE;
	Welds.clear();
	if (PipelineLayout) vkDestroyPipelineLayout(Dev, PipelineLayout, nullptr);
	if (SetLayout) vkDestroyDescriptorSetLayout(Dev, SetLayout, nullptr);
}

uint8_t *Device::Allocate_Ring(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize &offset)
{
	Frame *frame = &Frames[FrameIndex];
	VkDeviceSize start = (frame->RingUsed + alignment - 1) & ~(alignment - 1);
	if (start + size > RING_SIZE) {
		if (size > RING_SIZE) {
			return nullptr;
		}
		++PerfRingFlushes;
		Flush_And_Wait();
		ShadowCasters.clear();			// their vertices are about to be overwritten
		ShadowStateFrame = ~0ull;
		frame = &Frames[FrameIndex];
		frame->RingUsed = 0;
		Invalidate_Bound_State();
		start = 0;
	}
	frame->RingUsed = start + size;
	if (frame->RingUsed > PerfRingPeak) PerfRingPeak = frame->RingUsed;
	offset = start;
	return frame->RingPtr + start;
}

/*
** Pipelines and samplers
*/
VkResult Device::Create_Graphics_Pipeline(const char *kind, const VkGraphicsPipelineCreateInfo &info, VkPipelineCache cache, VkPipeline *pipeline,
	bool timed)
{
	if (!timed) {
		return vkCreateGraphicsPipelines(Dev, cache, 1, &info, nullptr, pipeline);
	}
	const auto start = std::chrono::steady_clock::now();
	const VkResult result = vkCreateGraphicsPipelines(Dev, cache, 1, &info, nullptr, pipeline);
	const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	PipelineBuildMs += ms;
	PipelineBuilds++;
	// One line per build (a session builds 1 to ~50): cold-cache stalls show up with the frame they hit.
	if (PipelineBuilds <= 300 && PrebuildTrace && !PrebuildThreads.empty()) {
		Log("Pipeline built: %s %.1f ms (frame %llu, #%u, started at %.1f ms of the prebuild)%c", kind, ms, (unsigned long long)FrameNumber,
			PipelineBuilds, std::chrono::duration<double, std::milli>(start - PrebuildStart).count(), 10);
	} else if (PipelineBuilds <= 300) {
		Log("Pipeline built: %s %.1f ms (frame %llu, #%u)%c", kind, ms, (unsigned long long)FrameNumber, PipelineBuilds, 10);
	}
	return result;
}

VkPipeline Device::Get_Pipeline(D3DPRIMITIVETYPE type)
{
	Update_Relit_Probe_Frame();
	GpuImage *color = Color_Target();
	GpuImage *depth = Depth_Target();

	vkrhi::FfpPipelineDesc desc = {};
	const bool blend = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
	const bool lean = LeanDraw && !RockDrawOn && LeanFragmentShader != VK_NULL_HANDLE;
	desc.Fvf = uint32_t(FVF);
	desc.Stride = StreamStride;
	desc.Type = uint32_t(type);
	desc.Blend = blend ? 1 : 0;
	if (blend) {
		desc.SrcBlend = RenderStates[D3DRS_SRCBLEND];
		desc.DestBlend = RenderStates[D3DRS_DESTBLEND];
		desc.BlendOp = RenderStates[D3DRS_BLENDOP];
	}
	if (RelitPassDraw) {
		// The new light instead of the lightmap may exceed 1: 2 x source x framebuffer, the shader halves its colour.
		desc.SrcBlend = D3DBLEND_DESTCOLOR;
		desc.DestBlend = D3DBLEND_SRCCOLOR;
	}
	desc.ColorWrite = RenderStates[D3DRS_COLORWRITEENABLE];
	desc.FillMode = RenderStates[D3DRS_FILLMODE];
	desc.ColorFormat = uint32_t(color->Format);
	desc.DepthFormat = uint32_t(depth ? depth->Format : VK_FORMAT_UNDEFINED);
	desc.DepthStencil = depth && (depth->Aspect & VK_IMAGE_ASPECT_STENCIL_BIT) ? 1 : 0;
	// Without a temporal upscaler (ray tracing on) the motion is not read, but opaque draws still write it: their pipeline
	// is the one that resets the reactive coverage to 0.
	const bool object_motion = World_Masks_Attached();
	const bool writes_motion = object_motion && Writes_Object_Motion();
	const int reactive = object_motion ? Reactive_Mode() : 0;
	const bool vertex_motion = Object_Motion_Attached() && VertexMotionDraw;
	desc.Flags = (object_motion ? vkrhi::FFP_OBJECT_MOTION : 0) | (writes_motion ? vkrhi::FFP_WRITES_MOTION : 0)
		| (uint32_t(reactive) << vkrhi::FFP_REACTIVE_SHIFT) | (vertex_motion ? vkrhi::FFP_VERTEX_MOTION : 0)
		| (PnDraw ? vkrhi::FFP_PN : 0) | (ParticleLitDraw ? vkrhi::FFP_PARTICLE_LIT : 0) | (RockDrawOn ? vkrhi::FFP_ROCK : 0)
		| (lean ? vkrhi::FFP_LEAN : 0) | (ShadowMapsActive ? vkrhi::FFP_SHADOW_MAPS : 0)
		| (MaterialsOn || SkinOn ? vkrhi::FFP_MATERIALS : 0) | (DetailOn ? vkrhi::FFP_DETAIL : 0) | (DisplaceDraw ? vkrhi::FFP_DISPLACE : 0)
		| (RelitProbePath && ShadowMapsActive ? vkrhi::FFP_RELIT_PROBES : 0) | (ParallaxDraw ? vkrhi::FFP_PARALLAX : 0) | (WearDraw ? vkrhi::FFP_WEAR : 0);
	const uint64_t key = vkrhi::Ffp_Pipeline_Key(desc);

	auto found = Pipelines.find(key);
	if (found != Pipelines.end()) {
		return found->second;
	}

	const vkrhi::PipelineManifestEntry entry = vkrhi::Ffp_Manifest_Entry(desc);
	Await_Prebuild(entry);
	VkPipeline pipeline = VK_NULL_HANDLE;
	// (No pipeline cache with statistics: a cached pipeline need not carry them.)
	VkResult build_result = Build_Ffp_Pipeline(desc, PipelineStats ? VK_NULL_HANDLE : PipelineCache,
		PipelineStats ? VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR : 0, true, &pipeline);
	if (build_result != VK_SUCCESS) {
		Log("vkCreateGraphicsPipelines failed (fvf 0x%lx, stride %u)\n", (unsigned long)FVF, StreamStride);
	} else {
		if (PipelineStats) {
			Log_Fragment_Statistics(pipeline, RockDrawOn ? "rock" : (lean ? "ffp lean" : "ffp"), object_motion, blend);
		}
		Note_Manifest_Entry(entry);
	}
	Pipelines.emplace(key, pipeline);
	if (ParticleLitDraw) {
		ParticleLitPipelineKeys.push_back(key);		// (dropped when the particle lighting is re-made, vk_options.cpp)
	}
	return pipeline;
}

// vk_pipeline_manifest.h decides the FFP fragment shader's specialization from these values without the headers.
static_assert(uint32_t(VK_FORMAT_R16G16B16A16_SFLOAT) == vkrhi::FFP_FORMAT_HDR_WORLD, "HDR world format");
static_assert(uint32_t(D3DBLEND_ONE) == vkrhi::FFP_D3DBLEND_ONE && uint32_t(D3DBLEND_SRCALPHA) == vkrhi::FFP_D3DBLEND_SRCALPHA, "D3DBLEND");
static_assert(uint32_t(D3DBLEND_ONE) == vkrhi::GLASS_D3DBLEND_ONE && uint32_t(D3DBLEND_SRCALPHA) == vkrhi::GLASS_D3DBLEND_SRCALPHA &&
	uint32_t(D3DBLEND_INVSRCALPHA) == vkrhi::GLASS_D3DBLEND_INVSRCALPHA, "D3DBLEND (vk_glass.h)");
static_assert(uint32_t(D3DBLENDOP_SUBTRACT) == vkrhi::FFP_D3DBLENDOP_SUBTRACT && uint32_t(D3DBLENDOP_REVSUBTRACT) == 3
	&& uint32_t(D3DBLENDOP_MIN) == 4 && uint32_t(D3DBLENDOP_MAX) == vkrhi::FFP_D3DBLENDOP_MAX, "D3DBLENDOP: the non-ADD ops are 2-5");

// Builds the FFP pipeline 'desc' describes. Reads only handles made at device creation or by an options rebuild (which
// waits for the prebuild first), so the prebuild workers call it too ('timed' false: they keep their own counts).
VkResult Device::Build_Ffp_Pipeline(const vkrhi::FfpPipelineDesc &desc, VkPipelineCache cache, VkPipelineCreateFlags flags,
	bool timed, VkPipeline *pipeline)
{
	const DWORD fvf = desc.Fvf;
	const uint32_t stride = desc.Stride;
	const bool blend = desc.Blend != 0;
	const bool object_motion = (desc.Flags & vkrhi::FFP_OBJECT_MOTION) != 0;
	const bool writes_motion = (desc.Flags & vkrhi::FFP_WRITES_MOTION) != 0;
	const int reactive = int((desc.Flags >> vkrhi::FFP_REACTIVE_SHIFT) & 7);
	const bool vertex_motion = (desc.Flags & vkrhi::FFP_VERTEX_MOTION) != 0;
	const bool pn = (desc.Flags & vkrhi::FFP_PN) != 0;
	const bool particle_lit = (desc.Flags & vkrhi::FFP_PARTICLE_LIT) != 0;
	const bool rock = (desc.Flags & vkrhi::FFP_ROCK) != 0;
	const bool lean = (desc.Flags & vkrhi::FFP_LEAN) != 0;
	const bool shadow_maps_on = (desc.Flags & vkrhi::FFP_SHADOW_MAPS) != 0;
	const bool materials_on = (desc.Flags & vkrhi::FFP_MATERIALS) != 0;
	const bool detail_on = (desc.Flags & vkrhi::FFP_DETAIL) != 0;
	const bool displace = (desc.Flags & vkrhi::FFP_DISPLACE) != 0;
	const bool relit_probes = (desc.Flags & vkrhi::FFP_RELIT_PROBES) != 0 && shadow_maps_on;
	const bool parallax = (desc.Flags & vkrhi::FFP_PARALLAX) != 0 && !rock;		// (rock.glsl has its own relief)
	const bool wear = (desc.Flags & vkrhi::FFP_WEAR) != 0 && !rock;
	if ((pn && PnControlShader == VK_NULL_HANDLE) || (displace && DispControlShader == VK_NULL_HANDLE)) {
		return VK_ERROR_FEATURE_NOT_PRESENT;		// no tessellation (or no probe) this session (e.g. a manifest entry from a run with it)
	}
	const bool tessellated = pn || displace;
	const VkShaderModule vertex_shader = particle_lit ? ParticleVertexShader : VertexShader;
	const VkShaderModule fragment_shader = rock ? Rock_Shader() : (lean ? LeanFragmentShader : FragmentShader);
	const VkPipelineLayout layout = particle_lit ? ParticlePipelineLayout : PipelineLayout;
	if (vertex_shader == VK_NULL_HANDLE || fragment_shader == VK_NULL_HANDLE || layout == VK_NULL_HANDLE) {
		*pipeline = VK_NULL_HANDLE;
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	const VkFormat color_format = VkFormat(desc.ColorFormat);
	const VkFormat depth_format = VkFormat(desc.DepthFormat);
	const DWORD src_blend = desc.SrcBlend, dest_blend = desc.DestBlend, blend_op = desc.BlendOp;
	// The HDR world image's alpha carries 1 - the emissive share of the colour (ffp.frag AO_SHARE, vk_rt_defaults.h): opaque
	// draws write it, blended draws keep what is under them. Nothing in the game blends with the destination alpha, and only
	// the world image is a float target. Taken from the desc alone, so pipeline manifests stay valid.
	const bool hdr_world = color_format == VK_FORMAT_R16G16B16A16_SFLOAT;
	const bool ao_share = vkrhi::Ffp_Ao_Share(desc);
	// Additive blends (DESTBLEND ONE, op ADD, SRCBLEND ONE or SRCALPHA) into the world image: glow overlays among them raise the
	// share under them (ffp.frag ADD_SHARE, vk_rt_defaults.h Ao_Overlay_Weight). SRCALPHA becomes ONE with the shader
	// multiplying by alpha, so the alpha is free for the weight.
	// (The shader choice lives in vk_pipeline_manifest.h: the prebuild orders entries by it, Prebuild_Fragment_Variant.)
	const int add_share = vkrhi::Ffp_Add_Share(desc);

	VertexLayout vertex_layout = Decode_FVF(fvf);
	VkVertexInputBindingDescription vertex_bindings[4] = {
		{ 0, stride, VK_VERTEX_INPUT_RATE_VERTEX },
		{ 1, 0, VK_VERTEX_INPUT_RATE_VERTEX },
		{ 2, 3 * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX },
		{ 3, 4 * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX },	// welded normals (smooth silhouettes)
	};
	std::vector<VkVertexInputAttributeDescription> attributes(vertex_layout.Attributes, vertex_layout.Attributes + vertex_layout.AttributeCount);
	if (!vertex_layout.HasNormal) attributes.push_back({ 1, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(DefaultAttributeData, Normal) });
	if (!vertex_layout.HasDiffuse) attributes.push_back({ 2, 1, VK_FORMAT_B8G8R8A8_UNORM, offsetof(DefaultAttributeData, Diffuse) });
	if (!vertex_layout.HasSpecular) attributes.push_back({ 3, 1, VK_FORMAT_B8G8R8A8_UNORM, offsetof(DefaultAttributeData, Specular) });
	for (uint32_t i = 0; i < 4; ++i) {
		if (vertex_layout.TexCoordCounts[i] == 0) {
			attributes.push_back({ 4 + i, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(DefaultAttributeData, Tex) });
		}
	}
	// Per-vertex motion (skins) from its own stream, else the zero default normal.
	if (vertex_motion) {
		attributes.push_back({ 8, 2, VK_FORMAT_R32G32B32_SFLOAT, 0 });
	} else {
		attributes.push_back({ 8, 1, VK_FORMAT_R32G32B32_SFLOAT, offsetof(DefaultAttributeData, Normal) });
	}

	// Welded normals (tessellated draws) from their own stream, else (0, 0, 0, 1): weight read as 1 but unused.
	if (pn || rock) {
		attributes.push_back({ 9, 3, VK_FORMAT_R32G32B32A32_SFLOAT, 0 });
	} else {
		attributes.push_back({ 9, 1, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(DefaultAttributeData, Tex) });
	}

	VkPipelineVertexInputStateCreateInfo vertex_input = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	vertex_input.vertexBindingDescriptionCount = pn || rock ? 4 : (vertex_motion ? 3 : 2);
	vertex_input.pVertexBindingDescriptions = vertex_bindings;
	vertex_input.vertexAttributeDescriptionCount = uint32_t(attributes.size());
	vertex_input.pVertexAttributeDescriptions = attributes.data();

	VkPipelineInputAssemblyStateCreateInfo input_assembly = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
	input_assembly.topology = tessellated ? VK_PRIMITIVE_TOPOLOGY_PATCH_LIST : Topology(D3DPRIMITIVETYPE(desc.Type));
	VkPipelineTessellationStateCreateInfo tessellation = { VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO };
	tessellation.patchControlPoints = 3;

	VkPipelineViewportStateCreateInfo viewport = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
	viewport.viewportCount = 1;
	viewport.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo raster = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
	raster.polygonMode = desc.FillMode == D3DFILL_WIREFRAME ? VK_POLYGON_MODE_LINE :
		desc.FillMode == D3DFILL_POINT ? VK_POLYGON_MODE_POINT : VK_POLYGON_MODE_FILL;
	raster.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo multisample = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
	multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;

	VkPipelineDepthStencilStateCreateInfo depth_stencil = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };

	VkPipelineColorBlendAttachmentState attachment = {};
	attachment.blendEnable = blend ? VK_TRUE : VK_FALSE;
	if (blend) {
		attachment.srcColorBlendFactor = Blend_Factor(src_blend);
		attachment.dstColorBlendFactor = Blend_Factor(dest_blend);
		attachment.colorBlendOp = Blend_Op(blend_op);
		// D3D9 without SEPARATEALPHABLENDENABLE blends alpha with the colour factors.
		attachment.srcAlphaBlendFactor = attachment.srcColorBlendFactor;
		attachment.dstAlphaBlendFactor = attachment.dstColorBlendFactor;
		attachment.alphaBlendOp = attachment.colorBlendOp;
		// BOTHSRCALPHA / BOTHINVSRCALPHA (D3D7 legacy): src = srcalpha, dst = 1 - srcalpha
		if (src_blend == D3DBLEND_BOTHSRCALPHA) {
			attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
			attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		} else if (src_blend == D3DBLEND_BOTHINVSRCALPHA) {
			attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
			attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
		}
		if (hdr_world) {
			attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
			attachment.dstAlphaBlendFactor = add_share != 0 ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : VK_BLEND_FACTOR_ONE;
			attachment.alphaBlendOp = VK_BLEND_OP_ADD;
			if (add_share == 2) {
				attachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;		// (the shader multiplied by alpha)
			}
		}
	}
	attachment.colorWriteMask = desc.ColorWrite & 0xF;

	// Object motion attachment: no blending; written only by opaque, depth-writing draws.
	VkPipelineColorBlendAttachmentState attachments[3] = { attachment, {}, {} };
	attachments[1].colorWriteMask = writes_motion ? 0xF : 0;
	// Reactive mask: opaque surfaces reset it to 0, blended effects raise it (MAX). Its alpha is their coverage for the RT
	// relighting, shadows and AO (rt_relight_finish.glsl, rt_composite.comp): each layer adds its alpha over what is there (vk_rt_defaults.h Blended_Coverage).
	attachments[2].colorWriteMask = (writes_motion || reactive != 0) ? (VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_A_BIT) : 0;
	if (reactive != 0) {
		attachments[2].blendEnable = VK_TRUE;
		attachments[2].srcColorBlendFactor = attachments[2].dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
		attachments[2].colorBlendOp = VK_BLEND_OP_MAX;
		attachments[2].srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
		attachments[2].dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
		attachments[2].alphaBlendOp = VK_BLEND_OP_ADD;
	}
	VkPipelineColorBlendStateCreateInfo color_blend = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
	color_blend.attachmentCount = object_motion ? 3 : 1;
	color_blend.pAttachments = attachments;

	const VkDynamicState dynamic_states[] = {
		VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
		VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP,
		VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE,
		VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK,
		VK_DYNAMIC_STATE_STENCIL_REFERENCE, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
	};
	VkPipelineDynamicStateCreateInfo dynamic = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
	dynamic.dynamicStateCount = uint32_t(sizeof(dynamic_states) / sizeof(dynamic_states[0]));
	dynamic.pDynamicStates = dynamic_states;

	VkPipelineShaderStageCreateInfo stages[4] = {};
	stages[0] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
		vertex_shader, "main", nullptr };
	// Sun shadow maps (shadow_map.glsl), generated materials and detail tiles (ffp.frag): specialization constants 0, 1 and 2,
	// so pipelines without them stay as they were (the lean variant keeps its registers while they are off). 3: the emissive
	// share in the world image's alpha (AO_SHARE). 4: additive overlays and that share (ADD_SHARE, an int). 5: Relit world from
	// the light probes (RELIT_PROBES, non-RT, only with the shadow maps). 6: parallax mapping (PARALLAX, vk_parallax.h). 7: surface
	// wear (WEAR, vk_wear.h).
	const uint32_t fragment_constants[8] = { shadow_maps_on ? VK_TRUE : VK_FALSE, materials_on ? VK_TRUE : VK_FALSE, detail_on ? VK_TRUE : VK_FALSE,
		ao_share ? VK_TRUE : VK_FALSE, uint32_t(add_share), relit_probes ? VK_TRUE : VK_FALSE, parallax ? VK_TRUE : VK_FALSE, wear ? VK_TRUE : VK_FALSE };
	const VkSpecializationMapEntry fragment_entries[8] = { { 0, 0, sizeof(VkBool32) }, { 1, sizeof(VkBool32), sizeof(VkBool32) },
		{ 2, 2 * sizeof(VkBool32), sizeof(VkBool32) }, { 3, 3 * sizeof(VkBool32), sizeof(VkBool32) }, { 4, 4 * sizeof(VkBool32), sizeof(int32_t) },
		{ 5, 5 * sizeof(VkBool32), sizeof(VkBool32) }, { 6, 6 * sizeof(VkBool32), sizeof(VkBool32) }, { 7, 7 * sizeof(VkBool32), sizeof(VkBool32) } };
	const VkSpecializationInfo fragment_specialization = { 8, fragment_entries, sizeof(fragment_constants), fragment_constants };
	stages[1] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
		fragment_shader, "main", (shadow_maps_on || materials_on || detail_on || ao_share || add_share != 0 || relit_probes || parallax || wear) ? &fragment_specialization : nullptr };
	stages[2] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, PnControlShader, "main", nullptr };
	stages[3] = { VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT, PnEvalShader, "main", nullptr };
	// Displaced rock (vk_displace.h): its constants as specialization constants (ffp_disp.tesc 0-2, ffp_disp.tese 0-1); the
	// height reaches the evaluation shader per draw (fall[2].x), so changing it makes no pipeline.
	const float control_constants[3] = { Displace.PixelsPerSegment, Displace.MaxLevel, Displace.FarMetres };
	const float eval_constants[2] = { Displace.FarMetres, Displace.PixelsPerSegment };
	const VkSpecializationMapEntry float_entries[3] = { { 0, 0, sizeof(float) }, { 1, sizeof(float), sizeof(float) }, { 2, 2 * sizeof(float), sizeof(float) } };
	const VkSpecializationInfo control_specialization = { 3, float_entries, sizeof(control_constants), control_constants };
	const VkSpecializationInfo eval_specialization = { 2, float_entries, sizeof(eval_constants), eval_constants };
	if (displace) {
		stages[2].module = DispControlShader;
		stages[2].pSpecializationInfo = &control_specialization;
		stages[3].module = DispEvalShader;
		stages[3].pSpecializationInfo = &eval_specialization;
	}

	VkPipelineRenderingCreateInfo rendering = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
	const VkFormat color_formats[3] = { color_format, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R8G8B8A8_UNORM };
	rendering.colorAttachmentCount = object_motion ? 3 : 1;
	rendering.pColorAttachmentFormats = color_formats;
	rendering.depthAttachmentFormat = depth_format;
	if (desc.DepthStencil) {
		rendering.stencilAttachmentFormat = depth_format;
	}

	VkGraphicsPipelineCreateInfo info = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
	info.pNext = &rendering;
	info.flags = flags;
	info.stageCount = tessellated ? 4 : 2;
	info.pStages = stages;
	info.pTessellationState = tessellated ? &tessellation : nullptr;
	info.pVertexInputState = &vertex_input;
	info.pInputAssemblyState = &input_assembly;
	info.pViewportState = &viewport;
	info.pRasterizationState = &raster;
	info.pMultisampleState = &multisample;
	info.pDepthStencilState = &depth_stencil;
	info.pColorBlendState = &color_blend;
	info.pDynamicState = &dynamic;
	info.layout = layout;

	return Create_Graphics_Pipeline(rock ? "rock" : (lean ? "ffp lean" : "ffp"), info, cache, pipeline, timed);
}

VkResult Device::Build_Manifest_Pipeline(const vkrhi::PipelineManifestEntry &entry, VkPipeline *pipeline)
{
	*pipeline = VK_NULL_HANDLE;
	vkrhi::FfpPipelineDesc desc = {};
	if (vkrhi::Ffp_From_Manifest_Entry(entry, desc)) return Build_Ffp_Pipeline(desc, PipelineCache, 0, false, pipeline);
	if (entry.Kind == "traces") return Build_Trace_Pipeline(entry.Params, PipelineCache, false, pipeline);
	if (entry.Kind == "fire") return Build_Fire_Spark_Pipeline(entry.Params, PipelineCache, false, pipeline);
	if (entry.Kind == "grass") return Build_Grass_Pipeline(entry.Params, PipelineCache, false, pipeline);
	if (entry.Kind == "trees") return Build_Tree_Pipeline(entry.Params, PipelineCache, false, pipeline);
	if (entry.Kind == "shadow") return Build_Shadow_Pipeline(entry.Params, PipelineCache, false, pipeline);
	return VK_ERROR_INITIALIZATION_FAILED;
}

// OPENW3D_PIPELINE_STATS=1: what the driver reports for the fragment stage of a new pipeline (NVIDIA: registers per thread, ...).
void Device::Log_Fragment_Statistics(VkPipeline pipeline, const char *shader, bool object_motion, bool blend)
{
	static unsigned logged = 0;
	if (logged >= 200) {
		return;
	}
	VkPipelineInfoKHR pipeline_info = { VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR };
	pipeline_info.pipeline = pipeline;
	uint32_t count = 0;
	vkGetPipelineExecutablePropertiesKHR(Dev, &pipeline_info, &count, nullptr);
	std::vector<VkPipelineExecutablePropertiesKHR> executables(count, { VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR });
	vkGetPipelineExecutablePropertiesKHR(Dev, &pipeline_info, &count, executables.data());
	for (uint32_t i = 0; i < count; ++i) {
		if ((executables[i].stages & VK_SHADER_STAGE_FRAGMENT_BIT) == 0) {
			continue;
		}
		VkPipelineExecutableInfoKHR exec_info = { VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR };
		exec_info.pipeline = pipeline;
		exec_info.executableIndex = i;
		uint32_t stat_count = 0;
		vkGetPipelineExecutableStatisticsKHR(Dev, &exec_info, &stat_count, nullptr);
		std::vector<VkPipelineExecutableStatisticKHR> stats(stat_count, { VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR });
		vkGetPipelineExecutableStatisticsKHR(Dev, &exec_info, &stat_count, stats.data());
		std::string line;
		for (const VkPipelineExecutableStatisticKHR &stat : stats) {
			char text[160];
			switch (stat.format) {
				case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR: snprintf(text, sizeof(text), "%s=%u; ", stat.name, unsigned(stat.value.b32)); break;
				case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_INT64_KHR: snprintf(text, sizeof(text), "%s=%lld; ", stat.name, (long long)stat.value.i64); break;
				case VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_UINT64_KHR: snprintf(text, sizeof(text), "%s=%llu; ", stat.name, (unsigned long long)stat.value.u64); break;
				default: snprintf(text, sizeof(text), "%s=%.3f; ", stat.name, stat.value.f64); break;
			}
			line += text;
		}
		Log("Pipeline stats %s (motion %d, blend %d) %s: %s%c", shader, object_motion ? 1 : 0, blend ? 1 : 0, executables[i].name, line.c_str(), 10);
		++logged;
	}
}

VkSampler Device::Get_Sampler(unsigned stage)
{
	const DWORD *s = SamplerStates[stage];
	uint64_t key = 0;
	key = Hash(key, s[D3DSAMP_ADDRESSU]);
	key = Hash(key, s[D3DSAMP_ADDRESSV]);
	key = Hash(key, s[D3DSAMP_MAGFILTER]);
	key = Hash(key, s[D3DSAMP_MINFILTER]);
	key = Hash(key, s[D3DSAMP_MIPFILTER]);
	key = Hash(key, s[D3DSAMP_MAXANISOTROPY]);
	// Temporal upscaling samples textures at the output resolution's detail: bias by log2(scale).
	float lod_bias = As_Float(s[D3DSAMP_MIPMAPLODBIAS]);
	if (World_Redirect() && Temporal_Active()) {
		float sx, sy;
		Target_Scale(sx, sy);
		lod_bias += std::log2(std::max(0.01f, std::min(sx, sy)));
	}
	uint32_t lod_bits;
	memcpy(&lod_bits, &lod_bias, 4);
	key = Hash(key, lod_bits);
	key = Hash(key, s[D3DSAMP_MAXMIPLEVEL]);
	key = Hash(key, s[D3DSAMP_BORDERCOLOR]);
	const bool sharp = GroundDetail > 0.0f && World_Redirect();
	key = Hash(key, sharp ? 1 : 0);
	auto found = Samplers.find(key);
	if (found != Samplers.end()) {
		return found->second;
	}

	VkSamplerCreateInfo info = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
	// With the ground detail on, the world always gets 16x anisotropic filtering: ground seen at a flat angle smears
	// without it, whatever the game's own texture filter setting.
	// (the setting "Bilinear", which nearly everyone has, picks the nearest mip level: counted in, and blended too)
	const bool forced = sharp && s[D3DSAMP_MIPFILTER] != D3DTEXF_NONE && s[D3DSAMP_MINFILTER] >= D3DTEXF_LINEAR;
	const bool aniso = forced || s[D3DSAMP_MINFILTER] == D3DTEXF_ANISOTROPIC || s[D3DSAMP_MAGFILTER] == D3DTEXF_ANISOTROPIC;
	info.magFilter = s[D3DSAMP_MAGFILTER] <= D3DTEXF_POINT ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
	info.minFilter = s[D3DSAMP_MINFILTER] <= D3DTEXF_POINT ? VK_FILTER_NEAREST : VK_FILTER_LINEAR;
	info.mipmapMode = forced || s[D3DSAMP_MIPFILTER] == D3DTEXF_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
	info.addressModeU = Address_Mode(s[D3DSAMP_ADDRESSU]);
	info.addressModeV = Address_Mode(s[D3DSAMP_ADDRESSV]);
	info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	info.mipLodBias = lod_bias;
	info.anisotropyEnable = aniso ? VK_TRUE : VK_FALSE;
	info.maxAnisotropy = forced ? 16.0f : aniso ? float(std::max<DWORD>(1, std::min<DWORD>(16, s[D3DSAMP_MAXANISOTROPY]))) : 1.0f;
	info.minLod = float(s[D3DSAMP_MAXMIPLEVEL]);
	// MIPFILTER NONE samples only the top level.
	info.maxLod = s[D3DSAMP_MIPFILTER] == D3DTEXF_NONE ? info.minLod : VK_LOD_CLAMP_NONE;
	info.borderColor = (s[D3DSAMP_BORDERCOLOR] >> 24) ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;

	VkSampler sampler = VK_NULL_HANDLE;
	vkCreateSampler(Dev, &info, nullptr, &sampler);
	Samplers.emplace(key, sampler);
	return sampler;
}

void Device::Prepare_Textures(void)
{
	bool need_barrier = false;
	// Lightmapped (PrelitMode 2): stage 0 is the lightmap, the picture sits on stage 1 with its own UV.
	const bool lightmapped = RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && Textures[1] != nullptr && Textures[1]->GetType() == D3DRTYPE_TEXTURE &&
		StageStates[1][D3DTSS_COLOROP] != D3DTOP_DISABLE && StageStates[0][D3DTSS_COLOROP] != D3DTOP_DISABLE &&
		Rt_Bake_Source((FVF & D3DFVF_DIFFUSE) != 0).kind == RelitBake::LIGHTMAP;
	// Generated normal map for lit, opaque draws with a stage 0 picture (made here: uploads outside rendering), not lightmapped
	// ones (vk_parallax.h Raster_Bumped).
	DrawNormalMap = nullptr;
	if (BumpStrength > 0.0f && !(GrassOn && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Cracked) &&
		vkrhi::Raster_Bumped(RenderStates[D3DRS_LIGHTING] != 0, lightmapped && !BumpLightmappedOn) && RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && Textures[0] != nullptr &&
		StageStates[0][D3DTSS_COLOROP] != D3DTOP_DISABLE && Lit_Normal_In_Fvf() && (StageStates[0][D3DTSS_TEXCOORDINDEX] >> 16) == 0) {
		DrawNormalMap = static_cast<Texture *>(Textures[0])->Get_Normal_Map(BumpStrength, GeneratedNormalMapsOn);
	}
	// Parallax mapping (vk_parallax.h): the setup's map of the picture's stage (its height in alpha) for opaque, not alpha-tested
	// draws with plain UVs, lit or prelit, whatever Bump maps; DrawIndexedPrimitive narrows it down (world pass, no special
	// material). The picture is stage 0's, or stage 1's on a lightmapped draw (Rt_Bake_Source; stage 0 is the lightmap, whose UV
	// stays; Parallax_Stage). Textures with a flat relief (depth 0) have no map.
	DrawParallaxMap = nullptr;
	DrawParallaxDepth = 0.0f;
	DrawParallaxStage = 0;
	if (ParallaxOn && RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && RenderStates[D3DRS_ALPHATESTENABLE] == 0) {
		const int stage = vkrhi::Parallax_Stage(lightmapped);
		if (!(lightmapped && (DrawNormalMap != nullptr || !ParallaxLightmappedOn)) && Textures[stage] != nullptr && Textures[stage]->GetType() == D3DRTYPE_TEXTURE &&
			StageStates[stage][D3DTSS_COLOROP] != D3DTOP_DISABLE && (StageStates[stage][D3DTSS_TEXCOORDINDEX] >> 16) == 0 &&
			StageStates[stage][D3DTSS_TEXTURETRANSFORMFLAGS] == 0) {
			Texture *picture = static_cast<Texture *>(Textures[stage]);
			// Ground pictures on a lightmapped draw (rock, terrain) stay flat: the rock and terrain shaders have their relief on
			// stage 0, and this march at their depth smears them into streaks (vk_parallax.h Parallax_Picture_Marched).
			if (!(GrassOn && picture->Cracked) && vkrhi::Parallax_Picture_Marched(stage, picture->Rock.Rock || picture->Terrain)) {
				GpuImage *map = picture->Get_Generated_Normal_Map(BumpStrength > 0.0f ? BumpStrength : 1.0f);
				if (map != nullptr && map->View != VK_NULL_HANDLE && picture->Normal_Depth_Cm() > 0.0f) {
					DrawParallaxMap = map;
					DrawParallaxDepth = picture->Normal_Depth_Cm() * Parallax_Depth_Scale();
					DrawParallaxStage = stage;
				}
			}
		}
	}
	// Surface wear (vk_wear.h): opaque static prelit mesh draws (their normals are detail only: SetDrawDetailNormal) whose bake
	// multiplies a picture (stage 0, or stage 1 of a lightmapped draw: Rt_Bake_Source); DrawIndexedPrimitive narrows it down.
	// The grime reads the height of that picture's setup map (Generated normal maps on) and stage 0's material map AO.
	DrawWearStage = -1;
	DrawWearMap = nullptr;
	if (SurfaceWearOn && DrawDetailNormal && World_Redirect() && RenderStates[D3DRS_LIGHTING] == 0 && DrawLighting == RhiDrawLighting::BAKED &&
		RenderStates[D3DRS_ALPHABLENDENABLE] == 0) {
		const RelitBakeSource bake = Rt_Bake_Source((FVF & D3DFVF_DIFFUSE) != 0);
		const int stage = bake.kind == RelitBake::VERTEX ? 0 : bake.kind == RelitBake::LIGHTMAP ? 1 : -1;
		const Texture *picture = stage >= 0 && Textures[stage] != nullptr && Textures[stage]->GetType() == D3DRTYPE_TEXTURE ?
			static_cast<Texture *>(Textures[stage]) : nullptr;
		if (picture != nullptr && StageStates[stage][D3DTSS_TEXTURETRANSFORMFLAGS] == 0 && (StageStates[stage][D3DTSS_TEXCOORDINDEX] >> 16) == 0 &&
			picture->Tree <= 0 && !picture->Water && !picture->Fall && picture->Sky == 0 && !picture->Halo && !picture->Glow &&
			!picture->SelfLit && !picture->Crystal && !picture->Cracked && !picture->Tiberium) {
			DrawWearStage = stage;
			if (GeneratedNormalMapsOn) {
				GpuImage *map = static_cast<Texture *>(Textures[stage])->Get_Generated_Normal_Map(BumpStrength > 0.0f ? BumpStrength : 1.0f);
				DrawWearMap = map != nullptr && map->View != VK_NULL_HANDLE ? map : nullptr;
			}
		}
	}
	// The setup's normal maps of the pictures the RT relight may bump (stage 0, or stage 1 of a lightmapped draw:
	// Rt_Record_Draw picks), whatever the draw's lighting: the relight's receivers are prelit.
	DrawRtNormalMap[0] = DrawRtNormalMap[1] = nullptr;
	if (GeneratedNormalMapsOn && BumpStrength > 0.0f && RtEnabled && RtRelightBump > 0.0f) {
		for (int stage = 0; stage < 2; ++stage) {
			if (Textures[stage] != nullptr && Textures[stage]->GetType() == D3DRTYPE_TEXTURE && StageStates[stage][D3DTSS_COLOROP] != D3DTOP_DISABLE) {
				DrawRtNormalMap[stage] = static_cast<Texture *>(Textures[stage])->Get_Generated_Normal_Map(BumpStrength);
			}
		}
	}
	// Generated material map (vk_materials.h): opaque draws whose stage 0 picture has one; DrawIndexedPrimitive narrows it down.
	// Blended draws get it only for their glass, with the two blends vk_glass.h knows (Glass_Blend_Mode: SRCALPHA / INVSRCALPHA,
	// map glass; ONE / SRCALPHA, the Humvee's and Nod truck's 'windows').
	DrawMaterialMap = nullptr;
	// Skin shading (vk_skin.h) reads the same map, for pictures with skin in it, whatever MaterialsOn.
	if ((MaterialsOn || SkinOn) && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE &&
		StageStates[0][D3DTSS_COLOROP] != D3DTOP_DISABLE && static_cast<Texture *>(Textures[0])->Material) {
		const Texture *t = static_cast<Texture *>(Textures[0]);
		const bool blend = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
		const bool opaque_ok = !blend && (MaterialsOn || vkrhi::Skin_Active(SkinOn, t->Skin));
		const bool glass_ok = blend && MaterialsOn && t->Glass >= vkrhi::GLASS_MIN_SHARE &&
			vkrhi::Glass_Blend_Mode(true, RenderStates[D3DRS_SRCBLEND], RenderStates[D3DRS_DESTBLEND], RenderStates[D3DRS_BLENDOP]) > vkrhi::GLASS_BLEND_OPAQUE;
		if (opaque_ok || glass_ok) {
			DrawMaterialMap = static_cast<Texture *>(Textures[0])->Get_Material_Map();
		}
	}
	// Close-range detail tile (vk_detail.h): draws whose stage 0 picture stands for ground, rock, sand, snow, ice or concrete;
	// DrawIndexedPrimitive narrows it down.
	DrawDetailTile = nullptr;
	if (DetailOn && World_Redirect() && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE &&
		StageStates[0][D3DTSS_COLOROP] != D3DTOP_DISABLE && static_cast<Texture *>(Textures[0])->DetailTile >= 0) {
		DrawDetailTile = Get_Detail_Tile(static_cast<Texture *>(Textures[0])->DetailTile);
	}
	for (unsigned stage = 0; stage < 2; ++stage) {
		if (StageStates[stage][D3DTSS_COLOROP] == D3DTOP_DISABLE) {
			break;
		}
		Texture *texture = static_cast<Texture *>(Textures[stage]);
		if (texture == nullptr) {
			continue;
		}
		texture->Prepare_For_Sampling();
		GpuImage *image = texture->Get_Gpu_Image();
		if (image->WrittenByGpu) {
			// Rendered to earlier in this frame: make the writes visible before sampling.
			need_barrier = true;
			image->WrittenByGpu = false;
		}
	}
	if (need_barrier) {
		End_Rendering();	// ends with a full barrier
	}
}

/*
** Draw
*/
/*
** Dynamic state of the draw path, recorded only where it differs from what the last draw left (DrawShadow,
** vk_draw_state.h). Bias is the Vulkan constant factor; the clamp is always 0.
*/
void Device::Set_Viewport_Scissor(VkCommandBuffer cmd, const VkViewport &vp, const VkRect2D &scissor)
{
	if (DrawShadow.Viewport.Update({ Float_Bits(vp.x), Float_Bits(vp.y), Float_Bits(vp.width), Float_Bits(vp.height),
			Float_Bits(vp.minDepth), Float_Bits(vp.maxDepth) })) {
		vkCmdSetViewport(cmd, 0, 1, &vp);
	}
	if (DrawShadow.Scissor.Update({ uint32_t(scissor.offset.x), uint32_t(scissor.offset.y), scissor.extent.width, scissor.extent.height })) {
		vkCmdSetScissor(cmd, 0, 1, &scissor);
	}
}

void Device::Set_Raster_State(VkCommandBuffer cmd, VkCullModeFlags cull)
{
	if (DrawShadow.CullMode.Update({ uint32_t(cull) })) {
		vkCmdSetCullMode(cmd, cull);
	}
	if (DrawShadow.FrontFace.Update({ uint32_t(VK_FRONT_FACE_CLOCKWISE) })) {
		vkCmdSetFrontFace(cmd, VK_FRONT_FACE_CLOCKWISE);
	}
}

void Device::Set_Depth_State(VkCommandBuffer cmd, bool test, bool write, VkCompareOp compare, float bias, float slope)
{
	if (DrawShadow.DepthTest.Update({ uint32_t(test) })) {
		vkCmdSetDepthTestEnable(cmd, test);
	}
	if (DrawShadow.DepthWrite.Update({ uint32_t(write) })) {
		vkCmdSetDepthWriteEnable(cmd, write);
	}
	if (DrawShadow.DepthCompare.Update({ uint32_t(compare) })) {
		vkCmdSetDepthCompareOp(cmd, compare);
	}
	const bool bias_on = bias != 0.0f || slope != 0.0f;
	if (DrawShadow.DepthBiasEnable.Update({ uint32_t(bias_on) })) {
		vkCmdSetDepthBiasEnable(cmd, bias_on);
	}
	if (DrawShadow.DepthBias.Update({ Float_Bits(bias), Float_Bits(0.0f), Float_Bits(slope) })) {
		vkCmdSetDepthBias(cmd, bias, 0.0f, slope);
	}
}

// The op, masks and reference are recorded even with the test off: the pipelines declare them dynamic, so they must
// be set before the first draw of a command buffer either way (vk_draw_state.h, Stencil_Updates).
void Device::Set_Stencil_State(VkCommandBuffer cmd, bool test, VkStencilOp fail, VkStencilOp pass, VkStencilOp depth_fail,
	VkCompareOp compare, uint32_t compare_mask, uint32_t write_mask, uint32_t reference)
{
	const uint32_t op[4] = { uint32_t(fail), uint32_t(pass), uint32_t(depth_fail), uint32_t(compare) };
	const StencilRecord record = Stencil_Updates(DrawShadow, test, op, compare_mask, write_mask, reference);
	if (record.Test) {
		vkCmdSetStencilTestEnable(cmd, test);
	}
	if (record.Op) {
		vkCmdSetStencilOp(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, fail, pass, depth_fail, compare);
	}
	if (record.CompareMask) {
		vkCmdSetStencilCompareMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, compare_mask);
	}
	if (record.WriteMask) {
		vkCmdSetStencilWriteMask(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, write_mask);
	}
	if (record.Reference) {
		vkCmdSetStencilReference(cmd, VK_STENCIL_FACE_FRONT_AND_BACK, reference);
	}
}

void Device::Set_Blend_Constants(VkCommandBuffer cmd, float r, float g, float b, float a)
{
	if (DrawShadow.BlendConstants.Update({ Float_Bits(r), Float_Bits(g), Float_Bits(b), Float_Bits(a) })) {
		const float constants[4] = { r, g, b, a };
		vkCmdSetBlendConstants(cmd, constants);
	}
}

HRESULT Device::DrawIndexedPrimitive(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count)
{
	if (Stream == nullptr || Indices == nullptr || RenderTarget == nullptr || prim_count == 0 || num_vertices == 0 || StreamStride == 0) {
		++DrawSkips[0];
		return D3D_OK;
	}
	++DrawCalls;
	struct PerfTimer
	{
		DrawPerf *Perf;
		double Start;
		explicit PerfTimer(DrawPerf &perf) : Perf(Perf_Log_On() ? &perf : nullptr), Start(Perf ? Perf_Now() : 0.0) {}
		~PerfTimer() { if (Perf) Perf->Add_Time(Perf_Now() - Start); }
	} perf_timer(PerfDraw);

	// Gather data first: ring allocation may flush the GPU, which ends rendering.
	const UINT index_size = Indices->Desc.Format == D3DFMT_INDEX32 ? 4 : 2;
	const UINT index_count = Index_Count(type, prim_count);
	const size_t vertex_begin = size_t(StreamOffset) + size_t(int64_t(base_vertex) + min_index) * StreamStride;
	const size_t vertex_bytes = size_t(num_vertices) * StreamStride;
	const size_t index_begin = size_t(start_index) * index_size;
	const size_t index_bytes = size_t(index_count) * index_size;
	if (vertex_begin + vertex_bytes > Stream->Storage.Data.size() || index_begin + index_bytes > Indices->Storage.Data.size()) {
		Log("Draw outside buffer bounds (vertices %zu+%zu of %zu, indices %zu+%zu of %zu)\n", vertex_begin, vertex_bytes,
			Stream->Storage.Data.size(), index_begin, index_bytes, Indices->Storage.Data.size());
		return D3DERR_INVALIDCALL;
	}

	Prepare_Textures();

	// Trees (vk_trees.cpp): leaves are drawn after the opaque meshes, a trunk sways while it is drawn.
	if (TreesOn && type == D3DPT_TRIANGLELIST && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Tree > 0 &&
		Tree_Draw(UINT(vertex_begin / StreamStride), num_vertices, min_index, start_index, index_count)) {
		return D3D_OK;
	}
	const TreeSway tree_sway(*this, UINT(vertex_begin / StreamStride), num_vertices);

	SurfaceLayerDraw = false;
	RelitLayerDraw = false;		// (Rt_Record_Draw, before the pipeline is picked)
	SurfaceShape = 0;
	// Prelit level surfaces: unlit (vertex bake), or opaque lightmapped ones (lit by their material, stage 0 the lightmap:
	// Lightmapped_Surface), so the rock and terrain shaders take those too (td-c73cb8).
	if (World_Redirect() && DrawLighting == RhiDrawLighting::BAKED &&
		(RenderStates[D3DRS_LIGHTING] == 0 || (RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && Lightmapped_Surface()))) {
		// Each pass of a mesh has its own indices, but all use the same vertices.
		uint64_t shape = Hash(Stream->Storage.Id, uint32_t(int64_t(base_vertex) + min_index));
		shape = Hash(shape, num_vertices);
		uint32_t place[3];
		memcpy(place, &Transforms[D3DTS_WORLD]._41, sizeof(place));
		for (uint32_t value : place) {
			shape = Hash(shape, value);
		}
		SurfaceShape = shape;
		if (RenderStates[D3DRS_ALPHABLENDENABLE] == 0) {
			if (RenderStates[D3DRS_ZWRITEENABLE] != 0) {
				OpaqueShapes.insert(shape);
			}
		} else {
			SurfaceLayerDraw = RenderStates[D3DRS_DESTBLEND] != D3DBLEND_ONE && OpaqueShapes.count(shape) != 0;	// glows stay out
		}
	}

	// Vehicle dirt (rhi_vehicle_dirt.h): the map's ground colour from the ground pictures of the level's draws (the layers
	// blended over the ground too: gravel, sand and grass strips are where the vehicles drive), each draw and picture once.
	if (World_Redirect() && DrawLevel && DrawLighting == RhiDrawLighting::BAKED &&
		Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE) {
		Texture *ground = static_cast<Texture *>(Textures[0]);
		if (ground->Terrain && SurfaceShape != 0 && DirtGroundShapes.size() < 200000 && DirtGroundShapes.insert(Hash(SurfaceShape, uint32_t(uintptr_t(ground) >> 4))).second) {
			float mean[3];
			if (ground->Get_Mean_Color(mean)) {
				const size_t known = DirtGround.Count();
				DirtGround.Add(ground->Name, mean, float(prim_count));
				if (DirtGround.Count() != known && DirtGround.Count() <= 16) {
					Log("Vehicle dirt: ground picture %s (mean %.2f %.2f %.2f)%c", ground->Name.c_str(), mean[0], mean[1], mean[2], 10);
				}
			}
		}
	}

	RockDrawData rock_data;
	const bool rock = !Debug_Draw() && Rock_Draw(type, rock_data);
	// Terrain mapping (vk_terrain.cpp): ground that is not the rock shader's takes the same shader in its terrain mode.
	RockDrawData terrain_data;
	const bool terrain = !rock && !Debug_Draw() &&
		Terrain_Draw(type, vertex_begin, num_vertices, min_index, index_begin, index_size, index_count, terrain_data);
	// Rock displacement: rock (and the soil blended over it, so it stays on it) tessellated and displaced; rock.glsl
	// learns where (fall[1].w: the cut-off distance) and takes its parallax back there. Bump maps off or no tessellation:
	// today's draw, no displaced pipeline bound.
	// A rock layer blended over another base stays flat like that base (vk_displace.h Displace_Layer).
	const bool displaced = rock && vkrhi::Displace_Effective(Displace.On, BumpStrength > 0.0f, DispControlShader != VK_NULL_HANDLE) &&
		RenderStates[D3DRS_FILLMODE] == D3DFILL_SOLID &&
		vkrhi::Displace_Layer(RenderStates[D3DRS_ALPHABLENDENABLE] != 0, rock_data.Params[1][2] != 0.0f);
	if (displaced) {
		rock_data.Params[1][3] = Displace.FarMetres;
	}
	// Lightmapped rock and terrain (picture on stage 1, td-c73cb8): never the lightmap's bump map (Raster_Bumped already leaves it
	// out, but for OPENW3D_BUMP_LIGHTMAPPED=1). rock.glsl has its own relief (and the normal slot).
	if ((rock && rock_data.PictureStage != 0) || (terrain && terrain_data.PictureStage != 0)) {
		DrawNormalMap = nullptr;
		// Lightmapped draws of each kind so far, logged at 1, 2, 4, 8, ...
		static uint64_t counts[2] = { 0, 0 };
		const uint64_t count = ++counts[rock ? 0 : 1];
		if ((count & (count - 1)) == 0) {
			Log("%s: lightmapped draw %llu (%s on stage 1)%c", rock ? "Rock" : "Terrain mapping", (unsigned long long)count,
				static_cast<Texture *>(Textures[1])->Name.c_str(), 10);
		}
	}

	// The engine's sky: clouds, and the sun's disc with HDR (vk_weather.cpp).
	const int sky_draw = Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && !Debug_Draw() ?
		Weather_Sky_Draw(static_cast<Texture *>(Textures[0])) : 0;
	if (sky_draw == 1) {
		return D3D_OK;
	}

	// Waterfalls (part of the Water option): the blended sheets get their own shading, mist and foam.
	FallMesh *fall = nullptr;
	static const bool falls_on = getenv("OPENW3D_FALLS") == nullptr || atoi(getenv("OPENW3D_FALLS")) != 0;
	if (falls_on && (WaterOn || Water_Raster_Active(WaterWanted, WaterOn)) && World_Redirect() && HaveWorldCamera && type == D3DPT_TRIANGLELIST && (FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZ &&
		Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && !Debug_Draw() && TraceMode != RhiTraceMode::SHADOW_ONLY) {
		const Texture *texture = static_cast<Texture *>(Textures[0]);
		const D3DMATRIX &scroll = Transforms[D3DTS_TEXTURE0];
		const bool blended = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
		const bool sheet = (texture->Fall || texture->Creek) && blended && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA &&
			RenderStates[D3DRS_ZWRITEENABLE] == 0 && RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE && SceneDepth.Image != VK_NULL_HANDLE &&
			Depth_Target() == &SceneDepth && (StageStates[0][D3DTSS_TEXCOORDINDEX] >> 16) == 0 &&
			memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) == 0;
		if (sheet || !Falls.empty()) {
			FallGeometry geometry = {};
			geometry.Vertices = Stream->Storage.Data.data() + vertex_begin;
			geometry.Stride = StreamStride;
			geometry.Count = num_vertices;
			geometry.Indices = Indices->Storage.Data.data() + index_begin;
			geometry.IndexSize = index_size;
			geometry.IndexCount = index_count;
			geometry.MinIndex = min_index;
			geometry.World = &Transforms[D3DTS_WORLD];
			geometry.Uv = geometry.Color = -1;
			uint64_t key = Hash(Stream->Storage.Id, Stream->Storage.Version);
			key = Hash(key, start_index);
			key = Hash(key, vertex_begin);
			key = Hash(key, index_count);
			uint32_t place[3];
			memcpy(place, &Transforms[D3DTS_WORLD]._41, sizeof(place));
			key = Hash(Hash(Hash(key, place[0]), place[1]), place[2]);
			if (sheet) {
				const VertexLayout fall_layout = Decode_FVF(FVF);
				const uint32_t uv_location = 4 + (StageStates[0][D3DTSS_TEXCOORDINDEX] & 0xFFFF);
				for (uint32_t i = 0; i < fall_layout.AttributeCount; ++i) {
					if (fall_layout.Attributes[i].location == uv_location) geometry.Uv = int(fall_layout.Attributes[i].offset);
					if (fall_layout.Attributes[i].location == 2) geometry.Color = int(fall_layout.Attributes[i].offset);
				}
				fall = Fall_Find(geometry, !texture->Fall);
				if (fall != nullptr) {
					fall->Moving |= (StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] & 0xFF) != 0 && (scroll._31 != 0.0f || scroll._32 != 0.0f);
					if (!fall->Steep || !fall->Moving) {
						fall = nullptr;
					}
				}
			}
			const bool water = texture->Water || texture->Creek;
			const bool sorted = (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0;
			if (fall == nullptr && (sorted ? water : DrawLighting == RhiDrawLighting::BAKED) && (blended ? water : RenderStates[D3DRS_ZWRITEENABLE] != 0)) {
				Fall_Test_Ground(sorted ? 0 : key, geometry, water);
			}
		}
	}

	if (FallPending != nullptr && fall != FallPending) {
		Fall_Draw_Spray();
	}

	// Raster water (vk_water_raster.h): where the ray traced water does not run, the level's water planes get waves, the
	// reflected sky, depth colour, shore foam and the sun's glint in ffp.frag (special material 9). The same surfaces as the
	// ray traced pass picks (vk_raytrace.cpp): not dynamically lit, animated texture coordinates, large, flat and level.
	// The planes are found on the ray traced path too: the shore's wet sand (vk_shore.h) takes the water bodies' levels from them.
	bool water_raster = false;
	bool water_plane = false;
	if (fall == nullptr && sky_draw == 0 && !rock && WaterWanted && World_Redirect() && HaveWorldCamera &&
		type == D3DPT_TRIANGLELIST && (FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZ && DrawLighting != RhiDrawLighting::DYNAMIC &&
		Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && !Debug_Draw() && TraceMode != RhiTraceMode::SHADOW_ONLY &&
		(StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] != 0 || StageStates[1][D3DTSS_TEXTURETRANSFORMFLAGS] != 0) &&
		!(RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_ONE) &&
		memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) == 0) {
		uint64_t key = Hash(Stream->Storage.Id, Stream->Storage.Version);
		key = Hash(Hash(key, vertex_begin), num_vertices);
		uint32_t world[12];
		for (int row = 0; row < 4; ++row) {
			memcpy(&world[row * 3], &Transforms[D3DTS_WORLD].m[row][0], 12);
		}
		for (uint32_t value : world) {
			key = Hash(key, value);
		}
		water_plane = Water_Raster_Plane(key, Stream->Storage.Data.data() + vertex_begin, StreamStride, num_vertices);
		water_raster = water_plane && Water_Raster_Active(WaterWanted, WaterOn);
		if (water_raster && (++WaterRasterDraws == 1 || WaterRasterDraws % 5000 == 0)) {
			const Texture *texture = static_cast<Texture *>(Textures[0]);
			Log("Raster water: %u draws (%s; blend %u src %u dst %u zwrite %u, lighting %d, stages %u/%u)%c", WaterRasterDraws, texture->Name.c_str(),
				unsigned(RenderStates[D3DRS_ALPHABLENDENABLE]), unsigned(RenderStates[D3DRS_SRCBLEND]), unsigned(RenderStates[D3DRS_DESTBLEND]),
				unsigned(RenderStates[D3DRS_ZWRITEENABLE]), int(DrawLighting), unsigned(StageStates[0][D3DTSS_COLOROP]), unsigned(StageStates[1][D3DTSS_COLOROP]), 10);
		}
	}

	// Soft particles: blended, depth-tested draws without depth writes or bias in the world pass. The world
	// depth is copied at the first one of a frame, and again if world depth was written since (vk_soft_particles.h).
	int particle_kind = 0;		// SoftParticleKind (vk_soft_particles.h): 1 alpha blend (fade alpha), 2 additive or screen (fade colour)
	bool particle_lit = false;
	bool particle_raster_lit = false;
	static const bool particle_log = getenv("OPENW3D_PARTICLE_LOG") != nullptr;
	if (particle_log && RenderStates[D3DRS_ALPHABLENDENABLE] != 0) {
		static unsigned counts[8] = {};
		++counts[0];
		if (World_Redirect()) ++counts[1];
		if (Depth_Target() == &SceneDepth) ++counts[2];
		if (RenderStates[D3DRS_ZWRITEENABLE] == 0) ++counts[3];
		if (RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE) ++counts[4];
		if (RenderStates[D3DRS_DEPTHBIAS] == 0 && RenderStates[D3DRS_SLOPESCALEDEPTHBIAS] == 0) ++counts[5];
		if (RenderStates[D3DRS_DESTBLEND] == D3DBLEND_ONE) ++counts[6];
		if (RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA) ++counts[7];
		if ((counts[0] % 2000) == 0) {
			Log("particles: blended %u redirect %u scene-depth %u no-zwrite %u ztest %u no-bias %u add %u alpha %u (soft %d)%c", counts[0], counts[1],
				counts[2], counts[3], counts[4], counts[5], counts[6], counts[7], int(SoftParticles), 10);
		}
	}
	// Not light glows (dazzles, lens flares): those are drawn over everything, without a depth comparison.
	if (SoftParticles && World_Redirect() && SceneDepth.Image != VK_NULL_HANDLE && Depth_Target() == &SceneDepth &&
		RenderStates[D3DRS_ZFUNC] != D3DCMP_ALWAYS && DrawLighting == RhiDrawLighting::UNKNOWN &&	// (nor meshes)
		!(Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Halo) &&	// (nor a lamp's halo)
		RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && RenderStates[D3DRS_ZWRITEENABLE] == 0 && RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE &&
		RenderStates[D3DRS_DEPTHBIAS] == 0 && RenderStates[D3DRS_SLOPESCALEDEPTHBIAS] == 0 && !Debug_Draw()) {
		particle_kind = Soft_Particle_Kind(RenderStates[D3DRS_SRCBLEND], RenderStates[D3DRS_DESTBLEND]);
	}
	// (the raster water's shore foam and depth colour read the depth behind it too, when it is drawn into the scene depth)
	bool water_depth = water_raster && SceneDepth.Image != VK_NULL_HANDLE && Depth_Target() == &SceneDepth;
	if (particle_kind != 0 || fall != nullptr || water_depth) {
		if (Particle_Depth_Copy_Needed(ParticleDepthCopy, FrameNumber)) {
			End_Rendering();
			VkCommandBuffer copy_cmd = Frames[FrameIndex].Main;
			if (ParticleDepth.Image == VK_NULL_HANDLE || ParticleDepth.Width != SceneDepth.Width || ParticleDepth.Height != SceneDepth.Height ||
				ParticleDepth.Format != SceneDepth.Format) {
				if (ParticleDepth.Image != VK_NULL_HANDLE) {
					Destroy_Image_Deferred(ParticleDepth);
				}
				Create_Image(ParticleDepth, SceneDepth.Format, SceneDepth.Width, SceneDepth.Height, 1, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
			}
			if (ParticleDepth.Image != VK_NULL_HANDLE) {
				Barrier_All(copy_cmd);		// the depth written so far; earlier particles' reads of the last copy
				Copy_Image(copy_cmd, SceneDepth, ParticleDepth);
				Barrier_All(copy_cmd);
				Particle_Depth_Copied(ParticleDepthCopy, FrameNumber);
			}
		}
		if (!Particle_Depth_Copied_This_Frame(ParticleDepthCopy, FrameNumber)) {
			particle_kind = 0;
			fall = nullptr;
			water_depth = false;
		}
		// (no FVF test: W3D's particle buffers carry a normal, so a "no normal" test let almost no smoke through, the
		// C&C_Field blast smoke included; meshes are kept out by DrawLighting and D3DRS_LIGHTING, as for the raster light)
		particle_lit = particle_kind == 1 && LitParticles && !RtWorldEnded && ParticleSetValid[FrameIndex] && RenderStates[D3DRS_LIGHTING] == 0;
	}
	// Without ray queries: alpha-blended sprites lit in ffp.frag by the sun (vk_particle_light.h). The light needs
	// no depth copy, so it also takes the sprites that write depth (the C&C_Field blast smoke, e_master01), which get no fade.
	if (RasterLitParticles && World_Redirect() && Depth_Target() == &SceneDepth && RenderStates[D3DRS_ZFUNC] != D3DCMP_ALWAYS &&
		DrawLighting == RhiDrawLighting::UNKNOWN && RenderStates[D3DRS_LIGHTING] == 0 &&		// (W3D's particle buffers carry a normal: no FVF test)
		!(Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Halo) &&
		RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE && RenderStates[D3DRS_DEPTHBIAS] == 0 &&
		RenderStates[D3DRS_SLOPESCALEDEPTHBIAS] == 0 && !Debug_Draw()) {
		particle_raster_lit = Soft_Particle_Kind(RenderStates[D3DRS_SRCBLEND], RenderStates[D3DRS_DESTBLEND]) == SOFT_PARTICLE_FADE_ALPHA;
		if (particle_raster_lit && !RasterLitLogged) {
			RasterLitLogged = true;
			Log("Raster lit particles: first draw (sun %s %.2f %.2f %.2f, colour %.2f %.2f %.2f)%c", SunValid ? "valid" : "none",
				SunDirection[0], SunDirection[1], SunDirection[2], SunColor[0], SunColor[1], SunColor[2], 10);
		}
	}
	if (Writes_Particle_Depth(World_Redirect(), Depth_Target() == &SceneDepth, RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE,
		RenderStates[D3DRS_ZWRITEENABLE] != 0, RenderStates[D3DRS_ALPHABLENDENABLE] != 0)) {
		Particle_Depth_Note_Write(ParticleDepthCopy, FrameNumber);		// the next particle copies again
	}

	// Smooth silhouettes: indexed triangle lists of dynamically lit meshes (XYZ + normal), whole vertices.
	const float *welded = nullptr;
	if (SmoothSilhouettes && type == D3DPT_TRIANGLELIST && DrawLighting == RhiDrawLighting::DYNAMIC && RenderStates[D3DRS_LIGHTING] != 0 &&
		(FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZ && Lit_Normal_In_Fvf() && RenderStates[D3DRS_FILLMODE] == D3DFILL_SOLID &&
		!Debug_Draw() && vertex_begin % StreamStride == 0 &&
		!(Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && (static_cast<Texture *>(Textures[0])->Water ||
			(static_cast<Texture *>(Textures[0])->Crystal && static_cast<Texture *>(Textures[0])->Name.compare(0, 8, "tiber_03") != 0 && GrassOn)))) {
		// (crystals keep their edges; not "tiber_03", whose second, mirroring pass would no longer lie on it)
		welded = Get_Welded_Normals(Stream->Storage, StreamStride, vertex_begin / StreamStride, num_vertices);
	}

	// Per-vertex motion covering this draw's vertices (skins)
	const size_t first_vertex = StreamStride ? StreamOffset / StreamStride + size_t(int64_t(base_vertex) + min_index) : 0;
	const bool vertex_motion = !VertexMotion.empty() && Object_Motion_Attached() && first_vertex >= VertexMotionFirst &&
		first_vertex + num_vertices <= VertexMotionFirst + VertexMotion.size() / 3;

	Shadow_Prepare_State();		// (vk_shadowmap.cpp) before this draw's ring space: a flush there would recycle it
	VkDeviceSize vertex_offset, index_offset, constants_offset, motion_offset = 0;
	uint8_t *vertex_ptr = Allocate_Ring(vertex_bytes, 16, vertex_offset);
	uint8_t *index_ptr = Allocate_Ring(index_bytes, 16, index_offset);
	uint8_t *constants_ptr = Allocate_Ring(sizeof(DrawConstants), UniformAlignment, constants_offset);
	uint8_t *motion_ptr = vertex_motion ? Allocate_Ring(size_t(num_vertices) * 12, 16, motion_offset) : nullptr;
	VkDeviceSize welded_offset = 0;
	uint8_t *welded_ptr = welded || rock || terrain ? Allocate_Ring(size_t(num_vertices) * 16, 16, welded_offset) : nullptr;
	if (!vertex_ptr || !index_ptr || !constants_ptr || (vertex_motion && !motion_ptr) || ((welded || rock || terrain) && !welded_ptr)) {
		return D3DERR_OUTOFVIDEOMEMORY;
	}
	const double copy_start = perf_timer.Perf ? Perf_Now() : 0.0;
	if (welded_ptr) {
		memcpy(welded_ptr, rock ? Rock_Normals(vertex_begin, num_vertices, min_index, index_begin, index_size, index_count) :
			terrain ? Terrain_Normals(vertex_begin, num_vertices, min_index, index_begin, index_size, index_count) : welded, size_t(num_vertices) * 16);
		// Rock normals carry in w how far the place may move (metres, 0 on an open edge, vk_rocks.cpp); undisplaced rock reads w
		// as how far it moved (rock.glsl), so there it is 0.
		if (rock && !displaced) {
			for (UINT v = 0; v < num_vertices; ++v) {
				memset(welded_ptr + size_t(v) * 16 + 12, 0, 4);
			}
		}
	}
	if (motion_ptr) {
		memcpy(motion_ptr, VertexMotion.data() + (first_vertex - VertexMotionFirst) * 3, size_t(num_vertices) * 12);
	}
	// A flush inside Allocate_Ring would have recycled earlier allocations of this draw; the
	// ring is large enough that this only matters in theory, but keep the data consistent.
	memcpy(vertex_ptr, Stream->Storage.Data.data() + vertex_begin, vertex_bytes);
	memcpy(index_ptr, Indices->Storage.Data.data() + index_begin, index_bytes);
	if (perf_timer.Perf) {
		PerfDraw.Add_Copy_Time(Perf_Now() - copy_start);
		PerfDraw.Add_Draw(uint64_t(vertex_bytes) + index_bytes + sizeof(DrawConstants) + (motion_ptr ? size_t(num_vertices) * 12 : 0) +
			(welded_ptr ? size_t(num_vertices) * 16 : 0));
		if (World_Redirect()) {
			PerfDraw.Add_Triangles(Draw_Triangles(unsigned(type), prim_count), welded != nullptr || displaced);
		}
	}

	/*
	** Constants
	*/
	Update_Relit_Probe_Frame();		// (once per frame: RelitProbePath, the level's gain, blend and tint; Get_Pipeline reads it)
	DrawConstants c;
	memset(&c, 0, sizeof(c));
	const D3DMATRIX &world = Transforms[D3DTS_WORLD];
	const D3DMATRIX &view = Transforms[D3DTS_VIEW];
	c.world_view = Multiply(world, view);
	c.proj = Transforms[D3DTS_PROJECTION];
	c.normal_matrix = Normal_Matrix(c.world_view);
	c.tex_matrix[0] = Transforms[D3DTS_TEXTURE0];
	c.tex_matrix[1] = Transforms[D3DTS_TEXTURE1];
	if (MotionMoving) {
		c.motion_delta = Multiply(world, MotionDelta);	// world position * (inverse(T) * T_prev - I)
	}
	if (World_Masks_Attached() || (World_Redirect() && Temporal_Active())) {
		static const float reactive_scale = getenv("OPENW3D_REACTIVE_SCALE") ? float(atof(getenv("OPENW3D_REACTIVE_SCALE"))) : 0.9f;
		c.motion_misc = { float(Reactive_Mode()), reactive_scale, 0.0f, 0.0f };
	}

	if (RenderStates[D3DRS_LIGHTING] == 0 && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE &&
		static_cast<Texture *>(Textures[0])->Concrete && Rt_Relight_On()) {
		c.motion_misc.z = 1.0f;
	}
	if (GroundDetail > 0.0f && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Detail != 0.0f &&
		RenderStates[D3DRS_LIGHTING] == 0 && (StageStates[0][D3DTSS_TEXCOORDINDEX] >> 16) == 0) {
		c.motion_misc.w = GroundDetail * static_cast<Texture *>(Textures[0])->Detail;
	}

	c.mat_diffuse = To_Vec4(Material.Diffuse);
	c.mat_ambient = To_Vec4(Material.Ambient);
	c.mat_specular = To_Vec4(Material.Specular);
	c.mat_emissive = To_Vec4(Material.Emissive);
	c.global_ambient = To_Vec4(D3DCOLOR(RenderStates[D3DRS_AMBIENT]));
	c.fog_params = { As_Float(RenderStates[D3DRS_FOGSTART]), As_Float(RenderStates[D3DRS_FOGEND]), As_Float(RenderStates[D3DRS_FOGDENSITY]), 0.0f };
	c.fog_color = To_Vec4(D3DCOLOR(RenderStates[D3DRS_FOGCOLOR]));
	c.tfactor = To_Vec4(D3DCOLOR(RenderStates[D3DRS_TEXTUREFACTOR]));
	const D3DVIEWPORT9 effective_viewport = Effective_Viewport();
	const float vw = float(std::max<DWORD>(1, effective_viewport.Width)), vh = float(std::max<DWORD>(1, effective_viewport.Height));
	c.misc = { Material.Power, float(RenderStates[D3DRS_ALPHAREF] & 0xFF), 1.0f / vw, -1.0f / vh };
	if (World_Redirect() && Temporal_Active()) {
		// Sub-pixel jitter for the temporal upscaler: shifts the image by (JitterX, JitterY) render pixels.
		c.misc.z += 2.0f * JitterX / vw;
		c.misc.w -= 2.0f * JitterY / vh;
	}

	const VertexLayout layout = Decode_FVF(FVF);
	int vs = 0;
	if (RenderStates[D3DRS_LIGHTING]) vs |= VS_LIGHTING;
	if (RenderStates[D3DRS_NORMALIZENORMALS]) vs |= VS_NORMALIZE;
	if (RenderStates[D3DRS_LOCALVIEWER]) vs |= VS_LOCAL_VIEWER;
	if (RenderStates[D3DRS_SPECULARENABLE]) vs |= VS_SPECULAR;
	if (RenderStates[D3DRS_COLORVERTEX]) vs |= VS_COLOR_VERTEX;
	// Fog distance (range or depth) is evaluated per pixel in ffp.frag, like the reference driver.
	if (RenderStates[D3DRS_RANGEFOGENABLE]) vs |= VS_RANGE_FOG;
	// A prelit mesh's detail-only normal (SetDrawDetailNormal) reaches ffp.frag as in_view_normal for surface detail, but the
	// vertex lighting, texture coordinate generation and the frag's lighting paths see none (ffp_vert_body.glsl, ffp.frag).
	if (layout.HasNormal) vs |= DrawDetailNormal ? VS_DETAIL_NORMAL : VS_HAS_NORMAL;
	static const bool detail_normal_debug = getenv("OPENW3D_DETAIL_NORMAL_DEBUG") != nullptr && atoi(getenv("OPENW3D_DETAIL_NORMAL_DEBUG")) != 0;
	if (detail_normal_debug && DrawDetailNormal && World_Redirect()) vs |= VS_DETAIL_NORMAL_DEBUG;
	if (layout.HasDiffuse) vs |= VS_HAS_DIFFUSE;
	if (layout.HasSpecular) vs |= VS_HAS_SPECULAR;
	const bool fog = RenderStates[D3DRS_FOGENABLE] != 0;
	DWORD fog_mode = RenderStates[D3DRS_FOGTABLEMODE] != D3DFOG_NONE ? RenderStates[D3DRS_FOGTABLEMODE] : RenderStates[D3DRS_FOGVERTEXMODE];
	if (fog && fog_mode != D3DFOG_NONE) vs |= VS_FOG;

	// Enabled lights, transformed to camera space.
	int light_count = 0;
	if (vs & VS_LIGHTING) {
		for (int i = 0; i < 8 && light_count < 4; ++i) {
			if (!LightEnabled[i]) {
				continue;
			}
			const D3DLIGHT9 &l = Lights[i];
			LightConstants &out = c.lights[light_count++];
			out.diffuse = To_Vec4(l.Diffuse);
			out.specular = To_Vec4(l.Specular);
			out.ambient = To_Vec4(l.Ambient);
			out.position = Transform_Point(l.Position, view);
			out.position.w = float(l.Type);
			out.direction = Transform_Direction(l.Direction, view);
			out.direction.w = l.Type == D3DLIGHT_DIRECTIONAL ? 1e30f : l.Range;
			out.attenuation = { l.Attenuation0, l.Attenuation1, l.Attenuation2, l.Falloff };
			out.spot = { std::cos(l.Theta * 0.5f), std::cos(l.Phi * 0.5f), 0.0f, 0.0f };
		}
	}
	c.vs_flags = { vs, int(fog_mode), light_count, TracesOn && DrawLighting == RhiDrawLighting::DYNAMIC && (DrawObject == nullptr || MotionHasMoved) ? 1 : 0 };
	c.mat_sources = { int(RenderStates[D3DRS_AMBIENTMATERIALSOURCE]), int(RenderStates[D3DRS_DIFFUSEMATERIALSOURCE]),
					  int(RenderStates[D3DRS_SPECULARMATERIALSOURCE]), int(RenderStates[D3DRS_EMISSIVEMATERIALSOURCE]) };

	for (int stage = 0; stage < 2; ++stage) {
		const DWORD *ts = StageStates[stage];
		const DWORD index = ts[D3DTSS_TEXCOORDINDEX] & 0xFFFF;
		const DWORD tci = ts[D3DTSS_TEXCOORDINDEX] >> 16;
		const int input_count = index < 8 && layout.TexCoordCounts[index] ? layout.TexCoordCounts[index] : 2;
		c.tex_gen[stage] = { int(index), int(tci), int(ts[D3DTSS_TEXTURETRANSFORMFLAGS]), input_count };
		c.stage_color[stage] = { int(ts[D3DTSS_COLOROP]), int(ts[D3DTSS_COLORARG1]), int(ts[D3DTSS_COLORARG2]), int(ts[D3DTSS_COLORARG0]) };
		c.stage_alpha[stage] = { int(ts[D3DTSS_ALPHAOP]), int(ts[D3DTSS_ALPHAARG1]), int(ts[D3DTSS_ALPHAARG2]), int(ts[D3DTSS_ALPHAARG0]) };
		c.stage_misc[stage] = { int(ts[D3DTSS_RESULTARG]), Textures[stage] != nullptr ? 1 : 0,
			stage == 0 ? (DrawNormalMap != nullptr ? 1 : 0) : (welded != nullptr ? 1 : 0), stage == 1 ? int(effective_viewport.Height) : 0 };
		c.bump_matrix[stage] = { As_Float(ts[D3DTSS_BUMPENVMAT00]), As_Float(ts[D3DTSS_BUMPENVMAT01]),
								 As_Float(ts[D3DTSS_BUMPENVMAT10]), As_Float(ts[D3DTSS_BUMPENVMAT11]) };
		c.bump_luminance[stage] = { As_Float(ts[D3DTSS_BUMPENVLSCALE]), As_Float(ts[D3DTSS_BUMPENVLOFFSET]), 0.0f, 0.0f };
	}
	if (particle_kind != 0 || particle_raster_lit) {
		static const float fade = getenv("OPENW3D_SOFT_FADE") ? float(atof(getenv("OPENW3D_SOFT_FADE"))) : 0.75f;
		// (point groups draw in camera space with an identity view: their camera is the world camera, Particle_Camera_View)
		c.inverse_view = Rigid_Inverse(*reinterpret_cast<const D3DMATRIX *>(Particle_Camera_View(&view._11, &WorldView._11, HaveWorldCamera)));
		c.particle_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f : 0.0f };
		c.particle_params = { particle_kind != 0 ? fade : 0.0f, float(particle_kind), particle_lit ? float(PARTICLE_LIGHT_RT) : particle_raster_lit ? float(PARTICLE_LIGHT_RASTER) : 0.0f, 0.0f };
		c.particle_ambient = To_Vec4(D3DCOLOR(RtGlobalAmbient));
		if (particle_raster_lit || particle_lit) {
			c.material_sun_color = { SunColor[0], SunColor[1], SunColor[2], 0.0f };		// (no material on particles) the sun's colour
		}
		if (particle_lit) {
			c.particle_ambient.w = ParticleGlowStrength;		// ffp.frag: the per-pixel sun light after the RT one (Particle_Rt_Pixel_Share)
		}
	} else if ((vs & VS_LIGHTING) == 0 && RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && Textures[0] != nullptr &&
			Textures[0]->GetType() == D3DRTYPE_TEXTURE && static_cast<Texture *>(Textures[0])->Glow) {
		c.particle_params.w = 1.0f;		// an unlit lamp or screen picture: all its own light, AO spares it (ffp.frag AO_SHARE)
	} else if (RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_ONE && Textures[0] != nullptr &&
			Textures[0]->GetType() == D3DRTYPE_TEXTURE && (static_cast<Texture *>(Textures[0])->Glow ||
			static_cast<Texture *>(Textures[0])->SelfLit || static_cast<Texture *>(Textures[0])->Halo)) {
		c.particle_params.w = 1.0f;		// an additive glow overlay (lamp halo, screen or panel glow): AO spares it (ffp.frag ADD_SHARE)
	}
	// Other additive effects (explosions, muzzle flashes, tracers) where no reactive mask spares them and an AO pass runs: AO
	// spares them too, through an alpha raised above 1 that the bloom reads as no glow (ffp.frag ADD_SHARE, vk_rt_defaults.h
	// Ao_Effect_Alpha).
	if (c.particle_params.w == 0.0f && RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_ONE &&
			!Object_Motion_Attached() && (SsaoActive || ContactActive || RtAoStrength > 0.0f)) {
		c.particle_params.w = 2.0f;
	}
	c.ps_flags = { RenderStates[D3DRS_ALPHATESTENABLE] ? int(RenderStates[D3DRS_ALPHAFUNC]) : 0, fog ? 1 : 0,
				   RenderStates[D3DRS_SPECULARENABLE] ? 1 : 0, Debug_Draw() ? 1 : 0 };
	// Generated materials (vk_materials.h): the sun's highlight on opaque world surfaces whose picture has a material. Not on
	// blended draws (particles, decals; alpha-blended glass gets only the glass term below), the special materials, foliage,
	// water, the sky, lamps and screens.
	bool material_draw = false;
	if (DrawMaterialMap != nullptr && World_Redirect() && c.fall[0].x == 0.0f &&
		particle_kind == 0 && !particle_raster_lit && !rock && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE &&
		c.stage_color[0].x > 1 && (StageStates[0][D3DTSS_TEXCOORDINDEX] >> 16) == 0) {
		const Texture *t = static_cast<const Texture *>(Textures[0]);
		const bool surface_ok = t->Tree <= 0 && !t->Water && !t->Fall && t->Sky == 0 && !t->Halo && !t->Glow && !t->SelfLit && !t->Crystal;
		// (an alpha-blended draw has the map only for its glass, Prepare_Textures: no skin, no sun highlight)
		const bool blended = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
		bool sun_material = false;
		float sun[3] = { 0.0f, 0.0f, 0.0f };
		if (SunValid) {
			for (int j = 0; j < 3; ++j) {		// world -> camera (D3D row vectors: rotation part of the view matrix)
				sun[j] = SunDirection[0] * view.m[0][j] + SunDirection[1] * view.m[1][j] + SunDirection[2] * view.m[2][j];
			}
		}
		// Skin shading (vk_skin.h, skin.glsl): the softened light on every light, the sun's scattered band where there is a
		// sun (material_sun 0 without). material.y: the strength (0 off). OPENW3D_SKIN_STRENGTH overrides SKIN_STRENGTH.
		if (surface_ok && !blended && Skin_Active(SkinOn, t->Skin)) {
			static const float skin_strength = getenv("OPENW3D_SKIN_STRENGTH") ? float(atof(getenv("OPENW3D_SKIN_STRENGTH"))) : SKIN_STRENGTH;
			static bool skin_logged = false;
			if (!skin_logged) {
				skin_logged = true;
				Log("Skin shading: first draw with skin (%s, share %.3f), strength %.2f, sun %s%c", t->Name.c_str(), t->Skin, skin_strength,
					SunValid ? "on" : "none", 10);
			}
			if (skin_strength > 0.0f) {
				material_draw = true;
				c.material.y = skin_strength;
				c.material_sun = { sun[0], sun[1], sun[2], 0.0f };
				c.material_sun_color = { SunValid ? SunColor[0] : 0.0f, SunValid ? SunColor[1] : 0.0f, SunValid ? SunColor[2] : 0.0f, 0.0f };
			}
		}
		if (SunValid && Materials_Active(MaterialsOn, DrawMaterialMap != nullptr) && surface_ok && !blended) {
			// Tuning overrides of the vk_materials.h constants: OPENW3D_MATERIALS_STRENGTH, OPENW3D_MATERIALS_ROUGHNESS (scale),
			// OPENW3D_MATERIALS_FRESNEL (weight), OPENW3D_MATERIALS_ENV (sky reflection).
			static const float strength = getenv("OPENW3D_MATERIALS_STRENGTH") ? float(atof(getenv("OPENW3D_MATERIALS_STRENGTH"))) : MATERIAL_STRENGTH;
			static const float rough_scale = getenv("OPENW3D_MATERIALS_ROUGHNESS") ? float(atof(getenv("OPENW3D_MATERIALS_ROUGHNESS"))) : 1.0f;
			static const float fresnel = getenv("OPENW3D_MATERIALS_FRESNEL") ? float(atof(getenv("OPENW3D_MATERIALS_FRESNEL"))) : MATERIAL_FRESNEL;
			static const float env = getenv("OPENW3D_MATERIALS_ENV") ? float(atof(getenv("OPENW3D_MATERIALS_ENV"))) : MATERIAL_SKY;
			static bool logged = false;
			if (!logged) {
				logged = true;
				Log("Materials: sun colour %.2f %.2f %.2f, strength %.2f, roughness scale %.2f, fresnel %.2f, sky %.2f%c", SunColor[0], SunColor[1], SunColor[2],
					strength, rough_scale, fresnel, env, 10);
			}
			material_draw = true;
			sun_material = true;
			c.material = { rough_scale, c.material.y, strength, fresnel };
			c.material_sun = { sun[0], sun[1], sun[2], 0.0f };
			c.material_sun_color = { SunColor[0], SunColor[1], SunColor[2], env };
			c.particle_ambient = To_Vec4(D3DCOLOR(RtGlobalAmbient));		// (unused by material draws otherwise) the sky's light
		}
		// Glass reflection (vk_glass.h): the sky and the sun's glint in the glass texels of the map (its alpha), with or without
		// a sun. material.y < 0: the glass strength (pictures with glass have no skin, whose strength is > 0 there). fall[1] /
		// fall[2]: the weather's horizon and zenith colours (material draws are no special material: fall[0].x is 0);
		// inverse_view turns the reflected direction to world space for its elevation. OPENW3D_GLASS: 0 off, else a strength.
		// Blended glass (vk_glass.h Glass_Blend_Mode): material.w -1 for SRCALPHA / INVSRCALPHA (the glass block raises the alpha
		// by the reflected share, Glass_Blend_Alpha), -2 for ONE / SRCALPHA (the Humvee's and Nod truck's 'windows': it lowers
		// the background's share, Glass_Transmit_Alpha); no sun highlight (material.z 0).
		const float glass_strength = Glass_Env_Strength();
		if (surface_ok && Glass_Active(MaterialsOn, glass_strength > 0.0f, t->Glass) && !(c.material.y > 0.0f)) {
			static bool glass_logged = false;
			if (!glass_logged) {
				glass_logged = true;
				Log("Glass: first draw with glass (%s, share %.3f), strength %.2f, sun %s%c", t->Name.c_str(), t->Glass, glass_strength,
					SunValid ? "on" : "none", 10);
			}
			if (blended) {
				static bool blend_logged = false;
				if (!blend_logged) {
					blend_logged = true;
					Log("Glass: first blended glass draw (%s, share %.3f, src %u dst %u)%c", t->Name.c_str(), t->Glass,
						unsigned(RenderStates[D3DRS_SRCBLEND]), unsigned(RenderStates[D3DRS_DESTBLEND]), 10);
				}
				const GlassBlend mode = Glass_Blend_Mode(true, RenderStates[D3DRS_SRCBLEND], RenderStates[D3DRS_DESTBLEND], RenderStates[D3DRS_BLENDOP]);
				c.material = { 0.0f, 0.0f, 0.0f, mode == GLASS_BLEND_TRANSMIT ? -2.0f : -1.0f };
			}
			const float fallback_horizon[3] = { 0.55f, 0.60f, 0.68f }, fallback_sky[3] = { 0.30f, 0.42f, 0.60f };
			const float *horizon = WeatherValid ? Weather.horizon : fallback_horizon;
			const float *zenith = WeatherValid ? Weather.sky : fallback_sky;
			material_draw = true;
			c.material.y = -glass_strength;
			// fall[1].w = 1: the RT reflection pass traces these glass texels (vk_glass.h Glass_Rt_Traced, the same conditions as
			// Rt_Record_Draw's glass map) and adds what it finds there, the sky included; the block here leaves the sky out. Not
			// blended glass: the pass shades the opaque surface behind the pane, so the pane keeps the raster sky.
			const bool rt_traced = !blended && RtEnabled && RenderStates[D3DRS_ZWRITEENABLE] != 0 && StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] == 0 &&
				Glass_Rt_Traced(Rt_Reflections_On(), RtGlossy && Glass_Rt_Env_On(), true, RenderStates[D3DRS_ALPHATESTENABLE] != 0);
			c.fall[1] = { horizon[0], horizon[1], horizon[2], rt_traced ? 1.0f : 0.0f };
			c.fall[2] = { zenith[0], zenith[1], zenith[2], 0.0f };
			c.inverse_view = Rigid_Inverse(view);
			if (!sun_material) {
				c.material_sun = { sun[0], sun[1], sun[2], 0.0f };
				c.material_sun_color = { SunValid ? SunColor[0] : 0.0f, SunValid ? SunColor[1] : 0.0f, SunValid ? SunColor[2] : 0.0f, 0.0f };
			}
		}
	}
	// Close-range detail tile (vk_detail.h): world-space tiles on ground, rock, sand, snow, ice and concrete, blended in under
	// DETAIL_FADE_END. Not on particles, the special materials (sky, falls, crystals, cracked soil), water, foliage and
	// rock relief draws (their own surface).
	bool detail_draw = false;
	if (DrawDetailTile != nullptr && c.fall[0].x == 0.0f && particle_kind == 0 && !rock && c.stage_color[0].x > 1 &&
		(StageStates[0][D3DTSS_TEXCOORDINDEX] >> 16) == 0) {
		const Texture *t = static_cast<const Texture *>(Textures[0]);
		if (Detail_Active(DetailOn, t->DetailTile, true) && t->Tree == 0 && !t->Water && !t->Fall && t->Sky == 0 && !t->Crystal) {
			static const float strength = getenv("OPENW3D_DETAIL_STRENGTH") ? float(atof(getenv("OPENW3D_DETAIL_STRENGTH"))) : DETAIL_STRENGTH;
			// Busy and dark polished floors: a stronger blend (OPENW3D_DETAIL_BUSY_SCALE overrides the factor, 1 = the plain strength).
			static const float busy = getenv("OPENW3D_DETAIL_BUSY_SCALE") ? float(atof(getenv("OPENW3D_DETAIL_BUSY_SCALE"))) : DETAIL_BUSY_POLISHED_SCALE;
			const float scale = t->DetailScale == DETAIL_BUSY_POLISHED_SCALE ? busy : t->DetailScale;
			detail_draw = true;
			c.detail = { strength * scale, DETAIL_TILES_PER_METRE, DETAIL_FINE_SCALE, 1.0f / DETAIL_FADE_END };
			// Dark polished floors: an additive sheen on the lit colour (OPENW3D_DETAIL_SHEEN overrides the amount, 0 = none).
			static const float sheen = getenv("OPENW3D_DETAIL_SHEEN") ? float(atof(getenv("OPENW3D_DETAIL_SHEEN"))) : DETAIL_DARK_POLISHED_SHEEN;
			c.detail_sheen = { t->DetailSheen > 0.0f ? sheen : 0.0f, 0.0f, 0.0f, 0.0f };
			c.inverse_view = Rigid_Inverse(view);		// camera -> world: the tiles are mapped in world space
		}
	}
	// Vehicle dirt (rhi_vehicle_dirt.h): the opaque, lit draws of a vehicle whose ground contact the game reported, with a
	// picture in stage 0; not its blended glass, not the first-person player's own body (SHADOW_ONLY is not drawn anyway).
	if (DirtCheckFrame != FrameNumber) {
		DirtCheckFrame = FrameNumber;
		DirtOn = Enhancement_Wanted(RhiEnhancement::VEHICLE_DIRT);
	}
	DrawRtDirt[0] = 0.0f;
	if (DirtDraw && DirtOn && World_Redirect() && c.fall[0].x == 0.0f && particle_kind == 0 && !particle_raster_lit && !rock &&
		RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && c.stage_color[0].x > 1 && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE &&
		(StageStates[0][D3DTSS_TEXCOORDINDEX] >> 16) == 0) {
		static const float dirt_strength = Vehicle_Dirt_Strength(getenv("OPENW3D_VEHICLE_DIRT_STRENGTH"));
		if (dirt_strength > 0.0f) {
			float ground[3], color[3];
			DirtGround.Mean(ground);
			Vehicle_Dirt_Color(ground, color);
			// Wet mud under rain: the ground's wetness (as the wet surfaces see it; none with that option off).
			const float wet = WetOn && WeatherValid ? std::min(std::max(Weather.wetness, 0.0f), 1.0f) : 0.0f;
			Vehicle_Dirt_Wet_Color(wet, color);
			static bool dirt_logged = false;
			if (!dirt_logged) {
				dirt_logged = true;
				Log("Vehicle dirt: first vehicle draw (%s, height %.2f m, fade end %.2f m, contact %.2f %.2f %.2f, up %.2f %.2f %.2f, mesh at %.2f %.2f %.2f), "
					"strength %.2f, colour %.2f %.2f %.2f from %u ground pictures%c",
					static_cast<Texture *>(Textures[0])->Name.c_str(), DrawDirt.Height, Vehicle_Dirt_Fade_End(DrawDirt.Height), DrawDirt.Ground[0],
					DrawDirt.Ground[1], DrawDirt.Ground[2], DrawDirt.Up[0], DrawDirt.Up[1], DrawDirt.Up[2], world.m[3][0], world.m[3][1], world.m[3][2],
					dirt_strength, color[0], color[1], color[2], unsigned(DirtGround.Count()), 10);
			}
			// The strength times what the vehicle has gathered so far (Vehicle_Dirt_Buildup).
			const float amount = std::min(std::max(DrawDirt.Amount, 0.0f), 1.0f);
			c.dirt = { dirt_strength * std::max(amount, 0.01f), VEHICLE_DIRT_FULL, Vehicle_Dirt_Fade_End(DrawDirt.Height), Vehicle_Dirt_Wet_Roughness(wet) };
			c.dirt_ground = { DrawDirt.Ground[0], DrawDirt.Ground[1], DrawDirt.Ground[2], wet };
			c.dirt_up = { DrawDirt.Up[0], DrawDirt.Up[1], DrawDirt.Up[2], 0.0f };
			// OPENW3D_VEHICLE_DIRT_DEBUG=1: the dirt's share painted red (ffp.frag Vehicle_Dirt).
			static const bool dirt_debug = getenv("OPENW3D_VEHICLE_DIRT_DEBUG") != nullptr && atoi(getenv("OPENW3D_VEHICLE_DIRT_DEBUG")) != 0;
			c.dirt_color = { color[0], color[1], color[2], dirt_debug ? 1.0f : 0.0f };
			c.inverse_view = Rigid_Inverse(view);
			// The noise's space: a rigid sub-object's own (a wheel turns it), a CPU-skinned mesh's (identity world) the vehicle's
			// frame, else the blotches would stay in the world while the hull drives through them.
			if (Vehicle_Dirt_Skinned(&world.m[0][0])) {
				D3DMATRIX frame = {};
				for (int r = 0; r < 3; ++r) {
					for (int k = 0; k < 3; ++k) {
						frame.m[k][r] = DrawDirt.Frame[r * 4 + k];
					}
					frame.m[3][r] = DrawDirt.Frame[r * 4 + 3];
				}
				frame.m[3][3] = 1.0f;
				c.dirt_object = Multiply(c.inverse_view, frame);
			} else {
				c.dirt_object = Rigid_Inverse(c.world_view);
			}
			// The same for the draw's RT instance (world -> the noise's space: the vehicle's frame or the mesh's own).
			const D3DMATRIX to_noise = Multiply(view, c.dirt_object);		// (world -> camera -> noise)
			memcpy(&DrawRtDirt[0], &c.dirt, sizeof(float) * 4);
			memcpy(&DrawRtDirt[4], &c.dirt_ground, sizeof(float) * 4);
			memcpy(&DrawRtDirt[8], &c.dirt_up, sizeof(float) * 4);
			// dirt_up.w: the dirt colour packed RGBA8 (rt_reflect.comp unpackUnorm4x8), for vehicles seen in reflections
			uint32_t packed = 0;
			for (int k = 0; k < 3; ++k) {
				packed |= uint32_t(std::lround(std::min(std::max(color[k], 0.0f), 1.0f) * 255.0f)) << (8 * k);
			}
			memcpy(&DrawRtDirt[11], &packed, 4);
			for (int r = 0; r < 3; ++r) {
				for (int k = 0; k < 3; ++k) {
					DrawRtDirt[12 + r * 4 + k] = to_noise.m[k][r];
				}
				DrawRtDirt[12 + r * 4 + 3] = to_noise.m[3][r];
			}
		}
	}
	// PrelitMode 1 (multi-pass lightmaps) without RT: the lightmap pass is relit, its base pass and layers are not.
	const bool relit_pass = type == D3DPT_TRIANGLELIST && Relit_Note_Pass(uint32_t(vertex_begin / StreamStride), num_vertices);
	if (!Debug_Draw()) {
		const bool other_camera = HaveWorldCamera && memcmp(&view, &WorldView, sizeof(D3DMATRIX)) != 0;
		c.ps_flags.w |= Shadow_Receiver_Flags(other_camera, particle_kind != 0 || sky_draw != 0 || fall != nullptr, relit_pass);
	}
	// Relit world without RT (vk_light_probes.cpp, ffp.frag Relit_Probe_Pixel): prelit level draws that receive the sun shadow
	// maps as prelit receivers, with a bake the texture stages multiply (vertex colour or lightmap), while the level has probes.
	// Not the special materials (falls, sky, crystals, water, particles). Rock and terrain draws keep their own shading in
	// the scene colour (the division by the bake leaves it in the albedo).
	if (RelitProbePath && ShadowMapsActive && RelitProbeCount != 0 && World_Redirect() && particle_kind == 0 && !particle_raster_lit &&
		fall == nullptr && sky_draw == 0 && c.fall[0].x <= 0.0f && (c.ps_flags.w & SHADOW_RECEIVE_PRELIT) != 0) {
		// (Dynamically lit draws come out NONE, but for the lit level meshes whose colour is the vertex colour alone.)
		const RelitBakeSource bake = Rt_Bake_Source((FVF & D3DFVF_DIFFUSE) != 0);
		if (bake.kind != RelitBake::NONE || relit_pass) {
			c.relit = { relit_pass ? 3.0f : bake.kind == RelitBake::LIGHTMAP ? 2.0f : 1.0f, RelitProbeBlend, RelitProbeGain, float(RelitDebug) };
			c.relit_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f + RelitProbeFloor : 0.0f };
			c.relit_sun_color = { SunColor[0] * RelitProbeMoon, SunColor[1] * RelitProbeMoon, SunColor[2] * RelitProbeMoon, RelitProbeKeep };
			c.relit_tint = { RelitProbeTint[0], RelitProbeTint[1], RelitProbeTint[2], RelitProbeBound };
			c.inverse_view = Rigid_Inverse(view);
		}
	}
	bool tib_map = false;
	GpuImage *tib_soil = nullptr;
	// Tiberium (with the Grass option): crystal shading on the level's crystal meshes, dried-out, cracked soil.
	if (GrassOn && fall == nullptr && World_Redirect() && HaveWorldCamera && Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE &&
		(StageStates[0][D3DTSS_TEXCOORDINDEX] >> 16) == 0 &&
		(RenderStates[D3DRS_ALPHABLENDENABLE] == 0 || RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA ||
		RenderStates[D3DRS_DESTBLEND] == D3DBLEND_SRCCOLOR)) {
		const Texture *texture = static_cast<Texture *>(Textures[0]);
		if (texture->Crystal || texture->Tiberium) {
			c.inverse_view = Rigid_Inverse(view);
			c.particle_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f : 0.0f };
			c.fall[0].x = texture->Crystal ? 5.0f : 6.0f;
			c.fall[0].y = (texture->Crystal ? texture->Name.compare(0, 8, "tiber_02") != 0 : texture->Cracked) ? 1.0f : 0.0f;
			// The field's soil is the ground around it (as the second texture), its crystals are in TibMap (vk_grass.cpp).
			const auto piece = texture->Cracked ? TibPieceOf.find(Tib_Piece_Key(Grass_Draw_Key(start_index, index_count), RenderStates[D3DRS_ALPHABLENDENABLE] != 0)) : TibPieceOf.end();
			if (piece != TibPieceOf.end() && TibMapValid && StageStates[1][D3DTSS_COLOROP] == D3DTOP_DISABLE) {
				tib_map = true;
				c.fall[0].w = 1.0f;
				// The crystals' sun shadows on the soil (vk_tib_shadow.h, cracks.glsl Tib_Shadow).
				static const float tib_shadow = Tib_Shadow_Base(getenv("OPENW3D_TIB_SHADOW"));
				c.fall[2].z = SunValid ? Tib_Shadow_Strength(tib_shadow, WeatherValid && Weather.night) : 0.0f;
				const int soil = TibPieces[piece->second].Soil;
				tib_soil = soil >= 0 ? TibSoils[size_t(soil)].Image->Get_Gpu_Image() : nullptr;
				if (tib_soil != nullptr && tib_soil->View != VK_NULL_HANDLE) {
					const float *map = TibSoils[size_t(soil)].Map;
					c.fall[0].z = 1.0f;
					c.fall[1] = { map[0], map[1], map[2], map[3] };
					c.fall[2].x = map[4];
					c.fall[2].y = map[5];
				}
			}
		}
	}
	if (sky_draw != 0) {
		c.inverse_view = Rigid_Inverse(view);
		c.particle_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f : 0.0f };
		// (the sky draw returns before any texture stage: bump_matrix carries the clear sky's colours)
		Weather_Sky_Constants(sky_draw, &c.inverse_view._41, &c.fall[0].x, &c.tfactor.x, &c.particle_ambient.x, &c.bump_matrix[0].x);
	}
	if (fall != nullptr) {
		float base = fall->Lo[2];
		int found = 0;
		for (unsigned i = 0; i < FALL_LINES; ++i) {
			if (fall->Found[i]) {
				base = (found == 0 ? 0.0f : base * float(found)) + fall->Base[i][2];
				base /= float(++found);
			}
		}
		c.inverse_view = Rigid_Inverse(view);
		c.particle_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f : 0.0f };
		c.particle_ambient = To_Vec4(D3DCOLOR(RtGlobalAmbient));
		c.fall[0] = { static_cast<Texture *>(Textures[0])->Fall ? 1.0f : 2.0f, Rt_Wave_Time(), fall->FlowV ? 1.0f : 0.0f, fall->Sign };
		c.fall[1] = { fall->CrossLo, fall->CrossHi, fall->CrossMetres, fall->FlowMetres };
		c.fall[2] = { base, fall->Hi[2], Transforms[D3DTS_TEXTURE0]._31, Transforms[D3DTS_TEXTURE0]._32 };
		if (fall->SprayFrame != uint32_t(FrameNumber) && FallPending == nullptr) {
			fall->SprayFrame = uint32_t(FrameNumber);
			DrawConstants s = c;
			s.world_view = view;
			s.motion_delta = {};
			s.motion_misc.z = s.motion_misc.w = 0.0f;
			s.vs_flags.x = (vs & (VS_FOG | VS_RANGE_FOG)) | VS_HAS_DIFFUSE;
			s.tex_gen[0] = { 0, 0, 0, 4 };
			s.tex_gen[1] = { 1, 0, 0, 2 };
			s.stage_misc[0].z = 0;
			s.particle_params = { 0.0f, 0.0f, 0.0f, 0.0f };
			FallPending = fall;
			FallPendingConstants.assign(reinterpret_cast<const uint8_t *>(&s), reinterpret_cast<const uint8_t *>(&s + 1));
			FallPendingStates.assign(std::begin(RenderStates), std::end(RenderStates));
		}
	}
	if (rock) {
		c.inverse_view = Rigid_Inverse(view);
		c.particle_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f : 0.0f };
		memcpy(&c.fall[0], rock_data.Params, sizeof(rock_data.Params));
		// (ffp_disp.tese: the displacement height in metres, read per draw so RockDisplacementHeight needs no rebuild)
		// fall[2].y: the share of its distance from the camera a place may move at most (Displace_Near_Share).
		// fall[2].z: terrain mapping (terrain.glsl): the picture's size, texture units per metre (0: no sides).
		const float terrain_scale = TerrainOn ? Terrain_Scale(vertex_begin, num_vertices, min_index, index_begin, index_size, index_count,
			RenderStates[D3DRS_ALPHABLENDENABLE] != 0) : 0.0f;
		// fall[2].w: the picture's stage (rock.glsl, terrain.glsl): 0, or 1 on a lightmapped draw (Surface_Picture_Stage).
		c.fall[2] = { displaced ? float(Displace_Height_Now()) * 0.01f : 0.0f, Displace_Near_Share(), std::max(terrain_scale, 0.0f),
			float(rock_data.PictureStage) };
		if (rock_data.Params[0][0] > -1.5f) {
			c.motion_misc.w = 0.0f;		// its own fine detail instead
		}
	}
	if (terrain) {
		c.inverse_view = Rigid_Inverse(view);
		c.particle_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f : 0.0f };
		memcpy(&c.fall[0], terrain_data.Params, sizeof(terrain_data.Params));
		c.fall[2] = { 0.0f, 0.0f, 0.0f, float(terrain_data.PictureStage) };		// (w: the picture's stage, as for rock)
	}
	if (water_raster) {
		// (ffp_common.glsl fall[]: 9 raster water; material_sun_color carries the sun's colour, material.z stays 0)
		static const float strength = getenv("OPENW3D_WATER_RASTER_STRENGTH") ? float(atof(getenv("OPENW3D_WATER_RASTER_STRENGTH"))) : 1.0f;
		const float fallback_horizon[3] = { 0.55f, 0.60f, 0.68f }, fallback_sky[3] = { 0.30f, 0.42f, 0.60f };
		const float *horizon = WeatherValid ? Weather.horizon : fallback_horizon;
		const float *zenith = WeatherValid ? Weather.sky : fallback_sky;
		c.inverse_view = Rigid_Inverse(view);
		c.particle_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid ? 1.0f : 0.0f };
		const bool alpha_blended = RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && RenderStates[D3DRS_SRCBLEND] == D3DBLEND_SRCALPHA &&
			RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA;
		c.fall[0] = { 9.0f, Rt_Wave_Time(), (water_depth ? 1.0f : 0.0f) + (alpha_blended ? 2.0f : 0.0f), strength };
		c.fall[1] = { horizon[0], horizon[1], horizon[2], WaterClarity };
		c.fall[2] = { zenith[0], zenith[1], zenith[2], WaterWaves };
		c.material_sun_color = { SunColor[0], SunColor[1], SunColor[2], WeatherValid && Weather.night ? 1.0f : 0.0f };
		c.motion_misc.w = 0.0f;		// (no ground detail on it)
	}
	// Wet sand along shores (vk_shore.h, ffp.frag Shore_Wet): the level's own prelit ground and buildings get the water bodies
	// around the camera; the shader wets only level ground near a body's level. Not the water itself, the sky, waterfalls,
	// tiberium or additive draws.
	bool shore_map = false;
	if (ShoreStrength > 0.0f && WaterWanted && !ShoreBodies.empty() && !water_plane && fall == nullptr && sky_draw == 0 &&
		DrawLighting == RhiDrawLighting::BAKED && World_Redirect() && HaveWorldCamera && type == D3DPT_TRIANGLELIST && !Debug_Draw() &&
		TraceMode != RhiTraceMode::SHADOW_ONLY && memcmp(&view, &WorldView, sizeof(D3DMATRIX)) == 0 &&
		!(RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_ONE) &&
		!(Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE && (static_cast<Texture *>(Textures[0])->Crystal ||
			static_cast<Texture *>(Textures[0])->Tiberium))) {
		c.inverse_view = Rigid_Inverse(view);
		if ((FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZ && Indices != nullptr) {
			// (The index range belongs to the key: a mesh draws its polygons in one draw per texture over the same vertices, and
			// the seabed under a beach is often not the first of them.)
			uint64_t key = Hash(Hash(Hash(Hash(Hash(Hash(Stream->Storage.Id, Stream->Storage.Version), vertex_begin), num_vertices),
				Indices->Storage.Id), index_begin), index_count);
			uint32_t bits[12];
			for (int row = 0; row < 4; ++row) {
				memcpy(&bits[row * 3], &world.m[row][0], 12);
			}
			for (uint32_t value : bits) {
				key = Hash(key, value);
			}
			FallGeometry geometry = {};
			geometry.Vertices = Stream->Storage.Data.data() + vertex_begin;
			geometry.Stride = StreamStride;
			geometry.Count = num_vertices;
			geometry.Indices = Indices != nullptr ? Indices->Storage.Data.data() + index_begin : nullptr;
			geometry.IndexSize = index_size;
			geometry.IndexCount = index_count;
			geometry.MinIndex = min_index;
			geometry.World = &world;
			geometry.Uv = geometry.Color = -1;
			Shore_Note_Ground(key, geometry);
		}
		Shore_Update_Map();
		shore_map = ShoreMap.View != VK_NULL_HANDLE && particle_kind == 0 && fall == nullptr && !water_depth;
		c.shore_map = shore_map ? Vec4{ ShoreShownOrigin[0], ShoreShownOrigin[1], 1.0f / ShoreShownExtent[0], 1.0f / ShoreShownExtent[1] } :
			Vec4{ 0.0f, 0.0f, 0.0f, 0.0f };
		if (ShorePickedFrame != FrameNumber) {
			ShorePickedFrame = FrameNumber;
			ShorePickedCount = Shore_Pick(ShoreBodies, c.inverse_view._41, c.inverse_view._42, ShorePicked);
		}
		float levels[SHORE_MAX_BODIES];
		for (int i = 0; i < SHORE_MAX_BODIES; ++i) {
			const bool used = i < ShorePickedCount;
			levels[i] = used ? ShorePicked[i].Level : SHORE_NO_LEVEL;
			c.shore_box[i] = used ? Vec4{ ShorePicked[i].Lo[0], ShorePicked[i].Lo[1], ShorePicked[i].Hi[0], ShorePicked[i].Hi[1] } : Vec4{ 0.0f, 0.0f, 0.0f, 0.0f };
		}
		const float fallback_horizon[3] = { 0.55f, 0.60f, 0.68f }, fallback_sky[3] = { 0.30f, 0.42f, 0.60f };
		const float *horizon = WeatherValid ? Weather.horizon : fallback_horizon;
		const float *zenith = WeatherValid ? Weather.sky : fallback_sky;
		static const int shore_debug = getenv("OPENW3D_SHORE_WET_DEBUG") ? atoi(getenv("OPENW3D_SHORE_WET_DEBUG")) : 0;
		static const float shore_reach = getenv("OPENW3D_SHORE_WET_DISTANCE") ?
			std::min(std::max(float(atof(getenv("OPENW3D_SHORE_WET_DISTANCE"))), 2.0f), 6.0f) : SHORE_WET_DISTANCE;
		c.shore = { ShoreStrength, Rt_Wave_Time(), float(shore_debug), shore_reach };
		c.shore_level = { levels[0], levels[1], levels[2], levels[3] };
		c.shore_sky = { horizon[0] * 0.6f + zenith[0] * 0.4f, horizon[1] * 0.6f + zenith[1] * 0.4f, horizon[2] * 0.6f + zenith[2] * 0.4f, 0.0f };
		c.shore_sun = { SunDirection[0], SunDirection[1], SunDirection[2], SunValid && !(WeatherValid && Weather.night) ? 1.0f : 0.0f };
		c.shore_sun_color = { SunColor[0], SunColor[1], SunColor[2], 0.0f };
	}
	// Parallax mapping (vk_parallax.h, ffp.frag PARALLAX): world draws of plain pictures with the setup's relief (Prepare_Textures),
	// not the special materials (falls, sky, crystals, cracked soil, water, particles), not rock or terrain (rock.glsl has its
	// own relief). The relief is shaded toward the sun here only where neither the raster bump (lit draws with Bump maps: ffp.frag
	// leaves it to Bump_Factor) nor the RT relight's surface detail (it marches the same relief, rt_relight.comp) shades it.
	DrawParallaxActive = false;
	if (DrawParallaxMap != nullptr && DrawParallaxDepth > 0.0f && World_Redirect() && HaveWorldCamera && !Debug_Draw() && particle_kind == 0 &&
		!particle_raster_lit && fall == nullptr && sky_draw == 0 && c.fall[0].x == 0.0f && !rock && !terrain && !tib_map && c.dirt.x <= 0.0f) {
		DrawParallaxActive = true;
		const bool rt_detail = vkrhi::Relight_Shades_Relief(RtEnabled && RtRelightBump > 0.0f, DrawParallaxStage == 1 && !BumpLightmappedOn, RelitWorldOn);
		float sun[3] = { 0.0f, 0.0f, 0.0f };
		if (SunValid) {
			for (int j = 0; j < 3; ++j) {		// world -> camera (D3D row vectors: rotation part of the view matrix)
				sun[j] = SunDirection[0] * view.m[0][j] + SunDirection[1] * view.m[1][j] + SunDirection[2] * view.m[2][j];
			}
		}
		const Vec4 ambient = To_Vec4(D3DCOLOR(RtGlobalAmbient));
		const float ambient_luma = 0.299f * ambient.x + 0.587f * ambient.y + 0.114f * ambient.z + 0.02f;
		const float sun_luma = 0.299f * SunColor[0] + 0.587f * SunColor[1] + 0.114f * SunColor[2];
		const bool night = WeatherValid && Weather.night;
		c.parallax = { DrawParallaxDepth, rt_detail ? 0.0f : 1.0f, sun_luma, ambient_luma };
		c.parallax_sun = { sun[0], sun[1], sun[2], SunValid && !night ? 1.0f : 0.0f };
		c.wear_info.y = float(DrawParallaxStage);		// (ffp.frag: the stage whose UV the march moves)
		// Draws of each kind so far, logged at 1, 2, 4, 8, ... (how many draws a level marches on its lightmapped walls).
		static uint64_t counts[2] = { 0, 0 };
		const uint64_t count = ++counts[DrawParallaxStage];
		if ((count & (count - 1)) == 0) {
			Log("Parallax mapping: %s draw %llu (%s, depth %.2f cm, shading %s, sun %.2f, ambient %.2f; %llu plain, %llu lightmapped)%c",
				DrawParallaxStage == 1 ? "lightmapped" : "plain", (unsigned long long)count,
				static_cast<Texture *>(Textures[DrawParallaxStage])->Name.c_str(), DrawParallaxDepth * 100.0f,
				rt_detail ? "by the RT relight" : "raster", sun_luma, ambient_luma, (unsigned long long)counts[0], (unsigned long long)counts[1], 10);
		}
	}
	// Surface wear (vk_wear.h, ffp.frag WEAR): the static prelit draws Prepare_Textures picked, not the special materials (falls,
	// sky, crystals, water, particles), rock, terrain or tiberium. The height of the picture's setup map only where nothing else
	// uses the normal slot (no raster bump; parallax reads the same picture's map: Parallax_Shares_Height); the material map's AO only for stage 0's
	// picture with a material draw (it is that picture's map).
	DrawWearActive = false;
	if (DrawWearStage >= 0 && World_Redirect() && HaveWorldCamera && !Debug_Draw() && particle_kind == 0 && !particle_raster_lit &&
		fall == nullptr && sky_draw == 0 && c.fall[0].x == 0.0f && !rock && !terrain && !tib_map && c.dirt.x <= 0.0f && c.stage_color[DrawWearStage].x > 1) {
		const float strength = Surface_Wear_Strength();
		const bool height = DrawWearMap != nullptr && DrawNormalMap == nullptr && vkrhi::Parallax_Shares_Height(DrawParallaxActive, DrawParallaxStage, DrawWearStage);
		const bool material_ao = material_draw && DrawWearStage == 0;
		if (strength > 0.0f && (height || material_ao)) {		// (with neither there is nothing to read the cavities from)
			DrawWearActive = true;
			static const bool debug = getenv("OPENW3D_WEAR_DEBUG") != nullptr && atoi(getenv("OPENW3D_WEAR_DEBUG")) != 0;
			c.wear = { strength, height ? 1.0f : 0.0f, material_ao ? 1.0f : 0.0f, debug ? 1.0f : 0.0f };
			c.wear_info.x = float(DrawWearStage);		// (y: the parallax stage, set above)
			static bool logged = false;
			if (!logged) {
				logged = true;
				Log("Surface wear: first draw (%s, stage %d, height %s, material AO %s, strength %.2f)%c",
					static_cast<Texture *>(Textures[DrawWearStage])->Name.c_str(), DrawWearStage, height ? "yes" : "no",
					c.wear.z > 0.5f ? "yes" : "no", strength, 10);
			}
		}
	}
	memcpy(constants_ptr, &c, sizeof(c));

	/*
	** Record
	*/
	if (!World_Redirect()) {
		// Boundary tracking (vk_scene.cpp): the back buffer is drawn into; the depth buffer only if the draw tests
		// against it, writes it or uses stencil (2D draws keep depth on with ZFUNC ALWAYS and no writes).
		Native_Access(RenderTarget->Get_Gpu_Image(), true);
		if (DepthStencil != nullptr && Draw_Uses_Depth(RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE, RenderStates[D3DRS_ZFUNC],
				RenderStates[D3DRS_ZWRITEENABLE] != 0, RenderStates[D3DRS_STENCILENABLE] != 0)) {
			Native_Access(DepthStencil->Get_Gpu_Image(), true);
		}
	}
	Begin_Rendering();
	if (!Rendering) {
		++DrawSkips[1];
		return D3D_OK;
	}
	if (GrassOn && type == D3DPT_TRIANGLELIST && StreamOffset % StreamStride == 0) {
		Grass_Record_Draw(UINT(first_vertex), num_vertices, min_index, start_index, index_count);
	}
	if (type == D3DPT_TRIANGLELIST) {
		Shadow_Record_Caster(vertex_offset, uint32_t(index_offset / index_size), index_count, -int32_t(min_index),
			index_size == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16, vertex_begin, num_vertices, min_index, start_index);
	}
	if (ShadowFogOn && !ShadowFogValid) {
		Shadow_Fog_Record_Fog();		// the medium of the shadow-map fog (vk_shadow_fog.cpp)
	}
	if (Rt_Record_Draw(type, base_vertex, min_index, num_vertices, start_index, prim_count)) {
		return D3D_OK;		// environment-map pass replaced by ray traced reflections
	}
	if (TraceMode == RhiTraceMode::SHADOW_ONLY) {
		return D3D_OK;
	}
	VertexMotionDraw = vertex_motion;
	PnDraw = welded != nullptr;
	ParticleLitDraw = particle_lit;
	RockDrawOn = rock || terrain;
	DisplaceDraw = displaced;
	ParallaxDraw = DrawParallaxActive;
	WearDraw = DrawWearActive;
	RelitPassDraw = c.relit.x > 2.5f;
	LeanDraw = c.fall[0].x == 0.0f && c.particle_params.x <= 0.0f && c.particle_params.z <= 0.0f && c.dirt.x <= 0.0f;		// none of ffp.frag's special paths (LEAN)
	VkPipeline pipeline = Get_Pipeline(type);
	LeanDraw = false;
	VertexMotionDraw = false;
	PnDraw = false;
	ParticleLitDraw = false;
	RockDrawOn = false;
	DisplaceDraw = false;
	ParallaxDraw = false;
	WearDraw = false;
	RelitPassDraw = false;
	if (pipeline == VK_NULL_HANDLE) {
		++DrawSkips[2];
		return D3D_OK;
	}
	VkCommandBuffer cmd = Frames[FrameIndex].Main;
	VkBuffer ring = Frames[FrameIndex].Ring;
	if (pipeline != BoundPipeline) {
		vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
		BoundPipeline = pipeline;
	}

	// Viewport: flip Y so D3D's clip space maps onto Vulkan's framebuffer like it does in D3D.
	GpuImage *target = Color_Target();
	const D3DVIEWPORT9 viewport = Effective_Viewport();
	VkViewport vp;
	vp.x = float(viewport.X);
	vp.y = float(viewport.Y + viewport.Height);
	vp.width = float(viewport.Width);
	vp.height = -float(viewport.Height);
	vp.minDepth = viewport.MinZ;
	vp.maxDepth = viewport.MaxZ;
	VkRect2D scissor = { { 0, 0 }, { target->Width, target->Height } };
	Set_Viewport_Scissor(cmd, vp, scissor);

	const DWORD cull = Debug_Draw() ? D3DCULL_NONE : RenderStates[D3DRS_CULLMODE];
	Set_Raster_State(cmd, cull == D3DCULL_CCW ? VK_CULL_MODE_BACK_BIT : cull == D3DCULL_CW ? VK_CULL_MODE_FRONT_BIT : VK_CULL_MODE_NONE);

	const bool has_depth = DepthStencil != nullptr;
	const float bias = As_Float(RenderStates[D3DRS_DEPTHBIAS]);
	const float slope = As_Float(RenderStates[D3DRS_SLOPESCALEDEPTHBIAS]);
	// D3D9's bias is in normalized depth; Vulkan's constant factor is in units of the format's
	// minimum resolvable difference (2^-bits for UNORM; float formats approximated with 2^-23).
	float bias_scale = 16777216.0f;
	if (DepthStencil) {
		const VkFormat depth_format = Depth_Target()->Format;
		if (depth_format == VK_FORMAT_D16_UNORM || depth_format == VK_FORMAT_D16_UNORM_S8_UINT) {
			bias_scale = 65536.0f;
		} else if (depth_format == VK_FORMAT_D32_SFLOAT || depth_format == VK_FORMAT_D32_SFLOAT_S8_UINT) {
			bias_scale = 8388608.0f;
		}
	}
	Set_Depth_State(cmd, !Debug_Draw() && has_depth && RenderStates[D3DRS_ZENABLE] != D3DZB_FALSE, has_depth && RenderStates[D3DRS_ZWRITEENABLE] != 0,
		Compare_Op(RenderStates[D3DRS_ZFUNC]), bias * bias_scale, slope);

	const bool stencil = has_depth && RenderStates[D3DRS_STENCILENABLE] != 0;
	Set_Stencil_State(cmd, stencil, Stencil_Op(RenderStates[D3DRS_STENCILFAIL]), Stencil_Op(RenderStates[D3DRS_STENCILPASS]),
		Stencil_Op(RenderStates[D3DRS_STENCILZFAIL]), Compare_Op(RenderStates[D3DRS_STENCILFUNC]), RenderStates[D3DRS_STENCILMASK],
		RenderStates[D3DRS_STENCILWRITEMASK], RenderStates[D3DRS_STENCILREF]);
	const Vec4 blend_factor = To_Vec4(D3DCOLOR(RenderStates[D3DRS_BLENDFACTOR]));
	Set_Blend_Constants(cmd, blend_factor.x, blend_factor.y, blend_factor.z, blend_factor.w);

	// Descriptors
	VkDescriptorBufferInfo constants_info = { ring, constants_offset, sizeof(DrawConstants) };
	VkDescriptorImageInfo image_infos[2];
	for (int stage = 0; stage < 2; ++stage) {
		Texture *texture = static_cast<Texture *>(Textures[stage]);
		GpuImage *image = texture ? texture->Get_Gpu_Image() : nullptr;
		const bool usable = image && image->View != VK_NULL_HANDLE;
		image_infos[stage].imageView = usable ? image->View : DummyTexture.View;
		image_infos[stage].sampler = Get_Sampler(stage);
		image_infos[stage].imageLayout = VK_IMAGE_LAYOUT_GENERAL;
	}
	if (tib_soil != nullptr && tib_soil->View != VK_NULL_HANDLE) {
		image_infos[1] = { Get_Sampler(0), tib_soil->View, VK_IMAGE_LAYOUT_GENERAL };
	}
	if (sky_draw == 2) {
		image_infos[1] = { CloudSampler, CloudNoise.View, VK_IMAGE_LAYOUT_GENERAL };
	}
	VkDescriptorImageInfo normal_info = { Get_Sampler(0), DrawNormalMap != nullptr && DrawNormalMap->View != VK_NULL_HANDLE ? DrawNormalMap->View : FlatNormal.View, VK_IMAGE_LAYOUT_GENERAL };
	// The picture's own map is read with its stage's sampler: on a lightmapped draw stage 0's is the lightmap's (clamped), and
	// the picture's tiling UVs past 0..1 read the map's edge texels there as long streaks (td-8a089c captures).
	if (DrawParallaxActive && DrawNormalMap == nullptr) {
		normal_info = { Get_Sampler(unsigned(DrawParallaxStage)), DrawParallaxMap->View, VK_IMAGE_LAYOUT_GENERAL };		// (the height for the march; stage_misc[0].z stays 0: no raster bump)
	}
	if (DrawWearActive && DrawNormalMap == nullptr && DrawWearMap != nullptr && !DrawParallaxActive) {
		normal_info = { Get_Sampler(unsigned(DrawWearStage)), DrawWearMap->View, VK_IMAGE_LAYOUT_GENERAL };		// (the height for the grime, wear.y)
	}
	if (tib_map) {
		normal_info = { PointClamp, TibMap.View, VK_IMAGE_LAYOUT_GENERAL };
	}
	if (rock) {
		normal_info = { Get_Sampler(0), Rock_Map()->View, VK_IMAGE_LAYOUT_GENERAL };
	}
	if (sky_draw == 2) {
		normal_info = { PointClamp, CloudBlue.View != VK_NULL_HANDLE ? CloudBlue.View : DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };		// (sky_clouds.glsl CLOUD_BLUE)
	}
	VkDescriptorImageInfo particle_depth_info = { PointClamp, particle_kind != 0 || fall != nullptr || water_depth ? ParticleDepth.View : DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };
	if (shore_map) {
		particle_depth_info = { LinearClamp, ShoreMap.View, VK_IMAGE_LAYOUT_GENERAL };		// (the shore's distance map, vk_shore.h)
	}
	VkDescriptorImageInfo shadow_map_info;
	VkDescriptorBufferInfo shadow_state_info;
	Shadow_Descriptors(constants_offset, shadow_map_info, shadow_state_info);
	const VkDescriptorImageInfo material_info = { Get_Sampler(0), material_draw ? DrawMaterialMap->View : DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo detail_info = { detail_draw ? DetailSampler : PointClamp, detail_draw ? DrawDetailTile->View : DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorBufferInfo probe_info = Relit_Probe_Descriptor();
	VkWriteDescriptorSet writes[10] = {};
	writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &constants_info, nullptr };
	writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 1, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &image_infos[0], nullptr, nullptr };
	writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &image_infos[1], nullptr, nullptr };
	writes[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &normal_info, nullptr, nullptr };
	writes[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &particle_depth_info, nullptr, nullptr };
	writes[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shadow_map_info, nullptr, nullptr };
	writes[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 6, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &shadow_state_info, nullptr };
	writes[7] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 7, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &material_info, nullptr, nullptr };
	writes[8] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 8, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &detail_info, nullptr, nullptr };
	writes[9] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 9, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &probe_info, nullptr };
	const VkPipelineLayout draw_layout = particle_lit ? ParticlePipelineLayout : PipelineLayout;
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, draw_layout, 0, 10, writes);
	if (particle_lit) {
		vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ParticlePipelineLayout, 1, 1, &ParticleSets[FrameIndex], 0, nullptr);
	}

	const VkBuffer vertex_buffers[4] = { ring, DefaultAttributes, vertex_motion ? ring : DefaultAttributes, ring };
	const VkDeviceSize vertex_offsets[4] = { vertex_offset, 0, vertex_motion ? motion_offset : 0, welded_offset };
	vkCmdBindVertexBuffers(cmd, 0, welded || rock || terrain ? 4 : (vertex_motion ? 3 : 2), vertex_buffers, vertex_offsets);
	// The ring stays bound as the index buffer at offset 0 (one bind per index type); the draw's indices start at
	// first_index (Allocate_Ring aligns to 16 bytes, a multiple of either index size).
	const VkIndexType index_type = index_size == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
	if (DrawShadow.IndexBuffer.Update({ uint64_t(ring), uint64_t(index_type) })) {
		vkCmdBindIndexBuffer(cmd, ring, 0, index_type);
	}
	const uint32_t first_index = uint32_t(index_offset / index_size);
	// Ring vertex 0 is buffer vertex (base_vertex + min_index); index i addresses base_vertex + i.
	vkCmdDrawIndexed(cmd, index_count, 1, first_index, -int32_t(min_index), 0);
	return D3D_OK;
}

/*
** The foam on the pool and the mist of the waterfall drawn last (see FallPending), with its blend and depth states.
*/
void Device::Fall_Draw_Spray(void)
{
	FallMesh *fall = FallPending;
	FallPending = nullptr;
	if (fall == nullptr || !World_Redirect() || !HaveWorldCamera || DepthStencil == nullptr || !Particle_Depth_Copied_This_Frame(ParticleDepthCopy, FrameNumber)) {
		return;
	}
	size_t foam_vertices = 0;
	Fall_Build_Spray(*fall, FallSpray, foam_vertices);
	if (FallSpray.empty()) {
		return;
	}
	VkDeviceSize vertex_offset, constants_offset[2];
	uint8_t *vertices = Allocate_Ring(FallSpray.size() * sizeof(FallVertex), 16, vertex_offset);
	uint8_t *constants[2] = { Allocate_Ring(sizeof(DrawConstants), UniformAlignment, constants_offset[0]),
		Allocate_Ring(sizeof(DrawConstants), UniformAlignment, constants_offset[1]) };
	if (!vertices || !constants[0] || !constants[1]) {
		return;
	}
	memcpy(vertices, FallSpray.data(), FallSpray.size() * sizeof(FallVertex));
	DrawConstants c;
	memcpy(&c, FallPendingConstants.data(), sizeof(c));
	for (int part = 0; part < 2; ++part) {
		c.fall[0].x = part == 0 ? 4.0f : 3.0f;		// foam, mist (ffp_common.glsl)
		memcpy(constants[part], &c, sizeof(c));
	}

	DWORD states[sizeof(RenderStates) / sizeof(RenderStates[0])];
	memcpy(states, RenderStates, sizeof(states));
	memcpy(RenderStates, FallPendingStates.data(), sizeof(states));
	const auto fvf = FVF;
	const auto stride = StreamStride;
	const bool layer = SurfaceLayerDraw;
	FVF = D3DFVF_XYZ | D3DFVF_DIFFUSE | D3DFVF_TEX1 | D3DFVF_TEXCOORDSIZE4(0);
	StreamStride = sizeof(FallVertex);
	SurfaceLayerDraw = false;
	Begin_Rendering();
	VkPipeline pipeline = Rendering ? Get_Pipeline(D3DPT_TRIANGLELIST) : VK_NULL_HANDLE;
	const DWORD depth_func = RenderStates[D3DRS_ZFUNC];
	memcpy(RenderStates, states, sizeof(states));
	FVF = fvf;
	StreamStride = stride;
	SurfaceLayerDraw = layer;
	if (pipeline == VK_NULL_HANDLE) {
		return;
	}
	VkCommandBuffer cmd = Frames[FrameIndex].Main;
	VkBuffer ring = Frames[FrameIndex].Ring;
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
	BoundPipeline = pipeline;
	const GpuImage *target = Color_Target();
	const VkViewport vp = { 0.0f, float(target->Height), float(target->Width), -float(target->Height), 0.0f, 1.0f };
	const VkRect2D scissor = { { 0, 0 }, { target->Width, target->Height } };
	Set_Viewport_Scissor(cmd, vp, scissor);
	Set_Raster_State(cmd, VK_CULL_MODE_NONE);
	Set_Depth_State(cmd, true, false, Compare_Op(depth_func), 0.0f, 0.0f);
	Set_Stencil_State(cmd, false, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xffu, 0xffu, 0u);
	Set_Blend_Constants(cmd, 0.0f, 0.0f, 0.0f, 0.0f);

	VkDescriptorBufferInfo constants_info = { ring, 0, sizeof(DrawConstants) };
	const VkDescriptorImageInfo white = { PointClamp, DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo depth = { PointClamp, ParticleDepth.View, VK_IMAGE_LAYOUT_GENERAL };
	VkDescriptorImageInfo shadow_map_info;
	VkDescriptorBufferInfo shadow_state_info;
	Shadow_Descriptors(constants_offset[0], shadow_map_info, shadow_state_info);
	const VkDescriptorBufferInfo probe_info = Relit_Probe_Descriptor();
	VkWriteDescriptorSet writes[10] = {};
	writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &constants_info, nullptr };
	writes[9] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 9, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &probe_info, nullptr };
	writes[7] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 7, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &white, nullptr, nullptr };
	writes[8] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 8, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &white, nullptr, nullptr };
	for (uint32_t i = 1; i < 5; ++i) {
		writes[i] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, i, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, i == 4 ? &depth : &white, nullptr, nullptr };
	}
	writes[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &shadow_map_info, nullptr, nullptr };
	writes[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 6, 0, 1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr, &shadow_state_info, nullptr };
	const VkBuffer buffers[2] = { ring, DefaultAttributes };
	const VkDeviceSize offsets[2] = { vertex_offset, 0 };
	vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
	const uint32_t first[3] = { 0, uint32_t(foam_vertices), uint32_t(FallSpray.size()) };
	for (int part = 0; part < 2; ++part) {
		if (first[part + 1] > first[part]) {
			constants_info.offset = constants_offset[part];
			vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, PipelineLayout, 0, 10, writes);
			vkCmdDraw(cmd, first[part + 1] - first[part], 1, first[part], 0);
		}
	}
}

/*
** Smooth silhouettes: the welded normals and smoothness weights of a draw's vertices (vk_weld.h). Welded per buffer
** version over the buffer's last lock when the draw lies in it (the skins' shared dynamic buffer: once per lock, over
** what that lock wrote), else over the whole buffer. The grouping of coincident vertices is kept per buffer and reused
** while it holds (WeldGroups), per welded vertex count: a lock of the same skins has the same count each frame, wherever
** in the buffer it lands. OPENW3D_PN_WELD_RANGE=0 always welds the whole buffer from scratch (the behaviour
** before 2026-12-27, for comparisons).
*/
const float *Device::Get_Welded_Normals(const Buffer &buffer, unsigned stride, size_t first_vertex, size_t num_vertices)
{
	static const bool range_on = getenv("OPENW3D_PN_WELD_RANGE") == nullptr || atoi(getenv("OPENW3D_PN_WELD_RANGE")) != 0;
	WeldCache &cache = Welds[&buffer];
	cache.LastFrame = uint32_t(FrameNumber);
	if (cache.Id == buffer.Id && cache.Version == buffer.Version && cache.Stride == stride && !cache.Normals.empty() &&
		first_vertex >= cache.First && first_vertex + num_vertices <= cache.First + cache.Count) {
		return cache.Normals.data() + (first_vertex - cache.First) * 4;
	}
	const double weld_start = Perf_Log_On() ? Perf_Now() : 0.0;
	const WeldRange range = range_on ? Weld_Range(buffer.LockBegin, buffer.LockEnd, buffer.Data.size(), stride, first_vertex, num_vertices) :
		WeldRange{ 0, buffer.Data.size() / stride };
	cache.Id = buffer.Id;
	cache.Version = buffer.Version;
	cache.Stride = stride;
	cache.First = range.First;
	cache.Count = range.Count;
	cache.Normals.resize(std::max<size_t>(range.Count, 1) * 4);
	Weld_Normals(buffer.Data.data() + range.First * stride, range.Count, stride, cache.Normals.data(), WeldWork, range_on ? &Use_Weld_Groups(cache.Groups, range.Count, uint32_t(FrameNumber)) : nullptr);
	// Forget buffers not drawn for a while (their memory, and addresses that may be reused), and groupings of vertex
	// counts not welded for a while (the shared skin buffer is drawn every frame, its lock counts keep changing).
	if ((FrameNumber & 255) == 0) {
		for (auto it = Welds.begin(); it != Welds.end();) {
			if (uint32_t(FrameNumber) - it->second.LastFrame > 600 && &it->second != &cache) {
				it = Welds.erase(it);
			} else {
				Prune_Weld_Groups(it->second.Groups, uint32_t(FrameNumber), WELD_GROUPS_KEPT_FRAMES);
				++it;
			}
		}
	}
	if (Perf_Log_On()) {
		PerfDraw.Add_Weld(range.Count, Perf_Now() - weld_start);
	}
	return cache.Normals.data() + (first_vertex - cache.First) * 4;
}

/*
** Lit particles: the particle vertex shader traces against this frame slot's TLAS (built FRAME_COUNT
** frames ago; rebuilt only after the world pass) and reads its lights and light grid (set 1).
*/
void Device::Create_Particle_Lighting(void)
{
	LitParticles = false;
	RasterLitParticles = false;
	const char *light = getenv("OPENW3D_PARTICLE_LIGHT");
	const ParticleLightMode mode = Particle_Light_Mode(SoftParticles, RtLayout != VK_NULL_HANDLE, light == nullptr || atoi(light) != 0);
	if (mode == PARTICLE_LIGHT_RASTER) {
		RasterLitParticles = true;		// no resources: ffp.frag lights them from the draw constants
		return;
	}
	if (mode != PARTICLE_LIGHT_RT) {
		return;
	}
	const char *glow = getenv("OPENW3D_PARTICLE_GLOW");		// strength of the per-pixel sun light with RT (0 off, default 1)
	ParticleGlowStrength = glow != nullptr ? std::min(std::max(float(atof(glow)), 0.0f), PARTICLE_GLOW_STRENGTH_MAX) : 1.0f;
	const VkDescriptorSetLayoutBinding bindings[3] = {
		{ 0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr },
		{ 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr },
		{ 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_VERTEX_BIT, nullptr },
	};
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.bindingCount = 3;
	set_info.pBindings = bindings;
	if (vkCreateDescriptorSetLayout(Dev, &set_info, nullptr, &ParticleSetLayout) != VK_SUCCESS) {
		return;
	}
	const VkDescriptorSetLayout layouts[2] = { SetLayout, ParticleSetLayout };
	VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	layout_info.setLayoutCount = 2;
	layout_info.pSetLayouts = layouts;
	if (vkCreatePipelineLayout(Dev, &layout_info, nullptr, &ParticlePipelineLayout) != VK_SUCCESS) {
		return;
	}
	const VkDescriptorPoolSize sizes[2] = {
		{ VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, FRAME_COUNT },
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 2 * FRAME_COUNT },
	};
	VkDescriptorPoolCreateInfo pool_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
	pool_info.maxSets = FRAME_COUNT;
	pool_info.poolSizeCount = 2;
	pool_info.pPoolSizes = sizes;
	if (vkCreateDescriptorPool(Dev, &pool_info, nullptr, &ParticlePool) != VK_SUCCESS) {
		return;
	}
	VkDescriptorSetLayout set_layouts[FRAME_COUNT];
	for (unsigned i = 0; i < FRAME_COUNT; ++i) {
		set_layouts[i] = ParticleSetLayout;
	}
	VkDescriptorSetAllocateInfo alloc = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
	alloc.descriptorPool = ParticlePool;
	alloc.descriptorSetCount = FRAME_COUNT;
	alloc.pSetLayouts = set_layouts;
	if (vkAllocateDescriptorSets(Dev, &alloc, ParticleSets) != VK_SUCCESS) {
		return;
	}
	VkShaderModuleCreateInfo module_info = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO };
	module_info.codeSize = sizeof(ffp_particle_vert_spv);
	module_info.pCode = ffp_particle_vert_spv;
	if (vkCreateShaderModule(Dev, &module_info, nullptr, &ParticleVertexShader) != VK_SUCCESS) {
		return;
	}
	LitParticles = true;
}

void Device::Destroy_Particle_Lighting(void)
{
	if (ParticleVertexShader) vkDestroyShaderModule(Dev, ParticleVertexShader, nullptr);
	if (ParticlePool) vkDestroyDescriptorPool(Dev, ParticlePool, nullptr);
	if (ParticlePipelineLayout) vkDestroyPipelineLayout(Dev, ParticlePipelineLayout, nullptr);
	if (ParticleSetLayout) vkDestroyDescriptorSetLayout(Dev, ParticleSetLayout, nullptr);
	ParticleVertexShader = VK_NULL_HANDLE;
	ParticlePool = VK_NULL_HANDLE;
	ParticlePipelineLayout = VK_NULL_HANDLE;
	ParticleSetLayout = VK_NULL_HANDLE;
	for (unsigned i = 0; i < FRAME_COUNT; ++i) {
		ParticleSets[i] = VK_NULL_HANDLE;
		ParticleSetValid[i] = false;
	}
	LitParticles = false;
	RasterLitParticles = false;
}

} // namespace vkrhi
