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
** Ray tracing scene (Phase 4): acceleration structures built from the world pass's own draws.
**
** The engine has no scene description the RHI could use, so the backend collects it from the draws:
** every opaque, depth-writing triangle-list draw of the world pass (the same set that defines the
** depth buffer) becomes a TLAS instance of a BLAS made from exactly the vertices and indices it drew,
** with its world transform.
**
** - BLASes are keyed by (vertex buffer, its version, index buffer, its version, draw range) and built
**   once; static level geometry is drawn the same way every frame, so after the first frames nothing
**   is rebuilt. Entries unused for a while (seconds, vk_rt_residency.h) are freed.
** - Dynamic vertex buffers (CPU-skinned characters) change every frame. A skin is named by its range of its
**   container's index buffer (each skinned mesh instance owns one), not by where this frame put its vertices: its
**   BLAS is built once (ALLOW_UPDATE) and refitted to the new pose every frame, with a full rebuild every
**   RtSkinRebuildFrames frames and after a frame without it ("skin refit"). OPENW3D_RT_SKIN_REFIT=0: built for the
**   frame that drew them and freed after it (PREFER_FAST_BUILD both ways).
** - Draws made with another camera than the world camera (the first-person weapon) are left out.
** - Instances carry the surface's lighting class (RhiDrawLighting) and whether it is level geometry
**   (RhiDevice::SetDrawLevel), see vk_rt_instance.h: mask RT_MASK_STATIC for prelit, unknown and level
**   surfaces (Glacier's runtime-lit mountain included), RT_MASK_DYNAMIC for dynamically lit units; custom
**   index bit RT_CUSTOM_DYNAMIC for every dynamically lit surface.
** - The TLAS is rebuilt every frame from the instances seen in that frame (deduplicated: multi-pass
**   materials draw the same mesh several times).
** - Builds and the TLAS run when the world pass ends, before the upscaler, so the passes that trace
**   rays see this frame's scene.
*/

#include "vk_device.h"
#include "vk_clouds.h"
#include "vk_parallax.h"
#include "vk_rt_blas_batch.h"
#include "vk_rt_skin_refit.h"
#include "vk_rt_instance.h"
#include "vk_rt_residency.h"
#include "vk_rt_exposure.h"
#include "vk_rt_targets.h"
#include "vk_water_raster.h"
#include "vk_terrain.h"
#include "vk_glass.h"
#include "vk_skin.h"
#include "vk_headlights.h"
#include "vk_ceiling_fixture.h"
#include "../rhi_glow.h"
#include "../../hdtexture.h"
#include "rt_debug_comp.h"
#include "rt_lighting_comp.h"
#include "rt_denoise_comp.h"
#include "rt_composite_comp.h"
#include "rt_reflect_comp.h"
#include "rt_gi_comp.h"
#include "rt_gi_apply_comp.h"
#include "rt_relight_comp.h"
#include "rt_relight_apply_comp.h"

#include <algorithm>
#include <string>
#include <chrono>
#include <cmath>
#include <cstring>

namespace vkrhi {

bool Rt_Invert(const D3DMATRIX &in, D3DMATRIX &out);	// vk_upscale.cpp
VkPipeline Rt_Compute_Pipeline(VkDevice device, VkPipelineLayout layout, const uint32_t *code, size_t size,
	const VkSpecializationInfo *specialization = nullptr);

namespace {

const uint32_t RT_SKIN_EVICT_FRAMES = 30;	// a refitted skin not drawn for this long is freed
const VkDeviceSize RT_BLAS_SCRATCH_POOL = 16ull * 1024 * 1024;	// BLAS batch scratch up to this size is kept per frame slot
// OPENW3D_RT_SKIN_REFIT=0: skins get a new BLAS every frame (the path before refitting). OPENW3D_RT_SKIN_REBUILD=n: full
// rebuild of a refitted skin every n frames (RT_SKIN_REBUILD_FRAMES, vk_rt_skin_refit.h).
const bool RtSkinRefit = !(getenv("OPENW3D_RT_SKIN_REFIT") && atoi(getenv("OPENW3D_RT_SKIN_REFIT")) == 0);
const uint32_t RtSkinRebuildFrames = getenv("OPENW3D_RT_SKIN_REBUILD") ? uint32_t(std::max(1, atoi(getenv("OPENW3D_RT_SKIN_REBUILD")))) : RT_SKIN_REBUILD_FRAMES;
const uint32_t RT_CUSTOM_SUNLIT = 2;		// drawn with the sun among its lights
const uint32_t RT_REFLECT_WATER = 1;		// mirror-like: Fresnel blend towards the reflection
const uint32_t RT_REFLECT_ENV = 2;		// environment-mapped (shiny): the reflection is added, like the env pass
const uint32_t RT_REFLECT_GLOSSY = 3;	// material pass: metal / polished surfaces by texture name (RtMaterial.surface)
const uint32_t RT_SURFACE_METAL = 1, RT_SURFACE_POLISHED = 2, RT_SURFACE_GLASS = 3;

// OPENW3D_RT_LOG: CPU time of the BLAS work, summed between the GPU time lines (Rt_End_World). Copies = the
// per-draw copies of skinned meshes in Rt_Record_Draw, builds = step 1 of Rt_End_World (buffers, AS objects, recording)
// plus freeing the slot's old AS objects at its start.
const bool RtLogCpu = getenv("OPENW3D_RT_LOG") != nullptr;
const std::chrono::steady_clock::time_point RtClockStart = std::chrono::steady_clock::now();
double RtCpuCopyMs = 0.0;
double RtCpuBuildMs = 0.0;

double Rt_Ms_Since(std::chrono::steady_clock::time_point start)
{
	return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
}

/*
** Material pass: what a surface is made of, from its texture's file name. Renegade has no material
** data beyond textures; its names are descriptive (dsp_metal1, cht_tile, lv8_flr, glass-2). Rough
** materials win over shiny words (metal_nod_symbol_rust, lv8_stone-flr).
*/
static uint32_t Rt_Classify_Surface(const char *name)
{
	if (name == nullptr) {
		return 0;
	}
	std::string n(name);
	for (char &c : n) {
		c = char(tolower((unsigned char)c));
	}
	auto has = [&n](const char *word) { return n.find(word) != std::string::npos; };
	static const char *const rough[] = { "rust", "dirt", "drt", "earth", "stone", "wood", "conc", "terra", "grass", "sand", "rock",
		"mud", "dust", "carpet", "cloth", "bush", "tree", "grate", "dmg", "damage", "burn", "scorch", "decal", "rubble", "brick" };
	for (const char *word : rough) {
		if (has(word)) {
			return 0;
		}
	}
	if (has("glass") || has("glas") || has("windw") || has("window")) {
		return RT_SURFACE_GLASS;
	}
	if (has("metal") || has("metl") || has("mtl") || has("steel") || has("chrome") || has("plate") || has("alum")) {
		return RT_SURFACE_METAL;
	}
	if (has("tile") || has("flr") || has("flor") || has("floor") || has("marble") || has("polish")) {
		return RT_SURFACE_POLISHED;
	}
	return 0;
}

/*
** Generated materials (hdtex/build_materials.py writes Data\HD\materials\materials.txt) decide which textures get
** glossy reflections and carry their roughness, metalness and AO to rt_reflect.comp, packed into the surface word
** (rt_common.glsl RT_SURFACE_MATERIAL). On with RhiEnhancement::MATERIALS (MaterialsOn, which also gives the raster
** draws their sun highlight, vk_materials.h); OPENW3D_RT_MATERIALS=0|1 overrides it for the reflections alone.
** Textures without an entry, and glass (always by name: its bump map is skipped in vk_resources.cpp), keep the
** name heuristic above.
*/
const uint32_t RT_SURFACE_MATERIAL = 0x80000000u;

static bool Rt_Materials_On(bool materials_on)
{
	const char *text = getenv("OPENW3D_RT_MATERIALS");
	return text != nullptr ? atoi(text) != 0 : materials_on;
}

static uint32_t Rt_Material_Surface(const char *name, uint32_t name_class, bool materials_on)
{
	float roughness, metalness, ao;
	if (name_class == RT_SURFACE_GLASS || !Rt_Materials_On(materials_on) || !HDTextures::Find_Material(name, &roughness, &metalness, &ao)) {
		return name_class;
	}
	// Conservative: only smooth surfaces reflect; a rough map switches the name's guess off.
	uint32_t surface_class = 0;
	if (metalness >= 0.5f && roughness <= 0.6f) {
		surface_class = RT_SURFACE_METAL;
	} else if (roughness <= 0.45f) {
		surface_class = RT_SURFACE_POLISHED;
	}
	if (surface_class == 0) {
		return 0;
	}
	auto unorm = [](float v, float scale) { return uint32_t(std::min(std::max(v, 0.0f), 1.0f) * scale + 0.5f); };
	return surface_class | RT_SURFACE_MATERIAL | (unorm(roughness, 255.0f) << 8) | (unorm(metalness, 255.0f) << 16) |
		(unorm(ao, 127.0f) << 24);
}

uint64_t Mix(uint64_t h, uint64_t v)
{
	h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
	return h * 0xFF51AFD7ED558CCDull;
}

// Byte offset of texture coordinate set 'set' (two floats or more) in an FVF vertex.
bool Rt_Texcoord_Offset(DWORD fvf, DWORD set, uint32_t &offset)
{
	switch (fvf & D3DFVF_POSITION_MASK) {
		case D3DFVF_XYZ: offset = 12; break;
		case D3DFVF_XYZB1: offset = 16; break;
		case D3DFVF_XYZB2: offset = 20; break;
		case D3DFVF_XYZB3: offset = 24; break;
		case D3DFVF_XYZB4: offset = 28; break;
		case D3DFVF_XYZB5: offset = 32; break;
		default: return false;
	}
	if (fvf & D3DFVF_NORMAL) offset += 12;
	if (fvf & D3DFVF_PSIZE) offset += 4;
	if (fvf & D3DFVF_DIFFUSE) offset += 4;
	if (fvf & D3DFVF_SPECULAR) offset += 4;
	const DWORD count = (fvf & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT;
	if (set >= count) {
		return false;
	}
	for (DWORD i = 0; i <= set; ++i) {
		const unsigned size_code = (fvf >> (16 + i * 2)) & 3;
		const uint32_t components = size_code == D3DFVF_TEXTUREFORMAT1 ? 1 : size_code == D3DFVF_TEXTUREFORMAT3 ? 3 :
			size_code == D3DFVF_TEXTUREFORMAT4 ? 4 : 2;
		if (i == set) {
			return components >= 2;
		}
		offset += components * 4;
	}
	return false;
}

// Byte offset of the normal (float3) in an FVF vertex.
bool Rt_Normal_Offset(DWORD fvf, uint32_t &offset)
{
	switch (fvf & D3DFVF_POSITION_MASK) {
		case D3DFVF_XYZ: offset = 12; break;
		case D3DFVF_XYZB1: offset = 16; break;
		case D3DFVF_XYZB2: offset = 20; break;
		case D3DFVF_XYZB3: offset = 24; break;
		case D3DFVF_XYZB4: offset = 28; break;
		case D3DFVF_XYZB5: offset = 32; break;
		default: return false;
	}
	return (fvf & D3DFVF_NORMAL) != 0;
}

// Byte offset of the diffuse colour (D3DCOLOR) in an FVF vertex.
bool Rt_Diffuse_Offset(DWORD fvf, uint32_t &offset)
{
	switch (fvf & D3DFVF_POSITION_MASK) {
		case D3DFVF_XYZ: offset = 12; break;
		case D3DFVF_XYZB1: offset = 16; break;
		case D3DFVF_XYZB2: offset = 20; break;
		case D3DFVF_XYZB3: offset = 24; break;
		case D3DFVF_XYZB4: offset = 28; break;
		case D3DFVF_XYZB5: offset = 32; break;
		default: return false;
	}
	if (fvf & D3DFVF_NORMAL) offset += 12;
	if (fvf & D3DFVF_PSIZE) offset += 4;
	return (fvf & D3DFVF_DIFFUSE) != 0;
}

// Per instance (set 1, binding 0); instanceCustomIndex >> 2 is its index + 1. Mirrors rt_common.glsl.
struct RtMaterial
{
	uint32_t positions[2];	// device addresses (low, high) of the BLAS's float3 positions,
	uint32_t indices[2];	// uint32 indices,
	uint32_t uvs[2];		// float2 stage 0 UVs (RT_MATERIAL_UV),
	uint32_t colors[2];		// D3DCOLOR diffuse colours (RT_MATERIAL_COLOR),
	uint32_t normals[2];	// float3 vertex normals (RT_MATERIAL_NORMAL)
	uint32_t texture;		// slot in rt_textures[] (0: white)
	float alpha_ref;
	uint32_t alpha_func;	// D3DCMP_*
	uint32_t flags;			// RT_MATERIAL_* (bits 0-10); bits 16-23 the skin share (vk_skin.h Skin_Pack)
	uint32_t reflect;		// RT_REFLECT_*
	float diffuse[3];		// FFP material diffuse (RT_MATERIAL_GI)
	float ambient[3];		// FFP ambient term: global ambient x material ambient (RT_MATERIAL_GI)
	uint32_t surface;		// RT_SURFACE_* (RT_REFLECT_GLOSSY), + RT_SURFACE_MATERIAL data
	float sun_ratio;		// sunlit dynamic draws: sun diffuse / the rest of the draw's light (0: unknown)
	float bump_scale;		// prelit: strength of the surface detail (rt_relight.comp)
	float to_world[12];		// the instance's transform
	uint32_t glass_map;		// slot in rt_textures[] of the material map whose alpha flags glass texels (0: none; vk_glass.h)
	float glass_strength;	// their reflection's strength
	uint32_t albedo_uvs[2];	// RT_MATERIAL_LIGHTMAP: float2 UVs of the albedo (stage 1) per vertex (with _PASS: of the lightmap)
	uint32_t albedo;		// RT_MATERIAL_LIGHTMAP: slot in rt_textures[] of the albedo (stage 1); 'texture' is the lightmap
							// (with RT_MATERIAL_LIGHTMAP_PASS the roles swap: 'texture' the albedo, this the lightmap pass's lightmap)
	float bake_scale[3];	// RT_MATERIAL_LIGHTMAP: the lit material's colour the lightmap is multiplied with (Relit_Lit_Bake_Scale)
	int32_t normal_texture;	// slot in rt_textures[] of the setup's normal map of the relit picture (Generated normal maps; -1 none)
	float parallax_depth;	// its relief depth (m; 0 none)
	uint32_t lightmaps[2];	// RT_MATERIAL_LIGHTMAP_PASS: device address of a slot in rt_textures[] per triangle, where several lightmap
							// passes share the draw (0: 'albedo' is the one of all)
	float dirt[24];			// vehicle dirt (rhi_vehicle_dirt.h, Device::DrawRtDirt): dirt, dirt_ground, dirt_up, world -> noise (3 rows)
};
static_assert(sizeof(RtMaterial) == 288, "std430 layout of rt_common.glsl");
const uint32_t RT_MATERIAL_ALPHA = 1, RT_MATERIAL_UV = 2, RT_MATERIAL_COLOR = 4, RT_MATERIAL_DYNAMIC = 8, RT_MATERIAL_NORMAL = 16,
	RT_MATERIAL_GI = 32, RT_MATERIAL_DIFFUSE_VERTEX = 64, RT_MATERIAL_AMBIENT_VERTEX = 128, RT_MATERIAL_CONTAINS_EYE = 256,
	RT_MATERIAL_RELIGHT = 512, RT_MATERIAL_VIEW_MODEL = 1024, RT_MATERIAL_LIGHTMAP = 2048, RT_MATERIAL_LIGHTMAP_PASS = 4096;
const uint32_t RT_TEXTURES = 1024;
const uint32_t RT_MAX_MATERIALS = (1u << 21) - 2;		// (rt_pack_surface has 23 bits for the custom index)
const size_t RT_MAX_LIGHTS = 2048;			// local lights per frame (indices go through RGBA16F reservoirs)
const uint32_t RT_GRID_MAX_PER_CELL = 32;	// lights listed per grid cell (the strongest kept)
const VkDeviceSize RT_LIGHTS_HEADER = 144;	// rt_common.glsl RtLights header
const size_t RT_MAX_DYNAMIC_LIGHTS = 48;		// SetDynamicLights (after the level's lights)
const size_t RT_MAX_EMISSIVE_LIGHTS = 24;		// emissive surfaces (after the dynamic lights)
static_assert(RT_MAX_DYNAMIC_LIGHTS + RT_MAX_EMISSIVE_LIGHTS <= 96, "one bit each in rt_dynlight.comp and rt_volumetric.comp");

} // namespace

// For vk_shadowmap.cpp (alpha-tested shadow casters).
bool Fvf_Texcoord_Offset(DWORD fvf, DWORD set, uint32_t &offset)
{
	return Rt_Texcoord_Offset(fvf, set, offset);
}


VkDeviceAddress Device::Rt_Address(VkBuffer buffer) const
{
	VkBufferDeviceAddressInfo info = { VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO };
	info.buffer = buffer;
	return vkGetBufferDeviceAddress(Dev, &info);
}

bool Device::Rt_Create_Buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host, VkDeviceSize alignment, RtBuffer &out)
{
	out = RtBuffer();
	VkBufferCreateInfo info = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
	info.size = std::max<VkDeviceSize>(size, 256);
	info.usage = usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
	VmaAllocationCreateInfo alloc = {};
	alloc.usage = VMA_MEMORY_USAGE_AUTO;
	if (host) {
		alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
	}
	VmaAllocationInfo result = {};
	const VkResult r = alignment > 1 ?
		vmaCreateBufferWithAlignment(Allocator, &info, &alloc, alignment, &out.Buffer, &out.Allocation, &result) :
		vmaCreateBuffer(Allocator, &info, &alloc, &out.Buffer, &out.Allocation, &result);
	if (r != VK_SUCCESS) {
		out = RtBuffer();
		return false;
	}
	out.Size = info.size;
	out.Mapped = static_cast<uint8_t *>(result.pMappedData);
	out.Address = Rt_Address(out.Buffer);
	return true;
}

bool Device::Rt_Create_Static_Buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkDeviceSize alignment, RtBuffer &out)
{
	out = RtBuffer();
	const VkDeviceSize bytes = std::max<VkDeviceSize>(size, 256);
	if (!Create_Static_Buffer(bytes, usage | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, alignment, STATIC_BLAS_INPUT, out.Buffer, out.Allocation, out.Mapped)) {
		out = RtBuffer();
		return false;
	}
	out.Size = bytes;
	out.Address = Rt_Address(out.Buffer);
	return true;
}

void Device::Rt_Destroy_Buffer(RtBuffer &buffer, bool deferred)
{
	if (buffer.Buffer != VK_NULL_HANDLE) {
		if (deferred) {
			std::lock_guard<std::mutex> lock(DeferredMutex);
			Frames[FrameIndex].DeferredBuffers.emplace_back(buffer.Buffer, buffer.Allocation);
		} else {
			vmaDestroyBuffer(Allocator, buffer.Buffer, buffer.Allocation);
		}
	}
	buffer = RtBuffer();
}

// Frees a BLAS once this frame slot comes round again (both slots of a refitted skin).
void Device::Rt_Free_Blas(RtBlas &blas, RtFrameData &frame)
{
	if (blas.As != VK_NULL_HANDLE) {
		frame.DeferredAs.emplace_back(blas.As, blas.Storage);
	} else {
		Rt_Destroy_Buffer(blas.Storage, true);
	}
	Rt_Destroy_Buffer(blas.Attributes, true);
	if (blas.SkinOtherAs != VK_NULL_HANDLE) {
		frame.DeferredAs.emplace_back(blas.SkinOtherAs, blas.SkinOtherStorage);
	} else {
		Rt_Destroy_Buffer(blas.SkinOtherStorage, true);
	}
	Rt_Destroy_Buffer(blas.SkinOtherAttributes, true);
	blas = RtBlas();
}

bool Device::Create_Rt_Resources(void)
{
	RtEnabled = false;
	if (!RayTracingSupported) {
		return true;
	}
	VkPhysicalDeviceAccelerationStructurePropertiesKHR as_props = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR };
	VkPhysicalDeviceProperties2 props = { VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2 };
	props.pNext = &as_props;
	vkGetPhysicalDeviceProperties2(Ctx->Physical, &props);
	RtScratchAlignment = std::max<VkDeviceSize>(as_props.minAccelerationStructureScratchOffsetAlignment, 1);
	RtTimestampPeriod = props.properties.limits.timestampPeriod;
	VkQueryPoolCreateInfo query_info = { VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO };
	query_info.queryType = VK_QUERY_TYPE_TIMESTAMP;
	query_info.queryCount = 2 * FRAME_COUNT;
	if (vkCreateQueryPool(Dev, &query_info, nullptr, &RtQueryPool) != VK_SUCCESS) {
		RtQueryPool = VK_NULL_HANDLE;
	}

	// 0 depth, 1 TLAS, 2 output (storage), 3 input A, 4 input B, 5 second storage image (or the output again)
	// 6 grass height above the ground (1x1: no grass this frame), 7 reactive mask (1x1: none): how much
	// transparent things cover a pixel, 8 object motion (1x1: none; rt_accumulate.comp follows moving objects with it)
	VkDescriptorSetLayoutBinding bindings[9] = {
		{ 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 3, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 4, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 5, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 7, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 8, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
	};
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 9;
	set_info.pBindings = bindings;
	if (vkCreateDescriptorSetLayout(Dev, &set_info, nullptr, &RtSetLayout) != VK_SUCCESS) {
		return false;
	}
	// Set 1: materials and their textures, written once per frame (one set per frame slot).
	VkDescriptorSetLayoutBinding material_bindings[8] = {
		{ 0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, RT_TEXTURES, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },
		{ 2, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },	// local lights
		{ 3, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },	// their grid
		{ 4, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },	// relighting exposure sums
		{ 5, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },	// tiles with work (vk_surface.cpp)
		{ 6, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },	// the surface each pixel shows
		{ 7, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, 1, VK_SHADER_STAGE_COMPUTE_BIT, nullptr },		// the same, to write it
	};
	VkDescriptorSetLayoutCreateInfo material_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	material_info.bindingCount = 8;
	material_info.pBindings = material_bindings;
	if (vkCreateDescriptorSetLayout(Dev, &material_info, nullptr, &RtMaterialSetLayout) != VK_SUCCESS) {
		return false;
	}
	const VkDescriptorPoolSize pool_sizes[3] = {
		{ VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 5 * FRAME_COUNT },
		{ VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, (RT_TEXTURES + 1) * FRAME_COUNT },
		{ VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, FRAME_COUNT },
	};
	VkDescriptorPoolCreateInfo pool_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO };
	pool_info.maxSets = FRAME_COUNT;
	pool_info.poolSizeCount = 3;
	pool_info.pPoolSizes = pool_sizes;
	if (vkCreateDescriptorPool(Dev, &pool_info, nullptr, &RtMaterialPool) != VK_SUCCESS) {
		return false;
	}
	for (RtFrameData &frame : RtFrames) {
		VkDescriptorSetAllocateInfo alloc = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO };
		alloc.descriptorPool = RtMaterialPool;
		alloc.descriptorSetCount = 1;
		alloc.pSetLayouts = &RtMaterialSetLayout;
		if (vkAllocateDescriptorSets(Dev, &alloc, &frame.MaterialSet) != VK_SUCCESS) {
			return false;
		}
	}
	VkSamplerCreateInfo sampler_info = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
	sampler_info.magFilter = VK_FILTER_LINEAR;
	sampler_info.minFilter = VK_FILTER_LINEAR;
	sampler_info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR;
	sampler_info.addressModeU = sampler_info.addressModeV = sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
	sampler_info.maxLod = VK_LOD_CLAMP_NONE;
	if (vkCreateSampler(Dev, &sampler_info, nullptr, &RtTextureSampler) != VK_SUCCESS) {
		return false;
	}

	VkPushConstantRange range = { VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RtPassConstants) };
	VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	const VkDescriptorSetLayout set_layouts[2] = { RtSetLayout, RtMaterialSetLayout };
	layout_info.setLayoutCount = 2;
	layout_info.pSetLayouts = set_layouts;
	layout_info.pushConstantRangeCount = 1;
	layout_info.pPushConstantRanges = &range;
	if (vkCreatePipelineLayout(Dev, &layout_info, nullptr, &RtLayout) != VK_SUCCESS) {
		return false;
	}
	RtDebugPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_debug_comp_spv, sizeof(rt_debug_comp_spv));
	if (RtDebugPipeline == VK_NULL_HANDLE) {
		Log("RT: debug pipeline creation failed%c", 10);
		return false;
	}
	const char *debug = getenv("OPENW3D_RT_DEBUG");
	RtDebugView = debug != nullptr ? atoi(debug) : 0;
	// Video options (Rhi_Set_Ray_Traced_*), overridden by the environment (also re-read by a live apply).
	Read_Rt_Option_Flags();
	RtShadowDebug = getenv("OPENW3D_RT_SHADOW_DEBUG") ? atoi(getenv("OPENW3D_RT_SHADOW_DEBUG")) : 0;
	auto env_float = [](const char *name, float value, float low, float high) {
		const char *text = getenv(name);
		return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
	};
	auto env_int = [](const char *name, int value, int low, int high) {
		const char *text = getenv(name);
		return text != nullptr ? std::min(std::max(atoi(text), low), high) : value;
	};
	RtGlossy = env_int("OPENW3D_RT_GLOSSY", 1, 0, 1) != 0;
	RtShadowStrength = env_float("OPENW3D_RT_SHADOW_STRENGTH", RtShadowStrength, 0.0f, 1.0f);
	RtLocalShadowStrength = env_float("OPENW3D_RT_LOCAL_SHADOWS", RtLocalShadowStrength, 0.0f, 1.0f);
	RtAoRadius = env_float("OPENW3D_RT_AO_RADIUS", RtAoRadius, 0.1f, 20.0f);
	RtAoFloor = env_float("OPENW3D_RT_AO_FLOOR", RtAoFloor, 0.0f, 1.0f);
	RtAoFalloff = env_float("OPENW3D_RT_AO_FALLOFF", RtAoFalloff, 1.0f, 8.0f);
	RtShadowSamples = env_int("OPENW3D_RT_SHADOW_SAMPLES", RtShadowSamples, 1, 16);
	RtAoSamples = env_int("OPENW3D_RT_AO_SAMPLES", 0, 0, 32);	// 0: Rt_Ao_Samples picks by the upscaler
	RtReflectDebug = env_int("OPENW3D_RT_REFLECT_DEBUG", 0, 0, 2);
	// (RtGiSamples, RtRelightSamples and RtRelightBump: Create_Relight_Pipelines)
	RtGiRange = env_float("OPENW3D_RT_GI_RANGE", RtGiRange, 1.0f, 200.0f);
	RtGiDebug = env_int("OPENW3D_RT_GI_DEBUG", 0, 0, 2);
	RtRelightDebug = env_int("OPENW3D_RT_RELIGHT_DEBUG", 0, 0, 4);
	RtRelightDetailOnly = env_int("OPENW3D_RT_RELIGHT_DETAIL_ONLY", 1, 0, 1) != 0;
	RtDenoisePasses = env_int("OPENW3D_RT_DENOISE", RtDenoisePasses, 0, 5);
	RtSunAngle = env_float("OPENW3D_RT_SUN_ANGLE", RtSunAngle, 0.0f, 0.2f);
	// Fixed settings of the lighting pass as specialization constants (ids 0..4; the tile list, id 10, is shared with denoise).
	// Two variants that differ in the AO ray count (vk_rt_defaults.h Rt_Ao_Samples): the dispatch picks by Temporal_Active, so
	// switching the upscaler at run time needs no new pipeline.
	struct { int32_t shadow_samples, ao_samples; float sun_angle; int32_t list; float ao_floor, shadow_floor, ao_falloff; } spec_data = { RtShadowSamples, Rt_Ao_Samples(false, RtAoSamples), RtSunAngle, RT_TILES_LIGHT, RtAoFloor, RT_SHADOW_FLOOR, RtAoFalloff };
	const VkSpecializationMapEntry spec_entries[7] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 }, { 10, 12, 4 }, { 3, 16, 4 }, { 4, 20, 4 }, { 5, 24, 4 } };
	const VkSpecializationInfo spec = { 7, spec_entries, sizeof(spec_data), &spec_data };
	RtLightingPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_lighting_comp_spv, sizeof(rt_lighting_comp_spv), &spec);
	spec_data.ao_samples = Rt_Ao_Samples(true, RtAoSamples);
	RtLightingPipelineTemporal = Rt_Compute_Pipeline(Dev, RtLayout, rt_lighting_comp_spv, sizeof(rt_lighting_comp_spv), &spec);
	const VkSpecializationMapEntry list_entry = { 10, 12, 4 };
	const VkSpecializationInfo list_spec = { 1, &list_entry, sizeof(spec_data), &spec_data };
	RtDenoisePipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_denoise_comp_spv, sizeof(rt_denoise_comp_spv), &list_spec);
	RtCompositePipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_composite_comp_spv, sizeof(rt_composite_comp_spv));
	RtReflectPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_reflect_comp_spv, sizeof(rt_reflect_comp_spv));
	{
		const int32_t mode = 1;
		const VkSpecializationMapEntry mode_entry = { 0, 0, 4 };
		const VkSpecializationInfo mode_spec = { 1, &mode_entry, sizeof(mode), &mode };
		RtGiDenoisePipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_denoise_comp_spv, sizeof(rt_denoise_comp_spv), &mode_spec);
		RtGiApplyPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_gi_apply_comp_spv, sizeof(rt_gi_apply_comp_spv));
		RtRelightApplyPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_relight_apply_comp_spv, sizeof(rt_relight_apply_comp_spv));
	}
	if (RtLightingPipeline == VK_NULL_HANDLE || RtLightingPipelineTemporal == VK_NULL_HANDLE || RtDenoisePipeline == VK_NULL_HANDLE || RtCompositePipeline == VK_NULL_HANDLE ||
		RtReflectPipeline == VK_NULL_HANDLE || RtGiDenoisePipeline == VK_NULL_HANDLE || RtGiApplyPipeline == VK_NULL_HANDLE ||
		RtRelightApplyPipeline == VK_NULL_HANDLE || !Create_Relight_Pipelines() || !Create_Surface_Pipelines()) {
		Log("RT: lighting pipeline creation failed%c", 10);
		return false;
	}
	// The features that trace rays (also re-made by a live apply, vk_options.cpp). The scene is only built when one is on.
	Create_Volumetric();
	Create_Smoke_Fire();
	Create_Dynamic_Lights();
	Create_Water_Weather();
	if (const char *idle = getenv("OPENW3D_RT_IDLE_SKIP")) {
		RtIdleSkip = atoi(idle) != 0;
	}
	RtEnabled = Rt_Enabled_Wanted();
	Log("RT: scene %s; shadows %d (%d rays, strength %.2f, local lights %.2f), AO %.2f (%d rays, %d with a temporal upscaler, %.1f m, falloff %.1f, floor %.2f), denoise %d, reflections %.2f, indirect %.2f (%d rays, %.0f m)%c", RtEnabled ? "on" : "off (no ray traced pass enabled)",
		RtShadowMode, RtShadowSamples, RtShadowStrength, RtShadowMode != 0 ? RtLocalShadowStrength : 0.0f, RtAoStrength, Rt_Ao_Samples(false, RtAoSamples), Rt_Ao_Samples(true, RtAoSamples), RtAoRadius, RtAoFalloff, RtAoFloor, RtDenoisePasses, RtReflectStrength, RtGiStrength, RtGiSamples, RtGiRange, 10);
	Log("RT: level relighting %.2f (%d bounce rays, surface detail %.1f, sun-averted contrast %.2f, floor %.2f, sky fill %.2f)%c", RtRelightStrength, RtRelightSamples, RtRelightBump, RtRelightAverted, RtRelightAvertedFloor, RtRelightAvertedSky, 10);
	return true;
}

namespace {

float Rt_Env_Float(const char *name, float value, float low, float high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(float(atof(text)), low), high) : value;
}

int Rt_Env_Int(const char *name, int value, int low, int high)
{
	const char *text = getenv(name);
	return text != nullptr ? std::min(std::max(atoi(text), low), high) : value;
}

} // namespace

bool Device::Create_Relight_Pipelines(void)
{
	// (a temporal upscaler averages the noise of fewer rays)
	const bool temporal = Rhi_Get_Upscaler() != RhiUpscaler::NONE;
	RtGiSamples = Rt_Gi_Samples(temporal, Rt_Env_Int("OPENW3D_RT_GI_SAMPLES", 0, 0, 32));
	RtRelightSamples = Rt_Relight_Samples(temporal, Rt_Env_Int("OPENW3D_RT_RELIGHT_SAMPLES", 0, 0, 32));
	// Surface detail on prelit geometry comes with the bump map option (with or without relighting).
	RtRelightBump = Rt_Env_Float("OPENW3D_RT_RELIGHT_BUMP", BumpStrength > 0.0f ? 8.0f * BumpStrength : 0.0f, 0.0f, 20.0f);
	struct { int32_t samples; float range; int32_t list; } gi_data = { RtGiSamples, RtGiRange, RT_TILES_GI };
	const VkSpecializationMapEntry gi_entries[3] = { { 0, 0, 4 }, { 1, 4, 4 }, { 10, 8, 4 } };
	const VkSpecializationInfo gi_spec = { 3, gi_entries, sizeof(gi_data), &gi_data };
	RtGiPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_gi_comp_spv, sizeof(rt_gi_comp_spv), &gi_spec);
	RtRelightAverted = Rt_Relight_Averted(Rhi_Get_Ray_Traced_Sun_Contrast(), getenv("OPENW3D_RT_RELIGHT_AVERTED"));
	RtRelightAvertedFloor = Rt_Relight_Averted_Share(getenv("OPENW3D_RT_RELIGHT_AVERTED_FLOOR"), RT_RELIGHT_AVERTED_FLOOR);
	RtRelightAvertedSky = Rt_Relight_Averted_Share(getenv("OPENW3D_RT_RELIGHT_AVERTED_SKY"), RT_RELIGHT_AVERTED_SKY);
	// Relit world: the relight packs the texture's saturation with the detail factor (RELIT_WORLD; the apply unpacks it while
	// RelitPacked says these pipelines do). Read here, not from RelitWorldOn: a live apply makes these before the flags are
	// read again (vk_options.cpp Groups).
	RelitPacked = RtLayout != VK_NULL_HANDLE && Enhancement_Wanted(RhiEnhancement::RELIT_WORLD);
	// The night outdoor light (vk_relit_world.h): the shader applies it only where the night tint does (Relit world at night).
	const float night_sky_bake = Relit_Night_Sky_Bake(getenv("OPENW3D_RELIT_NIGHT_SKY_BAKE"));
	const float night_moon = Relit_Night_Moon(getenv("OPENW3D_RELIT_NIGHT_MOON"));
	// Cast shadows by day (vk_relit_world.h): the shader leaves it out where the night tint applies.
	const float cast_shade = Relit_Cast_Shade(RelitPacked, false, getenv("OPENW3D_RELIT_CAST_SHADE"));
	// The level-light bake bound (vk_relit_world.h): 0 with Relit world off.
	const float level_bake = Relit_Level_Bake(RelitPacked, getenv("OPENW3D_RELIT_LEVEL_BAKE"));
	// How far a bounce ray looks for a surface before it counts as open sky (vk_relit_world.h).
	const float bounce_range = Relit_Bounce_Range(RelitPacked, RtGiRange, getenv("OPENW3D_RELIT_BOUNCE_RANGE"));
	struct { int32_t samples; float range; float sun_angle; float bump; int32_t detail_only; float averted, averted_floor, averted_sky; int32_t relit_world; float night_sky_bake, night_moon, cast_shade, level_bake; } relight_data =
		{ RtRelightSamples, bounce_range, RtSunAngle, RtRelightBump, 0, RtRelightAverted, RtRelightAvertedFloor, RtRelightAvertedSky, RelitPacked ? 1 : 0, night_sky_bake, night_moon, cast_shade, level_bake };
	const VkSpecializationMapEntry relight_entries[13] = { { 0, 0, 4 }, { 1, 4, 4 }, { 2, 8, 4 }, { 3, 12, 4 }, { 4, 16, 4 }, { 5, 20, 4 }, { 6, 24, 4 }, { 7, 28, 4 }, { 8, 32, 4 }, { 9, 36, 4 }, { 12, 40, 4 }, { 13, 44, 4 }, { 14, 48, 4 } };
	const VkSpecializationInfo relight_spec = { 13, relight_entries, sizeof(relight_data), &relight_data };
	RtRelightPipeline = Rt_Compute_Pipeline(Dev, RtLayout, rt_relight_comp_spv, sizeof(rt_relight_comp_spv), &relight_spec);
	relight_data.detail_only = 1;
	relight_data.relit_world = 0;		// (the surface detail alone writes no baked image)
	relight_data.cast_shade = 1.0f;
	relight_data.level_bake = 0.0f;
	RtRelightDetailInPlace = Rt_Compute_Pipeline(Dev, RtLayout, rt_relight_comp_spv, sizeof(rt_relight_comp_spv), &relight_spec);
	Log("RT relight pipelines made: %d samples, Relit world %s, cast shade %.2f, level bake bound %.2f, bounce range %.0f m%c", RtRelightSamples, RelitPacked ? "on" : "off", cast_shade,
		level_bake, bounce_range, 10);
	return RtGiPipeline != VK_NULL_HANDLE && RtRelightPipeline != VK_NULL_HANDLE && RtRelightDetailInPlace != VK_NULL_HANDLE;
}

void Device::Destroy_Relight_Pipelines(void)
{
	for (VkPipeline *pipeline : { &RtGiPipeline, &RtRelightPipeline, &RtRelightDetailInPlace }) {
		if (*pipeline) vkDestroyPipeline(Dev, *pipeline, nullptr);
		*pipeline = VK_NULL_HANDLE;
	}
}

// An enhancement's option, overridden by its environment variable (RhiEnhancementTable env; a number, 0 is off).
bool Device::Enhancement_Wanted(RhiEnhancement which)
{
	bool on = Rhi_Get_Enhancement(which);
	const char *env = Rhi_Enhancement_Info(which).env;
	if (const char *text = env != nullptr ? getenv(env) : nullptr) {
		on = atoi(text) != 0;
	}
	return on;
}

/*
** The ray traced features, each from its option and environment override. Called by Create_Rt_Resources and by the live
** rebuild of their group (vk_options.cpp, with the group's old objects destroyed). They need the RT pass layout: without
** it (no ray queries) they stay off and nothing is made. Each returns the enhancements (Enhancement_Bit) that were wanted
** but could not be made; those are left off.
*/
uint64_t Device::Create_Volumetric(void)
{
	VolumetricOn = RtLayout != VK_NULL_HANDLE && Enhancement_Wanted(RhiEnhancement::VOLUMETRIC_FOG);
	VolumetricFogQuality = Rhi_Get_Volumetric_Fog_Quality();
	VolumetricStrength = Rt_Env_Float("OPENW3D_VOLUMETRIC_STRENGTH", VolumetricStrength, 0.0f, 8.0f);
	if (VolumetricOn && !Create_Volumetric_Pipeline()) {
		VolumetricOn = false;
		return Enhancement_Bit(RhiEnhancement::VOLUMETRIC_FOG);
	}
	return 0;
}

uint64_t Device::Create_Smoke_Fire(void)
{
	SmokeOn = FireOn = false;
	if (RtLayout == VK_NULL_HANDLE) {
		return 0;
	}
	SmokeOn = Enhancement_Wanted(RhiEnhancement::VOLUMETRIC_SMOKE);
	Create_Fire();			// (vk_fire.cpp, with HDR; the smoke pass draws the fire too)
	if ((SmokeOn || FireOn) && !Create_Smoke_Pipeline()) {
		const bool smoke_wanted = SmokeOn;
		Destroy_Fire();
		SmokeOn = FireOn = false;
		// Fire without smoke is part of HDR: it stays off silently, as at start; HDR itself is not switched off.
		return smoke_wanted ? Enhancement_Bit(RhiEnhancement::VOLUMETRIC_SMOKE) : 0;
	}
	return 0;
}

uint64_t Device::Create_Dynamic_Lights(void)
{
	uint64_t failed = 0;
	DynamicLightsOn = RtLayout != VK_NULL_HANDLE && Enhancement_Wanted(RhiEnhancement::DYNAMIC_LIGHTS);
	DynamicLightStrength = Rt_Env_Float("OPENW3D_DYNAMIC_LIGHT_STRENGTH", DynamicLightStrength, 0.0f, 8.0f);
	if (DynamicLightsOn && !Create_Dynlight_Pipeline()) {
		DynamicLightsOn = false;
		failed |= Enhancement_Bit(RhiEnhancement::DYNAMIC_LIGHTS);
	}
	// Relit world turns the glowing surfaces on too: they light its rooms (Rt_Glowing_Lights_Wanted).
	EmissiveLightsOn = RtLayout != VK_NULL_HANDLE && Rt_Glowing_Lights_Wanted(Enhancement_Wanted(RhiEnhancement::EMISSIVE_LIGHTS),
		Enhancement_Wanted(RhiEnhancement::RELIT_WORLD), RtRelightStrength > 0.0f);	// Read_Rt_Option_Flags ran first
	EmissiveStrength = Rt_Env_Float("OPENW3D_EMISSIVE_STRENGTH", EmissiveStrength, 0.0f, 8.0f);
	CeilingFixtureGain = Rt_Env_Float("OPENW3D_EMISSIVE_CEILING", RT_CEILING_FIXTURE_GAIN, 0.0f, 50.0f);
	CeilingFixtureDrop = Rt_Env_Float("OPENW3D_EMISSIVE_CEILING_DROP", RT_CEILING_FIXTURE_DROP, 0.0f, 2.0f);
	RelitEmissiveGain = Rt_Env_Float("OPENW3D_RELIT_EMISSIVE_GAIN", RELIT_EMISSIVE_GAIN, 0.0f, RT_EMISSIVE_GAIN_MAX);
	RelitEmissiveCap = Rt_Env_Float("OPENW3D_RELIT_EMISSIVE_CAP", RELIT_EMISSIVE_CAP, 0.0f, 16.0f);
	RelitGlowBake = Rt_Env_Float("OPENW3D_RELIT_GLOW_BAKE", RELIT_GLOW_BAKE, 0.0f, 16.0f);
	if (EmissiveLightsOn && RtDynLightPipeline == VK_NULL_HANDLE && !Create_Dynlight_Pipeline()) {
		EmissiveLightsOn = false;
		failed |= Enhancement_Bit(RhiEnhancement::EMISSIVE_LIGHTS);
	}
	return failed;
}

uint64_t Device::Create_Water_Weather(void)
{
	uint64_t failed = 0;
	WaterOn = RtLayout != VK_NULL_HANDLE && Enhancement_Wanted(RhiEnhancement::WATER);
	WaterWaves = Rt_Env_Float("OPENW3D_WATER_WAVES", WaterWaves, 0.0f, 4.0f);
	WaterClarity = Rt_Env_Float("OPENW3D_WATER_CLARITY", WaterClarity, 0.0f, 50.0f);
	if (WaterOn && !Create_Water_Pipeline()) {
		WaterOn = false;
		failed |= Enhancement_Bit(RhiEnhancement::WATER);
	}
	WetOn = false;
	if (RtLayout != VK_NULL_HANDLE) {
		Create_Weather();		// cloud shadows and wet ground; a failure leaves the clouds in the sky and the water
	}
	return failed;
}

// The RT switches and strengths from the video options, each overridden by its environment variable.
void Device::Read_Rt_Option_Flags(void)
{
	const char *shadows = getenv("OPENW3D_RT_SHADOWS");
	RtShadowMode = shadows != nullptr ? atoi(shadows) : (Rhi_Get_Ray_Traced_Shadows() ? 1 : 0);
	RtAoStrength = Rt_Ao_Effective_Strength(Rhi_Get_Ray_Traced_AO(), Rhi_Get_Ray_Traced_AO_Strength(), getenv("OPENW3D_RT_AO"),
		getenv("OPENW3D_RT_AO_STRENGTH"));
	RtReflectStrength = Rhi_Get_Ray_Traced_Reflections() ? 1.0f : 0.0f;
	if (const char *reflections = getenv("OPENW3D_RT_REFLECTIONS")) {
		RtReflectStrength = std::min(std::max(float(atof(reflections)), 0.0f), 2.0f);	// 0 off, 1 default strength
	}
	RtGiStrength = Rhi_Get_Ray_Traced_GI() ? RT_GI_STRENGTH : 0.0f;
	if (const char *gi = getenv("OPENW3D_RT_GI")) {
		RtGiStrength = std::min(std::max(float(atof(gi)), 0.0f), 2.0f);	// 0 off, 1 full replacement of the ambient term
	}
	RtRelightStrength = Rhi_Get_Ray_Traced_Relight() ? RT_RELIGHT_STRENGTH : 0.0f;
	if (const char *relight = getenv("OPENW3D_RT_RELIGHT")) {
		RtRelightStrength = std::min(std::max(float(atof(relight)), 0.0f), 1.0f);	// 0 off, 1 the bake fully replaced
	}
	// Relit world rides on the relight (ray queries; the relight pipelines are made again when it flips). Without RT
	// relighting the probe path lights the world (vk_light_probes.cpp), which needs the sun shadow maps.
	const bool relit_world = RtLayout != VK_NULL_HANDLE && Enhancement_Wanted(RhiEnhancement::RELIT_WORLD);
	if (relit_world && RtRelightStrength <= 0.0f) {
		Log("Relit world: on, RT relighting off: light probes instead (with sun shadow maps)%c", 10);
	}
	RelitWorldOn = relit_world;
	RelitRoomsLit = Relit_Rooms_Lit(relit_world, RtRelightStrength);
	RelitWorldLevelSet = false;		// the level's blend and gain again, with the new state
	Update_Relit_World_Level();
}

void Device::Update_Relit_World_Level(void)
{
	const char *level = Rhi_Get_Level_Name();
	if (RelitWorldLevelSet && RelitWorldLevel == level) {
		return;
	}
	RelitWorldLevel = level;
	RelitWorldLevelSet = true;
	const float gain = Relit_World_Gain(level, getenv("OPENW3D_RELIT_WORLD_GAIN"));
	const float blend = Relit_World_Blend(level, getenv("OPENW3D_RELIT_WORLD_BLEND"));
	RelitRelight = Relit_Relight_Constants(RelitRoomsLit, gain, blend);	// (surface detail alone: a plain apply)
	Log("Relit world (RT relight): %s, level '%s', gain %.3f, blend %.3f%c", RelitRoomsLit ? "on" : "off", level, RelitRelight.gain,
		RelitRelight.blend, 10);
}

// Whether any pass traces rays with the current flags (the scene is only built then).
bool Device::Rt_Enabled_Wanted(void) const
{
	return WaterOn || EmissiveLightsOn || DynamicLightsOn || SoftParticles || VolumetricOn || SmokeOn || RtDebugView != 0 ||
		Rt_Lighting_On() || Rt_Reflections_On() || Rt_Gi_On() || Rt_Relight_On();
}

void Device::Destroy_Rt_Resources(void)
{
	for (auto &entry : RtBlases) {
		if (entry.second.As) vkDestroyAccelerationStructureKHR(Dev, entry.second.As, nullptr);
		Rt_Destroy_Buffer(entry.second.Storage, false);
		Rt_Destroy_Buffer(entry.second.Attributes, false);
		if (entry.second.SkinOtherAs) vkDestroyAccelerationStructureKHR(Dev, entry.second.SkinOtherAs, nullptr);
		Rt_Destroy_Buffer(entry.second.SkinOtherStorage, false);
		Rt_Destroy_Buffer(entry.second.SkinOtherAttributes, false);
	}
	RtBlases.clear();
	RtSkinKeys.clear();
	RtSkinCandidateKeys.Clear();
	for (RtFrameData &frame : RtFrames) {
		if (frame.Tlas) vkDestroyAccelerationStructureKHR(Dev, frame.Tlas, nullptr);
		frame.Tlas = VK_NULL_HANDLE;
		Rt_Destroy_Buffer(frame.TlasStorage, false);
		Rt_Destroy_Buffer(frame.Scratch, false);
		Rt_Destroy_Buffer(frame.BlasScratch, false);
		Rt_Destroy_Buffer(frame.Instances, false);
		for (auto &old : frame.DeferredAs) {
			vkDestroyAccelerationStructureKHR(Dev, old.first, nullptr);
			Rt_Destroy_Buffer(old.second, false);
		}
		frame.DeferredAs.clear();
	}
	RtPending.clear();
	RtFrameInstances.clear();
	Destroy_Image_Deferred(RtOutput);
	if (RtDebugPipeline) vkDestroyPipeline(Dev, RtDebugPipeline, nullptr);
	if (RtQueryPool) vkDestroyQueryPool(Dev, RtQueryPool, nullptr);
	if (RtMarkPool) vkDestroyQueryPool(Dev, RtMarkPool, nullptr);
	RtMarkPool = VK_NULL_HANDLE;
	if (RtMaterialPool) vkDestroyDescriptorPool(Dev, RtMaterialPool, nullptr);
	if (RtMaterialSetLayout) vkDestroyDescriptorSetLayout(Dev, RtMaterialSetLayout, nullptr);
	if (RtTextureSampler) vkDestroySampler(Dev, RtTextureSampler, nullptr);
	RtMaterialPool = VK_NULL_HANDLE;
	RtMaterialSetLayout = VK_NULL_HANDLE;
	RtTextureSampler = VK_NULL_HANDLE;
	for (RtFrameData &frame : RtFrames) {
		frame.MaterialSet = VK_NULL_HANDLE;
		Rt_Destroy_Buffer(frame.Materials, false);
		Rt_Destroy_Buffer(frame.Lights, false);
		Rt_Destroy_Buffer(frame.LightGrid, false);
		Rt_Destroy_Buffer(frame.Stats, false);
		Rt_Destroy_Buffer(frame.StatsRead, false);
		Rt_Destroy_Buffer(frame.Smoke, false);
	}
	RtQueryPool = VK_NULL_HANDLE;
	for (VkPipeline *pipeline : { &RtLightingPipeline, &RtLightingPipelineTemporal, &RtDenoisePipeline, &RtCompositePipeline, &RtReflectPipeline, &RtGiDenoisePipeline, &RtGiApplyPipeline, &RtRelightApplyPipeline }) {
		if (*pipeline) vkDestroyPipeline(Dev, *pipeline, nullptr);
		*pipeline = VK_NULL_HANDLE;
	}
	Destroy_Relight_Pipelines();
	Destroy_Image_Deferred(RtMask[0]);
	Destroy_Image_Deferred(RtMask[1]);
	Destroy_Image_Deferred(RtReservoir[0]);
	Destroy_Image_Deferred(RtReservoir[1]);
	RtReservoirValid = false;
	Destroy_Image_Deferred(RtGi[0]);
	Destroy_Image_Deferred(RtGi[1]);
	Destroy_Image_Deferred(RtGiTexture);
	Destroy_Image_Deferred(RtRelight[0]);
	Destroy_Image_Deferred(RtRelight[1]);
	Destroy_Image_Deferred(RtRelightBaked);
	for (RtAccumHistory *history : { &RtMaskHistory, &RtGiHistory, &RtRelightHistory }) {
		Destroy_Image_Deferred(history->Image);
		history->Valid = false;
	}
	Destroy_Image_Deferred(RtFogHalf);
	Destroy_Image_Deferred(RtFogHistory[0]);
	Destroy_Image_Deferred(RtFogHistory[1]);
	RtFogHistoryValid = false;
	RtCutCameraValid = false;
	Destroy_Surface_Pipelines();
	RtTransientKeys.clear();
	RtPersistent.clear();
	RtPersistentViews.clear();
	RtMovers.clear();
	RtMovingGeometries = 0;
	RtEvictedKeys.clear();
	RtFrameBaseKeys.clear();
	RtEnvMarks.clear();
	RtLightmapPasses.clear();
	RtRelitBases.clear();
	RtRelitTriangles.clear();
	RtLightmapSplits.clear();
	RtRelitLayers.clear();
	Destroy_Volumetric_Pipeline();
	Destroy_Smoke_Pipeline();
	Destroy_Fire();
	Destroy_Dynlight_Pipeline();
	Destroy_Water_Pipeline();
	Destroy_Weather();
	if (RtLayout) vkDestroyPipelineLayout(Dev, RtLayout, nullptr);
	if (RtSetLayout) vkDestroyDescriptorSetLayout(Dev, RtSetLayout, nullptr);
	RtDebugPipeline = VK_NULL_HANDLE;
	RtLayout = VK_NULL_HANDLE;
	RtSetLayout = VK_NULL_HANDLE;
	RtEnabled = false;
}

// Relit world (RT or the non-RT probe path) on, and the current draw a level mesh drawn lit whose colour is its vertex colour
// alone (vk_relit_world.h Relit_Lit_Vertex_Is_Bake: C&C_Glacier_Flying): Rt_Bake_Source takes it as a vertex bake, so the
// relight and the probe shading take it as a prelit receiver. Off: today's dynamically lit draw, unchanged.
bool Device::Relit_Lit_Vertex_Bake(bool has_color)
{
	if (!RelitWorldOn && !RelitProbePath) {
		return false;
	}
	const DWORD g = RenderStates[D3DRS_AMBIENT];
	RelitLitVertexState s = {};
	s.lighting = RenderStates[D3DRS_LIGHTING] != 0;
	s.level = DrawLevel && Stream != nullptr && (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) == 0;
	s.vertex_color = has_color;
	s.color_vertex = RenderStates[D3DRS_COLORVERTEX] != 0;
	s.ambient_source = RenderStates[D3DRS_AMBIENTMATERIALSOURCE];
	s.emissive_source = RenderStates[D3DRS_EMISSIVEMATERIALSOURCE];
	s.emissive = { Material.Emissive.r, Material.Emissive.g, Material.Emissive.b };
	s.global_ambient = { float((g >> 16) & 255) / 255.0f, float((g >> 8) & 255) / 255.0f, float(g & 255) / 255.0f };
	s.lights = int(std::count_if(LightEnabled, LightEnabled + 8, [](BOOL on) { return on != 0; }));
	return Relit_Lit_Vertex_Is_Bake(s);
}

// Which bake a prelit draw multiplies (vk_relit_world.h Relit_Bake_Source): record.Relight / record.Bake and what
// OPENW3D_RELIT_LOG reports, so the two cannot disagree. Stage 0's picture is the albedo of an unlit draw; a lit draw's may
// sit on either stage.
RelitDrawStages Device::Rt_Draw_Stages(bool has_color)
{
	const auto tex_of = [&](int stage) {
		return Textures[stage] != nullptr && Textures[stage]->GetType() == D3DRTYPE_TEXTURE ? static_cast<Texture *>(Textures[stage]) : nullptr;
	};
	const Texture *t0 = tex_of(0), *t1 = tex_of(1);
	RelitDrawStages stages = {};
	for (int i = 0; i < 2; ++i) {
		stages.op[i] = StageStates[i][D3DTSS_COLOROP];
		stages.arg1[i] = StageStates[i][D3DTSS_COLORARG1];
		stages.arg2[i] = StageStates[i][D3DTSS_COLORARG2];
		stages.texcoord[i] = StageStates[i][D3DTSS_TEXCOORDINDEX];
	}
	stages.texture[0] = t0 != nullptr;
	stages.texture[1] = t1 != nullptr;
	stages.lighting = RenderStates[D3DRS_LIGHTING] != 0;
	stages.vertex_color = has_color;
	stages.dynamic = (Stream != nullptr && (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0) || DrawLighting == RhiDrawLighting::DYNAMIC;
	stages.self_lit = (t0 != nullptr && t0->SelfLit) || (stages.lighting && t1 != nullptr && t1->SelfLit);
	stages.material_from_vertex = stages.lighting && has_color && RenderStates[D3DRS_COLORVERTEX] != 0 &&
		(RenderStates[D3DRS_DIFFUSEMATERIALSOURCE] == D3DMCS_COLOR1 || RenderStates[D3DRS_AMBIENTMATERIALSOURCE] == D3DMCS_COLOR1 ||
		 RenderStates[D3DRS_EMISSIVEMATERIALSOURCE] == D3DMCS_COLOR1);
	stages.lit_vertex_bake = stages.lighting && Relit_Lit_Vertex_Bake(has_color);
	return stages;
}

RelitBakeSource Device::Rt_Bake_Source(bool has_color)
{
	return Relit_Bake_Source(Rt_Draw_Stages(has_color));
}

// The current draw as a later pass of a multi-pass material (vk_relit_world.h Relit_Lightmap_Pass).
RelitPassStates Device::Rt_Pass_States(void)
{
	const Texture *t0 = Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE ? static_cast<Texture *>(Textures[0]) : nullptr;
	const bool has_color = (FVF & D3DFVF_DIFFUSE) != 0;
	RelitPassStates pass = {};
	pass.blend = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
	pass.src_blend = RenderStates[D3DRS_SRCBLEND];
	pass.dst_blend = RenderStates[D3DRS_DESTBLEND];
	pass.zwrite = RenderStates[D3DRS_ZWRITEENABLE] != 0;
	pass.op = StageStates[0][D3DTSS_COLOROP];
	pass.arg1 = StageStates[0][D3DTSS_COLORARG1];
	pass.arg2 = StageStates[0][D3DTSS_COLORARG2];
	pass.texture = t0 != nullptr;
	pass.texcoord = StageStates[0][D3DTSS_TEXCOORDINDEX];
	pass.transformed = StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] != 0;
	pass.op1 = StageStates[1][D3DTSS_COLOROP];
	pass.lighting = RenderStates[D3DRS_LIGHTING] != 0;
	pass.material_from_vertex = pass.lighting && has_color && RenderStates[D3DRS_COLORVERTEX] != 0 &&
		(RenderStates[D3DRS_DIFFUSEMATERIALSOURCE] == D3DMCS_COLOR1 || RenderStates[D3DRS_AMBIENTMATERIALSOURCE] == D3DMCS_COLOR1 ||
		 RenderStates[D3DRS_EMISSIVEMATERIALSOURCE] == D3DMCS_COLOR1);
	pass.self_lit = t0 != nullptr && t0->SelfLit;
	return pass;
}

// What the passes of one mesh have in common besides their vertices: the buffer and the transform (PrelitMode 1).
uint64_t Device::Relit_Pass_Key(void)
{
	uint64_t key = Mix(Mix(0x9A55, Stream->Storage.Id), Stream->Storage.Version);
	key = Mix(key, StreamStride);
	for (int i = 0; i < 16; ++i) {
		uint32_t bits;
		memcpy(&bits, &(&Transforms[D3DTS_WORLD]._11)[i], 4);
		key = Mix(key, bits);
	}
	return key;
}

// The current draw's triangles by their vertices' places in the buffer (first_vertex: the place of index value min_index), kept
// for Rt_Find_Lightmaps. The index range is inside the buffer (Rt_Record_Draw).
uint64_t Device::Rt_Note_Relit_Triangles(uint32_t first_vertex, UINT min_index, UINT start_index, UINT index_count)
{
	uint64_t key = Mix(Mix(0x7219, Stream->Storage.Id), Stream->Storage.Version);
	key = Mix(Mix(key, Indices->Storage.Id), Indices->Storage.Version);
	key = Mix(Mix(key, (uint64_t(first_vertex) << 32) | min_index), (uint64_t(start_index) << 32) | index_count);
	key = Mix(key, StreamStride);
	std::vector<RelitTriangle> &triangles = RtRelitTriangles[key];
	if (triangles.empty()) {
		triangles.reserve(index_count / 3);
		const uint8_t *data = Indices->Storage.Data.data();
		const bool wide = Indices->Desc.Format == D3DFMT_INDEX32;
		const auto place = [&](UINT i) {
			const uint32_t value = wide ? reinterpret_cast<const uint32_t *>(data)[i] : reinterpret_cast<const uint16_t *>(data)[i];
			return first_vertex + value - min_index;
		};
		for (UINT i = start_index; i + 2 < start_index + index_count; i += 3) {
			triangles.push_back(Relit_Triangle(place(i), place(i + 1), place(i + 2)));
		}
	}
	return key;
}

// Whether the current blended draw is a further picture on this frame's multi-pass bases (PrelitMode 1).
bool Device::Rt_Relit_Layer(uint32_t first_vertex, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count)
{
	if (RtRelitBases.empty() || RenderStates[D3DRS_SRCBLEND] != D3DBLEND_SRCALPHA || RenderStates[D3DRS_DESTBLEND] != D3DBLEND_INVSRCALPHA) {
		return false;
	}
	const auto found = RtRelitBases.find(Relit_Pass_Key());
	if (found == RtRelitBases.end()) {
		return false;
	}
	const uint64_t geometry = Rt_Note_Relit_Triangles(first_vertex, min_index, start_index, index_count);
	uint64_t key = geometry;
	std::vector<const std::vector<RelitTriangle> *> bases;
	for (const RtRelitBaseInfo &base : found->second) {
		if (Relit_Ranges_Meet(base.First, base.Count, first_vertex, num_vertices)) {
			bases.push_back(&RtRelitTriangles[base.Geometry]);
			key = Mix(key, base.Geometry);
		}
	}
	if (bases.empty()) {
		return false;
	}
	const auto known = RtRelitLayers.find(key);
	return known != RtRelitLayers.end() ? known->second :
		RtRelitLayers.emplace(key, Relit_Layer_On_Bases(RtRelitTriangles[geometry], bases)).first->second;
}

// This frame's lightmap passes over a multi-pass base (PrelitMode 1) and which one each of its triangles takes; null unless
// every triangle has exactly one, all with the same scale.
const Device::RtLightmapSplit *Device::Rt_Find_Lightmaps(const RtInstanceRecord &record, std::vector<const RtLightmapPassInfo *> &passes)
{
	passes.clear();
	const auto found = RtLightmapPasses.find(record.PassKey);
	const auto base = RtRelitTriangles.find(record.PassGeometry);
	if (found == RtLightmapPasses.end() || base == RtRelitTriangles.end()) {
		return nullptr;
	}
	uint64_t key = 0;
	for (const RtLightmapPassInfo &info : found->second) {
		if (info.Uv == record.PassUv && Relit_Ranges_Meet(info.First, info.Count, record.PassFirst, record.PassCount)) {
			passes.push_back(&info);
			key = Mix(key, info.Geometry);
		}
	}
	if (passes.empty()) {
		return nullptr;
	}
	RtLightmapSplit &split = RtLightmapSplits[record.PassGeometry];
	if (split.Passes != key) {
		split.Passes = key;
		std::vector<const std::vector<RelitTriangle> *> triangles;
		for (const RtLightmapPassInfo *info : passes) {
			triangles.push_back(&RtRelitTriangles[info->Geometry]);
		}
		split.Ok = Relit_Split_Lightmaps(base->second, triangles, split.PassOf);
		split.Single = split.Ok && std::all_of(split.PassOf.begin(), split.PassOf.end(), [&](uint16_t p) { return p == split.PassOf[0]; });
	}
	if (!split.Ok) {
		return nullptr;
	}
	for (uint16_t p : split.PassOf) {
		if (memcmp(passes[p]->Scale, passes[split.PassOf[0]]->Scale, sizeof(passes[p]->Scale)) != 0) {
			return nullptr;
		}
	}
	return &split;
}

// vk_relit_world.h Relit_Lit_Bake_Scale of the current material, global ambient and enabled lights.
RelitRgb Device::Rt_Lit_Bake_Scale(void)
{
	const DWORD g = RenderStates[D3DRS_AMBIENT];
	RelitRgb lights_ambient = { 0.0f, 0.0f, 0.0f };
	for (int i = 0; i < 8; ++i) {
		if (LightEnabled[i]) {
			lights_ambient.r += Lights[i].Ambient.r;
			lights_ambient.g += Lights[i].Ambient.g;
			lights_ambient.b += Lights[i].Ambient.b;
		}
	}
	return Relit_Lit_Bake_Scale({ Material.Emissive.r, Material.Emissive.g, Material.Emissive.b },
		{ float((g >> 16) & 255) / 255.0f, float((g >> 8) & 255) / 255.0f, float(g & 255) / 255.0f },
		{ Material.Ambient.r, Material.Ambient.g, Material.Ambient.b }, lights_ambient);
}

/*
** Called by DrawIndexedPrimitive for every draw; keeps those that belong in the RT scene. Returns true
** when the draw should not be rasterised: an environment-map pass that ray traced reflections replace.
*/
bool Device::Rt_Record_Draw(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count)
{
	if (!RtEnabled || !World_Redirect() || Stream == nullptr || Indices == nullptr || StreamStride < 12 || type != D3DPT_TRIANGLELIST) {
		return false;
	}
	const UINT index_size = Indices->Desc.Format == D3DFMT_INDEX32 ? 4 : 2;
	const UINT index_count = prim_count * 3;
	const size_t first_vertex = StreamOffset / StreamStride + size_t(int64_t(base_vertex) + min_index);
	const size_t vertex_begin = size_t(StreamOffset) + size_t(int64_t(base_vertex) + min_index) * StreamStride;
	if (num_vertices == 0 || index_count == 0 || vertex_begin + size_t(num_vertices) * StreamStride > Stream->Storage.Data.size() ||
		size_t(start_index + index_count) * index_size > Indices->Storage.Data.size()) {
		return false;
	}
	const bool other_camera = HaveWorldCamera && memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0;
	const D3DMATRIX &w = Transforms[D3DTS_WORLD];

	// The draw's geometry, independent of how it is shaded; with the transform it names one surface,
	// so a material's passes (base pass, environment-map pass) can be matched.
	uint64_t base_key = Mix(0, uint64_t(uintptr_t(&Stream->Storage)));
	base_key = Mix(base_key, Stream->Storage.Version);
	base_key = Mix(base_key, uint64_t(uintptr_t(&Indices->Storage)));
	base_key = Mix(base_key, Indices->Storage.Version);
	base_key = Mix(base_key, (uint64_t(first_vertex) << 32) | num_vertices);
	base_key = Mix(base_key, (uint64_t(start_index) << 32) | index_count);
	base_key = Mix(base_key, (uint64_t(StreamStride) << 32) | min_index);
	uint64_t reflect_key = base_key;
	for (int i = 0; i < 16; ++i) {
		uint32_t bits;
		memcpy(&bits, &(&w._11)[i], 4);
		reflect_key = Mix(reflect_key, bits);
	}

	// Environment-mapped passes (camera-space normal / reflection vector texture coordinates), blended
	// over a surface drawn earlier this frame: that surface is reflective. With ray traced reflections
	// the pass itself is not drawn; the reflection pass adds the real reflection instead.
	for (int stage = 0; stage < 2; ++stage) {
		const DWORD tci = StageStates[stage][D3DTSS_TEXCOORDINDEX] >> 16;
		if (Textures[stage] != nullptr && (tci == 1 || tci == 3) && RenderStates[D3DRS_ALPHABLENDENABLE] != 0 &&
			RenderStates[D3DRS_ZWRITEENABLE] == 0) {
			++RtStats.EnvDraws;
			if (!other_camera && RtFrameBaseKeys.count(reflect_key) != 0) {
				RtEnvMarks.insert(reflect_key);
				++RtStats.EnvMarked;
				if (Rt_Reflections_On()) {
					++RtStats.EnvSkipped;
					return true;
				}
			}
			return false;
		}
	}

	static const bool emissive_log = getenv("OPENW3D_EMISSIVE_LOG") != nullptr;
	if (emissive_log && EmissiveLightsOn && !other_camera) {
		Rt_Log_Emissive_Candidate(vertex_begin, num_vertices, reflect_key);
	}
	static const bool relit_log = getenv("OPENW3D_RELIT_LOG") != nullptr;
	if (relit_log && !other_camera) {
		Rt_Log_Relit_Draw(vertex_begin, num_vertices, reflect_key);
	}

	// Relit world: a multiplicative lightmap pass over a base pass drawn this frame (PrelitMode 1). Not in the RT scene (no
	// depth write); its lightmap becomes the bake of the base instances below it where the materials are made.
	if (RelitWorldOn && !other_camera && RenderStates[D3DRS_ALPHABLENDENABLE] != 0 && (FVF & D3DFVF_POSITION_MASK) != D3DFVF_XYZRHW &&
		DrawLighting == RhiDrawLighting::BAKED && (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) == 0) {
		const RelitLightmapPass pass = Relit_Lightmap_Pass(Rt_Pass_States());
		Texture *lightmap = pass.ok ? static_cast<Texture *>(Textures[0]) : nullptr;
		GpuImage *lightmap_image = lightmap != nullptr ? lightmap->Get_Gpu_Image() : nullptr;
		if (lightmap_image != nullptr && lightmap_image->View != VK_NULL_HANDLE) {
			const uint64_t geometry = Rt_Note_Relit_Triangles(uint32_t(first_vertex), min_index, start_index, index_count);
			std::vector<RtLightmapPassInfo> &over = RtLightmapPasses[Relit_Pass_Key()];
			auto known = std::find_if(over.begin(), over.end(), [&](const RtLightmapPassInfo &i) { return i.Geometry == geometry; });
			RtLightmapPassInfo &info = known != over.end() ? *known : over.emplace_back();		// (drawn twice: once)
			info.Geometry = geometry;
			info.First = uint32_t(first_vertex);
			info.Count = num_vertices;
			info.Lightmap = lightmap_image->View;
			info.Uv = pass.uv;
			const RelitRgb lit = pass.lit_modulate ? Rt_Lit_Bake_Scale() : RelitRgb{ 1.0f, 1.0f, 1.0f };
			info.Scale[0] = pass.scale * lit.r;
			info.Scale[1] = pass.scale * lit.g;
			info.Scale[2] = pass.scale * lit.b;
		}
		RelitLayerDraw = lightmap == nullptr && Rt_Relit_Layer(uint32_t(first_vertex), num_vertices, min_index, start_index, index_count);
		return false;
	}

	// The surfaces that define the depth buffer: opaque, depth-writing, transformed (not XYZRHW).
	if ((FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW || DepthStencil == nullptr ||
		RenderStates[D3DRS_ZWRITEENABLE] == 0 || RenderStates[D3DRS_ALPHABLENDENABLE] != 0 ||
		(RenderStates[D3DRS_COLORWRITEENABLE] & 0xF) == 0) {
		return false;
	}
	// Stage 0's texture and plain texture coordinates (hit shading). Alpha-tested draws (fences,
	// foliage, grates) are traced with an any-hit alpha test of that texture; with generated or
	// transformed coordinates they stay out of the scene.
	const bool alpha = RenderStates[D3DRS_ALPHATESTENABLE] != 0;
	Texture *texture = static_cast<Texture *>(Textures[0]);
	GpuImage *image = texture ? texture->Get_Gpu_Image() : nullptr;
	const VkImageView view = image != nullptr ? image->View : VK_NULL_HANDLE;
	const DWORD tci = StageStates[0][D3DTSS_TEXCOORDINDEX];
	uint32_t uv_offset = 0;
	const bool has_uv = view != VK_NULL_HANDLE && (tci >> 16) == 0 && Rt_Texcoord_Offset(FVF, tci & 0xFFFF, uv_offset) && uv_offset + 8 <= StreamStride;
	if (alpha && (!has_uv || StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] != 0)) {
		++RtStats.AlphaTested;
		return false;
	}
	uint32_t color_offset = 0;
	const bool has_color = (FVF & D3DFVF_DIFFUSE) != 0 && Rt_Diffuse_Offset(FVF, color_offset) && color_offset + 4 <= StreamStride;
	uint32_t normal_offset = 0;
	// (a prelit mesh's detail-only normal is left out: the hit shading keeps the face normal it had before)
	const bool has_normal = Lit_Normal_In_Fvf() && Rt_Normal_Offset(FVF, normal_offset) && normal_offset + 12 <= StreamStride;
	if (other_camera) {
		++RtStats.OtherCamera;		// first-person weapon: drawn with its own camera, not part of the world
		return false;
	}
	RtFrameBaseKeys.insert(reflect_key);
	if (RenderStates[D3DRS_FOGENABLE] != 0) {
		RtFogColor = RenderStates[D3DRS_FOGCOLOR];
		memcpy(&RtFogStart, &RenderStates[D3DRS_FOGSTART], 4);
		memcpy(&RtFogEnd, &RenderStates[D3DRS_FOGEND], 4);
		RtFogValid = true;
	}
	const bool transient = (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0;	// skins: new vertices every frame

	// Which bake the draw multiplies (Relit world). A lightmapped draw (PrelitMode 2: stage 0 the lightmap, stage 1 the albedo)
	// also keeps its albedo's UVs for the relight; the BLAS key says so (the same vertices without them are another BLAS).
	RelitBakeSource bake = Rt_Bake_Source(has_color);
	bool picture_only = false;		// a self-lit lightmapped draw: no receiver, but the RT passes need its picture
	if (bake.kind == RelitBake::NONE && !transient) {
		const RelitBakeSource picture = Relit_Lightmap_Picture(Rt_Draw_Stages(has_color));
		if (picture.kind == RelitBake::LIGHTMAP) {
			bake = picture;
			picture_only = true;
		}
	}
	Texture *albedo_texture = nullptr;
	GpuImage *albedo_image = nullptr;
	uint32_t uv1_offset = 0;
	bool has_uv1 = false;
	if (bake.kind == RelitBake::LIGHTMAP && has_uv && StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] == 0 && StageStates[1][D3DTSS_TEXTURETRANSFORMFLAGS] == 0) {
		albedo_texture = static_cast<Texture *>(Textures[1]);	// (a 2D texture: Rt_Bake_Source)
		albedo_image = albedo_texture->Get_Gpu_Image();
		has_uv1 = albedo_image != nullptr && albedo_image->View != VK_NULL_HANDLE && Rt_Texcoord_Offset(FVF, bake.albedo_uv, uv1_offset) &&
			uv1_offset + 8 <= StreamStride;
	}
	// A multi-pass base (PrelitMode 1: the albedo here, the lightmap in a later blended pass) keeps the other UV set for the
	// lightmap, in Relit world only: off, its BLAS stays as it was.
	RelitMultiPassBase multi_pass = { false, 0 };
	if (RelitWorldOn && bake.kind == RelitBake::NONE && has_uv && StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] == 0) {
		multi_pass = Relit_Multi_Pass_Base(Rt_Draw_Stages(has_color), (FVF & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
		multi_pass.ok = multi_pass.ok && Rt_Texcoord_Offset(FVF, multi_pass.lightmap_uv, uv1_offset) && uv1_offset + 8 <= StreamStride;
		has_uv1 = multi_pass.ok;
	}

	// What stays is named by its contents, not by where it lies in the buffers (vk_geometry.cpp). A skin by its index
	// range: every skinned mesh instance has its own in its container's index buffer, while its place in the dynamic
	// vertex buffer moves with what else is visible.
	bool skin = transient && RtSkinRefit;
	uint64_t skin_key = 0;
	if (skin) {
		skin_key = Mix(0x5C1, uint64_t(uintptr_t(&Indices->Storage)));
		skin_key = Mix(skin_key, Indices->Storage.Version);
		skin_key = Mix(skin_key, (uint64_t(start_index) << 32) | index_count);
		skin_key = Mix(skin_key, (uint64_t(num_vertices) << 32) | min_index);
		skin_key = Mix(skin_key, StreamStride);
	}
	const uint64_t attribute_bits = (uint64_t(has_normal ? normal_offset : 0xFFFF) << 32) | (uint64_t(has_uv ? uv_offset : 0xFFFF) << 16) | (has_color ? color_offset : 0xFFFF);
	const auto key_of = [&](uint64_t shape_key) {
		uint64_t k = Mix(shape_key, attribute_bits);
		if (transient) {
			k = Mix(k, 0xD1);
		}
		if (alpha) {
			k = Mix(k, 0xA1);
		}
		if (has_uv1) {
			k = Mix(k, 0x1A00000000ull | uv1_offset);
		}
		return k;
	};
	uint64_t key = key_of(skin ? skin_key : transient ? base_key : Geometry_Key(vertex_begin, num_vertices, min_index, start_index, index_count));

	auto found = RtBlases.find(key);
	if (skin && found == RtBlases.end() && !RtSkinCandidateKeys.Seen(key)) {
		// Not drawn with this key last frame: built for this frame only, kept once the key comes back (vk_rt_skin_refit.h).
		skin = false;
		key = key_of(base_key);
		found = RtBlases.find(key);
	}
	// A built skin's first draw this frame: its new pose (positions, normals) for the refit at the end of the pass.
	bool skin_pose = found != RtBlases.end() && found->second.Skin && found->second.LastFrame != RtFrameCounter;
	if (skin_pose && found->second.As == VK_NULL_HANDLE) {
		RtBlases.erase(found);		// never built (a frame that did not trace dropped its build): queued anew below
		found = RtBlases.end();
		skin_pose = false;
	}
	if (found == RtBlases.end() || skin_pose) {
		// New geometry: copy its positions, (rebased) indices and shading attributes for the build at the end of the pass.
		const auto copy_start = RtLogCpu ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
		RtPendingBuild build;
		build.Key = key;
		build.Update = skin_pose;
		build.Positions.resize(size_t(num_vertices) * 3);
		RtBlas fresh;
		RtBlas &blas = skin_pose ? found->second : fresh;
		for (int k = 0; k < 3; ++k) {
			blas.Lo[k] = 1e30f;
			blas.Hi[k] = -1e30f;
		}
		const uint8_t *src = Stream->Storage.Data.data() + vertex_begin;
		for (UINT v = 0; v < num_vertices; ++v) {
			float *dst = &build.Positions[size_t(v) * 3];
			memcpy(dst, src + size_t(v) * StreamStride, 12);
			for (int k = 0; k < 3; ++k) {
				if (!std::isfinite(dst[k]) || std::fabs(dst[k]) > 1e7f) {
					dst[k] = 0.0f;
					++RtStats.BadVertices;
				}
				blas.Lo[k] = std::min(blas.Lo[k], dst[k]);
				blas.Hi[k] = std::max(blas.Hi[k], dst[k]);
			}
		}
		const uint8_t *indices = Indices->Storage.Data.data() + size_t(start_index) * index_size;
		build.Indices.resize(skin_pose ? 0 : index_count);
		for (UINT i = 0; !skin_pose && i < index_count; ++i) {
			const uint32_t value = index_size == 4 ? reinterpret_cast<const uint32_t *>(indices)[i] : reinterpret_cast<const uint16_t *>(indices)[i];
			// Index values address base_vertex + value; our vertex 0 is base_vertex + min_index.
			const int64_t local = int64_t(value) - int64_t(min_index);
			build.Indices[i] = (local >= 0 && local < int64_t(num_vertices)) ? uint32_t(local) : 0u;
		}
		if (has_uv && !skin_pose) {
			build.Uvs.resize(size_t(num_vertices) * 2);
			for (UINT v = 0; v < num_vertices; ++v) {
				memcpy(&build.Uvs[size_t(v) * 2], src + size_t(v) * StreamStride + uv_offset, 8);
			}
		}
		if (has_uv1 && !skin_pose) {
			build.Uvs1.resize(size_t(num_vertices) * 2);
			for (UINT v = 0; v < num_vertices; ++v) {
				memcpy(&build.Uvs1[size_t(v) * 2], src + size_t(v) * StreamStride + uv1_offset, 8);
			}
		}
		if (has_normal) {
			build.Normals.resize(size_t(num_vertices) * 3);
			for (UINT v = 0; v < num_vertices; ++v) {
				float *n = &build.Normals[size_t(v) * 3];
				memcpy(n, src + size_t(v) * StreamStride + normal_offset, 12);
				if (!std::isfinite(n[0]) || !std::isfinite(n[1]) || !std::isfinite(n[2])) {
					n[0] = n[1] = 0.0f;
					n[2] = 1.0f;
				}
			}
		}
		if (has_color && !skin_pose) {
			build.Colors.resize(num_vertices);
			for (UINT v = 0; v < num_vertices; ++v) {
				memcpy(&build.Colors[v], src + size_t(v) * StreamStride + color_offset, 4);
			}
		}
		RtPending.push_back(std::move(build));
		if (!skin_pose) {
			fresh.Triangles = prim_count;
			fresh.Transient = transient;
			fresh.Skin = skin;
			fresh.Alpha = alpha;
			fresh.HasUv = has_uv;
			fresh.HasUv1 = has_uv1;
			fresh.HasColor = has_color;
			fresh.HasNormal = has_normal;
			found = RtBlases.emplace(key, std::move(fresh)).first;
			if (!transient && !RtEvictedKeys.empty() && RtEvictedKeys.erase(key) != 0) {
				++RtRebuiltStatic;		// freed by the keep window, drawn again
			}
			if (skin) {
				RtSkinKeys.insert(key);
			} else if (transient) {
				RtTransientKeys.push_back(key);
			}
		}
		if (transient) {
			++RtStats.Dynamic;
			if (RtLogCpu) {
				RtCpuCopyMs += Rt_Ms_Since(copy_start);
			}
		}
	}
	found->second.LastFrame = RtFrameCounter;
	found->second.LastSeconds = RtFrameSeconds;

	// Instance: the world transform. VkTransformMatrixKHR is 3x4 for column vectors; D3D's world
	// matrix is for row vectors (p' = p W), so the instance matrix is the transpose of W's first 3 columns.
	for (int i = 0; i < 16; ++i) {
		if (!std::isfinite((&w._11)[i]) || std::fabs((&w._11)[i]) > 1e7f) {
			++RtStats.BadTransforms;	// one non-finite instance would break the whole TLAS
			return false;
		}
	}
	RtInstanceRecord record;
	record.Key = key;
	record.ReflectKey = reflect_key;
	for (int r = 0; r < 3; ++r) {
		for (int c = 0; c < 4; ++c) {
			record.Transform.matrix[r][c] = w.m[c][r];
		}
	}
	// Facing: the raster culls by screen-space winding (D3D: clockwise = front, CULL_CCW default), ray
	// tracing by object-space winding, so a mirrored world matrix flips it. Two-sided draws stay two-sided.
	// Measured (OPENW3D_RT_DEBUG=2 on C&C_Field): with FLIP_FACING for CULL_CCW, 0.14% of pixels
	// disagree with the depth buffer when back faces are culled; without it, 93%.
	const DWORD cull = RenderStates[D3DRS_CULLMODE];
	if (cull == D3DCULL_NONE) {
		record.Flags = VK_GEOMETRY_INSTANCE_TRIANGLE_FACING_CULL_DISABLE_BIT_KHR;
	} else {
		const float det = w._11 * (w._22 * w._33 - w._23 * w._32) - w._12 * (w._21 * w._33 - w._23 * w._31) + w._13 * (w._21 * w._32 - w._22 * w._31);
		const bool flip = (cull == D3DCULL_CW) == (det < 0.0f);
		record.Flags = flip ? VK_GEOMETRY_INSTANCE_TRIANGLE_FLIP_FACING_BIT_KHR : 0;
	}
	// A lit level mesh whose colour is the vertex colour alone is a vertex bake in Relit world (Relit_Lit_Vertex_Bake): relit
	// like a prelit draw, not given the indirect light of dynamically lit surfaces on top.
	const bool dynamic_lit = transient || (DrawLighting == RhiDrawLighting::DYNAMIC && bake.kind != RelitBake::VERTEX);
	// Level geometry lit at run time (not skins) is a static occluder all the same (vk_rt_instance.h).
	const RtInstanceClass instance_class = Rt_Instance_Class(TraceMode == RhiTraceMode::SHADOW_ONLY, TraceMode == RhiTraceMode::VIEW_MODEL,
		dynamic_lit, DrawLevel && !transient);
	record.Mask = instance_class.Mask;
	record.Custom = instance_class.Custom;
	if (dynamic_lit) {
		// The engine only adds the sun to the lights of objects that are in the sun (not indoors).
		// Without it there is no sunlight on the surface to take away. Draw_Sun_Light (vk_shadowmap.cpp) gives
		// the sun's share of the draw's light, for shadows that take away what it gives.
		int sun_slot = 0;
		float sun_ratio = 0.0f;
		if (Draw_Sun_Light(&sun_slot, &sun_ratio) >= 0) {
			record.Custom |= RT_CUSTOM_SUNLIT;
			++RtStats.Sunlit;
			record.SunRatio = sun_ratio;
		}
	}
	if (!RtSceneLightsValid && dynamic_lit && RenderStates[D3DRS_LIGHTING] != 0 && RtShadowMode != 0 && RtLocalShadowStrength > 0.0f) {
		Rt_Gather_Lights();
	}
	record.Texture = view;
	if (EmissiveLightsOn && texture != nullptr && !alpha) {
		// Emissive surfaces as lights (rhi_glow.h): self-lit lit draws, unlit and prelit draws of glowing textures.
		const bool prelit = DrawLighting == RhiDrawLighting::BAKED;
		Texture *picture = prelit && Relit_Glow_Picture_Stage(Rt_Draw_Stages(has_color)) == 1 ? static_cast<Texture *>(Textures[1]) : texture;
		const RhiGlowSurface surface = { prelit, RenderStates[D3DRS_LIGHTING] != 0,
			RenderStates[D3DRS_COLORVERTEX] != 0 && has_color && RenderStates[D3DRS_EMISSIVEMATERIALSOURCE] == D3DMCS_COLOR1,
			{ Material.Emissive.r, Material.Emissive.g, Material.Emissive.b }, picture->Glow };
		float tint[3];
		if (Rhi_Surface_Glows(surface, tint)) {
			Rt_Add_Emissive(picture, w, found->second.Lo, found->second.Hi, tint);
		}
	}
	// Indirect lighting replaces the FFP ambient term of dynamically lit surfaces whose colour is
	// texture x lit diffuse (stage 0 MODULATE / SELECTARG2, the way W3D draws them).
	if (dynamic_lit && RenderStates[D3DRS_LIGHTING] != 0) {
		const DWORD op = StageStates[0][D3DTSS_COLOROP];
		const DWORD arg1 = StageStates[0][D3DTSS_COLORARG1] & D3DTA_SELECTMASK, arg2 = StageStates[0][D3DTSS_COLORARG2] & D3DTA_SELECTMASK;
		const bool modulate = op == D3DTOP_MODULATE && ((arg1 == D3DTA_TEXTURE && arg2 == D3DTA_DIFFUSE) || (arg1 == D3DTA_DIFFUSE && arg2 == D3DTA_TEXTURE));
		const bool diffuse_only = (op == D3DTOP_SELECTARG2 && arg2 == D3DTA_DIFFUSE) || (op == D3DTOP_SELECTARG1 && arg1 == D3DTA_DIFFUSE);
		// Self-lit (emissive) surfaces such as terminal screens saturate the lit colour: their ambient
		// share is not what the term says, and they do not need light from the scene. Left alone.
		const bool emissive_vertex = RenderStates[D3DRS_COLORVERTEX] != 0 && has_color && RenderStates[D3DRS_EMISSIVEMATERIALSOURCE] == D3DMCS_COLOR1;
		const bool emissive = emissive_vertex || std::max(Material.Emissive.r, std::max(Material.Emissive.g, Material.Emissive.b)) > 0.2f;
		if ((modulate || diffuse_only) && !emissive) {
			const DWORD g = RenderStates[D3DRS_AMBIENT];
			float ambient[3] = { float((g >> 16) & 255) / 255.0f, float((g >> 8) & 255) / 255.0f, float(g & 255) / 255.0f };
			for (int i = 0; i < 8; ++i) {
				if (LightEnabled[i]) {
					ambient[0] += Lights[i].Ambient.r;
					ambient[1] += Lights[i].Ambient.g;
					ambient[2] += Lights[i].Ambient.b;
				}
			}
			const bool vertex_colors = RenderStates[D3DRS_COLORVERTEX] != 0 && has_color;
			const bool ambient_vertex = vertex_colors && RenderStates[D3DRS_AMBIENTMATERIALSOURCE] == D3DMCS_COLOR1;
			const bool diffuse_vertex = vertex_colors && RenderStates[D3DRS_DIFFUSEMATERIALSOURCE] == D3DMCS_COLOR1;
			const float mat_ambient[3] = { Material.Ambient.r, Material.Ambient.g, Material.Ambient.b };
			const float mat_diffuse[3] = { Material.Diffuse.r, Material.Diffuse.g, Material.Diffuse.b };
			for (int k = 0; k < 3; ++k) {
				record.Ambient[k] = ambient[k] * (ambient_vertex ? 1.0f : mat_ambient[k]);	// vertex: x the vertex colour in the shader
				record.Diffuse[k] = diffuse_vertex ? 1.0f : mat_diffuse[k];
			}
			record.Gi = true;
			record.GiFlags = (ambient_vertex ? RT_MATERIAL_AMBIENT_VERTEX : 0) | (diffuse_vertex ? RT_MATERIAL_DIFFUSE_VERTEX : 0);
			RtGlobalAmbient = g;
			if (diffuse_only) {
				record.Texture = VK_NULL_HANDLE;	// white
			}
		}
	}
	record.Object = DrawObject;
	record.SelfLit = !dynamic_lit && texture != nullptr && texture->SelfLit;
	// Level relighting: prelit draws whose colour is texture x vertex colour (the baked light), or the
	// vertex colour alone.
	// Not lamps, screens and lit windows: they shine by themselves.
	// Lightmapped prelit draws (stage 0 the lightmap x the lit material, stage 1 the albedo) are receivers in Relit world only
	// (RT_MATERIAL_LIGHTMAP, set where the materials are made): the bake is the lightmap texel x the material's colour.
	// A multi-pass base (PrelitMode 1) is a receiver in Relit world once its lightmap pass is seen (RtLightmapPasses).
	record.Relight = bake.kind == RelitBake::VERTEX;
	if (has_uv1) {
		if (multi_pass.ok) {
			record.Bake = RelitBake::LIGHTMAP_PASS;
			record.PassKey = Relit_Pass_Key();
			record.PassGeometry = Rt_Note_Relit_Triangles(uint32_t(first_vertex), min_index, start_index, index_count);
			record.PassFirst = uint32_t(first_vertex);
			record.PassCount = num_vertices;
			record.PassUv = multi_pass.lightmap_uv;
			if (!other_camera) {
				RtRelitBases[record.PassKey].push_back({ record.PassGeometry, record.PassFirst, record.PassCount });
			}
		} else {
			record.Bake = RelitBake::LIGHTMAP;
			record.Albedo = albedo_image->View;
			record.PictureOnly = picture_only;
		}
		const RelitRgb scale = Rt_Lit_Bake_Scale();
		record.BakeScale[0] = scale.r;
		record.BakeScale[1] = scale.g;
		record.BakeScale[2] = scale.b;
	}
	if (alpha) {
		record.Alpha = true;
		record.AlphaFunc = RenderStates[D3DRS_ALPHAFUNC];
		record.AlphaRef = float(RenderStates[D3DRS_ALPHAREF] & 0xFF) / 255.0f;
		++RtStats.AlphaInstances;
	}
	// Water: a large, flat, horizontal opaque surface with animated texture coordinates.
	if (!dynamic_lit && (StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] != 0 || StageStates[1][D3DTSS_TEXTURETRANSFORMFLAGS] != 0)) {
		const RtBlas &blas = found->second;
		float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
		for (int corner = 0; corner < 8; ++corner) {
			const float p[3] = { (corner & 1) ? blas.Hi[0] : blas.Lo[0], (corner & 2) ? blas.Hi[1] : blas.Lo[1], (corner & 4) ? blas.Hi[2] : blas.Lo[2] };
			for (int k = 0; k < 3; ++k) {
				const float x = p[0] * w.m[0][k] + p[1] * w.m[1][k] + p[2] * w.m[2][k] + w.m[3][k];
				lo[k] = std::min(lo[k], x);
				hi[k] = std::max(hi[k], x);
			}
		}
		const float extent = std::max(hi[0] - lo[0], hi[1] - lo[1]);
		if (Water_Raster_Surface(extent, hi[2] - lo[2])) {	// vk_water_raster.h: the raster water picks the same
			record.Reflect = RT_REFLECT_WATER;
			++RtStats.Water;
		}
	}
	record.BumpScale = record.Bake == RelitBake::LIGHTMAP ? albedo_texture->BumpScale : texture != nullptr ? texture->BumpScale : 1.0f;
	// Generated normal maps: the relight bends its normal by the setup's map of the relit picture (Prepare_Textures made it)
	// instead of the picture's luminance; the parallax reads its depth.
	{
		const int stage = record.Bake == RelitBake::LIGHTMAP ? 1 : 0;
		const Texture *picture = stage == 1 ? albedo_texture : texture;
		if (DrawRtNormalMap[stage] != nullptr && DrawRtNormalMap[stage]->View != VK_NULL_HANDLE && picture != nullptr &&
			has_uv && StageStates[stage][D3DTSS_TEXTURETRANSFORMFLAGS] == 0) {
			record.NormalMap = DrawRtNormalMap[stage]->View;
			record.BumpScale = picture->GeneratedBumpScale;
			// The relief the raster parallax moves the picture by (Rt_Write_Materials applies the option and its depth): stage 0's,
			// or a lightmapped draw's stage 1 (vk_parallax.h Parallax_Stage; rt_relight.comp marches the albedo's UV either way).
			// Lightmapped ground (rock, terrain) stays flat there (Prepare_Textures, Parallax_Picture_Marched), and the terrain
			// shader never marches this relief.
			record.ParallaxDepth = (stage == 0 || ParallaxLightmappedOn) && !(TerrainOn && picture->Terrain) &&
				vkrhi::Parallax_Picture_Marched(stage, picture->Rock.Rock || picture->Terrain) ? picture->Normal_Depth_Cm() : 0.0f;		// (cm here)
		}
	}
	record.Skin = texture != nullptr && Skin_Active(SkinOn, texture->Skin) ? texture->Skin : 0.0f;
	// Material pass: shiny surfaces by texture name get glossy reflections.
	if (record.Reflect == 0 && RtGlossy && texture != nullptr && texture->SurfaceClass != 0 && !alpha) {
		record.Reflect = RT_REFLECT_GLOSSY;
		record.Surface = texture->SurfaceClass;
	}
	// Glass reflection per texel (vk_glass.h): the reflection pass traces the glass texels of the material map (its alpha),
	// whatever the picture's class or reflection kind. The map is this draw's (Prepare_Textures).
	if (texture != nullptr && has_uv && StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] == 0 && DrawMaterialMap != nullptr &&
		Glass_Rt_Traced(Rt_Reflections_On(), RtGlossy && Glass_Rt_Env_On(), Glass_Active(MaterialsOn, Glass_Env_Strength() > 0.0f, texture->Glass), alpha)) {
		record.GlassMap = DrawMaterialMap->View;
		record.GlassStrength = Glass_Env_Strength();
	}
	// Vehicle dirt (vk_draw.cpp DrawRtDirt): the reflection pass makes the dirty paint matte as the raster does.
	if (DrawRtDirt[0] > 0.0f && !alpha) {
		memcpy(record.Dirt, DrawRtDirt, sizeof(record.Dirt));
	}
	uint64_t instance_key = Mix(key, record.Flags | (record.Mask << 8));
	if (alpha) {
		instance_key = Mix(instance_key, uint64_t(uintptr_t(view)));
	}
	for (int r = 0; r < 3; ++r) {
		for (int c = 0; c < 4; ++c) {
			uint32_t bits;
			memcpy(&bits, &record.Transform.matrix[r][c], 4);
			instance_key = Mix(instance_key, bits);
		}
	}
	// Prelit and level geometry is kept after it leaves the view (vk_rt_instance.h).
	bool persists = Rt_Instance_Persists(transient, alpha, DrawLighting == RhiDrawLighting::BAKED, DrawLevel);
	if (persists && RtPersistent.find(instance_key) == RtPersistent.end()) {
		// A new placement: a geometry that gets one near its last on many frames in a row moves (a prelit door or
		// elevator), and its kept placements would leave ghost shadows for the keep window (vk_rt_mover.h).
		RtMoverState &mover = RtMovers[key];
		const bool was_moving = mover.Moving;
		const RtBlas &blas = found->second;
		float centre[3], reach = 0.0f;
		for (int k = 0; k < 3; ++k) {
			const float c[3] = { 0.5f * (blas.Lo[0] + blas.Hi[0]), 0.5f * (blas.Lo[1] + blas.Hi[1]), 0.5f * (blas.Lo[2] + blas.Hi[2]) };
			centre[k] = c[0] * w.m[0][k] + c[1] * w.m[1][k] + c[2] * w.m[2][k] + w.m[3][k];
			const float half = 0.5f * (blas.Hi[k] - blas.Lo[k]);
			const float scale = std::sqrt(w.m[k][0] * w.m[k][0] + w.m[k][1] * w.m[k][1] + w.m[k][2] * w.m[k][2]);
			reach += half * half * scale * scale;
		}
		reach = std::sqrt(reach);
		if (Rt_Mover_New_Placement(mover, RtFrameCounter, centre, reach)) {
			persists = false;
			if (!was_moving) {
				++RtMovingGeometries;
				for (auto it = RtPersistent.begin(); it != RtPersistent.end();) {	// its trail so far
					it = it->second.Record.Key == key ? RtPersistent.erase(it) : std::next(it);
				}
			}
		}
	} else if (persists) {
		const auto mover = RtMovers.find(key);
		persists = mover == RtMovers.end() || !mover->second.Moving;
	}
	if (persists) {
		RtPersistentInstance &persistent = RtPersistent[instance_key];
		persistent.Record = record;
		persistent.LastFrame = RtFrameCounter;
		persistent.LastSeconds = RtFrameSeconds;
		if (view != VK_NULL_HANDLE) {
			RtPersistentViews.insert(view);
		}
		if (record.GlassMap != VK_NULL_HANDLE) {
			RtPersistentViews.insert(record.GlassMap);
		}
		if (record.NormalMap != VK_NULL_HANDLE) {
			RtPersistentViews.insert(record.NormalMap);
		}
		if (record.Albedo != VK_NULL_HANDLE) {
			RtPersistentViews.insert(record.Albedo);
		}
		return false;
	}
	if (RtInstanceKeys.insert(instance_key).second) {
		RtFrameInstances.push_back(record);
	}
	return false;
}

void Device::Rt_Begin_Frame(void)
{
	++RtFrameCounter;
	RtSkinCandidateKeys.End_Frame();
	RtFrameSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - RtClockStart).count();
	RtFrameInstances.clear();
	RtInstanceKeys.clear();
	RtFrameBaseKeys.clear();
	RtEnvMarks.clear();
	RtLightmapPasses.clear();
	RtRelitBases.clear();
	RtFogValid = false;
	RtFrameLights.clear();
	RtEmissive.clear();
	RtSmokeParticles.clear();
	RtStats = RtFrameStats();
	RtWorldEnded = false;
	Rt_Update_Particle_Set();
}

/*
** Lit particles: point this slot's particle set at its TLAS (from FRAME_COUNT frames ago; the slot's
** fence has been waited) and its light buffers (rewritten by the host this frame before submission).
*/
void Device::Rt_Update_Particle_Set(void)
{
	if (!LitParticles || ParticleSets[FrameIndex] == VK_NULL_HANDLE) {
		return;
	}
	RtFrameData &frame = RtFrames[FrameIndex];
	ParticleSetValid[FrameIndex] = false;
	if (!frame.TlasBuilt || frame.Tlas == VK_NULL_HANDLE || frame.Lights.Buffer == VK_NULL_HANDLE || frame.LightGrid.Buffer == VK_NULL_HANDLE) {
		return;
	}
	VkWriteDescriptorSetAccelerationStructureKHR as_info = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR };
	as_info.accelerationStructureCount = 1;
	as_info.pAccelerationStructures = &frame.Tlas;
	const VkDescriptorBufferInfo light_info = { frame.Lights.Buffer, 0, VK_WHOLE_SIZE };
	const VkDescriptorBufferInfo grid_info = { frame.LightGrid.Buffer, 0, VK_WHOLE_SIZE };
	VkWriteDescriptorSet writes[3] = {};
	writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, &as_info, ParticleSets[FrameIndex], 0, 0, 1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, nullptr, nullptr, nullptr };
	writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ParticleSets[FrameIndex], 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &light_info, nullptr };
	writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, ParticleSets[FrameIndex], 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &grid_info, nullptr };
	vkUpdateDescriptorSets(Dev, 3, writes, 0, nullptr);
	ParticleSetValid[FrameIndex] = true;
}

/*
** Does a pass trace rays this frame? With only volumetric smoke on (the default settings) the smoke
** pass is the only one, and most frames have no smoke: then the TLAS, the material table and the
** BLASes of skinned meshes are not built. Called after the world pass, when this frame's smoke and
** fire particles (and the dust of recent blasts) are known.
*/
bool Device::Rt_Scene_Wanted(void) const
{
	if (!RtIdleSkip || WaterOn || EmissiveLightsOn || DynamicLightsOn || SoftParticles || VolumetricOn || RtDebugView != 0 ||
		Rt_Lighting_On() || Rt_Reflections_On() || Rt_Gi_On() || Rt_Relight_On()) {
		return true;
	}
	if (!RtSmokeParticles.empty()) {
		return true;
	}
	// Cloud shadows and wet ground trace too (rt_weather.comp): without this they vanish on frames with nothing else.
	float shadow = 0.0f, wetness = 0.0f;
	Weather_Strengths(shadow, wetness);
	if (Weather_Pass_Draws(shadow, wetness)) {
		return true;
	}
	// Fire sparks keep simulating (and mask the upscaler) for a while after a blast.
	return FireOn && (FireParticles > 0 || !FireBlasts.empty() || FireTime < FireSparksUntil);
}

/*
** End of the world pass: build new BLASes, the TLAS, then run the passes that trace rays.
*/
void Device::Rt_End_World(VkCommandBuffer cmd)
{
	RtWorldEnded = true;
	if (!RtEnabled) {
		return;
	}
	RtFrameData &frame = RtFrames[FrameIndex];
	// GPU time of the RT work (this slot's previous frame has finished): OPENW3D_RT_LOG reports it.
	if (RtQueryPool != VK_NULL_HANDLE) {
		if (RtQueryWritten[FrameIndex]) {
			uint64_t ticks[2] = {};
			if (vkGetQueryPoolResults(Dev, RtQueryPool, 2 * FrameIndex, 2, sizeof(ticks), ticks, sizeof(uint64_t), VK_QUERY_RESULT_64_BIT) == VK_SUCCESS &&
				ticks[1] >= ticks[0]) {
				const double ms = double(ticks[1] - ticks[0]) * RtTimestampPeriod * 1e-6;
				RtGpuMsSum += ms;
				++RtGpuMsCount;
				if (RtQueryStaticBuilds[FrameIndex]) {
					RtBuildGpuMsSum += ms;
					RtBuildGpuMsMax = std::max(RtBuildGpuMsMax, ms);
					++RtBuildGpuFrames;
				}
			}
		}
		vkCmdResetQueryPool(cmd, RtQueryPool, 2 * FrameIndex, 2);
		vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, RtQueryPool, 2 * FrameIndex);
	}
	if (RtGpuMsCount >= 60) {
		static const bool log_time = getenv("OPENW3D_RT_LOG") != nullptr;
		if (log_time) {
			Log("RT: GPU time %.3f ms/frame (average of %u frames, %ux%u); CPU skinned copies %.3f, BLAS builds %.3f ms/frame%c", RtGpuMsSum / RtGpuMsCount,
				RtGpuMsCount, SceneColor.Width, SceneColor.Height, RtCpuCopyMs / RtGpuMsCount, RtCpuBuildMs / RtGpuMsCount, 10);
		}
		RtCpuCopyMs = 0.0;
		RtCpuBuildMs = 0.0;
		RtGpuMsSum = 0.0;
		RtGpuMsCount = 0;
	}
	const auto free_start = RtLogCpu ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
	for (auto &old : frame.DeferredAs) {
		vkDestroyAccelerationStructureKHR(Dev, old.first, nullptr);
		Rt_Destroy_Buffer(old.second, false);
	}
	frame.DeferredAs.clear();
	if (RtLogCpu) {
		RtCpuBuildMs += Rt_Ms_Since(free_start);
	}
	Rt_Forget_Dead_Views();
	Rt_Mark(cmd, nullptr);

	Tree_Trace();
	if (FireOn) {
		Fire_Add_Dust();		// (into the smoke list: decides whether this frame traces)
	}
	const bool trace = Rt_Scene_Wanted();
	if (!trace) {
		// Nothing traces: skinned meshes (new vertices every frame) are not built. Static geometry still
		// is, once, so the first frame that traces again has no backlog.
		RtPending.erase(std::remove_if(RtPending.begin(), RtPending.end(), [this](const RtPendingBuild &pending) {
			const auto found = RtBlases.find(pending.Key);
			return found == RtBlases.end() || found->second.Transient;
		}), RtPending.end());
		for (uint64_t key : RtTransientKeys) {
			RtBlases.erase(key);		// (never built: nothing to free)
		}
		RtTransientKeys.clear();
	}

	// 1. BLAS builds for new geometry (one batch, its scratch within RtScratchBudget, see vk_rt_blas_batch.h).
	const auto build_start = RtLogCpu ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point();
	if (!RtPending.empty()) {
		std::vector<VkAccelerationStructureGeometryKHR> geometries(RtPending.size());
		std::vector<VkAccelerationStructureBuildGeometryInfoKHR> infos(RtPending.size());
		std::vector<VkAccelerationStructureBuildRangeInfoKHR> ranges(RtPending.size());
		std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> range_ptrs(RtPending.size());
		std::vector<VkDeviceSize> scratch_offsets(RtPending.size());
		std::vector<size_t> pending_of(RtPending.size());	// batch slot -> RtPending index
		std::vector<bool> refit(RtPending.size(), false);	// batch slot: a skin's refit (MODE_UPDATE)
		std::vector<bool> keep(RtPending.size(), false);	// stays pending for a later frame
		VkDeviceSize scratch_total = 0;
		size_t built = 0;
		size_t deferred = 0;
		// Out of memory: the entry is removed, so that the scene never refers to geometry that wasn't built and
		// the next draw tries again.
		const auto failed = [this](uint64_t key) {
			static bool logged_failure = false;
			if (!logged_failure) {
				logged_failure = true;
				Log("RT: out of memory for geometry, trying again%c", 10);
			}
			RtSkinKeys.erase(key);
			RtBlases.erase(key);
		};
		for (size_t i = 0; i < RtPending.size(); ++i) {
			RtPendingBuild &pending = RtPending[i];
			const auto found = RtBlases.find(pending.Key);
			if (found == RtBlases.end() || (found->second.As != VK_NULL_HANDLE && !pending.Update)) {
				continue;		// evicted while it waited for its build, or queued twice and already built
			}
			RtBlas &blas = found->second;
			if (pending.Update) {
				// A built skin's new pose, into the slot the GPU has finished with, refitted or built anew (vk_rt_skin_refit.h).
				const RtSkinStep step = Rt_Skin_Step(blas.SkinFrame, RtFrameCounter, pending.Key, RtSkinRebuildFrames);
				if (step.Swap) {
					std::swap(blas.As, blas.SkinOtherAs);
					std::swap(blas.Storage, blas.SkinOtherStorage);
					std::swap(blas.Attributes, blas.SkinOtherAttributes);
				}
				const bool update = step.Update;
				blas.Address = 0;		// (set again once the build is recorded)
				blas.SkinFrame = 0;
				memcpy(blas.Attributes.Mapped, pending.Positions.data(), pending.Positions.size() * sizeof(float));
				if (!pending.Normals.empty()) {
					memcpy(blas.Attributes.Mapped + blas.NormalOffset, pending.Normals.data(), pending.Normals.size() * sizeof(float));
				}
				vmaFlushAllocation(Allocator, blas.Attributes.Allocation, 0, VK_WHOLE_SIZE);
				VkAccelerationStructureGeometryKHR &geometry = geometries[built];
				geometry = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
				geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
				geometry.flags = blas.Alpha ? 0 : VK_GEOMETRY_OPAQUE_BIT_KHR;
				VkAccelerationStructureGeometryTrianglesDataKHR &triangles = geometry.geometry.triangles;
				triangles = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR };
				triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
				triangles.vertexStride = 12;
				triangles.maxVertex = uint32_t(pending.Positions.size() / 3) - 1;
				triangles.indexType = VK_INDEX_TYPE_UINT32;
				triangles.vertexData.deviceAddress = blas.Attributes.Address;
				triangles.indexData.deviceAddress = blas.Attributes.Address + blas.IndexOffset;
				VkAccelerationStructureBuildGeometryInfoKHR &info = infos[built];
				info = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
				info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
				info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR | VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
				info.mode = update ? VK_BUILD_ACCELERATION_STRUCTURE_MODE_UPDATE_KHR : VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
				info.srcAccelerationStructure = update ? blas.SkinOtherAs : VK_NULL_HANDLE;
				info.dstAccelerationStructure = blas.As;
				info.geometryCount = 1;
				info.pGeometries = &geometry;
				const VkDeviceSize build_scratch = update ? blas.SkinUpdateScratch : blas.SkinBuildScratch;
				scratch_offsets[built] = scratch_total;
				scratch_total += build_scratch;
				ranges[built] = { blas.Triangles, 0, 0, 0 };
				range_ptrs[built] = &ranges[built];
				refit[built] = update;
				pending_of[built] = i;
				++built;
				continue;
			}
			const VkDeviceSize position_bytes = pending.Positions.size() * sizeof(float);
			const VkDeviceSize index_bytes = pending.Indices.size() * sizeof(uint32_t);
			const VkDeviceSize uv_bytes = pending.Uvs.size() * sizeof(float);
			const VkDeviceSize color_bytes = pending.Colors.size() * sizeof(uint32_t);
			const VkDeviceSize index_offset = (position_bytes + 15) & ~VkDeviceSize(15);
			const VkDeviceSize uv_offset = (index_offset + index_bytes + 15) & ~VkDeviceSize(15);
			const VkDeviceSize normal_bytes = pending.Normals.size() * sizeof(float);
			const VkDeviceSize color_offset = (uv_offset + uv_bytes + 15) & ~VkDeviceSize(15);
			const VkDeviceSize normal_offset = (color_offset + color_bytes + 15) & ~VkDeviceSize(15);
			const VkDeviceSize uv1_bytes = pending.Uvs1.size() * sizeof(float);
			const VkDeviceSize uv1_offset = (normal_offset + normal_bytes + 15) & ~VkDeviceSize(15);

			// Sizes first (the query ignores the device addresses): a build over the budget waits without allocating.
			VkAccelerationStructureGeometryKHR &geometry = geometries[built];
			geometry = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
			geometry.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR;
			// Alpha-tested geometry is not opaque: ray queries see its candidate hits and run the alpha test.
			geometry.flags = blas.Alpha ? 0 : VK_GEOMETRY_OPAQUE_BIT_KHR;
			VkAccelerationStructureGeometryTrianglesDataKHR &triangles = geometry.geometry.triangles;
			triangles = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR };
			triangles.vertexFormat = VK_FORMAT_R32G32B32_SFLOAT;
			triangles.vertexStride = 12;
			triangles.maxVertex = uint32_t(pending.Positions.size() / 3) - 1;
			triangles.indexType = VK_INDEX_TYPE_UINT32;

			VkAccelerationStructureBuildGeometryInfoKHR &info = infos[built];
			info = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
			info.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			info.flags = blas.Transient ? VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR : VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
			if (blas.Skin) {
				info.flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_UPDATE_BIT_KHR;
			}
			info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
			info.geometryCount = 1;
			info.pGeometries = &geometry;
			const uint32_t triangle_count = uint32_t(pending.Indices.size() / 3);
			VkAccelerationStructureBuildSizesInfoKHR sizes = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
			vkGetAccelerationStructureBuildSizesKHR(Dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &triangle_count, &sizes);
			const VkDeviceSize build_scratch = (sizes.buildScratchSize + RtScratchAlignment - 1) & ~(RtScratchAlignment - 1);
			if (!Rt_Blas_Joins_Batch(scratch_total, build_scratch, built, blas.Transient, RtScratchBudget)) {
				keep[i] = true;		// (no As, Address 0: not instanced until it is built)
				++deferred;
				continue;
			}

			// Static geometry is counted as write-once data (Log_Static_Placement); skinned meshes, new every frame, are not.
			RtBuffer input;
			const VkDeviceSize input_bytes = uv1_offset + uv1_bytes + 16;
			const VkBufferUsageFlags input_usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT;
			if (!(blas.Transient ? Rt_Create_Buffer(input_bytes, input_usage, true, 16, input) : Rt_Create_Static_Buffer(input_bytes, input_usage, 16, input))) {
				failed(pending.Key);
				continue;
			}
			memcpy(input.Mapped, pending.Positions.data(), size_t(position_bytes));
			memcpy(input.Mapped + index_offset, pending.Indices.data(), size_t(index_bytes));
			if (uv_bytes > 0) {
				memcpy(input.Mapped + uv_offset, pending.Uvs.data(), size_t(uv_bytes));
			}
			if (color_bytes > 0) {
				memcpy(input.Mapped + color_offset, pending.Colors.data(), size_t(color_bytes));
			}
			if (normal_bytes > 0) {
				memcpy(input.Mapped + normal_offset, pending.Normals.data(), size_t(normal_bytes));
			}
			if (uv1_bytes > 0) {
				memcpy(input.Mapped + uv1_offset, pending.Uvs1.data(), size_t(uv1_bytes));
			}
			vmaFlushAllocation(Allocator, input.Allocation, 0, VK_WHOLE_SIZE);
			triangles.vertexData.deviceAddress = input.Address;
			triangles.indexData.deviceAddress = input.Address + index_offset;

			if (!Rt_Create_Buffer(sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, 256, blas.Storage)) {
				Rt_Destroy_Buffer(input, true);
				failed(pending.Key);
				continue;
			}
			VkAccelerationStructureCreateInfoKHR create = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR };
			create.buffer = blas.Storage.Buffer;
			create.size = sizes.accelerationStructureSize;
			create.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
			if (vkCreateAccelerationStructureKHR(Dev, &create, nullptr, &blas.As) != VK_SUCCESS) {
				Rt_Destroy_Buffer(blas.Storage, false);
				Rt_Destroy_Buffer(input, true);
				failed(pending.Key);
				continue;
			}
			info.dstAccelerationStructure = blas.As;
			scratch_offsets[built] = scratch_total;
			scratch_total += build_scratch;
			ranges[built] = { triangle_count, 0, 0, 0 };
			range_ptrs[built] = &ranges[built];
			blas.Attributes = input;		// kept: the any-hit test and hit shading read it
			blas.IndexOffset = index_offset;
			blas.UvOffset = uv_offset;
			blas.ColorOffset = color_offset;
			blas.NormalOffset = normal_offset;
			blas.Uv1Offset = uv1_offset;
			if (blas.Skin) {
				// The other frame slot's storage, AS and inputs (indices, UVs, colours stay; poses are written per frame).
				bool ok = Rt_Create_Buffer(input_bytes, input_usage, true, 16, blas.SkinOtherAttributes) &&
					Rt_Create_Buffer(sizes.accelerationStructureSize, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, 256, blas.SkinOtherStorage);
				if (ok) {
					create.buffer = blas.SkinOtherStorage.Buffer;
					ok = vkCreateAccelerationStructureKHR(Dev, &create, nullptr, &blas.SkinOtherAs) == VK_SUCCESS;
				}
				if (!ok) {
					vkDestroyAccelerationStructureKHR(Dev, blas.As, nullptr);
					blas.As = VK_NULL_HANDLE;
					Rt_Destroy_Buffer(blas.Storage, false);
					Rt_Destroy_Buffer(blas.Attributes, true);
					Rt_Destroy_Buffer(blas.SkinOtherAttributes, true);
					Rt_Destroy_Buffer(blas.SkinOtherStorage, false);
					blas.SkinOtherAs = VK_NULL_HANDLE;
					failed(pending.Key);
					continue;
				}
				memcpy(blas.SkinOtherAttributes.Mapped, input.Mapped, size_t(input_bytes));
				vmaFlushAllocation(Allocator, blas.SkinOtherAttributes.Allocation, 0, VK_WHOLE_SIZE);
				blas.SkinBuildScratch = build_scratch;
				blas.SkinUpdateScratch = (sizes.updateScratchSize + RtScratchAlignment - 1) & ~(RtScratchAlignment - 1);
			}
			pending_of[built] = i;
			++built;
		}
		bool batch_failed = false;
		if (built > 0) {
			static uint32_t forced_failures = getenv("OPENW3D_RT_FAIL_SCRATCH") ? uint32_t(atoi(getenv("OPENW3D_RT_FAIL_SCRATCH"))) : 0u;
			// Small batches (skinned meshes every frame) reuse this slot's scratch buffer; big ones (a level's static
			// geometry) get one of their own, freed after the frame.
			RtBuffer own_scratch;
			RtBuffer *scratch = nullptr;
			if (!Rt_Take_Forced_Failure(forced_failures)) {
				const VkDeviceSize pool_size = Rt_Blas_Scratch_Pool_Size(frame.BlasScratch.Size, scratch_total, RT_BLAS_SCRATCH_POOL);
				if (pool_size != 0) {
					if (pool_size != frame.BlasScratch.Size) {
						Rt_Destroy_Buffer(frame.BlasScratch, true);
						Rt_Create_Buffer(pool_size, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, RtScratchAlignment, frame.BlasScratch);
					}
					if (frame.BlasScratch.Buffer != VK_NULL_HANDLE) {
						scratch = &frame.BlasScratch;
					}
				} else if (Rt_Create_Buffer(scratch_total, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, RtScratchAlignment, own_scratch)) {
					scratch = &own_scratch;
				}
			}
			if (scratch != nullptr) {
				uint32_t refits = 0;
				for (size_t b = 0; b < built; ++b) {
					RtBlas &blas = RtBlases[RtPending[pending_of[b]].Key];
					// The address only now: until its build is recorded, step 2 never instances it.
					VkAccelerationStructureDeviceAddressInfoKHR address = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR };
					address.accelerationStructure = blas.As;
					blas.Address = vkGetAccelerationStructureDeviceAddressKHR(Dev, &address);
					if (blas.Skin) {
						blas.SkinFrame = RtFrameCounter;
					}
					infos[b].pGeometries = &geometries[b];
					infos[b].scratchData.deviceAddress = scratch->Address + scratch_offsets[b];
					if (refit[b]) {
						++refits;
					} else {
						RtStats.BuiltTriangles += ranges[b].primitiveCount;
					}
				}
				vkCmdBuildAccelerationStructuresKHR(cmd, uint32_t(built), infos.data(), range_ptrs.data());
				Rt_Destroy_Buffer(own_scratch, true);
				RtStats.BuiltBlases += uint32_t(built) - refits;
				RtStats.Refits += refits;
				RtStats.BuiltScratch += scratch_total;
			} else {
				// No scratch for the whole batch: nothing was recorded. Free what was made for it; static geometry
				// waits for the next frames with half the budget, dynamic geometry (this frame only) and a single
				// build that can't be split are dropped (the next draw queues them again). A built skin keeps its
				// slots and is not instanced this frame; its next pose gets a full build.
				batch_failed = true;
				Log("RT: no scratch memory for %zu BLAS builds (%.2f MB), next batches within %.2f MB%c", built, scratch_total / 1048576.0,
					Rt_Scratch_Budget_After_Failure(scratch_total) / 1048576.0, 10);
				for (size_t b = 0; b < built; ++b) {
					const size_t i = pending_of[b];
					RtBlas &blas = RtBlases[RtPending[i].Key];
					if (RtPending[i].Update) {
						continue;		// (Address and SkinFrame are 0 already)
					}
					vkDestroyAccelerationStructureKHR(Dev, blas.As, nullptr);		// no command uses it yet
					blas.As = VK_NULL_HANDLE;
					blas.Address = 0;
					Rt_Destroy_Buffer(blas.Storage, false);
					Rt_Destroy_Buffer(blas.Attributes, true);
					if (blas.SkinOtherAs != VK_NULL_HANDLE) {
						vkDestroyAccelerationStructureKHR(Dev, blas.SkinOtherAs, nullptr);
						blas.SkinOtherAs = VK_NULL_HANDLE;
					}
					Rt_Destroy_Buffer(blas.SkinOtherStorage, false);
					Rt_Destroy_Buffer(blas.SkinOtherAttributes, true);
					if (built > 1 && !blas.Transient) {
						keep[i] = true;
						++deferred;
					} else {
						failed(RtPending[i].Key);
					}
				}
				RtScratchBudget = Rt_Scratch_Budget_After_Failure(scratch_total);
			}
		}
		if (!batch_failed && deferred == 0) {
			RtScratchBudget = Rt_Scratch_Budget_After_Drained(RtScratchBudget);
		}
		RtStats.DeferredBlases = uint32_t(deferred);
		if (deferred == 0) {
			RtPending.clear();
		} else {
			size_t out = 0;
			for (size_t i = 0; i < RtPending.size(); ++i) {
				if (keep[i]) {
					if (out != i) {
						RtPending[out] = std::move(RtPending[i]);
					}
					++out;
				}
			}
			RtPending.resize(out);
		}
		VkMemoryBarrier barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR,
			0, 1, &barrier, 0, nullptr, 0, nullptr);
	}

	if (RtLogCpu) {
		RtCpuBuildMs += Rt_Ms_Since(build_start);
	}

	// 2. Instances of this frame plus the prelit ones drawn recently (BLASes that failed to build are skipped).
	RtTlasValid = false;
	for (auto it = RtPersistent.begin(); trace && it != RtPersistent.end();) {
		if (Rt_Keep_Expired(RtKeep, RtKeepPressure, RtFrameCounter, it->second.LastFrame, RtFrameSeconds, it->second.LastSeconds)) {
			it = RtPersistent.erase(it);
			continue;
		}
		auto blas = RtBlases.find(it->second.Record.Key);
		if (blas == RtBlases.end()) {
			it = RtPersistent.erase(it);
			continue;
		}
		blas->second.LastFrame = std::max(blas->second.LastFrame, it->second.LastFrame);
		blas->second.LastSeconds = std::max(blas->second.LastSeconds, it->second.LastSeconds);
		RtFrameInstances.push_back(it->second.Record);
		++RtStats.Persistent;
		++it;
	}
	std::vector<uint32_t> material_of_record;
	std::vector<VkAccelerationStructureInstanceKHR> instances;
	if (trace) {
		Rt_Write_Materials(RtFrameInstances, material_of_record);
		instances.reserve(RtFrameInstances.size());
	}
	for (size_t r = 0; trace && r < RtFrameInstances.size(); ++r) {
		const RtInstanceRecord &record = RtFrameInstances[r];
		auto found = RtBlases.find(record.Key);
		if (found == RtBlases.end() || found->second.Address == 0) {
			continue;
		}
		VkAccelerationStructureInstanceKHR instance = {};
		instance.transform = record.Transform;
		// Custom index: bits 0-1 lighting class, bits 2-23 material + 1 (0 = none).
		instance.instanceCustomIndex = record.Custom | (material_of_record[r] << 2);
		instance.mask = record.Mask;
		instance.instanceShaderBindingTableRecordOffset = 0;
		instance.flags = record.Flags | (record.Alpha ? 0 : VK_GEOMETRY_INSTANCE_FORCE_OPAQUE_BIT_KHR);
		instance.accelerationStructureReference = found->second.Address;
		instances.push_back(instance);
		RtStats.Triangles += found->second.Triangles;
	}
	RtStats.Instances = uint32_t(instances.size());
	static const int dump_frame = getenv("OPENW3D_RT_DUMP_FRAME") ? atoi(getenv("OPENW3D_RT_DUMP_FRAME")) : -1;
	if (int(RtFrameCounter) == dump_frame) {
		for (size_t i = 0; i < instances.size(); ++i) {
			const VkTransformMatrixKHR &t = instances[i].transform;
			for (const auto &b : RtBlases) {
				if (b.second.Address == instances[i].accelerationStructureReference) {
					Log("RT box %zu: tris %u alpha %d transient %d mask %u lo %.2f %.2f %.2f hi %.2f %.2f %.2f%c", i, b.second.Triangles, int(b.second.Alpha), int(b.second.Transient), unsigned(instances[i].mask),
						b.second.Lo[0], b.second.Lo[1], b.second.Lo[2], b.second.Hi[0], b.second.Hi[1], b.second.Hi[2], 10);
					break;
				}
			}
			Log("RT dump %zu: blas %llx flags %u row0 %.3f %.3f %.3f %.2f row1 %.3f %.3f %.3f %.2f row2 %.3f %.3f %.3f %.2f%c", i,
				(unsigned long long)instances[i].accelerationStructureReference, unsigned(instances[i].flags),
				t.matrix[0][0], t.matrix[0][1], t.matrix[0][2], t.matrix[0][3], t.matrix[1][0], t.matrix[1][1], t.matrix[1][2], t.matrix[1][3],
				t.matrix[2][0], t.matrix[2][1], t.matrix[2][2], t.matrix[2][3], 10);
		}
	}
	if (!instances.empty()) {
		const VkDeviceSize instance_bytes = instances.size() * sizeof(VkAccelerationStructureInstanceKHR);
		if (frame.Instances.Size < instance_bytes) {
			Rt_Destroy_Buffer(frame.Instances, true);
			Rt_Create_Buffer(instance_bytes * 2, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR, true, 16, frame.Instances);
		}
		if (frame.Instances.Mapped != nullptr) {
			memcpy(frame.Instances.Mapped, instances.data(), size_t(instance_bytes));
			vmaFlushAllocation(Allocator, frame.Instances.Allocation, 0, VK_WHOLE_SIZE);

			VkAccelerationStructureGeometryKHR geometry = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR };
			geometry.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR;
			geometry.geometry.instances = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR };
			geometry.geometry.instances.data.deviceAddress = frame.Instances.Address;
			VkAccelerationStructureBuildGeometryInfoKHR info = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR };
			info.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
			info.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
			info.mode = VK_BUILD_ACCELERATION_STRUCTURE_MODE_BUILD_KHR;
			info.geometryCount = 1;
			info.pGeometries = &geometry;
			const uint32_t count = uint32_t(instances.size());
			VkAccelerationStructureBuildSizesInfoKHR sizes = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR };
			vkGetAccelerationStructureBuildSizesKHR(Dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &info, &count, &sizes);
			if (frame.Tlas == VK_NULL_HANDLE || frame.TlasStorage.Size < sizes.accelerationStructureSize) {
				if (frame.Tlas != VK_NULL_HANDLE) {
					frame.DeferredAs.emplace_back(frame.Tlas, frame.TlasStorage);
					frame.Tlas = VK_NULL_HANDLE;
					frame.TlasStorage = RtBuffer();
				}
				if (Rt_Create_Buffer(sizes.accelerationStructureSize * 2, VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR, false, 256, frame.TlasStorage)) {
					VkAccelerationStructureCreateInfoKHR create = { VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR };
					create.buffer = frame.TlasStorage.Buffer;
					create.size = frame.TlasStorage.Size;
					create.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR;
					if (vkCreateAccelerationStructureKHR(Dev, &create, nullptr, &frame.Tlas) != VK_SUCCESS) {
						frame.Tlas = VK_NULL_HANDLE;
					}
				}
			}
			if (frame.Scratch.Size < sizes.buildScratchSize) {
				Rt_Destroy_Buffer(frame.Scratch, true);
				Rt_Create_Buffer(sizes.buildScratchSize * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, false, RtScratchAlignment, frame.Scratch);
			}
			if (frame.Tlas != VK_NULL_HANDLE && frame.Scratch.Buffer != VK_NULL_HANDLE) {
				info.dstAccelerationStructure = frame.Tlas;
				info.scratchData.deviceAddress = frame.Scratch.Address;
				VkAccelerationStructureBuildRangeInfoKHR range = { count, 0, 0, 0 };
				const VkAccelerationStructureBuildRangeInfoKHR *range_ptr = &range;
				vkCmdBuildAccelerationStructuresKHR(cmd, 1, &info, &range_ptr);
				frame.TlasBuilt = true;
				VkMemoryBarrier barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
				barrier.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
				barrier.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR;
				vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
					0, 1, &barrier, 0, nullptr, 0, nullptr);
				RtTlasValid = true;
			}
		}
	}

	// 3. This frame's dynamic geometry is not reused: freed once the frame's commands have run.
	for (uint64_t key : RtTransientKeys) {
		auto it = RtBlases.find(key);
		if (it != RtBlases.end()) {
			if (it->second.As != VK_NULL_HANDLE) {
				frame.DeferredAs.emplace_back(it->second.As, it->second.Storage);
				Rt_Destroy_Buffer(it->second.Attributes, true);
			}
			RtBlases.erase(it);
		}
	}
	RtTransientKeys.clear();
	// Refitted skins nobody drew for a while (dead, out of view, a relocked index buffer).
	if ((RtFrameCounter & 7) == 0) {
		for (auto key = RtSkinKeys.begin(); key != RtSkinKeys.end();) {
			auto it = RtBlases.find(*key);
			if (it == RtBlases.end() || RtFrameCounter - it->second.LastFrame > RT_SKIN_EVICT_FRAMES) {
				if (it != RtBlases.end()) {
					Rt_Free_Blas(it->second, frame);
					RtBlases.erase(it);
				}
				key = RtSkinKeys.erase(key);
			} else {
				++key;
			}
		}
	}

	// 4. Evict geometry nobody drew for a while (another level, destroyed objects, relocked buffers).
	// The window is in seconds (vk_rt_residency.h), the short one while a device-local heap is near its budget.
	if ((RtFrameCounter & 63) == 0) {
		Forget_Old_Geometry();
		const VkPhysicalDeviceMemoryProperties *props = nullptr;
		vmaGetMemoryProperties(Allocator, &props);
		VmaBudget budgets[VK_MAX_MEMORY_HEAPS];
		vmaGetHeapBudgets(Allocator, budgets);
		bool pressure = false;
		uint64_t vram_usage = 0, vram_budget = 0;
		for (uint32_t h = 0; h < props->memoryHeapCount; ++h) {
			if ((props->memoryHeaps[h].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) != 0) {
				pressure = pressure || Rt_Keep_Pressure(budgets[h].usage, budgets[h].budget);
				if (budgets[h].budget > vram_budget) {
					vram_usage = budgets[h].usage;
					vram_budget = budgets[h].budget;
				}
			}
		}
		if (pressure != RtKeepPressure) {
			Log("RT keep: %s (VRAM %.0f of %.0f MB budget), window %.1f s%c", pressure ? "memory pressure" : "pressure gone",
				double(vram_usage) / 1048576.0, double(vram_budget) / 1048576.0, Rt_Keep_Window(RtKeep, pressure), 10);
			RtKeepPressure = pressure;
		}
		for (auto it = RtPersistent.begin(); !trace && it != RtPersistent.end();) {	// (step 2 does it when tracing)
			it = Rt_Keep_Expired(RtKeep, RtKeepPressure, RtFrameCounter, it->second.LastFrame, RtFrameSeconds, it->second.LastSeconds) ? RtPersistent.erase(it) : std::next(it);
		}
		if (RtMovers.size() > 8192) {	// geometries whose run is over start a fresh one just as well
			for (auto it = RtMovers.begin(); it != RtMovers.end();) {
				it = !it->second.Moving && RtFrameCounter - it->second.LastNewPlace > uint32_t(RT_MOVING_RUN) ? RtMovers.erase(it) : std::next(it);
			}
		}
		if (RtEvictedKeys.size() > 100000) {
			RtEvictedKeys.clear();		// (only counts rebuilds)
		}
		for (auto it = RtBlases.begin(); it != RtBlases.end();) {
			if (Rt_Keep_Expired(RtKeep, RtKeepPressure, RtFrameCounter, it->second.LastFrame, RtFrameSeconds, it->second.LastSeconds)) {
				if (it->second.Skin) {
					RtSkinKeys.erase(it->first);
				} else if (!it->second.Transient) {
					++RtEvictedStatic;
					RtEvictedKeys.insert(it->first);
				}
				Rt_Free_Blas(it->second, frame);
				it = RtBlases.erase(it);
			} else {
				++it;
			}
		}
		// Resident static BLAS memory and the eviction counts: every 30 s, every 10 s with OPENW3D_RT_LOG.
		if (RtFrameSeconds - RtKeepLogSeconds >= (RtLogCpu ? 10.0 : 30.0)) {
			RtKeepLogSeconds = RtFrameSeconds;
			size_t resident = 0;
			VkDeviceSize bytes = 0;
			for (const auto &entry : RtBlases) {
				if (!entry.second.Transient) {
					++resident;
					bytes += entry.second.Storage.Size + entry.second.Attributes.Size;
				}
			}
			char window[32];
			if (RtKeep.Frames) {
				snprintf(window, sizeof(window), "%u frames", RT_KEEP_FRAMES);
			} else {
				snprintf(window, sizeof(window), "%.1f s", Rt_Keep_Window(RtKeep, RtKeepPressure));
			}
			Log("RT keep: frame %u, window %s, %zu static BLAS resident (%.1f MB), %zu prelit instances kept, %u moving geometries not kept, %u static BLAS evicted, %u of them rebuilt (since start), VRAM %.0f of %.0f MB budget; RT GPU time of %u frames that built static BLASes: average %.3f, max %.3f ms%c",
				RtFrameCounter, window, resident, double(bytes) / 1048576.0, RtPersistent.size(), RtMovingGeometries, RtEvictedStatic, RtRebuiltStatic,
				double(vram_usage) / 1048576.0, double(vram_budget) / 1048576.0, RtBuildGpuFrames,
				RtBuildGpuFrames > 0 ? RtBuildGpuMsSum / RtBuildGpuFrames : 0.0, RtBuildGpuMsMax, 10);
			RtBuildGpuMsSum = RtBuildGpuMsMax = 0.0;
			RtBuildGpuFrames = 0;
		}
	}

	static unsigned logged = 0;
	static unsigned logged_builds = 0;
	static const int log_mode = getenv("OPENW3D_RT_LOG") ? atoi(getenv("OPENW3D_RT_LOG")) : 0;
	// Mode 1: every 120th frame (20 lines) and the frames that build static geometry or defer builds (500 lines; skinned
	// meshes build every frame and would use up the lines before a level has loaded).
	const bool static_builds = RtStats.BuiltBlases > RtStats.Dynamic || RtStats.DeferredBlases > 0;
	const bool log_builds = log_mode == 1 && static_builds && logged_builds < 500;
	if (log_builds || (log_mode == 1 && logged < 20 && (RtFrameCounter % 120) == 0) || (log_mode == 2 && logged < 2000)) {
		if (log_builds) {
			++logged_builds;
		} else {
			++logged;
		}
		Log("RT: frame %u instances %u (%u prelit kept, %u sunlit draws, %u alpha-tested, %u textures) triangles %u, built %u BLAS (%u tris, %u dynamic, %u refits, %.2f MB scratch, %u deferred, budget %.2f MB), %zu cached, skipped alpha-test %u other-camera %u bad-transform %u, bad vertices %u; reflective %u (water draws %u, env passes %u marked %u skipped %u), indirect-lit %u, lightmap receivers %u (%u with several lightmaps), local lights %u, emissive lights %u (of %zu candidates)%c",
			RtFrameCounter, RtStats.Instances, RtStats.Persistent, RtStats.Sunlit, RtStats.AlphaInstances, RtStats.Textures, RtStats.Triangles, RtStats.BuiltBlases, RtStats.BuiltTriangles, RtStats.Dynamic, RtStats.Refits, RtStats.BuiltScratch / 1048576.0, RtStats.DeferredBlases, RtScratchBudget / 1048576.0, RtBlases.size(),
			RtStats.AlphaTested, RtStats.OtherCamera, RtStats.BadTransforms, RtStats.BadVertices, RtStats.Reflective, RtStats.Water, RtStats.EnvDraws, RtStats.EnvMarked, RtStats.EnvSkipped, RtStats.GiInstances, RtStats.LightmapReceivers, RtStats.LightmapSplits, RtStats.Lights, RtStats.Emissive, RtEmissive.size(), 10);
	}

	// 5. Passes that trace rays.
	Rt_Free_Unused_Targets();
	if (RtTlasValid && HaveWorldCamera && SceneDepth.Image != VK_NULL_HANDLE) {
		Rt_Mark(cmd, "scene");
		if (!Rt_Surface_Pass(cmd)) {
			return;
		}
		Rt_Mark(cmd, "surface");
		if (Rt_Relight_On()) {
			Rt_Relight_Passes(cmd);		// first: the shadow / AO mask leaves relit pixels alone
		}
		Rt_Mark(cmd, "relight");
		if (Rt_Lighting_On()) {
			Rt_Lighting_Passes(cmd);
		}
		Rt_Mark(cmd, "shadows+ao");
		if (Rt_Gi_On() && RtStats.GiInstances > 0) {
			Rt_Gi_Passes(cmd);
		}
		Rt_Mark(cmd, "indirect");
		Rt_Weather_Pass(cmd);		// cloud shadows, wet ground
		Rt_Mark(cmd, "weather");
		if (WaterOn && RtStats.Water > 0) {
			Rt_Water_Pass(cmd);
		}
		RtReflectionsInFrame = Rt_Reflections_On() && RtStats.Reflective > 0;
		if (RtReflectionsInFrame) {
			Rt_Reflection_Pass(cmd);
		}
		Rt_Mark(cmd, "water+reflections");
		if ((DynamicLightsOn || EmissiveLightsOn) && RtFrameDynamicLights > 0) {
			Rt_Dynamic_Light_Pass(cmd);
		}
		Rt_Mark(cmd, "lights");
		Fire_Timestamp(cmd, false);
		Rt_Smoke_Pass(cmd);		// before the fog: the smoke is inside the medium
		Fire_Sparks_Pass(cmd);
		Fire_Timestamp(cmd, true);
		Rt_Mark(cmd, "smoke+fire");
		if (VolumetricOn) {
			Update_Volumetric_Medium();
			Rt_Volumetric_Pass(cmd);
		}
		Rt_Mark(cmd, "fog");
		if (RtDebugView != 0) {
			Rt_Debug_Pass(cmd);
		}
		Rt_Log_Target_Bytes();
	} else if (!trace) {
		Fire_Sparks_Pass(cmd);		// nothing alive: only clears this frame's fire bookkeeping
	}
	if (RtQueryPool != VK_NULL_HANDLE) {
		vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, RtQueryPool, 2 * FrameIndex + 1);
		RtQueryWritten[FrameIndex] = true;
		RtQueryStaticBuilds[FrameIndex] = RtStats.BuiltBlases > RtStats.Dynamic;
	}
}

void Device::SetSunLight(const float *toward_sun)
{
	SunValid = toward_sun != nullptr && std::isfinite(toward_sun[0]) && std::isfinite(toward_sun[1]) && std::isfinite(toward_sun[2]);
	if (SunValid) {
		memcpy(SunDirection, toward_sun, sizeof(SunDirection));
	}
}

void Device::SetSunColor(const float *rgb)
{
	if (rgb != nullptr && std::isfinite(rgb[0]) && std::isfinite(rgb[1]) && std::isfinite(rgb[2])) {
		memcpy(SunColor, rgb, sizeof(SunColor));
	}
}

void Device::SetDrawLighting(RhiDrawLighting lighting)
{
	DrawLighting = lighting;
}

void Device::SetTextureName(RhiBaseTexture *texture, const char *name)
{
	if (texture != nullptr && texture->GetType() == D3DRTYPE_TEXTURE) {
		Texture *material_texture = static_cast<Texture *>(texture);
		const uint32_t name_class = Rt_Classify_Surface(name);
		material_texture->SurfaceClass = Rt_Material_Surface(name, name_class, MaterialsOn);
		// The sun highlight of the raster draws (ffp.frag MATERIALS, per pixel from the material map): kept whatever the
		// option, the draw reads MaterialsOn. Glass by name keeps none (its look is the reflection's) unless its map flags the
		// glass (HD version 22): then the glass reflection (vk_glass.h) reads the map.
		const bool has_material = name != nullptr && HDTextures::Find_Material(name, nullptr, nullptr, nullptr);
		material_texture->Glass = has_material ? HDTextures::Find_Glass(name) : 0.0f;
		material_texture->Material = has_material && (name_class != RT_SURFACE_GLASS || material_texture->Glass >= GLASS_MIN_SHARE);
		// Skin shading (vk_skin.h): the share of skin in its map, whatever the option (the draws and RT instances read SkinOn).
		material_texture->Skin = material_texture->Material ? HDTextures::Find_Skin(name) : 0.0f;
		if (material_texture->Skin >= SKIN_MIN_SHARE && (++SkinTextures == 1 || SkinTextures % 20 == 0)) {
			Log("Skin shading: %u textures named with skin in their material map (%s, share %.3f; option %s)%c", SkinTextures, name,
				material_texture->Skin, SkinOn ? "on" : "off", 10);
		}
		if (material_texture->Material && (++MaterialTextures == 1 || MaterialTextures % 100 == 0)) {
			Log("Materials: %u textures named with a generated material (sun highlight %s)%c", MaterialTextures, MaterialsOn ? "on" : "off", 10);
		}
		static_cast<Texture *>(texture)->Glow = Rhi_Is_Glow_Name(name);
		std::string &lower = static_cast<Texture *>(texture)->Name;
		lower = name != nullptr ? name : "";
		for (char &c : lower) {
			c = char(tolower((unsigned char)c));
		}
		auto has = [&lower](std::initializer_list<const char *> words) {
			return std::any_of(words.begin(), words.end(), [&lower](const char *word) { return lower.find(word) != std::string::npos; });
		};
		Texture *named = static_cast<Texture *>(texture);
		named->SelfLit = named->Glow || has({ "panel", "scrn", "pterm", "mct_", "console", "keyb", "button", "disp_" });
		named->Halo = has({ "halo", "flare", "flar0" });
		named->Water = has({ "water", "wtr", "ocean", "wave" });
		named->Fall = has({ "wtrfall", "waterfall" });
		named->Creek = has({ "creek" });
		named->Sky = lower.compare(0, 10, "cloudlayer") == 0 ? 1 : (lower.compare(0, 4, "sun.") == 0 ? 2 : 0);
		named->Crystal = has({ "tibcrys" }) || lower.compare(0, 8, "tiber_02") == 0 || lower.compare(0, 8, "tiber_03") == 0;
		named->Tree = Tree_Kind(lower);
		named->Tiberium = has({ "tibgrnd" });
		named->Cracked = has({ "l03_tibgrnd" });		// ("l01-tibgrnd" is a meteorite's rock)
		named->Concrete = has({ "cemnt", "cement", "cmnt", "conc" });
		// Fine detail up close (ffp.frag), by how far these pictures are stretched in the levels (texels per metre).
		const bool far_away = has({ "bckdr", "djam", "cht_mount", "cc_bldg" });
		named->Detail = far_away ? 0.0f :
			named->Concrete ? -0.8f :
			has({ "tarma", "asphalt", "shingle", "brick", "brk", "wall", "stone", "stn", "tmb", "flor", "floor", "tile" }) ? -0.6f :
			has({ "metal", "metl", "mtl", "steel", "pipe", "hull" }) ? -0.45f :
			has({ "sand", "snd", "beach", "mtn", "mnt", "mountn", "cliff", "rock", "rck", "drt", "dirt", "grass", "gras", "grs", "gravel", "scree",
				"cave", "grnd", "mud", "snow", "snw", "ice", "cbble", "road", "tibgrnd" }) ? 1.0f : 0.0f;
		// Close-range detail tile (vk_detail.h): kept whatever the option, the draw reads DetailOn.
		named->DetailTile = Detail_Tile_For_Name(lower.c_str());
		named->DetailScale = Detail_Strength_Scale_For_Name(lower.c_str());
		named->DetailSheen = Detail_Sheen_For_Name(lower.c_str());
		if (named->DetailTile >= 0 && (++DetailTextures == 1 || DetailTextures % 100 == 0)) {
			Log("Detail textures: %u textures named with a detail tile (%s: %s; %s)%c", DetailTextures, lower.c_str(),
				Detail_Tile_Name(named->DetailTile), DetailOn ? "on" : "off", 10);
		}
		Rock_Kind(lower, named->Rock);
		named->Terrain = !named->Rock.Rock && !named->Tiberium && !named->Water && !named->Crystal && vkrhi::Terrain_Kind(lower);
		named->BumpScale = named->Cracked && GrassOn ? 0.0f :		// (its relief comes with the cracks)
			named->Concrete ? 1.0f : has({ "bchsnd", "beach", "snd.", "sand", "snow" }) ? 0.0f :
			(has({ "mtn", "mnt", "cliff", "rock", "rck", "drt", "dirt", "grass", "gras", "grs", "gravel", "scree", "cave", "grnd", "bushes", "mud" }) ? 0.3f :
			(has({ "brick", "brk", "stone", "stn", "plast", "wall", "wood" }) ? 0.25f : 0.35f));
		named->GeneratedBumpScale = vkrhi::Generated_Bump_Scale(lower.c_str(), named->BumpScale);
	}
}

void Device::SetSceneLights(UINT count, const RhiLightSource *lights)
{
	RtSceneLights.clear();
	for (UINT i = 0; i < count && lights != nullptr && RtSceneLights.size() < RT_MAX_LIGHTS; ++i) {
		const RhiLightSource &source = lights[i];
		if (source.type == RhiLightSource::NONE || !(source.atten_end > source.atten_start) ||
			std::max(source.diffuse[0], std::max(source.diffuse[1], source.diffuse[2])) < 0.02f) {
			continue;
		}
		RtLight light = {};
		memcpy(light.position, source.position, sizeof(light.position));
		memcpy(light.color, source.diffuse, sizeof(light.color));
		light.atten_start = source.atten_start;
		light.atten_end = source.atten_end;
		if (source.type == RhiLightSource::SPOT) {
			memcpy(light.spot, source.spot_direction, sizeof(light.spot));
			light.spot_cos = source.spot_cos;
		} else {
			light.spot_cos = -2.0f;
		}
		RtSceneLights.push_back(light);
	}
	RtSceneLightsValid = true;
}

void Device::Rt_Add_Emissive(Texture *texture, const D3DMATRIX &world, const float lo[3], const float hi[3], const float tint[3])
{
	static const bool emissive_log = getenv("OPENW3D_EMISSIVE_LOG") != nullptr;
	static unsigned rejects = 0;
	auto reject = [&](const char *why) {
		if (emissive_log && rejects < 200) {
			++rejects;
			Log("Emissive log: %s dropped in Rt_Add_Emissive: %s%c", texture->Name.c_str(), why, 10);
		}
	};
	float color[3];
	if (RtEmissive.size() >= 4096 || !texture->Get_Glow_Color(color)) {
		reject("no glow colour or list full");
		return;
	}
	for (int k = 0; k < 3; ++k) {
		color[k] *= std::min(tint[k], 1.0f);
	}
	// The draw's bounds in its own axes: centre and axes in the world (the matrix rows carry its scale), half extents in metres.
	const float c[3] = { (lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f };
	float centre[3], axis[3][3], half[3];
	for (int k = 0; k < 3; ++k) {
		centre[k] = c[0] * world.m[0][k] + c[1] * world.m[1][k] + c[2] * world.m[2][k] + world.m[3][k];
	}
	for (int a = 0; a < 3; ++a) {
		const float scale = std::sqrt(world.m[a][0] * world.m[a][0] + world.m[a][1] * world.m[a][1] + world.m[a][2] * world.m[a][2]);
		for (int k = 0; k < 3; ++k) {
			axis[a][k] = world.m[a][k];
		}
		half[a] = (hi[a] - lo[a]) * 0.5f * scale;
	}
	RtEmissiveCandidate candidate;
	if (const char *why = Rt_Emissive_From_Box(color, centre, axis, half, EmissiveStrength, candidate)) {
		reject(why);
		return;
	}
	RtEmissive.push_back(candidate);
}

void Device::SetLevelGlows(UINT count, const RhiLevelGlow *glows)
{
	// OPENW3D_RT_LEVEL_GLOWS=0: only the frame's draws, as before the level list (for before/after captures).
	static const bool level_glows = Rt_Env_Float("OPENW3D_RT_LEVEL_GLOWS", 1.0f, 0.0f, 1.0f) > 0.5f;
	if (!level_glows) {
		count = 0;
	}
	RtLevelGlows.assign(glows, glows + (glows != nullptr ? std::min<UINT>(count, 16384) : 0));
	RtLevelEmissiveStrength = -1.0f;
	Rt_Make_Level_Emissive();
	Log("RT emissive: %zu glowing surfaces of the level, %zu of them lights%c", RtLevelGlows.size(), RtLevelEmissive.size(), 10);
}

// The level's glowing surfaces as lights, again when the strength changes (OPENW3D_EMISSIVE_STRENGTH, live options).
void Device::Rt_Make_Level_Emissive(void)
{
	if (RtLevelEmissiveStrength == EmissiveStrength) {
		return;
	}
	RtLevelEmissiveStrength = EmissiveStrength;
	RtLevelEmissive.clear();
	for (const RhiLevelGlow &g : RtLevelGlows) {
		RtEmissiveCandidate candidate;
		if (Rt_Emissive_From_Box(g.Glow, g.Center, g.Axis, g.Half, EmissiveStrength, candidate) == nullptr) {
			candidate.Level = true;
			RtLevelEmissive.push_back(candidate);
		}
	}
}

void Device::Rt_Log_Emissive_Candidate(size_t vertex_begin, UINT num_vertices, uint64_t reflect_key)
{
	static std::unordered_set<uint64_t> seen;
	Texture *texture = Textures[0] != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE ? static_cast<Texture *>(Textures[0]) : nullptr;
	if (texture == nullptr || seen.size() > 20000 || (FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
		return;
	}
	const uint64_t key = Mix(reflect_key, uint64_t(uintptr_t(texture)));
	if (seen.count(key) != 0) {
		return;
	}
	float glow[3], bright[3], share = 0.0f;
	if (!texture->Get_Glow_Color(glow) || !texture->Get_Bright_Texels(share, bright)) {
		return;
	}
	const float glow_luma = 0.299f * glow[0] + 0.587f * glow[1] + 0.114f * glow[2];
	if (glow_luma < 0.35f && share < 0.01f && !texture->Glow) {
		return;		// nothing bright on it
	}
	D3DMATRIX view_inv;
	if (!Rt_Invert(WorldView, view_inv)) {
		return;
	}
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	const uint8_t *src = Stream->Storage.Data.data() + vertex_begin;
	for (UINT v = 0; v < num_vertices; ++v) {
		float p[3];
		memcpy(p, src + size_t(v) * StreamStride, 12);
		for (int k = 0; k < 3; ++k) {
			lo[k] = std::min(lo[k], p[k]);
			hi[k] = std::max(hi[k], p[k]);
		}
	}
	const D3DMATRIX &w = Transforms[D3DTS_WORLD];
	const float c[3] = { (lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f };
	float wc[3];
	for (int k = 0; k < 3; ++k) {
		wc[k] = c[0] * w.m[0][k] + c[1] * w.m[1][k] + c[2] * w.m[2][k] + w.m[3][k];
	}
	const float scale = std::sqrt(w._11 * w._11 + w._12 * w._12 + w._13 * w._13);
	const float ex = (hi[0] - lo[0]) * scale, ey = (hi[1] - lo[1]) * scale, ez = (hi[2] - lo[2]) * scale;
	const float size = std::sqrt(ex * ex + ey * ey + ez * ez);
	const float dx = wc[0] - view_inv._41, dy = wc[1] - view_inv._42, dz = wc[2] - view_inv._43;
	const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
	if (distance > 15.0f + size * 0.5f) {
		return;		// too far to be what the view shows up close
	}
	seen.insert(key);
	const bool lit = RenderStates[D3DRS_LIGHTING] != 0;
	const bool blend = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
	const bool alpha_test = RenderStates[D3DRS_ALPHATESTENABLE] != 0;
	const bool zwrite = RenderStates[D3DRS_ZWRITEENABLE] != 0;
	const bool vertex_color = (FVF & D3DFVF_DIFFUSE) != 0 && RenderStates[D3DRS_COLORVERTEX] != 0;
	const DWORD emissive_source = RenderStates[D3DRS_EMISSIVEMATERIALSOURCE];
	const float e = std::max(Material.Emissive.r, std::max(Material.Emissive.g, Material.Emissive.b));
	const char *reason = "candidate";
	if (blend || !zwrite) {
		reason = "blended or no depth write (not in the RT scene)";
	} else if (alpha_test) {
		reason = "alpha tested";
	} else if (lit && !(vertex_color && emissive_source == D3DMCS_COLOR1) && !(e > 0.2f)) {
		reason = "lit without emissive";
	} else if (!lit && !texture->Glow) {
		reason = "unlit, name not a glow word";
	} else if (glow_luma < 0.2f) {
		reason = "brightest quarter too dark";
	} else if (size > 30.0f) {
		reason = "bounds over 30 m";
	}
	Log("Emissive log: %s | tex %s %ux%u glow %.2f %.2f %.2f (luma %.2f) bright share %.3f colour %.2f %.2f %.2f | lit %d vcol %d emis-src %u mat-emis %.2f "
		"blend %d src %u dst %u atest %d zwrite %d op %u arg %u/%u | centre %.1f %.1f %.1f size %.1f (%.1f x %.1f x %.1f) dist %.1f verts %u%c",
		reason, texture->Name.c_str(), texture->Width, texture->Height, glow[0], glow[1], glow[2], glow_luma, share, bright[0], bright[1], bright[2], int(lit),
		int(vertex_color), unsigned(emissive_source), e, int(blend), unsigned(RenderStates[D3DRS_SRCBLEND]), unsigned(RenderStates[D3DRS_DESTBLEND]),
		int(alpha_test), int(zwrite), unsigned(StageStates[0][D3DTSS_COLOROP]), unsigned(StageStates[0][D3DTSS_COLORARG1]),
		unsigned(StageStates[0][D3DTSS_COLORARG2]), wc[0], wc[1], wc[2], size, ex, ey, ez, distance, num_vertices, 10);
}

// OPENW3D_RELIT_LOG=1 (Relit world, docs/RHI_DESIGN.md "Relit world: where the bake's bands come from"): every unlit
// or prelit (DrawLighting BAKED) draw near the camera, and every lit level draw (Glacier's level is lit, not prelit), once per surface and pass setup, with what the draw multiplies (stage 0 and 1, their textures),
// the pass number on that surface this run, the vertex colours (the bake in vertex mode), and whether the level relight
// rescales it (record.Relight) or why not.
void Device::Rt_Log_Relit_Draw(size_t vertex_begin, UINT num_vertices, uint64_t reflect_key)
{
	static std::unordered_set<uint64_t> seen;
	static std::unordered_map<uint64_t, int> passes;	// surface -> pass setups logged so far
	const bool lit = RenderStates[D3DRS_LIGHTING] != 0;
	if ((lit && DrawLighting != RhiDrawLighting::BAKED && !DrawLevel) || seen.size() > 20000 || (FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
		return;
	}
	const auto tex_of = [&](int stage) {
		return Textures[stage] != nullptr && Textures[stage]->GetType() == D3DRTYPE_TEXTURE ? static_cast<Texture *>(Textures[stage]) : nullptr;
	};
	Texture *t0 = tex_of(0), *t1 = tex_of(1);
	const DWORD op0 = StageStates[0][D3DTSS_COLOROP], op1 = StageStates[1][D3DTSS_COLOROP];
	const bool blend = RenderStates[D3DRS_ALPHABLENDENABLE] != 0;
	uint64_t setup = Mix(uint64_t(uintptr_t(t0)), uint64_t(uintptr_t(t1)));
	setup = Mix(setup, (uint64_t(op0) << 32) | op1);
	setup = Mix(setup, blend ? (uint64_t(RenderStates[D3DRS_SRCBLEND]) << 8 | RenderStates[D3DRS_DESTBLEND]) : 0);
	const uint64_t key = Mix(reflect_key, setup);
	if (seen.count(key) != 0) {
		return;
	}
	D3DMATRIX view_inv;
	if (!Rt_Invert(WorldView, view_inv)) {
		return;
	}
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	const uint8_t *src = Stream->Storage.Data.data() + vertex_begin;
	uint32_t color_offset = 0;
	const bool has_color = (FVF & D3DFVF_DIFFUSE) != 0 && Rt_Diffuse_Offset(FVF, color_offset) && color_offset + 4 <= StreamStride;
	double sum[3] = { 0.0, 0.0, 0.0 };
	float cmin = 1.0f, cmax = 0.0f;		// luminance of the darkest and brightest vertex colour
	for (UINT v = 0; v < num_vertices; ++v) {
		float p[3];
		memcpy(p, src + size_t(v) * StreamStride, 12);
		for (int k = 0; k < 3; ++k) {
			lo[k] = std::min(lo[k], p[k]);
			hi[k] = std::max(hi[k], p[k]);
		}
		if (has_color) {
			uint32_t c;
			memcpy(&c, src + size_t(v) * StreamStride + color_offset, 4);	// D3DCOLOR: A R G B
			const float r = float((c >> 16) & 255) / 255.0f, g = float((c >> 8) & 255) / 255.0f, b = float(c & 255) / 255.0f;
			sum[0] += r;
			sum[1] += g;
			sum[2] += b;
			const float l = 0.299f * r + 0.587f * g + 0.114f * b;
			cmin = std::min(cmin, l);
			cmax = std::max(cmax, l);
		}
	}
	const D3DMATRIX &w = Transforms[D3DTS_WORLD];
	const float c[3] = { (lo[0] + hi[0]) * 0.5f, (lo[1] + hi[1]) * 0.5f, (lo[2] + hi[2]) * 0.5f };
	float wc[3];
	for (int k = 0; k < 3; ++k) {
		wc[k] = c[0] * w.m[0][k] + c[1] * w.m[1][k] + c[2] * w.m[2][k] + w.m[3][k];
	}
	const float scale = std::sqrt(w._11 * w._11 + w._12 * w._12 + w._13 * w._13);
	const float ex = (hi[0] - lo[0]) * scale, ey = (hi[1] - lo[1]) * scale, ez = (hi[2] - lo[2]) * scale;
	const float size = std::sqrt(ex * ex + ey * ey + ez * ez);
	const float dx = wc[0] - view_inv._41, dy = wc[1] - view_inv._42, dz = wc[2] - view_inv._43;
	const float distance = std::sqrt(dx * dx + dy * dy + dz * dz);
	if (distance > 20.0f + size * 0.5f) {
		return;		// too far to be what the view shows up close
	}
	seen.insert(key);
	const int pass = ++passes[reflect_key];
	const bool zwrite = RenderStates[D3DRS_ZWRITEENABLE] != 0;
	const bool self_lit = t0 != nullptr && t0->SelfLit;
	const bool stage0_bake = Relit_Stage0_Is_Bake(op0, StageStates[0][D3DTSS_COLORARG1], StageStates[0][D3DTSS_COLORARG2]);
	const bool lightmap_stage = t1 != nullptr && op1 != D3DTOP_DISABLE;
	const RelitBakeSource bake = Rt_Bake_Source(has_color);
	const bool lightmap_pass = Relit_Lightmap_Pass(Rt_Pass_States()).ok;
	const bool multi_pass_base = bake.kind == RelitBake::NONE &&
		Relit_Multi_Pass_Base(Rt_Draw_Stages(has_color), (FVF & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT).ok;
	// This sees one draw, not its mesh: without Relit world a console's casing is no receiver after all (Rt_Write_Materials).
	const char *relit = RelitWorldOn ? "yes" : "yes, unless a \"console casing\" line names it";
	if ((blend || !zwrite) && lightmap_pass) {
		relit = RelitWorldOn ? "lightmap pass: the bake of its base pass (Relit world, PrelitMode 1)" :
			"no: lightmap pass (PrelitMode 1), its base pass a receiver in Relit world only";
	} else if (blend || !zwrite) {
		relit = "no: blended or no depth write (not in the RT scene)";
	} else if (lit && bake.kind == RelitBake::VERTEX) {
		relit = "yes: lit, but the colour is the vertex colour alone (Relit world)";
	} else if (DrawLighting == RhiDrawLighting::DYNAMIC) {
		relit = lit ? "no: dynamically lit level geometry (not prelit; a vertex bake in Relit world if its colour is the vertex colour alone)" :
			"no: dynamically lit";
	} else if (lit && multi_pass_base) {
		relit = RelitWorldOn ? "yes: multi-pass base, its lightmap from a later pass (Relit world)" :
			"no: multi-pass base (PrelitMode 1), a receiver in Relit world only";
	} else if (lit && bake.kind == RelitBake::LIGHTMAP) {
		relit = RelitWorldOn ? "yes: lightmap (stage 0) x lit material, albedo stage 1 (Relit world)" :
			"no: lightmap (stage 0) x lit material, a receiver in Relit world only";
	} else if (lit) {
		relit = "no: prelit but drawn with lighting on and not stage 0 lightmap x stage 1 albedo";
	} else if (!has_color) {
		relit = "no: no vertex colour";
	} else if (self_lit) {
		relit = "no: self-lit texture";
	} else if (!stage0_bake) {
		relit = "no: stage 0 is not texture x diffuse";
	} else if (lightmap_stage) {
		relit = "yes, but stage 1 multiplies a lightmap the relight keeps";
	}
	Log("Relit log: relit %s | pass %d lighting %d d3d-lighting %d | tex0 %s op0 %u arg %u/%u tci0 %u of %u | tex1 %s op1 %u arg %u/%u tci1 %u | blend %d src %u dst %u zwrite %d "
		"| vcol %d mean %.2f %.2f %.2f luma %.2f..%.2f | centre %.1f %.1f %.1f size %.1f dist %.1f verts %u | mat emissive %.2f %.2f %.2f ambient %.2f %.2f %.2f "
		"global ambient %08x lights %d | colorvertex %d src diffuse %u ambient %u emissive %u%c",
		relit, pass, int(DrawLighting), int(lit), t0 != nullptr ? t0->Name.c_str() : "-", unsigned(op0), unsigned(StageStates[0][D3DTSS_COLORARG1]),
		unsigned(StageStates[0][D3DTSS_COLORARG2]), unsigned(StageStates[0][D3DTSS_TEXCOORDINDEX]),
		unsigned((FVF & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT), t1 != nullptr ? t1->Name.c_str() : "-", unsigned(op1), unsigned(StageStates[1][D3DTSS_COLORARG1]),
		unsigned(StageStates[1][D3DTSS_COLORARG2]), unsigned(StageStates[1][D3DTSS_TEXCOORDINDEX]), int(blend), unsigned(RenderStates[D3DRS_SRCBLEND]),
		unsigned(RenderStates[D3DRS_DESTBLEND]), int(zwrite), int(has_color), num_vertices > 0 ? sum[0] / num_vertices : 0.0,
		num_vertices > 0 ? sum[1] / num_vertices : 0.0, num_vertices > 0 ? sum[2] / num_vertices : 0.0, has_color ? cmin : 0.0f, has_color ? cmax : 0.0f,
		wc[0], wc[1], wc[2], size, distance, num_vertices, Material.Emissive.r, Material.Emissive.g, Material.Emissive.b, Material.Ambient.r,
		Material.Ambient.g, Material.Ambient.b, unsigned(RenderStates[D3DRS_AMBIENT]), int(std::count_if(LightEnabled, LightEnabled + 8, [](BOOL on) { return on != 0; })),
		int(RenderStates[D3DRS_COLORVERTEX] != 0), unsigned(RenderStates[D3DRS_DIFFUSEMATERIALSOURCE]), unsigned(RenderStates[D3DRS_AMBIENTMATERIALSOURCE]),
		unsigned(RenderStates[D3DRS_EMISSIVEMATERIALSOURCE]), 10);
}

void Device::SetDynamicLights(UINT count, const RhiLightSource *lights)
{
	RtDynamicLights.clear();
	// The SPOT ones are the vehicles' headlights (TransientLights::Add_Headlight): gone with the option off (vk_headlights.h).
	const bool headlights = Headlights_Wanted();
	for (UINT i = 0; i < count && lights != nullptr && RtDynamicLights.size() < RT_MAX_DYNAMIC_LIGHTS; ++i) {
		const RhiLightSource &source = lights[i];
		if (!(source.atten_end > source.atten_start) || !Headlight_Keep(source.type == RhiLightSource::SPOT, headlights)) {
			continue;
		}
		RtLight light = {};
		memcpy(light.position, source.position, sizeof(light.position));
		memcpy(light.color, source.diffuse, sizeof(light.color));
		light.atten_start = source.atten_start;
		light.atten_end = source.atten_end;
		light.spot_cos = -2.0f;
		if (source.type == RhiLightSource::SPOT) {
			memcpy(light.spot, source.spot_direction, sizeof(light.spot));
			light.spot_cos = source.spot_cos;
		}
		RtDynamicLights.push_back(light);
	}
}

/*
** Local lights binned into a world grid: cells of RtGridCell metres over the lights' reach, each listing
** the lights whose range touches it (the strongest RT_GRID_MAX_PER_CELL). Rebuilt when the lights change.
*/
void Device::Rt_Build_Light_Grid(void)
{
	uint64_t hash = 1469598103934665603ull;
	for (const RtLight &light : RtFrameLights) {
		const unsigned char *bytes = reinterpret_cast<const unsigned char *>(&light);
		for (size_t i = 0; i < sizeof(RtLight); ++i) {
			hash = (hash ^ bytes[i]) * 1099511628211ull;
		}
	}
	hash ^= RtFrameLights.size();
	RtLightsChanged = hash != RtGridHash;
	if (!RtLightsChanged && !RtLightGrid.empty()) {
		return;
	}
	RtGridHash = hash;
	RtLightGrid.clear();
	if (RtFrameLights.empty()) {
		RtGridDims[0] = RtGridDims[1] = RtGridDims[2] = 0;
		RtLightGrid.push_back(0);
		return;
	}
	float lo[3] = { 1e30f, 1e30f, 1e30f }, hi[3] = { -1e30f, -1e30f, -1e30f };
	for (const RtLight &light : RtFrameLights) {
		for (int k = 0; k < 3; ++k) {
			lo[k] = std::min(lo[k], light.position[k] - light.atten_end);
			hi[k] = std::max(hi[k], light.position[k] + light.atten_end);
		}
	}
	// 4 m cells, coarser if the grid would get too big (at most 64^3 cells).
	float cell = 4.0f;
	for (;;) {
		bool fits = true;
		for (int k = 0; k < 3; ++k) {
			fits = fits && (hi[k] - lo[k]) / cell <= 64.0f;
		}
		if (fits) {
			break;
		}
		cell *= 1.5f;
	}
	RtGridCell = cell;
	for (int k = 0; k < 3; ++k) {
		RtGridLo[k] = lo[k];
		RtGridDims[k] = std::max(1, int(std::ceil((hi[k] - lo[k]) / cell)));
	}
	const size_t cells = size_t(RtGridDims[0]) * RtGridDims[1] * RtGridDims[2];
	std::vector<std::vector<std::pair<float, uint32_t>>> lists(cells);
	for (uint32_t index = 0; index < RtFrameLights.size(); ++index) {
		const RtLight &light = RtFrameLights[index];
		const float strength = (light.color[0] * 0.299f + light.color[1] * 0.587f + light.color[2] * 0.114f) * light.atten_end;
		int c0[3], c1[3];
		for (int k = 0; k < 3; ++k) {
			c0[k] = std::max(0, int(std::floor((light.position[k] - light.atten_end - lo[k]) / cell)));
			c1[k] = std::min(RtGridDims[k] - 1, int(std::floor((light.position[k] + light.atten_end - lo[k]) / cell)));
		}
		for (int z = c0[2]; z <= c1[2]; ++z) {
			for (int y = c0[1]; y <= c1[1]; ++y) {
				for (int x = c0[0]; x <= c1[0]; ++x) {
					// Does the light's sphere touch the cell box?
					float d2 = 0.0f;
					const int c[3] = { x, y, z };
					for (int k = 0; k < 3; ++k) {
						const float a = lo[k] + c[k] * cell, b = a + cell;
						const float v = light.position[k] < a ? a - light.position[k] : (light.position[k] > b ? light.position[k] - b : 0.0f);
						d2 += v * v;
					}
					if (d2 <= light.atten_end * light.atten_end) {
						lists[(size_t(z) * RtGridDims[1] + y) * RtGridDims[0] + x].push_back({ strength, index });
					}
				}
			}
		}
	}
	RtLightGrid.resize(cells + 1);
	uint32_t offset = uint32_t(cells + 1);
	for (size_t i = 0; i < cells; ++i) {
		auto &list = lists[i];
		if (list.size() > RT_GRID_MAX_PER_CELL) {
			std::partial_sort(list.begin(), list.begin() + RT_GRID_MAX_PER_CELL, list.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
			list.resize(RT_GRID_MAX_PER_CELL);
		}
		RtLightGrid[i] = offset;
		offset += uint32_t(list.size());
	}
	RtLightGrid[cells] = offset;
	for (size_t i = 0; i < cells; ++i) {
		for (const auto &entry : lists[i]) {
			RtLightGrid.push_back(entry.second);
		}
	}
}

void Device::SetLightSources(UINT count, const RhiLightSource *sources)
{
	for (UINT i = 0; i < 8; ++i) {
		LightSources[i] = i < count && sources != nullptr ? sources[i] : RhiLightSource{};
	}
}

/*
** The point and spot lights of the level that light the dynamic object drawn now (the engine passes
** them as directional stand-ins plus SetLightSources): collected once per frame for local light shadows.
*/
void Device::Rt_Gather_Lights(void)
{
	for (int i = 0; i < 8; ++i) {
		const RhiLightSource &source = LightSources[i];
		if (!LightEnabled[i] || source.type == RhiLightSource::NONE || !(source.atten_end > source.atten_start) ||
			std::max(source.diffuse[0], std::max(source.diffuse[1], source.diffuse[2])) < 0.02f) {
			continue;
		}
		bool known = false;
		for (const RtLight &light : RtFrameLights) {
			const float dx = light.position[0] - source.position[0], dy = light.position[1] - source.position[1], dz = light.position[2] - source.position[2];
			if (dx * dx + dy * dy + dz * dz < 1e-4f && std::fabs(light.atten_end - source.atten_end) < 1e-3f) {
				known = true;
				break;
			}
		}
		if (known || RtFrameLights.size() >= RT_MAX_LIGHTS) {
			continue;
		}
		RtLight light = {};
		memcpy(light.position, source.position, sizeof(light.position));
		memcpy(light.color, source.diffuse, sizeof(light.color));
		light.atten_start = source.atten_start;
		light.atten_end = source.atten_end;
		if (source.type == RhiLightSource::SPOT) {
			memcpy(light.spot, source.spot_direction, sizeof(light.spot));
			light.spot_cos = source.spot_cos;
		} else {
			light.spot_cos = -2.0f;
		}
		RtFrameLights.push_back(light);
	}
}

/*
** Materials of this frame's instances: a table (set 1, binding 0) and their textures (set 1, binding 1;
** slot 0 and unused slots hold the white dummy texture). material_of_record gets each record's material
** index + 1, or 0 (no material: no attributes, or no room left). Alpha-tested records whose texture
** finds no slot lose their alpha test (the instance becomes opaque).
*/
void Device::Rt_Write_Materials(std::vector<RtInstanceRecord> &records, std::vector<uint32_t> &material_of_record)
{
	RtFrameData &frame = RtFrames[FrameIndex];
	material_of_record.assign(records.size(), 0);
	std::vector<RtMaterial> materials;
	materials.reserve(records.size());
	std::vector<VkImageView> textures(1, DummyTexture.View);
	std::unordered_map<VkImageView, uint32_t> texture_slot;
	// The camera's position: dynamic instances around it (the player's own body in first person) are
	// not what the pixels show (the first-person weapon, drawn there with the world camera, unless view model shadows are on).
	D3DMATRIX inverse_view;
	const bool have_eye = HaveWorldCamera && Rt_Invert(WorldView, inverse_view);
	const float eye[3] = { have_eye ? inverse_view._41 : 0.0f, have_eye ? inverse_view._42 : 0.0f, have_eye ? inverse_view._43 : 0.0f };
	auto split = [](VkDeviceAddress address, uint32_t out[2]) {
		out[0] = uint32_t(address);
		out[1] = uint32_t(address >> 32);
	};
	// OPENW3D_RT_LIGHTMAP_PICTURE=0 (comparison): without Relit world the RT passes read a lightmapped draw's lightmap as its picture.
	static const bool lightmap_pictures = getenv("OPENW3D_RT_LIGHTMAP_PICTURE") == nullptr || atoi(getenv("OPENW3D_RT_LIGHTMAP_PICTURE")) != 0;
	static const bool relit_log = getenv("OPENW3D_RELIT_LOG") != nullptr;
	static std::unordered_set<uint64_t> logged_casings;	// OPENW3D_RELIT_LOG: each casing once
	std::unordered_set<const void *> lit_objects;	// meshes with a self-lit panel
	std::vector<uint32_t> lightmap_slots;			// after the materials: RtMaterial.lightmaps (its index here + 1 until the address is known)
	std::vector<const RtLightmapPassInfo *> lightmap_passes;
	std::vector<uint32_t> pass_slots;
	for (const RtInstanceRecord &record : records) {
		if (record.SelfLit && record.Object != nullptr) {
			lit_objects.insert(record.Object);
		}
	}
	for (size_t r = 0; r < records.size(); ++r) {
		RtInstanceRecord &record = records[r];
		auto blas = RtBlases.find(record.Key);
		if (blas == RtBlases.end() || blas->second.Attributes.Buffer == VK_NULL_HANDLE || materials.size() >= RT_MAX_MATERIALS) {
			record.Alpha = false;
			continue;
		}
		const RtBlas &b = blas->second;
		RtMaterial material = {};
		const VkDeviceAddress base = b.Attributes.Address;
		split(base, material.positions);
		split(base + b.IndexOffset, material.indices);
		split(base + b.UvOffset, material.uvs);
		split(base + b.ColorOffset, material.colors);
		split(base + b.NormalOffset, material.normals);
		uint32_t slot_index = 0;
		if (record.Texture != VK_NULL_HANDLE) {
			auto slot = texture_slot.find(record.Texture);
			if (slot != texture_slot.end()) {
				slot_index = slot->second;
			} else if (textures.size() < RT_TEXTURES) {
				slot_index = uint32_t(textures.size());
				texture_slot.emplace(record.Texture, slot_index);
				textures.push_back(record.Texture);
			}
		}
		material.texture = slot_index;
		if (record.GlassMap != VK_NULL_HANDLE && b.HasUv) {
			auto slot = texture_slot.find(record.GlassMap);
			if (slot != texture_slot.end()) {
				material.glass_map = slot->second;
			} else if (textures.size() < RT_TEXTURES) {
				material.glass_map = uint32_t(textures.size());
				texture_slot.emplace(record.GlassMap, material.glass_map);
				textures.push_back(record.GlassMap);
			}
			material.glass_strength = record.GlassStrength;
		}
		memcpy(material.dirt, record.Dirt, sizeof(material.dirt));
		material.flags = (b.HasUv ? RT_MATERIAL_UV : 0) | (b.HasColor ? RT_MATERIAL_COLOR : 0) | ((record.Custom & RT_CUSTOM_DYNAMIC) ? RT_MATERIAL_DYNAMIC : 0) |
			(b.HasNormal ? RT_MATERIAL_NORMAL : 0);
		if (have_eye && (record.Custom & RT_CUSTOM_DYNAMIC)) {
			// World bounds of the object-space box (row k of the 3x4 instance matrix).
			float lo[3], hi[3], size = 0.0f;
			for (int k = 0; k < 3; ++k) {
				const float *row = record.Transform.matrix[k];
				lo[k] = hi[k] = row[3];
				for (int j = 0; j < 3; ++j) {
					const float a = row[j] * b.Lo[j], c = row[j] * b.Hi[j];
					lo[k] += std::min(a, c);
					hi[k] += std::max(a, c);
				}
				size = std::max(size, hi[k] - lo[k]);
			}
			// The camera inside a part: the player's own body in first person. Only with the camera
			// (nearly) inside: a cutscene close-up comes within a metre of an actor's body and head,
			// which must keep their lighting and shadows (a 1 m margin made them flip while it moved).
			const float margin = 0.25f;
			(void)size;
			bool inside = true;
			for (int k = 0; k < 3 && inside; ++k) {
				inside = eye[k] >= lo[k] - margin && eye[k] <= hi[k] + margin;
			}
			// The weapon in first person and its hands reach back to the eye too: shaded with view model shadows on.
			if (Rt_Contains_Eye(inside, record.Mask == RT_MASK_VIEW_MODEL, ViewModelShadowsOn)) {
				material.flags |= RT_MATERIAL_CONTAINS_EYE;
			}
		}
		if (record.Mask == 8u) {
			material.flags |= RT_MATERIAL_VIEW_MODEL;
		}
		// Without Relit world a console's casing keeps its painted light like its panels (Relit_Casing_Keeps_Bake).
		const RtBlas &shape = blas->second;
		const float sx = shape.Hi[0] - shape.Lo[0], sy = shape.Hi[1] - shape.Lo[1], sz = shape.Hi[2] - shape.Lo[2];
		const bool keeps_bake = Relit_Casing_Keeps_Bake(RelitWorldOn, lit_objects.count(record.Object) != 0, sx * sx + sy * sy + sz * sz);
		if (record.Relight && !keeps_bake) {
			material.flags |= RT_MATERIAL_RELIGHT;
		} else if (record.Relight && relit_log && logged_casings.insert(record.Key).second) {
			float at[3];
			for (int k = 0; k < 3; ++k) {
				const float *row = record.Transform.matrix[k];
				at[k] = row[3];
				for (int j = 0; j < 3; ++j) {
					at[k] += row[j] * (shape.Lo[j] + shape.Hi[j]) * 0.5f;
				}
			}
			Log("Relit log: console casing keeps its bake (Relit world off) | centre %.1f %.1f %.1f size %.1f%c", at[0], at[1], at[2],
				std::sqrt(sx * sx + sy * sy + sz * sz), 10);
		}
		// A lightmapped prelit draw: its picture and its bake, the lightmap texel x the lit material's colour (rt_common.glsl
		// rt_albedo, rt_bake), for every pass that shades it. In Relit world it is a receiver too (Relit_Lightmap_Relights).
		if (record.Bake == RelitBake::LIGHTMAP && (RelitWorldOn || lightmap_pictures) && record.Albedo != VK_NULL_HANDLE && b.HasUv && b.HasUv1 && slot_index != 0) {
			auto slot = texture_slot.find(record.Albedo);
			if (slot != texture_slot.end()) {
				material.albedo = slot->second;
			} else if (textures.size() < RT_TEXTURES) {
				material.albedo = uint32_t(textures.size());
				texture_slot.emplace(record.Albedo, material.albedo);
				textures.push_back(record.Albedo);
			}
			if (material.albedo != 0) {
				split(base + b.Uv1Offset, material.albedo_uvs);
				memcpy(material.bake_scale, record.BakeScale, sizeof(material.bake_scale));
				material.flags |= RT_MATERIAL_LIGHTMAP;
				if (Relit_Lightmap_Relights(RelitWorldOn, record.PictureOnly)) {
					material.flags |= RT_MATERIAL_RELIGHT;
					++RtStats.LightmapReceivers;
				}
			}
		}
		// PrelitMode 1: the base pass's material keeps its picture ('texture' / 'uvs', as every other RT pass reads it); the
		// lightmap its later pass multiplied in goes into the second slot (RT_MATERIAL_LIGHTMAP_PASS: 'albedo' / 'albedo_uvs'
		// hold the lightmap, rt_common.glsl rt_lightmap_texture). The relight's apply divides the final colour, base pass x
		// lightmap pass, by that bake once.
		if (RelitWorldOn && record.Bake == RelitBake::LIGHTMAP_PASS && b.HasUv && b.HasUv1 && slot_index != 0) {
			const RtLightmapSplit *cover = Rt_Find_Lightmaps(record, lightmap_passes);
			pass_slots.assign(lightmap_passes.size(), 0);
			bool all = cover != nullptr;
			for (size_t p = 0; p < pass_slots.size() && all; ++p) {
				const VkImageView lightmap = lightmap_passes[p]->Lightmap;
				auto slot = texture_slot.find(lightmap);
				if (slot != texture_slot.end()) {
					pass_slots[p] = slot->second;
				} else if (textures.size() < RT_TEXTURES) {
					pass_slots[p] = uint32_t(textures.size());
					texture_slot.emplace(lightmap, pass_slots[p]);
					textures.push_back(lightmap);
				}
				all = pass_slots[p] != 0;
			}
			if (all) {
				const uint16_t first = cover->PassOf[0];
				material.albedo = pass_slots[first];
				if (!cover->Single) {
					material.lightmaps[0] = uint32_t(lightmap_slots.size()) + 1;
					for (uint16_t p : cover->PassOf) {
						lightmap_slots.push_back(pass_slots[p]);
					}
					++RtStats.LightmapSplits;
				}
				split(base + b.Uv1Offset, material.albedo_uvs);
				for (int k = 0; k < 3; ++k) {
					material.bake_scale[k] = record.BakeScale[k] * lightmap_passes[first]->Scale[k];
				}
				material.flags |= RT_MATERIAL_LIGHTMAP | RT_MATERIAL_LIGHTMAP_PASS | RT_MATERIAL_RELIGHT;
				++RtStats.LightmapReceivers;
			}
		}
		material.sun_ratio = record.SunRatio;
		material.bump_scale = record.BumpScale;
		material.normal_texture = -1;
		if (record.NormalMap != VK_NULL_HANDLE && b.HasUv && (record.Bake != RelitBake::LIGHTMAP || (material.flags & RT_MATERIAL_RELIGHT) != 0)) {
			auto slot = texture_slot.find(record.NormalMap);
			if (slot != texture_slot.end()) {
				material.normal_texture = int32_t(slot->second);
			} else if (textures.size() < RT_TEXTURES) {
				material.normal_texture = int32_t(textures.size());
				texture_slot.emplace(record.NormalMap, uint32_t(material.normal_texture));
				textures.push_back(record.NormalMap);
			}
			// Parallax mapping (vk_parallax.h): the relight marches the same relief as the raster (rt_relight.comp bumped_normal).
			material.parallax_depth = material.normal_texture >= 0 && ParallaxOn ? record.ParallaxDepth * Parallax_Depth_Scale() : 0.0f;	// (m)
		}
		material.flags |= Skin_Pack(record.Skin);		// (vk_skin.h, skin.glsl Skin_Unpack: bits 16-23)
		memcpy(material.to_world, record.Transform.matrix, sizeof(material.to_world));
		if (record.Gi) {
			material.flags |= RT_MATERIAL_GI | record.GiFlags;
			memcpy(material.diffuse, record.Diffuse, sizeof(material.diffuse));
			memcpy(material.ambient, record.Ambient, sizeof(material.ambient));
			++RtStats.GiInstances;
		}
		if (record.Alpha && b.Alpha && b.HasUv && slot_index != 0) {
			material.flags |= RT_MATERIAL_ALPHA;
			material.alpha_ref = record.AlphaRef;
			material.alpha_func = record.AlphaFunc;
		} else {
			record.Alpha = false;
		}
		if (record.Reflect == 0 && RtEnvMarks.count(record.ReflectKey) != 0) {
			record.Reflect = RT_REFLECT_ENV;
		}
		material.reflect = record.Reflect;
		material.surface = record.Surface;
		RtStats.Reflective += record.Reflect != 0 || material.glass_map != 0;
		materials.push_back(material);
		material_of_record[r] = uint32_t(materials.size());
	}
	RtStats.Textures = uint32_t(textures.size() - 1);

	const VkDeviceSize material_bytes = std::max<VkDeviceSize>(materials.size(), 1) * sizeof(RtMaterial);
	const VkDeviceSize bytes = material_bytes + lightmap_slots.size() * sizeof(uint32_t);
	if (frame.Materials.Size < bytes) {
		Rt_Destroy_Buffer(frame.Materials, true);
		Rt_Create_Buffer(bytes * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, 16, frame.Materials);
	}
	if (frame.Materials.Mapped != nullptr && !materials.empty()) {
		for (RtMaterial &material : materials) {
			if (material.lightmaps[0] != 0) {
				split(frame.Materials.Address + material_bytes + VkDeviceSize(material.lightmaps[0] - 1) * sizeof(uint32_t), material.lightmaps);
			}
		}
		if (!lightmap_slots.empty()) {
			memcpy(static_cast<uint8_t *>(frame.Materials.Mapped) + material_bytes, lightmap_slots.data(), lightmap_slots.size() * sizeof(uint32_t));
		}
		memcpy(frame.Materials.Mapped, materials.data(), materials.size() * sizeof(RtMaterial));
		vmaFlushAllocation(Allocator, frame.Materials.Allocation, 0, VK_WHOLE_SIZE);
	}
	if (frame.MaterialSet == VK_NULL_HANDLE || frame.Materials.Mapped == nullptr || !Rt_Ensure_Surface()) {
		material_of_record.assign(records.size(), 0);
		for (RtInstanceRecord &record : records) {
			record.Alpha = false;
		}
		return;
	}
	// Local lights: a header, the lights, and their grid.
	if (RtSceneLightsValid) {
		RtFrameLights = RtSceneLights;
	}
	Rt_Build_Light_Grid();
	RtStats.Lights = uint32_t(RtFrameLights.size());
	if (RtFrameLights.size() > RT_MAX_LIGHTS) {
		RtFrameLights.resize(RT_MAX_LIGHTS);
	}
	// Lights after the level's: this frame's dynamic lights, then the emissive surfaces that send the
	// most light towards the camera (intensity x range^2 / distance^2), merged when they share a place.
	static std::vector<RtLight> extra;
	extra.clear();
	if (DynamicLightsOn) {
		extra.assign(RtDynamicLights.begin(), RtDynamicLights.begin() + std::min(RtDynamicLights.size(), RT_MAX_DYNAMIC_LIGHTS));
	} else if (RtDynLightPipeline != VK_NULL_HANDLE) {
		// Weapon lights off, the pass there for the glowing surfaces: the headlights (their own option, already filtered by
		// SetDynamicLights) still go through it, with their shadow rays (Device::Rt_Lights_Headlights).
		for (const RtLight &light : RtDynamicLights) {
			if (light.spot_cos > -1.5f && extra.size() < RT_MAX_DYNAMIC_LIGHTS) {
				extra.push_back(light);
			}
		}
	}
	D3DMATRIX emissive_view;
	Rt_Make_Level_Emissive();
	if (EmissiveLightsOn && (!RtEmissive.empty() || !RtLevelEmissive.empty()) && Rt_Invert(WorldView, emissive_view)) {
		const float eye[3] = { emissive_view._41, emissive_view._42, emissive_view._43 };
		// The level's glowing surfaces near the eye whether drawn or not (a lamp overhead lights the room), and this frame's
		// draws that are not one of them (vk_emissive_pick.h).
		static std::vector<RtEmissiveOrder> order;
		Rt_Order_Emissive(RtLevelEmissive, RtEmissive, eye, order);
		const size_t first_emissive = extra.size();
		// Relit world: the glowing surfaces stand in for the bake's light in rooms (Rt_Emissive_Gain; 1 off or without relighting).
		const float emissive_gain = Rt_Emissive_Gain(RelitRoomsLit, RelitEmissiveGain);
		for (const auto &entry : order) {
			if (extra.size() - first_emissive >= RT_MAX_EMISSIVE_LIGHTS) {
				break;
			}
			const RtEmissiveCandidate &c = *entry.Candidate;
			const bool ceiling_fixture = Rt_Ceiling_Fixture(c.Flat, c.Normal, c.Position, eye);
			bool merged = false;
			for (size_t k = first_emissive; k < extra.size() && !merged; ++k) {
				const float dx = extra[k].position[0] - c.Position[0], dy = extra[k].position[1] - c.Position[1], dz = extra[k].position[2] - c.Position[2];
				merged = dx * dx + dy * dy + dz * dz < 0.5f * 0.5f;		// the same surface drawn twice (passes)
			}
			if (merged) {
				continue;
			}
			RtLight light = {};
			memcpy(light.position, c.Position, sizeof(light.position));
			for (int k = 0; k < 3; ++k) {
				light.color[k] = c.Color[k] * emissive_gain;
			}
			if (RelitRoomsLit && c.Level && !ceiling_fixture) {
				const RtLight *own = nullptr;		// the level's light for it (rhi_glow.h)
				float nearest = RHI_GLOW_OWN_LIGHT_DISTANCE * RHI_GLOW_OWN_LIGHT_DISTANCE;
				for (const RtLight &level : RtFrameLights) {
					if (Rhi_Is_Glows_Own_Light(c.Position, level.position, nearest)) {
						own = &level;
					}
				}
				if (own != nullptr) {
					Rhi_Glow_Take_Colour(light.color, own->color);
				}
			}
			light.atten_end = c.Radius;
			light.atten_start = 0.0f;
			memcpy(light.spot, c.Axes, sizeof(light.spot));
			light.spot_cos = -3.0f;		// a glowing surface: spot = its half axes
			if (ceiling_fixture) {
				// A lamp panel in a ceiling: its light lies in the ceiling's plane at the panel's centre, where the ceiling
				// next to it gets none (N.L 0) and the floor 4 m below a fraction. Moved under the panel, reaching the floor,
				// brighter, and shining down (rt_dynlight.comp: spot.w -4, a hemisphere facing down).
				light.position[2] -= CeilingFixtureDrop;
				light.atten_end = std::max(c.Radius, RT_CEILING_FIXTURE_RANGE);
				for (int k = 0; k < 3; ++k) {
					light.color[k] *= CeilingFixtureGain;
				}
				light.spot_cos = -4.0f;
			}
			extra.push_back(light);
		}
		RtStats.Emissive = uint32_t(extra.size() - first_emissive);
	}
	RtFrameDynamicLights = uint32_t(extra.size());
	// OPENW3D_RT_LIGHTS_DUMP=1: the level's lights (each time they change, a few times) and every 300 frames the
	// glowing surfaces picked as lights near the camera, with positions: which lamps the lighting and the fog get.
	static const bool lights_dump = getenv("OPENW3D_RT_LIGHTS_DUMP") != nullptr;
	if (lights_dump) {
		static unsigned scene_dumps = 0, emissive_dumps = 0, calls = 0;
		if (RtLightsChanged && scene_dumps < 4) {
			++scene_dumps;
			Log("RT lights dump: %zu level lights, grid %d x %d x %d cells of %.1f m; fog %d %.0f..%.0f m, medium %.4f/m to %.0f m, sun %d %.2f %.2f %.2f colour %.2f %.2f %.2f%c",
				RtFrameLights.size(), RtGridDims[0], RtGridDims[1], RtGridDims[2], RtGridCell, int(RtFogValid), RtFogStart, RtFogEnd, VolumetricDensity,
				VolumetricMaxDistance, int(SunValid), SunDirection[0], SunDirection[1], SunDirection[2], SunColor[0], SunColor[1], SunColor[2], 10);
			for (size_t i = 0; i < RtFrameLights.size(); ++i) {
				const RtLight &l = RtFrameLights[i];
				Log("  level %zu at %.1f %.1f %.1f colour %.2f %.2f %.2f range %.1f..%.1f spot %.2f%c", i, l.position[0], l.position[1], l.position[2],
					l.color[0], l.color[1], l.color[2], l.atten_start, l.atten_end, l.spot_cos, 10);
			}
		}
		// OPENW3D_RT_LIGHTS_DUMP=<n> (n > 1): every n frames instead, up to 400 times (one per capture view).
		static const int dump_period = std::max(atoi(getenv("OPENW3D_RT_LIGHTS_DUMP")), 0);
		const unsigned period = dump_period > 1 ? unsigned(dump_period) : 300u, most = dump_period > 1 ? 400u : 40u;
		if ((calls++ % period) == 0 && emissive_dumps < most) {
			++emissive_dumps;
			Log("RT lights dump: frame %u, %u dynamic, %u glowing surfaces (of %zu candidates, %zu level lights); fog %d %.0f..%.0f m, medium %.4f/m to %.0f m, sun %d %.2f %.2f %.2f colour %.2f %.2f %.2f%c",
				RtFrameCounter, RtFrameDynamicLights - RtStats.Emissive, RtStats.Emissive, RtEmissive.size(), RtLevelEmissive.size(), int(RtFogValid), RtFogStart, RtFogEnd,
				VolumetricDensity, VolumetricMaxDistance, int(SunValid), SunDirection[0], SunDirection[1], SunDirection[2], SunColor[0], SunColor[1], SunColor[2], 10);
			for (size_t i = extra.size() - RtStats.Emissive; i < extra.size(); ++i) {
				const RtLight &l = extra[i];
				Log("  glow at %.1f %.1f %.1f colour %.2f %.2f %.2f range %.1f%s%c", l.position[0], l.position[1], l.position[2], l.color[0], l.color[1], l.color[2],
					l.atten_end, l.spot_cos < -3.5f ? " (ceiling fixture)" : "", 10);
			}
			for (size_t i = 0; i < RtEmissive.size() && i < 64; ++i) {
				const RtEmissiveCandidate &c = RtEmissive[i];
				Log("  candidate at %.1f %.1f %.1f colour %.2f %.2f %.2f range %.1f%c", c.Position[0], c.Position[1], c.Position[2], c.Color[0], c.Color[1], c.Color[2], c.Radius, 10);
			}
			// The ray traced instances whose world bounds come within 3 m of each dynamic light: what its shadow rays can
			// hit near the lamp.
			D3DMATRIX dump_view;
			if (extra.size() > RtStats.Emissive && Rt_Invert(WorldView, dump_view)) {
				Log("  eye %.1f %.1f %.1f%c", dump_view._41, dump_view._42, dump_view._43, 10);
			}
			for (size_t i = 0; i < extra.size() - RtStats.Emissive; ++i) {
				const RtLight &l = extra[i];
				Log("  dynamic at %.1f %.1f %.1f colour %.2f %.2f %.2f range %.1f..%.1f spot %.2f %.2f %.2f cos %.2f%c", l.position[0], l.position[1],
					l.position[2], l.color[0], l.color[1], l.color[2], l.atten_start, l.atten_end, l.spot[0], l.spot[1], l.spot[2], l.spot_cos, 10);
				for (const RtInstanceRecord &record : records) {
					auto blas = RtBlases.find(record.Key);
					if (blas == RtBlases.end()) {
						continue;
					}
					float lo[3], hi[3];
					for (int r = 0; r < 3; ++r) {
						lo[r] = hi[r] = record.Transform.matrix[r][3];
						for (int c = 0; c < 3; ++c) {
							const float a = record.Transform.matrix[r][c] * blas->second.Lo[c], b = record.Transform.matrix[r][c] * blas->second.Hi[c];
							lo[r] += std::min(a, b);
							hi[r] += std::max(a, b);
						}
					}
					float d2 = 0.0f;
					for (int r = 0; r < 3; ++r) {
						const float out = std::max(std::max(lo[r] - l.position[r], l.position[r] - hi[r]), 0.0f);
						d2 += out * out;
					}
					if (d2 < 9.0f) {
						Log("    instance %.1f %.1f %.1f .. %.1f %.1f %.1f, %u triangles, mask %u custom %u alpha %d skin %d transient %d object %p%c", lo[0],
							lo[1], lo[2], hi[0], hi[1], hi[2], blas->second.Triangles, record.Mask, record.Custom, int(record.Alpha), int(blas->second.Skin),
							int(blas->second.Transient), record.Object, 10);
					}
				}
			}
		}
	}
	// OPENW3D_RT_LIGHTS_LOG=1: every 60 frames the mean and highest number of dynamic lights and of glowing surfaces
	// that the lights pass shaded (benchmarks relate the pass time to them).
	static const bool lights_log = getenv("OPENW3D_RT_LIGHTS_LOG") != nullptr;
	if (lights_log) {
		static uint32_t frames = 0, dynamic_sum = 0, dynamic_max = 0, emissive_sum = 0, emissive_max = 0;
		const uint32_t dynamic = RtFrameDynamicLights - RtStats.Emissive;
		dynamic_sum += dynamic;
		dynamic_max = std::max(dynamic_max, dynamic);
		emissive_sum += RtStats.Emissive;
		emissive_max = std::max(emissive_max, RtStats.Emissive);
		if (++frames == 60) {
			Log("RT lights: dynamic %.1f (at most %u), emissive %.1f (at most %u) per frame%c", float(dynamic_sum) / 60.0f, dynamic_max,
				float(emissive_sum) / 60.0f, emissive_max, 10);
			frames = dynamic_sum = dynamic_max = emissive_sum = emissive_max = 0;
		}
	}
	const VkDeviceSize light_bytes = RT_LIGHTS_HEADER + std::max<VkDeviceSize>(RtFrameLights.size() + RtFrameDynamicLights, 1) * sizeof(RtLight);
	if (frame.Lights.Size < light_bytes) {
		Rt_Destroy_Buffer(frame.Lights, true);
		Rt_Create_Buffer(RT_LIGHTS_HEADER + (RT_MAX_LIGHTS + RT_MAX_DYNAMIC_LIGHTS + RT_MAX_EMISSIVE_LIGHTS) * sizeof(RtLight), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, 16,
			frame.Lights);
	}
	const VkDeviceSize grid_bytes = RtLightGrid.size() * sizeof(uint32_t);
	if (frame.LightGrid.Size < grid_bytes) {
		Rt_Destroy_Buffer(frame.LightGrid, true);
		Rt_Create_Buffer(grid_bytes * 2, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, true, 16, frame.LightGrid);
	}
	if (frame.Lights.Mapped == nullptr || frame.LightGrid.Mapped == nullptr) {
		material_of_record.assign(records.size(), 0);
		for (RtInstanceRecord &record : records) {
			record.Alpha = false;
		}
		return;
	}
	{
		// Temporal reuse of last frame's reservoirs: same lights, same images, a previous camera.
		const bool temporal = RtReservoirValid && !RtLightsChanged && HavePreviousCamera &&
			RtReservoir[0].Width == SceneColor.Width && RtReservoir[0].Height == SceneColor.Height;
		D3DMATRIX inverse_previous_view;
		const bool previous_eye = Rt_Invert(PreviousView, inverse_previous_view);
		struct
		{
			float h0[4];		// count, strength, cell size, temporal reuse (1)
			float lo[4];		// grid origin
			int32_t dims[4];	// grid cells x, y, z
			D3DMATRIX previous_vp;
			float previous_eye[4];	// w = dynamic lights after the level's (SetDynamicLights)
			float sun_color[4];	// rgb sun diffuse, w = level relighting strength (prelit pixels: no shadow / AO mask)
		} header = {};
		static_assert(sizeof(header) == RT_LIGHTS_HEADER, "rt_common.glsl RtLights header");
		header.h0[0] = float(RtFrameLights.size());
		header.h0[1] = RtShadowMode != 0 ? RtLocalShadowStrength : 0.0f;
		header.h0[2] = RtGridCell;
		header.h0[3] = temporal && previous_eye ? 1.0f : 0.0f;
		memcpy(header.lo, RtGridLo, sizeof(RtGridLo));
		memcpy(header.dims, RtGridDims, sizeof(RtGridDims));
		header.previous_vp = PreviousViewProjection;
		if (previous_eye) {
			header.previous_eye[0] = inverse_previous_view._41;
			header.previous_eye[1] = inverse_previous_view._42;
			header.previous_eye[2] = inverse_previous_view._43;
		}
		header.previous_eye[3] = float(RtFrameDynamicLights);
		header.sun_color[0] = SunColor[0];
		header.sun_color[1] = SunColor[1];
		header.sun_color[2] = SunColor[2];
		header.sun_color[3] = RtRelightStrength;
		memcpy(frame.Lights.Mapped, &header, sizeof(header));
		if (!RtFrameLights.empty()) {
			memcpy(frame.Lights.Mapped + RT_LIGHTS_HEADER, RtFrameLights.data(), RtFrameLights.size() * sizeof(RtLight));
		}
		if (RtFrameDynamicLights > 0) {
			memcpy(frame.Lights.Mapped + RT_LIGHTS_HEADER + RtFrameLights.size() * sizeof(RtLight), extra.data(),
				RtFrameDynamicLights * sizeof(RtLight));
		}
		vmaFlushAllocation(Allocator, frame.Lights.Allocation, 0, VK_WHOLE_SIZE);
		memcpy(frame.LightGrid.Mapped, RtLightGrid.data(), grid_bytes);
		vmaFlushAllocation(Allocator, frame.LightGrid.Allocation, 0, VK_WHOLE_SIZE);
	}
	// Relighting exposure: this slot's sums are from FRAME_COUNT frames ago (its fence has been waited).
	// The sums are in GPU memory and copied for the CPU: the shader's atomics on memory the CPU can see cost 5 to 8 ms
	// where that is system memory (PCs without Resizable BAR).
	if (frame.Stats.Buffer == VK_NULL_HANDLE) {
		Rt_Create_Buffer(64, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT, false, 16, frame.Stats);
		Rt_Create_Buffer(64, VK_BUFFER_USAGE_TRANSFER_DST_BIT, true, 16, frame.StatsRead);
		if (frame.StatsRead.Mapped != nullptr) {
			memset(frame.StatsRead.Mapped, 0, 64);
			vmaFlushAllocation(Allocator, frame.StatsRead.Allocation, 0, VK_WHOLE_SIZE);
		}
	}
	if (frame.StatsRead.Mapped != nullptr) {
		vmaInvalidateAllocation(Allocator, frame.StatsRead.Allocation, 0, VK_WHOLE_SIZE);
		uint32_t sums[3];
		memcpy(sums, frame.StatsRead.Mapped, sizeof(sums));	// log2 new light, log2 baked light (+8, x 256), samples
		const float new_log = sums[2] ? float(sums[0]) / 256.0f / float(sums[2]) - 8.0f : 0.0f;
		const float baked_log = sums[2] ? float(sums[1]) / 256.0f / float(sums[2]) - 8.0f : 0.0f;
		if (sums[2] >= 64) {
			RtRelightExposure = Rt_Relight_Exposure_Next(RtRelightExposure, Rt_Relight_Exposure_Target(new_log, baked_log), frame.StatsCut,
				RtExposureCut);
		}
		static const bool log_exposure = getenv("OPENW3D_RT_LOG") != nullptr && atoi(getenv("OPENW3D_RT_LOG")) == 9;
		if (log_exposure && (RtFrameCounter % 30) == 0) {
			Log("RT relight: samples %u, log-mean new %.3f baked %.3f, exposure %.3f%c", sums[2], std::exp2(new_log), std::exp2(baked_log), RtRelightExposure, 10);
		}
		memset(frame.StatsRead.Mapped, 0, 64);
		vmaFlushAllocation(Allocator, frame.StatsRead.Allocation, 0, VK_WHOLE_SIZE);
	}
	// This frame's sums go into the slot: count a camera cut first (the first camera after a level start counts as one).
	{
		D3DMATRIX camera;
		if (HaveWorldCamera && Rt_Invert(WorldView, camera)) {
			const float eye[3] = { camera._41, camera._42, camera._43 };
			const float forward[3] = { camera._31, camera._32, camera._33 };
			if (!RtCutCameraValid || Camera_Cut(eye, forward, RtCutEye, RtCutForward)) {
				++RtCameraCuts;
			}
			std::copy(eye, eye + 3, RtCutEye);
			std::copy(forward, forward + 3, RtCutForward);
			RtCutCameraValid = true;
		}
		frame.StatsCut = RtCameraCuts;
	}
	const VkDescriptorBufferInfo stats_info = { frame.Stats.Buffer, 0, VK_WHOLE_SIZE };
	const VkDescriptorBufferInfo light_info = { frame.Lights.Buffer, 0, VK_WHOLE_SIZE };
	const VkDescriptorBufferInfo grid_info = { frame.LightGrid.Buffer, 0, VK_WHOLE_SIZE };
	const VkDescriptorBufferInfo buffer_info = { frame.Materials.Buffer, 0, VK_WHOLE_SIZE };
	std::vector<VkDescriptorImageInfo> image_infos(RT_TEXTURES);
	for (uint32_t i = 0; i < RT_TEXTURES; ++i) {
		image_infos[i] = { RtTextureSampler, i < textures.size() ? textures[i] : DummyTexture.View, VK_IMAGE_LAYOUT_GENERAL };
	}
	const VkDescriptorBufferInfo tiles_info = { RtTiles.Buffer, 0, VK_WHOLE_SIZE };
	const VkDescriptorImageInfo surface_info = { PointClamp, RtSurface.View, VK_IMAGE_LAYOUT_GENERAL };
	VkWriteDescriptorSet writes[8] = {};
	writes[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &tiles_info, nullptr };
	writes[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 6, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &surface_info, nullptr, nullptr };
	writes[7] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 7, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &surface_info, nullptr, nullptr };
	writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &buffer_info, nullptr };
	writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 1, 0, RT_TEXTURES, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, image_infos.data(), nullptr, nullptr };
	writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &light_info, nullptr };
	writes[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 3, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &grid_info, nullptr };
	writes[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, frame.MaterialSet, 4, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, nullptr, &stats_info, nullptr };
	const bool stats = frame.Stats.Buffer != VK_NULL_HANDLE;
	if (!stats) {
		writes[4] = writes[7];
	}
	vkUpdateDescriptorSets(Dev, stats ? 8 : 7, writes, 0, nullptr);
}

/*
** Images destroyed since the last frame: kept prelit instances stop using their views (a later image
** may get the same handle).
*/
void Device::Rt_Forget_Dead_Views(void)
{
	std::vector<VkImageView> dead;
	{
		std::lock_guard<std::mutex> lock(DeferredMutex);
		dead.swap(RtDeadViews);
	}
	for (VkImageView view : dead) {
		if (RtPersistentViews.erase(view) == 0) {
			continue;
		}
		Tree_Forget_View(view);
		for (auto &entry : RtPersistent) {
			if (entry.second.Record.Texture == view) {
				entry.second.Record.Texture = VK_NULL_HANDLE;
			}
			if (entry.second.Record.GlassMap == view) {
				entry.second.Record.GlassMap = VK_NULL_HANDLE;
			}
			if (entry.second.Record.Albedo == view) {
				entry.second.Record.Albedo = VK_NULL_HANDLE;
			}
			if (entry.second.Record.NormalMap == view) {
				entry.second.Record.NormalMap = VK_NULL_HANDLE;
				entry.second.Record.ParallaxDepth = 0.0f;
			}
		}
	}
}

// OPENW3D_RT_TARGETS_KEEP=1: the RT targets as before (comparison): the fog / smoke march image at full size, the images
// of switched-off passes kept until the RT shutdown or a resize, relighting's light images also for the surface detail.
static bool Rt_Targets_Keep(void)
{
	static const bool keep = getenv("OPENW3D_RT_TARGETS_KEEP") != nullptr && atoi(getenv("OPENW3D_RT_TARGETS_KEEP")) != 0;
	return keep;
}

bool Device::Rt_Ensure_Image(GpuImage &image)
{
	return Rt_Ensure_Image_Size(image, SceneColor.Width, SceneColor.Height);
}

bool Device::Rt_Ensure_Half_Image(GpuImage &image)
{
	if (Rt_Targets_Keep()) {
		return Rt_Ensure_Image(image);
	}
	return Rt_Ensure_Image_Size(image, Rt_Half_Extent(SceneColor.Width), Rt_Half_Extent(SceneColor.Height));
}

bool Device::Rt_Ensure_Image_Size(GpuImage &image, unsigned width, unsigned height)
{
	if (image.Image != VK_NULL_HANDLE && image.Width == width && image.Height == height) {
		return true;
	}
	Destroy_Image_Deferred(image);
	return Create_Image(image, VK_FORMAT_R16G16B16A16_SFLOAT, width, height, 1,
		VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
}

/*
** The images of passes that are switched off (options menu, live): freed right away instead of at the RT shutdown, so a
** player who turns indirect light or relighting off gets the memory back. Made again by their Ensure checks when the
** pass is turned on (a one-frame hitch, an options change). Content that only skips a pass for a while (no indirect-lit
** objects in view, no fire) keeps its images: that would allocate and free while playing.
*/
void Device::Rt_Free_Unused_Targets(void)
{
	if (Rt_Targets_Keep()) {
		return;
	}
	auto free_history = [this](RtAccumHistory &history) {
		Destroy_Image_Deferred(history.Image);
		history.Valid = false;
	};
	if (!Rt_Lighting_On()) {
		Destroy_Image_Deferred(RtMask[0]);
		Destroy_Image_Deferred(RtMask[1]);
		Destroy_Image_Deferred(RtReservoir[0]);
		Destroy_Image_Deferred(RtReservoir[1]);
		RtReservoirValid = false;
		free_history(RtMaskHistory);
	}
	if (!Rt_Gi_On()) {
		Destroy_Image_Deferred(RtGi[0]);
		Destroy_Image_Deferred(RtGi[1]);
		Destroy_Image_Deferred(RtGiTexture);
		free_history(RtGiHistory);
	}
	if (!Rt_Relight_Light_Images(RtRelightStrength, RtRelightBump, RtRelightDetailOnly, RtRelightDebug, Rt_In_Place())) {
		Destroy_Image_Deferred(RtRelight[0]);
		Destroy_Image_Deferred(RtRelight[1]);
		Destroy_Image_Deferred(RtRelightBaked);
		free_history(RtRelightHistory);
	}
	if (!Temporal_Active()) {		// the histories only blend with a temporal upscaler (Rt_Accumulate)
		free_history(RtMaskHistory);
		free_history(RtGiHistory);
		free_history(RtRelightHistory);
	}
	if (!VolumetricOn || !VolumetricTemporal) {
		Destroy_Image_Deferred(RtFogHistory[0]);
		Destroy_Image_Deferred(RtFogHistory[1]);
		RtFogHistoryValid = false;
	}
	if (!VolumetricOn && !SmokeOn) {
		Destroy_Image_Deferred(RtFogHalf);
	}
}

// The RT targets' VRAM (their allocations), logged when it changes: a resize, a pass turned on or off.
void Device::Rt_Log_Target_Bytes(void)
{
	auto bytes = [this](std::initializer_list<const GpuImage *> images) {
		uint64_t sum = 0;
		for (const GpuImage *image : images) {
			if (image->Image != VK_NULL_HANDLE && image->Allocation != VK_NULL_HANDLE) {
				VmaAllocationInfo info = {};
				vmaGetAllocationInfo(Allocator, image->Allocation, &info);
				sum += info.size;
			}
		}
		return sum;
	};
	const uint64_t output = bytes({ &RtOutput, &RtSurface });
	const uint64_t lighting = bytes({ &RtMask[0], &RtMask[1], &RtReservoir[0], &RtReservoir[1] });
	const uint64_t gi = bytes({ &RtGi[0], &RtGi[1], &RtGiTexture });
	const uint64_t relight = bytes({ &RtRelight[0], &RtRelight[1], &RtRelightBaked });
	const uint64_t histories = bytes({ &RtMaskHistory.Image, &RtGiHistory.Image, &RtRelightHistory.Image });
	const uint64_t fog = bytes({ &RtFogHalf, &RtFogHistory[0], &RtFogHistory[1] });
	const uint64_t total = output + lighting + gi + relight + histories + fog;
	if (total == RtTargetBytesLogged) {
		return;
	}
	RtTargetBytesLogged = total;
	const double mb = 1048576.0;
	Log("RT targets %ux%u: %.1f MB (output+surface %.1f, shadows/AO %.1f, indirect %.1f, relight %.1f, histories %.1f, fog %.1f)%c",
		SceneColor.Width, SceneColor.Height, total / mb, output / mb, lighting / mb, gi / mb, relight / mb, histories / mb, fog / mb, 10);
}

bool Device::Rt_Constants(RtPassConstants &constants)
{
	memset(&constants, 0, sizeof(constants));
	D3DMATRIX inverse_view;
	if (!Rt_Invert(WorldViewProjection, constants.inverse_vp) || !Rt_Invert(WorldView, inverse_view)) {
		return false;
	}
	constants.eye[0] = inverse_view._41;
	constants.eye[1] = inverse_view._42;
	constants.eye[2] = inverse_view._43;
	if (getenv("OPENW3D_RT_LOG") != nullptr && atoi(getenv("OPENW3D_RT_LOG")) == 3) {
		Log("RT camera frame %u: eye %.2f %.2f %.2f  sun %d %.3f %.3f %.3f%c", RtFrameCounter, constants.eye[0], constants.eye[1], constants.eye[2],
			int(SunValid), SunDirection[0], SunDirection[1], SunDirection[2], 10);
	}
	constants.render[0] = float(SceneColor.Width);
	constants.render[1] = float(SceneColor.Height);
	constants.render[2] = JitterX;
	constants.render[3] = JitterY;
	constants.sun[0] = SunDirection[0];
	constants.sun[1] = SunDirection[1];
	constants.sun[2] = SunDirection[2];
	constants.sun[3] = RtShadowStrength;
	constants.params[0] = SunValid ? float(RtShadowMode) : 0.0f;
	constants.params[1] = float(RtShadowDebug);
	constants.params[2] = RtAoStrength;
	constants.params[3] = RtAoRadius;
	return true;
}

/*
** One compute pass at render resolution: depth (0), TLAS (1), output storage image (2), inputs (3, 4).
** tiles >= 0: only the tiles of that list (its pipeline has TILE_LIST set).
*/
void Device::Rt_Dispatch(VkCommandBuffer cmd, VkPipeline pipeline, const void *constants, GpuImage &output, GpuImage &input_a, GpuImage &input_b, GpuImage *extra, int tiles)
{
	RtFrameData &frame = RtFrames[FrameIndex];
	const VkDescriptorImageInfo depth_info = { PointClamp, SceneDepth.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo output_info = { VK_NULL_HANDLE, output.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo a_info = { PointClamp, input_a.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo b_info = { PointClamp, input_b.View, VK_IMAGE_LAYOUT_GENERAL };
	const VkDescriptorImageInfo extra_info = { VK_NULL_HANDLE, (extra != nullptr ? *extra : output).View, VK_IMAGE_LAYOUT_GENERAL };
	VkWriteDescriptorSetAccelerationStructureKHR as_info = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR };
	as_info.accelerationStructureCount = 1;
	as_info.pAccelerationStructures = &frame.Tlas;
	const VkDescriptorImageInfo grass_info = { PointClamp, (GrassHeightFrame == FrameNumber && GrassHeight.View != VK_NULL_HANDLE ? GrassHeight : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	// The reactive image is there with a temporal upscaler and, for this coverage, with ray tracing on (World_Masks_Wanted).
	const VkDescriptorImageInfo reactive_info = { PointClamp, (vkrhi::World_Masks_Wanted(Temporal_Active(), RtEnabled) && Reactive.View != VK_NULL_HANDLE && Reactive.WrittenByGpu ? Reactive : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	// OPENW3D_RT_ACCUMULATE_MOTION=0: rt_accumulate reprojects with the camera only (comparison).
	static const bool motion_off = getenv("OPENW3D_RT_ACCUMULATE_MOTION") != nullptr && atoi(getenv("OPENW3D_RT_ACCUMULATE_MOTION")) == 0;
	const bool motion = !motion_off && Object_Motion_Attached() && ObjectMotion.WrittenByGpu;
	const VkDescriptorImageInfo motion_info = { PointClamp, (motion ? ObjectMotion : DummyTexture).View, VK_IMAGE_LAYOUT_GENERAL };
	VkWriteDescriptorSet writes[9] = {};
	writes[8] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 8, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &motion_info, nullptr, nullptr };
	writes[7] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 7, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &reactive_info, nullptr, nullptr };
	writes[6] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 6, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &grass_info, nullptr, nullptr };
	writes[0] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &depth_info, nullptr, nullptr };
	writes[1] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, &as_info, VK_NULL_HANDLE, 1, 0, 1, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, nullptr, nullptr, nullptr };
	writes[2] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 2, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &output_info, nullptr, nullptr };
	writes[3] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 3, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &a_info, nullptr, nullptr };
	writes[4] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 4, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &b_info, nullptr, nullptr };
	writes[5] = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 5, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, &extra_info, nullptr, nullptr };
	vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, pipeline);
	vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, RtLayout, 0, 9, writes);
	vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_COMPUTE, RtLayout, 1, 1, &frame.MaterialSet, 0, nullptr);
	vkCmdPushConstants(cmd, RtLayout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(RtPassConstants), constants);
	if (tiles >= 0) {
		vkCmdDispatchIndirect(cmd, RtTiles.Buffer, VkDeviceSize(tiles) * 16);
	} else {
		vkCmdDispatch(cmd, (SceneColor.Width + 7) / 8, (SceneColor.Height + 7) / 8, 1);
	}
	Barrier_All(cmd);
	Invalidate_Bound_State();
}

void Device::Rt_Debug_Pass(VkCommandBuffer cmd)
{
	RtPassConstants constants;
	if (!Rt_Ensure_Image(RtOutput) || !Rt_Constants(constants)) {
		return;
	}
	Init_Layout(cmd, RtOutput);
	constants.eye[3] = float(RtDebugView);
	Rt_Dispatch(cmd, RtDebugPipeline, &constants, RtOutput, SceneColor, SceneColor);
	Copy_Image(cmd, RtOutput, SceneColor);		// the check replaces the world image
	Barrier_All(cmd);
}

/*
** Temporal accumulation of a ray traced signal before its a-trous filter (rt_accumulate.comp, vk_rt_accumulate.h), only with
** a temporal upscaler (without one the rays' pattern is fixed and nothing flickers): 'signal' (this frame's rays) blended into
** the history, reprojected with the camera and each pixel's object motion (Rt_Dispatch binding 8) -> 'output', which is then copied into the history for the next frame. The history
** is used only if the pass ran last frame on images of this size, with a previous camera and no camera cut since.
** Returns false (nothing written) without a temporal upscaler or with OPENW3D_RT_ACCUMULATE=0 (comparison): the filter then
** reads 'signal' as before.
*/
bool Device::Rt_Accumulate(VkCommandBuffer cmd, VkPipeline pipeline, RtAccumHistory &history, const RtPassConstants &constants,
	GpuImage &signal, GpuImage &output, int tiles)
{
	static const bool off = getenv("OPENW3D_RT_ACCUMULATE") != nullptr && atoi(getenv("OPENW3D_RT_ACCUMULATE")) == 0;
	if (off || !Temporal_Active() || pipeline == VK_NULL_HANDLE) {
		history.Valid = false;
		return false;
	}
	const bool fresh = history.Image.Image == VK_NULL_HANDLE || history.Image.Width != SceneColor.Width || history.Image.Height != SceneColor.Height;
	if (!Rt_Ensure_Image(history.Image)) {
		history.Valid = false;
		return false;
	}
	Init_Layout(cmd, history.Image);
	const bool usable = !fresh && history.Valid && history.Frame + 1 == RtFrameCounter && history.Cuts == RtCameraCuts && HavePreviousCamera;
	RtPassConstants accumulate = constants;
	accumulate.params[0] = usable ? 1.0f : 0.0f;
	accumulate.params[1] = 0.0f;
	accumulate.params[2] = history.Jitter[0];
	accumulate.params[3] = history.Jitter[1];
	Rt_Dispatch(cmd, pipeline, &accumulate, output, signal, history.Image, nullptr, tiles);
	Copy_Image(cmd, output, history.Image);
	Barrier_All(cmd);
	history.Valid = true;
	history.Frame = RtFrameCounter;
	history.Cuts = RtCameraCuts;
	history.Jitter[0] = JitterX;
	history.Jitter[1] = JitterY;
	return true;
}

/*
** Ray traced sun shadows and ambient occlusion:
**   rt_lighting   rays per pixel -> RtMask[0] (shadow darkening, AO factor, distance)
**   rt_accumulate with a temporal upscaler: blended into last frame's mask (RtMaskHistory) -> RtMask[1] (Rt_Accumulate)
**   rt_denoise    depth-aware a-trous passes (steps 1, 2, 4, ...) ping-ponging RtMask[0] / [1]
**   rt_composite  world colour x mask -> RtOutput, copied over the world image
** The rays' noise pattern changes every frame only when a temporal upscaler (TAAU, DLSS, FSR) runs:
** rt_accumulate and its accumulation then average the remaining noise. Without one it stays fixed (no flicker). The same test picks the
** lighting pipeline: one AO ray per pixel with a temporal upscaler, four without (vk_rt_defaults.h Rt_Ao_Samples).
*/
void Device::Rt_Lighting_Passes(VkCommandBuffer cmd)
{
	RtPassConstants constants;
	if (!Rt_Ensure_Image(RtOutput) || !Rt_Ensure_Image(RtMask[0]) || !Rt_Ensure_Image(RtMask[1]) || !Rt_Constants(constants) ||
		!Rt_Ensure_Image(RtReservoir[0]) || !Rt_Ensure_Image(RtReservoir[1])) {
		return;
	}
	Init_Layout(cmd, RtOutput);
	Init_Layout(cmd, RtMask[0]);
	Init_Layout(cmd, RtMask[1]);
	Init_Layout(cmd, RtReservoir[0]);
	Init_Layout(cmd, RtReservoir[1]);
	const bool temporal = Temporal_Active();
	constants.eye[3] = temporal ? float(RtFrameCounter & 1023) : 0.0f;
	// Local light reservoirs: last frame's in (binding 4), this frame's out (binding 5).
	const unsigned previous = RtReservoirIndex;
	RtReservoirIndex ^= 1;
	Rt_Dispatch(cmd, temporal ? RtLightingPipelineTemporal : RtLightingPipeline, &constants, RtMask[0], SceneColor, RtReservoir[previous], &RtReservoir[RtReservoirIndex], RT_TILES_LIGHT);
	Rt_Mark(cmd, "shadows rays", true);
	RtReservoirValid = true;
	int current = 0;
	if (RtShadowDebug == 0) {
		current = Rt_Accumulate(cmd, RtAccumMaskPipeline, RtMaskHistory, constants, RtMask[0], RtMask[1], RT_TILES_LIGHT) ? 1 : 0;
		for (int pass = 0; pass < RtDenoisePasses; ++pass) {
			RtPassConstants denoise = constants;
			denoise.eye[3] = float(1 << pass);
			Rt_Dispatch(cmd, RtDenoisePipeline, &denoise, RtMask[current ^ 1], RtMask[current], RtMask[current], nullptr, RT_TILES_LIGHT);
			current ^= 1;
		}
	}
	Rt_Mark(cmd, "shadows filter", true);
	if (Rt_In_Place() && RtShadowDebug == 0) {
		Rt_Dispatch(cmd, RtCompositeInPlace, &constants, SceneColor, SceneColor, RtMask[current], nullptr, RT_TILES_LIGHT);
		return;
	}
	Rt_Dispatch(cmd, RtCompositePipeline, &constants, RtOutput, SceneColor, RtMask[current]);
	Copy_Image(cmd, RtOutput, SceneColor);
	Barrier_All(cmd);
}

/*
** Ray traced reflections of flagged surfaces (water planes, environment-mapped materials):
**   rt_reflect   one mirror ray per reflective pixel, shaded from the screen where the hit is visible,
**                else from its material (texture x vertex colour) -> RtOutput, copied over the world image.
*/
void Device::Rt_Reflection_Pass(VkCommandBuffer cmd)
{
	RtPassConstants constants;
	if (!Rt_Ensure_Image(RtOutput) || !Rt_Constants(constants)) {
		return;
	}
	Init_Layout(cmd, RtOutput);
	constants.eye[3] = Rt_Wave_Time();	// wave time (s)
	constants.sun[3] = SunValid ? 1.0f : 0.0f;
	constants.params[0] = RtReflectStrength;
	constants.params[1] = WaterOn && RtReflectDebug == 0 ? -1.0f : float(RtReflectDebug);	// -1: water done by the water pass
	memcpy(&constants.params[2], &RtFogColor, 4);		// raw D3DCOLOR bits
	constants.params[3] = RtFogValid ? 1.0f : 0.0f;
	Rt_Dispatch_And_Copy(cmd, RtReflectPipeline, RtReflectTilesPipeline, RtCopyReflectTiles, constants, RT_TILES_REFLECT, RtReflectDebug != 0);
}

/*
** Ray traced indirect lighting of dynamically lit surfaces (characters, vehicles), replacing the
** fixed-function ambient term with light gathered from the scene:
**   rt_gi        cosine rays per pixel -> RtGi[0] (diffuse x radiance - ambient term, demodulated),
**                RtGiTexture (the surface's texture colour)
**   rt_accumulate with a temporal upscaler: blended into last frame's (RtGiHistory) -> RtGi[1] (Rt_Accumulate)
**   rt_denoise   GI mode: depth-aware a-trous passes over RtGi
**   rt_gi_apply  colour + texture x RtGi -> RtOutput, copied over the world image
*/
void Device::Rt_Gi_Passes(VkCommandBuffer cmd)
{
	RtPassConstants constants;
	if (!Rt_Ensure_Image(RtOutput) || !Rt_Ensure_Image(RtGi[0]) || !Rt_Ensure_Image(RtGi[1]) || !Rt_Ensure_Image(RtGiTexture) ||
		!Rt_Constants(constants)) {
		return;
	}
	Init_Layout(cmd, RtOutput);
	Init_Layout(cmd, RtGi[0]);
	Init_Layout(cmd, RtGi[1]);
	Init_Layout(cmd, RtGiTexture);
	constants.eye[3] = Temporal_Active() ? float(RtFrameCounter & 1023) : 0.0f;
	constants.sun[3] = SunValid ? 1.0f : 0.0f;
	constants.params[0] = RtGiStrength;
	constants.params[1] = float(RtGiDebug);
	memcpy(&constants.params[2], &RtGlobalAmbient, 4);		// raw D3DCOLOR bits: radiance of rays that miss (sky)
	Rt_Dispatch(cmd, RtGiPipeline, &constants, RtGi[0], SceneColor, SceneColor, &RtGiTexture, RT_TILES_GI);
	Rt_Mark(cmd, "indirect rays", true);
	int current = RtGiDebug == 0 && Rt_Accumulate(cmd, RtAccumGiPipeline, RtGiHistory, constants, RtGi[0], RtGi[1], RT_TILES_GI) ? 1 : 0;
	for (int pass = 0; pass < RtDenoisePasses; ++pass) {
		RtPassConstants denoise = constants;
		denoise.eye[3] = float(1 << pass);
		Rt_Dispatch(cmd, RtGiTilesPipeline, &denoise, RtGi[current ^ 1], RtGi[current], RtGi[current], nullptr, RT_TILES_GI);
		current ^= 1;
	}
	Rt_Mark(cmd, "indirect filter", true);
	if (Rt_In_Place() && RtGiDebug == 0) {
		Rt_Dispatch(cmd, RtGiApplyInPlace, &constants, SceneColor, SceneColor, RtGi[current], &RtGiTexture, RT_TILES_GI);
		return;
	}
	Rt_Dispatch(cmd, RtGiApplyPipeline, &constants, RtOutput, SceneColor, RtGi[current], &RtGiTexture);
	Copy_Image(cmd, RtOutput, SceneColor);
	Barrier_All(cmd);
}

/*
** Ray traced lighting of the prelit level geometry:
**   rt_relight        per prelit pixel: sun (N.L x visibility), the level's lights (one sampled from the
**                     light grid, with a shadow ray) and one bounce (cosine rays) -> RtRelight[0];
**                     the baked light there (vertex colour) -> RtRelightBaked
**   rt_accumulate     with a temporal upscaler: blended into last frame's (RtRelightHistory) -> RtRelight[1] (Rt_Accumulate)
**   rt_denoise        GI mode over RtRelight
**   rt_relight_apply  colour x mix(1, new / baked, strength) -> RtOutput, copied over the world image
** Relighting off (surface detail only) with an HDR world image: one pass, rt_relight.comp DETAIL_ONLY, scales the
** bumped and rock pixels of the world image in place (no rays, no denoiser, no apply pass, no light images).
*/
void Device::Rt_Relight_Passes(VkCommandBuffer cmd)
{
	RtPassConstants constants;
	if (!Rt_Ensure_Image(RtOutput) || !Rt_Constants(constants)) {
		return;
	}
	Init_Layout(cmd, RtOutput);
	auto light_images = [this, cmd]() {
		if (!Rt_Ensure_Image(RtRelight[0]) || !Rt_Ensure_Image(RtRelight[1]) || !Rt_Ensure_Image(RtRelightBaked)) {
			return false;
		}
		Init_Layout(cmd, RtRelight[0]);
		Init_Layout(cmd, RtRelight[1]);
		Init_Layout(cmd, RtRelightBaked);
		return true;
	};
	if (Rt_Targets_Keep() && !light_images()) {
		return;		// (as before: made also for the surface detail alone)
	}
	constants.eye[3] = Temporal_Active() ? float(RtFrameCounter & 1023) : 0.0f;
	constants.sun[3] = SunValid ? 1.0f : 0.0f;
	GpuImage &relief = Rocks != nullptr && Object_Motion_Attached() ? ObjectMotion : DummyTexture;		// normals of rock (vk_rocks.cpp)
	if (RtRelightStrength <= 0.0f && RtRelightDetailOnly && RtRelightDebug == 0 && Rt_In_Place()) {
		constants.params[0] = 0.0f;
		memcpy(&constants.params[2], &RtGlobalAmbient, 4);
		Rt_Dispatch(cmd, RtRelightDetailInPlace, &constants, SceneColor, SceneColor, relief);
		Rt_Mark(cmd, "relight rays", true);
		return;
	}
	// The light images only from here (Rt_Relight_Light_Images: the same test; the detail pass above needs none).
	if (!light_images()) {
		return;
	}
	Update_Relit_World_Level();		// (the Relit world apply's gain and blend)
	constants.params[0] = RtRelightStrength;
	constants.params[1] = float(RtRelightDebug);
	memcpy(&constants.params[2], &RtGlobalAmbient, 4);		// raw D3DCOLOR bits: radiance of rays that miss (sky)
	constants.params[3] = RtRelightExposure;
	const RtFrameData &frame = RtFrames[FrameIndex];
	const bool stats = frame.Stats.Buffer != VK_NULL_HANDLE && frame.StatsRead.Buffer != VK_NULL_HANDLE;
	if (stats) {
		vkCmdFillBuffer(cmd, frame.Stats.Buffer, 0, VK_WHOLE_SIZE, 0);		// (the barrier after the rays covers it)
	}
	// The rays' own copy: params.w (unused by rt_relight.comp) carries the night tint of the moon and sky in Relit world
	// (vk_relit_world.h Relit_Night_Tint; 0 = none, also with the option off). The filter and apply keep the exposure there.
	RtPassConstants rays = constants;
	// Its flag byte also carries the share of the sun-averted contrast kept at night (Relit_Night_Averted).
	static const char *night_tint_env = getenv("OPENW3D_RELIT_NIGHT_TINT");
	static const char *night_averted_env = getenv("OPENW3D_RELIT_NIGHT_AVERTED");
	const bool relit_night = WeatherValid && Weather.night;
	const uint32_t night_tint = Relit_Pack_Night_Tint(Relit_Night_Tint(RelitRelight.full_colour, relit_night, night_tint_env),
		Relit_Night_Averted(RelitRelight.full_colour, relit_night, night_averted_env));
	memcpy(&rays.params[3], &night_tint, 4);
	Rt_Dispatch(cmd, RtRelightPipeline, &rays, RtRelight[0], SceneColor, relief, &RtRelightBaked);
	Rt_Mark(cmd, "relight rays", true);
	int current = RtRelightStrength > 0.0f && RtRelightDebug == 0 &&
		Rt_Accumulate(cmd, RtAccumRelightPipeline, RtRelightHistory, constants, RtRelight[0], RtRelight[1], -1) ? 1 : 0;
	for (int pass = 0; pass < (RtRelightStrength > 0.0f ? RtDenoisePasses : 0); ++pass) {
		RtPassConstants denoise = constants;
		denoise.eye[3] = float(1 << pass);
		Rt_Dispatch(cmd, RtGiDenoisePipeline, &denoise, RtRelight[current ^ 1], RtRelight[current], RtRelight[current]);
		current ^= 1;
	}
	Rt_Mark(cmd, "relight filter", true);
	// The apply has no use for the sun: in Relit world it carries the level's gain and blend (rt_relight_apply.comp). Its
	// share is 0 while the pipelines were made for Relit world but the option is off (the detail still comes packed).
	RtPassConstants apply = constants;
	apply.sun[0] = RelitRelight.gain;
	apply.sun[1] = RelitRelight.full_colour ? RelitRelight.blend : 0.0f;
	apply.sun[2] = RelitPacked ? 1.0f : 0.0f;
	apply.sun[3] = RelitRelight.full_colour ? float(RelitDebug) : 0.0f;
	static const char *const lightmap_fill = getenv("OPENW3D_RELIT_LIGHTMAP_FILL");
	apply.params[2] = Relit_Lightmap_Fill_Cap(RelitRelight.full_colour, relit_night, lightmap_fill);
	if (Rt_In_Place() && RtRelightDebug == 0) {
		Rt_Dispatch(cmd, RtRelightApplyInPlace, &apply, SceneColor, SceneColor, RtRelight[current], &RtRelightBaked);
	} else {
		Rt_Dispatch(cmd, RtRelightApplyPipeline, &apply, RtOutput, SceneColor, RtRelight[current], &RtRelightBaked);
		Copy_Image(cmd, RtOutput, SceneColor);
		Barrier_All(cmd);
	}
	if (stats) {
		const VkBufferCopy copy = { 0, 0, 64 };
		vkCmdCopyBuffer(cmd, frame.Stats.Buffer, frame.StatsRead.Buffer, 1, &copy);
		VkMemoryBarrier barrier = { VK_STRUCTURE_TYPE_MEMORY_BARRIER };
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &barrier, 0, nullptr, 0, nullptr);
	}
}

} // namespace vkrhi
