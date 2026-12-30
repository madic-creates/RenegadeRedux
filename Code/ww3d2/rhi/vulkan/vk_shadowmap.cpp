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
** Sun shadow maps for GPUs without ray tracing (RhiEnhancement::SHADOW_MAPS, --shadow-maps, default on; OPENW3D_SHADOW_MAPS=0/1
** overrides it). RT sun shadows win where they run (Shadow_Maps_Active).
**
** The engine draws immediately, so there is no scene to render a shadow map from before the world. Instead every opaque,
** depth-writing world draw is remembered as a caster (its vertices and indices are already in this frame's ring) and when
** the world pass ends (Shadow_End_World, before the RT passes) the casters are drawn into a D16 2D array: three cascades
** (vk_shadowmap.h) of static casters (layers 0..2) and of dynamic casters (characters, vehicles, doors; layers 3..5).
** The next frame's world draws sample it in ffp.frag (shadow_map.glsl, specialization constant SHADOW_MAPS), one frame late:
** the matrices take this frame's camera space to last frame's map, so only the casters lag by a frame, not the view.
**
** Receivers, as the RT sun shadows: prelit level geometry already has the static shadows in its bake, so it only gets
** shadows of dynamic casters where no static caster blocks the sun (strength RT_SHADOW_STRENGTH, less at night: Shadow_Prelit_Strength); dynamically lit surfaces
** with the sun among their lights lose the sun's share of their light. Both keep RT_SHADOW_FLOOR.
** Overrides: OPENW3D_SHADOW_MAP_SIZE (texels per side), OPENW3D_SHADOW_NIGHT_SHARE (Shadow_Prelit_Strength), OPENW3D_SHADOW_DEBUG=1 (logs casters per frame once a second).
*/

#include "vk_device.h"
#include "vk_rt_instance.h"
#include "vk_shadowmap.h"

#include "shadow_vert.h"
#include "shadow_frag.h"

#include <cmath>
#include <cstdlib>
#include <cstring>

namespace vkrhi {

bool Rt_Invert(const D3DMATRIX &in, D3DMATRIX &out);	// vk_upscale.cpp
bool Fvf_Texcoord_Offset(DWORD fvf, DWORD set, uint32_t &offset);	// vk_raytrace.cpp

namespace {

constexpr int SHADOW_ROOF_LAYER = 2 * SHADOW_CASCADES;
constexpr int SHADOW_LAYERS = 2 * SHADOW_CASCADES + 1;	// static casters 0..2, dynamic 3..5, top-down static (roofs) 6
constexpr float SHADOW_ROOF_REACH = 200.0f;		// metres above the camera that still count as a roof
constexpr VkFormat SHADOW_FORMAT = VK_FORMAT_D16_UNORM;
// Rasterizer bias of the casters (D16 units, slope factor) plus the receivers' normal offset (1.5 texels, shadow_map.glsl)
// against acne on surfaces lit at a grazing angle.
constexpr float SHADOW_BIAS_CONSTANT = 2.0f;
constexpr float SHADOW_BIAS_SLOPE = 2.0f;
constexpr float SHADOW_NORMAL_OFFSET_TEXELS = 1.5f;
// Kept static casters: a memory cap for their buffers. They stay for the keep window after their last draw, in seconds as
// the RT scene's (Keep_Expired, vk_rt_residency.h).
constexpr uint64_t SHADOW_STATIC_BYTES_MAX = 256ull * 1024 * 1024;
constexpr int SHADOW_MOVING_RUN = 8;		// new placements on this many frames in a row: it moves

// ffp.frag's ShadowState (std140).
struct ShadowStateData
{
	D3DMATRIX matrix[3];
	D3DMATRIX roof;			// camera space -> the top-down layer
	float splits[4];
	float params[4];		// strength, floor, 1 / size, roof margin in the top-down layer's depth units
	float offsets[4];
};
static_assert(sizeof(ShadowStateData) == 64 * 4 + 16 * 3, "ShadowState layout");

struct ShadowPush
{
	D3DMATRIX world_light;
	float alpha[4];
};
static_assert(sizeof(ShadowPush) == 80, "shadow push constants");

D3DMATRIX Multiply4(const D3DMATRIX &a, const D3DMATRIX &b)
{
	D3DMATRIX r;
	for (int i = 0; i < 4; ++i) {
		for (int j = 0; j < 4; ++j) {
			r.m[i][j] = a.m[i][0] * b.m[0][j] + a.m[i][1] * b.m[1][j] + a.m[i][2] * b.m[2][j] + a.m[i][3] * b.m[3][j];
		}
	}
	return r;
}

float Luma(const D3DCOLORVALUE &c)
{
	return 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
}

// Shadow_Prelit_Strength of this frame: night from the level's weather, the shares overridable by OPENW3D_SHADOW_NIGHT_SHARE
// and OPENW3D_SHADOW_DAY_SHARE (Device::ShadowDayShare).
float Prelit_Strength(bool night, float day_share)
{
	static const float share = getenv("OPENW3D_SHADOW_NIGHT_SHARE") != nullptr ? float(atof(getenv("OPENW3D_SHADOW_NIGHT_SHARE"))) : SHADOW_NIGHT_PRELIT_SHARE;
	return Shadow_Prelit_Strength(night, share, day_share);
}

} // namespace

void Device::Read_Shadow_Map_Option(void)
{
	ShadowMapsOption = Rhi_Get_Enhancement(RhiEnhancement::SHADOW_MAPS);
	if (const char *env = getenv("OPENW3D_SHADOW_MAPS")) {
		ShadowMapsOption = atoi(env) != 0;
	}
	ShadowDayShare = SHADOW_DAY_PRELIT_SHARE;
	if (const char *env = getenv("OPENW3D_SHADOW_DAY_SHARE")) {
		ShadowDayShare = std::min(std::max(float(atof(env)), 0.0f), 1.0f);
	}
}

bool Device::Create_Shadow_Resources(void)
{
	Read_Shadow_Map_Option();
	ShadowMapsActive = Shadow_Maps_Active(ShadowMapsOption, RtEnabled && RtShadowMode != 0);
	ShadowMapValid = false;

	VkFormatProperties format_props = {};
	vkGetPhysicalDeviceFormatProperties(Ctx->Physical, SHADOW_FORMAT, &format_props);
	ShadowLinearFilter = (format_props.optimalTilingFeatures & VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT) != 0;

	VkSamplerCreateInfo sampler = { VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO };
	sampler.magFilter = sampler.minFilter = ShadowLinearFilter ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
	sampler.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
	sampler.addressModeU = sampler.addressModeV = sampler.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
	sampler.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;		// outside the map: depth 1, lit
	sampler.compareEnable = VK_TRUE;
	sampler.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;				// lit where the receiver is not behind the caster
	sampler.maxLod = 0.0f;
	if (vkCreateSampler(Dev, &sampler, nullptr, &ShadowSampler) != VK_SUCCESS) {
		return false;
	}

	// The descriptors of ffp.frag need a valid array image even while the pass is off: a 1 x 1 dummy then.
	if (!Shadow_Ensure_Map(1)) {
		return false;
	}

	VkDescriptorSetLayoutBinding binding = { 0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr };
	VkDescriptorSetLayoutCreateInfo set_info = { VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO };
	set_info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
	set_info.bindingCount = 1;
	set_info.pBindings = &binding;
	VkPushConstantRange push = { VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(ShadowPush) };
	VkPipelineLayoutCreateInfo layout_info = { VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO };
	layout_info.setLayoutCount = 1;
	layout_info.pSetLayouts = &ShadowSetLayout;
	layout_info.pushConstantRangeCount = 1;
	layout_info.pPushConstantRanges = &push;
	VkShaderModuleCreateInfo vert = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(shadow_vert_spv), shadow_vert_spv };
	VkShaderModuleCreateInfo frag = { VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, nullptr, 0, sizeof(shadow_frag_spv), shadow_frag_spv };
	if (vkCreateDescriptorSetLayout(Dev, &set_info, nullptr, &ShadowSetLayout) != VK_SUCCESS ||
		vkCreatePipelineLayout(Dev, &layout_info, nullptr, &ShadowLayout) != VK_SUCCESS ||
		vkCreateShaderModule(Dev, &vert, nullptr, &ShadowVertexShader) != VK_SUCCESS ||
		vkCreateShaderModule(Dev, &frag, nullptr, &ShadowFragmentShader) != VK_SUCCESS) {
		Log("Sun shadow maps: pipeline layout or shaders failed; off%c", 10);
		ShadowMapsActive = false;
		return true;
	}
	if (!ShadowMapsOption) {
		Log("Sun shadow maps: off%c", 10);
	} else if (!ShadowMapsActive) {
		Log("Sun shadow maps: off (ray traced sun shadows run)%c", 10);
	} else {
		Log("Sun shadow maps: on (%d cascades over %.0f m, %s filtering, day share %.2f)%c", SHADOW_CASCADES, SHADOW_DISTANCE, ShadowLinearFilter ? "linear" : "nearest", ShadowDayShare, 10);
	}
	return true;
}

void Device::Destroy_Shadow_Resources(void)
{
	for (auto &entry : ShadowPipelines) {
		vkDestroyPipeline(Dev, entry.second, nullptr);
	}
	ShadowPipelines.clear();
	for (VkImageView view : ShadowLayerViews) {
		vkDestroyImageView(Dev, view, nullptr);
	}
	ShadowLayerViews.clear();
	if (ShadowMap.View) vkDestroyImageView(Dev, ShadowMap.View, nullptr);
	if (ShadowMap.Image) Destroy_Vma_Image(ShadowMap.Image, ShadowMap.Allocation);
	ShadowMap = GpuImage();
	ShadowMapSize = 0;
	if (ShadowVertexShader) vkDestroyShaderModule(Dev, ShadowVertexShader, nullptr);
	if (ShadowFragmentShader) vkDestroyShaderModule(Dev, ShadowFragmentShader, nullptr);
	if (ShadowLayout) vkDestroyPipelineLayout(Dev, ShadowLayout, nullptr);
	if (ShadowSetLayout) vkDestroyDescriptorSetLayout(Dev, ShadowSetLayout, nullptr);
	if (ShadowSampler) vkDestroySampler(Dev, ShadowSampler, nullptr);
	ShadowVertexShader = ShadowFragmentShader = VK_NULL_HANDLE;
	ShadowLayout = VK_NULL_HANDLE;
	ShadowSetLayout = VK_NULL_HANDLE;
	ShadowSampler = VK_NULL_HANDLE;
	ShadowCasters.clear();
	Shadow_Clear_Static(false);		// the device is idle here
	ShadowMapValid = false;
	ShadowMapsActive = false;
}

void Device::Shadow_Clear_Static(bool deferred)
{
	for (auto &entry : ShadowGeometries) {
		if (deferred) {
			std::lock_guard<std::mutex> lock(DeferredMutex);
			Frames[FrameIndex].DeferredBuffers.emplace_back(entry.second.Buffer, entry.second.Allocation);
		} else {
			vmaDestroyBuffer(Allocator, entry.second.Buffer, entry.second.Allocation);
		}
	}
	ShadowGeometries.clear();
	ShadowInstances.clear();
	ShadowGeometryBytes = 0;
	TreeShadows.clear();		// kept tree crowns (vk_trees.cpp Tree_Shadow_Casters)
	std::lock_guard<std::mutex> lock(DeferredMutex);
	ShadowDeadViews.clear();
}

// An opaque static caster: its geometry (once, by content, Geometry_Key) and its placement are kept and drawn every frame
// until the keep window (Keep_Expired) passes without it. Returns false when it could not be kept (then it is drawn from the ring).
bool Device::Shadow_Keep_Static(size_t vertex_begin, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count)
{
	if (Stream == nullptr || Indices == nullptr || num_vertices == 0 || index_count == 0) {
		return false;
	}
	const UINT index_size = Indices->Desc.Format == D3DFMT_INDEX32 ? 4 : 2;
	if (vertex_begin + size_t(num_vertices) * StreamStride > Stream->Storage.Data.size() ||
		size_t(start_index + index_count) * index_size > Indices->Storage.Data.size()) {
		return false;
	}
	const uint64_t geometry_key = Geometry_Key(vertex_begin, num_vertices, min_index, start_index, index_count) ^ (uint64_t(index_size) << 60);
	auto geometry = ShadowGeometries.find(geometry_key);
	if (geometry == ShadowGeometries.end()) {
		if (ShadowGeometryBytes > SHADOW_STATIC_BYTES_MAX) {
			return false;
		}
		ShadowGeometry g;
		const VkDeviceSize position_bytes = VkDeviceSize(num_vertices) * 12;
		g.IndexOffset = (position_bytes + 15) & ~VkDeviceSize(15);
		const VkDeviceSize index_bytes = VkDeviceSize(index_count) * index_size;
		VkBufferCreateInfo buffer_info = { VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
		buffer_info.size = g.IndexOffset + index_bytes;
		buffer_info.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT;
		VmaAllocationCreateInfo alloc = {};
		alloc.usage = VMA_MEMORY_USAGE_AUTO;
		alloc.flags = VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo info;
		if (vmaCreateBuffer(Allocator, &buffer_info, &alloc, &g.Buffer, &g.Allocation, &info) != VK_SUCCESS) {
			return false;
		}
		uint8_t *dst = static_cast<uint8_t *>(info.pMappedData);
		const uint8_t *src = Stream->Storage.Data.data() + vertex_begin;
		for (int k = 0; k < 3; ++k) {
			g.Lo[k] = 1e30f;
			g.Hi[k] = -1e30f;
		}
		for (UINT v = 0; v < num_vertices; ++v) {
			float p[3];
			memcpy(p, src + size_t(v) * StreamStride, 12);
			for (int k = 0; k < 3; ++k) {
				if (!std::isfinite(p[k]) || std::fabs(p[k]) > 1e7f) {
					p[k] = 0.0f;
				}
				g.Lo[k] = std::min(g.Lo[k], p[k]);
				g.Hi[k] = std::max(g.Hi[k], p[k]);
			}
			memcpy(dst + size_t(v) * 12, p, 12);
		}
		memcpy(dst + g.IndexOffset, Indices->Storage.Data.data() + size_t(start_index) * index_size, index_bytes);
		vmaFlushAllocation(Allocator, g.Allocation, 0, VK_WHOLE_SIZE);
		g.IndexCount = index_count;
		g.VertexBase = -int32_t(min_index);
		g.IndexType = index_size == 4 ? VK_INDEX_TYPE_UINT32 : VK_INDEX_TYPE_UINT16;
		ShadowGeometryBytes += buffer_info.size;
		geometry = ShadowGeometries.emplace(geometry_key, g).first;
	}
	geometry->second.LastFrame = FrameNumber;
	geometry->second.LastSeconds = RtFrameSeconds;

	const D3DMATRIX &w = Transforms[D3DTS_WORLD];
	uint64_t instance_key = geometry_key;
	for (int i = 0; i < 16; ++i) {
		uint32_t bits;
		memcpy(&bits, &(&w._11)[i], 4);
		instance_key = (instance_key ^ (bits + 0x9E3779B97F4A7C15ull + (instance_key << 6) + (instance_key >> 2))) * 0xFF51AFD7ED558CCDull;
	}
	ShadowGeometry &g = geometry->second;
	if (g.Moving) {
		return false;
	}
	auto found = ShadowInstances.find(instance_key);
	if (found == ShadowInstances.end()) {
		// A new placement on many frames in a row: the thing moves, and kept copies would leave a trail of shadows.
		g.NewPlaceRun = g.LastNewPlace + 1 == FrameNumber ? g.NewPlaceRun + 1 : (g.LastNewPlace == FrameNumber ? g.NewPlaceRun : 1);
		g.LastNewPlace = FrameNumber;
		if (g.NewPlaceRun >= SHADOW_MOVING_RUN) {
			g.Moving = true;
			return false;
		}
	}
	ShadowInstance &instance = ShadowInstances[instance_key];
	if (instance.Geometry != geometry_key) {
		instance.Geometry = geometry_key;
		instance.World = w;
		const float c[3] = { 0.5f * (g.Lo[0] + g.Hi[0]), 0.5f * (g.Lo[1] + g.Hi[1]), 0.5f * (g.Lo[2] + g.Hi[2]) };
		const float half[3] = { 0.5f * (g.Hi[0] - g.Lo[0]), 0.5f * (g.Hi[1] - g.Lo[1]), 0.5f * (g.Hi[2] - g.Lo[2]) };
		float scale = 0.0f;
		for (int r = 0; r < 3; ++r) {
			scale = std::max(scale, std::sqrt(w.m[r][0] * w.m[r][0] + w.m[r][1] * w.m[r][1] + w.m[r][2] * w.m[r][2]));
			instance.Centre[r] = c[0] * w.m[0][r] + c[1] * w.m[1][r] + c[2] * w.m[2][r] + w.m[3][r];
		}
		instance.Radius = scale * std::sqrt(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
	}
	instance.LastFrame = FrameNumber;
	instance.LastSeconds = RtFrameSeconds;
	return true;
}

// (Re)creates the map at size x size per layer; the old one is freed once the GPU is done with it.
bool Device::Shadow_Ensure_Map(int size)
{
	if (ShadowMapSize == size && ShadowMap.Image != VK_NULL_HANDLE) {
		return true;
	}
	if (ShadowMap.Image != VK_NULL_HANDLE) {
		std::lock_guard<std::mutex> lock(DeferredMutex);
		Frames[FrameIndex].DeferredImages.push_back(ShadowMap);
		for (VkImageView view : ShadowLayerViews) {
			GpuImage view_only;
			view_only.View = view;
			Frames[FrameIndex].DeferredImages.push_back(view_only);
		}
	}
	ShadowMap = GpuImage();
	ShadowLayerViews.clear();
	ShadowMapSize = 0;
	ShadowMapValid = false;

	VkImageCreateInfo info = { VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO };
	info.imageType = VK_IMAGE_TYPE_2D;
	info.format = SHADOW_FORMAT;
	info.extent = { unsigned(size), unsigned(size), 1 };
	info.mipLevels = 1;
	info.arrayLayers = SHADOW_LAYERS;
	info.samples = VK_SAMPLE_COUNT_1_BIT;
	info.tiling = VK_IMAGE_TILING_OPTIMAL;
	info.usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
	info.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	VmaAllocationCreateInfo alloc = {};
	alloc.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
	if (vmaCreateImage(Allocator, &info, &alloc, &ShadowMap.Image, &ShadowMap.Allocation, nullptr) != VK_SUCCESS) {
		Log("Sun shadow maps: %d x %d x %d map could not be allocated%c", size, size, SHADOW_LAYERS, 10);
		ShadowMap = GpuImage();
		return false;
	}
	++LiveImages;		// (freed through Destroy_Vma_Image, deferred or in Destroy_Shadow_Resources)
	ShadowMap.Format = SHADOW_FORMAT;
	ShadowMap.Width = ShadowMap.Height = unsigned(size);
	ShadowMap.Levels = 1;
	ShadowMap.Aspect = VK_IMAGE_ASPECT_DEPTH_BIT;
	ShadowMap.Initialized = false;
	VkImageViewCreateInfo view = { VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO };
	view.image = ShadowMap.Image;
	view.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
	view.format = SHADOW_FORMAT;
	view.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, uint32_t(SHADOW_LAYERS) };
	vkCreateImageView(Dev, &view, nullptr, &ShadowMap.View);
	view.viewType = VK_IMAGE_VIEW_TYPE_2D;
	for (int layer = 0; layer < SHADOW_LAYERS; ++layer) {
		view.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, uint32_t(layer), 1 };
		VkImageView layer_view = VK_NULL_HANDLE;
		vkCreateImageView(Dev, &view, nullptr, &layer_view);
		ShadowLayerViews.push_back(layer_view);
	}
	ShadowMapSize = size;
	// Out of UNDEFINED right away, on the open frame's main buffer (no rendering is open at any caller): draws before
	// the next world pass (menus, the options screen after a live toggle) already name it in their descriptors.
	Shadow_Init_Layout(Frames[FrameIndex].Main);
	if (size > 1) {
		Log("Sun shadow maps: %d x %d per cascade (%.0f MB)%c", size, size, double(size) * size * 2.0 * SHADOW_LAYERS / (1024.0 * 1024.0), 10);
	}
	return true;
}

VkPipeline Device::Shadow_Pipeline(uint32_t stride, uint32_t uv_offset)
{
	const std::vector<uint32_t> params = { stride, uv_offset };
	const uint64_t key = uint64_t(stride) | (uint64_t(uv_offset) << 32);
	const auto found = ShadowPipelines.find(key);
	if (found != ShadowPipelines.end()) {
		return found->second;
	}
	VkPipeline pipeline = VK_NULL_HANDLE;
	Await_Prebuild({ "shadow", params });
	if (Build_Shadow_Pipeline(params, PipelineCache, true, &pipeline) != VK_SUCCESS) {
		Log("Sun shadow maps: caster pipeline failed (stride %u, uv %u)%c", stride, uv_offset, 10);
		pipeline = VK_NULL_HANDLE;
	} else {
		Note_Manifest_Entry({ "shadow", params });
	}
	ShadowPipelines.emplace(key, pipeline);
	return pipeline;
}

// Builds the pipeline from what Shadow_Pipeline captured (also a manifest entry, on a prebuild worker).
VkResult Device::Build_Shadow_Pipeline(const std::vector<uint32_t> &params, VkPipelineCache cache, bool timed, VkPipeline *pipeline)
{
	const VkPipelineLayout layout = ShadowLayout;
	if (params.size() != 2 || layout == VK_NULL_HANDLE) {
		*pipeline = VK_NULL_HANDLE;
		return VK_ERROR_INITIALIZATION_FAILED;
	}
	const uint32_t stride = params[0], uv_offset = params[1];
	const VkVertexInputBindingDescription bindings[2] = {
		{ 0, stride, VK_VERTEX_INPUT_RATE_VERTEX },
		{ 1, 0, VK_VERTEX_INPUT_RATE_VERTEX },		// DefaultAttributes: a constant uv for opaque casters
	};
	const VkVertexInputAttributeDescription attributes[2] = {
		{ 0, 0, VK_FORMAT_R32G32B32_SFLOAT, 0 },
		uv_offset != 0 ? VkVertexInputAttributeDescription{ 1, 0, VK_FORMAT_R32G32_SFLOAT, uv_offset } :
			VkVertexInputAttributeDescription{ 1, 1, VK_FORMAT_R32G32_SFLOAT, 0 },
	};
	VkPipelineVertexInputStateCreateInfo vertex_input = { VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
	vertex_input.vertexBindingDescriptionCount = 2;
	vertex_input.pVertexBindingDescriptions = bindings;
	vertex_input.vertexAttributeDescriptionCount = 2;
	vertex_input.pVertexAttributeDescriptions = attributes;
	VkPipelineInputAssemblyStateCreateInfo input_assembly = { VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO };
	input_assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
	VkPipelineViewportStateCreateInfo viewport = { VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO };
	viewport.viewportCount = 1;
	viewport.scissorCount = 1;
	VkPipelineRasterizationStateCreateInfo raster = { VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO };
	raster.polygonMode = VK_POLYGON_MODE_FILL;
	raster.cullMode = VK_CULL_MODE_NONE;		// thin walls and both winding conventions cast alike
	raster.depthBiasEnable = VK_TRUE;
	raster.lineWidth = 1.0f;
	VkPipelineMultisampleStateCreateInfo multisample = { VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO };
	multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	VkPipelineDepthStencilStateCreateInfo depth = { VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO };
	depth.depthTestEnable = VK_TRUE;
	depth.depthWriteEnable = VK_TRUE;
	depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
	VkPipelineColorBlendStateCreateInfo blend = { VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO };
	const VkDynamicState dynamic_states[] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_DEPTH_BIAS };
	VkPipelineDynamicStateCreateInfo dynamic = { VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO };
	dynamic.dynamicStateCount = 3;
	dynamic.pDynamicStates = dynamic_states;
	VkPipelineShaderStageCreateInfo stages[2] = {
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, ShadowVertexShader, "main", nullptr },
		{ VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, ShadowFragmentShader, "main", nullptr },
	};
	VkPipelineRenderingCreateInfo rendering = { VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO };
	rendering.depthAttachmentFormat = SHADOW_FORMAT;
	VkGraphicsPipelineCreateInfo info = { VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO };
	info.pNext = &rendering;
	info.stageCount = uv_offset != 0 ? 2 : 1;		// opaque casters: depth only
	info.pStages = stages;
	info.pVertexInputState = &vertex_input;
	info.pInputAssemblyState = &input_assembly;
	info.pViewportState = &viewport;
	info.pRasterizationState = &raster;
	info.pMultisampleState = &multisample;
	info.pDepthStencilState = &depth;
	info.pColorBlendState = &blend;
	info.pDynamicState = &dynamic;
	info.layout = layout;
	const VkResult result = Create_Graphics_Pipeline("shadow", info, cache, pipeline, timed);
	return result;
}

/*
** Called by DrawIndexedPrimitive after the draw's vertices and indices are in the ring: keeps the draws that cast. The same
** surfaces as the RT scene: opaque, depth-writing, transformed triangle lists of the world camera (the first-person weapon
** too, unless view model shadows are on: it receives the map then and must not shade itself); shadow-only objects too. Alpha-tested ones keep their alpha test (shadow.frag).
*/
void Device::Shadow_Record_Caster(VkDeviceSize vertex_offset, uint32_t first_index, uint32_t index_count, int32_t vertex_base, VkIndexType index_type,
	size_t vertex_begin, UINT num_vertices, UINT min_index, UINT start_index)
{
	if (!ShadowMapsActive || !World_Redirect() || !HaveWorldCamera || DepthStencil == nullptr || StreamStride < 12 ||
		(FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW || RenderStates[D3DRS_ZWRITEENABLE] == 0 || RenderStates[D3DRS_ALPHABLENDENABLE] != 0 ||
		(TraceMode != RhiTraceMode::SHADOW_ONLY && (RenderStates[D3DRS_COLORWRITEENABLE] & 0xF) == 0) ||
		memcmp(&Transforms[D3DTS_VIEW], &WorldView, sizeof(D3DMATRIX)) != 0 ||
		!Shadow_Map_Casts(TraceMode == RhiTraceMode::VIEW_MODEL, ViewModelShadowsOn)) {
		return;
	}
	ShadowCaster caster = {};
	caster.VertexOffset = vertex_offset;
	caster.FirstIndex = first_index;
	caster.IndexCount = index_count;
	caster.VertexBase = vertex_base;
	caster.Stride = StreamStride;
	caster.IndexType = index_type;
	// Units (characters, vehicles, doors) are dynamic casters; level geometry lit at run time is static, as in the RT scene
	// (vk_rt_instance.h Rt_Instance_Class).
	const bool transient = Stream != nullptr && (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0;
	caster.Dynamic = transient || (DrawLighting == RhiDrawLighting::DYNAMIC && !DrawLevel);
	caster.World = Transforms[D3DTS_WORLD];
	if (!caster.Dynamic && RenderStates[D3DRS_ALPHATESTENABLE] == 0 &&
		Shadow_Keep_Static(vertex_begin, num_vertices, min_index, start_index, index_count)) {
		return;		// kept with its own buffers (drawn every frame for a while)
	}
	if (RenderStates[D3DRS_ALPHATESTENABLE] != 0) {
		Texture *texture = static_cast<Texture *>(Textures[0]);
		GpuImage *image = texture != nullptr && Textures[0]->GetType() == D3DRTYPE_TEXTURE ? texture->Get_Gpu_Image() : nullptr;
		const DWORD tci = StageStates[0][D3DTSS_TEXCOORDINDEX];
		uint32_t uv_offset = 0;
		if (image == nullptr || image->View == VK_NULL_HANDLE || (tci >> 16) != 0 || StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] != 0 ||
			!Fvf_Texcoord_Offset(FVF, tci & 0xFFFF, uv_offset) || uv_offset + 8 > StreamStride) {
			return;		// generated or transformed coordinates: left out, as in the RT scene
		}
		caster.UvOffset = uv_offset;
		caster.Texture = image->View;
		caster.Sampler = Get_Sampler(0);
		caster.AlphaRef = float(RenderStates[D3DRS_ALPHAREF] & 0xFF) / 255.0f;
	}
	ShadowCasters.push_back(caster);
}

// ps_flags.w bits of a world draw that receives sun shadows (vk_shadowmap.h); 0 when it does not.
int Device::Shadow_Receiver_Flags(bool other_camera, bool special, bool relit_pass)
{
	if (!ShadowMapsActive || !ShadowMapValid || ShadowStateFrame != FrameNumber || other_camera || special || !World_Redirect() ||
		(FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW || memcmp(&Transforms[D3DTS_VIEW], &ShadowStateView, sizeof(D3DMATRIX)) != 0) {
		return 0;
	}
	// Opaque surfaces, and blended layers over them (terrain blends, decals on the level) that cover rather than multiply.
	const bool opaque = RenderStates[D3DRS_ALPHABLENDENABLE] == 0 && RenderStates[D3DRS_ZWRITEENABLE] != 0;
	// (and the lightmap pass of PrelitMode 1 that the probe path turns into the new light: it brings the sun and its shadows)
	if (relit_pass) {
		return SHADOW_RECEIVE_PRELIT;
	}
	const bool layer = SurfaceLayerDraw && RenderStates[D3DRS_SRCBLEND] == D3DBLEND_SRCALPHA && RenderStates[D3DRS_DESTBLEND] == D3DBLEND_INVSRCALPHA;
	if (!opaque && !layer) {
		return 0;
	}
	if (RenderStates[D3DRS_LIGHTING] == 0) {
		return DrawLighting != RhiDrawLighting::DYNAMIC ? SHADOW_RECEIVE_PRELIT : 0;
	}
	// Relit world: a lit level mesh whose colour is the vertex colour alone is a vertex bake (Relit_Lit_Vertex_Bake), and
	// without RT a lightmapped one (PrelitMode 2) a lightmap bake: prelit receivers like the unlit ones, so the probes relight them.
	const bool has_color = (FVF & D3DFVF_DIFFUSE) != 0;
	if (Relit_Lit_Draw_Is_Prelit_Receiver(Relit_Lit_Vertex_Bake(has_color), Rt_Bake_Source(has_color).kind, RelitProbePath && RelitProbeCount != 0)) {
		return SHADOW_RECEIVE_PRELIT;
	}
	int slot = 0;
	float ratio = 0.0f;
	if (Draw_Sun_Light(&slot, &ratio) < 0 || slot >= 4) {
		return 0;		// no sun on it (indoors): nothing to take away
	}
	return SHADOW_RECEIVE_LIT | (slot << SHADOW_SUN_SLOT_SHIFT) | (Shadow_Encode_Ratio(ratio) << SHADOW_RATIO_SHIFT);
}

// ffp.frag's bindings 5 (map) and 6 (state). This frame's state is written once, at the first draw that needs it.
void Device::Shadow_Descriptors(VkDeviceSize constants_offset, VkDescriptorImageInfo &map, VkDescriptorBufferInfo &state)
{
	map = { ShadowSampler, ShadowMap.View, VK_IMAGE_LAYOUT_GENERAL };
	if (ShadowStateFrame == FrameNumber) {
		state = { Frames[FrameIndex].Ring, ShadowStateOffset, sizeof(ShadowStateData) };
	} else {
		state = { Frames[FrameIndex].Ring, constants_offset, sizeof(ShadowStateData) };	// not read (no receiver flags)
	}
}

// Before a world draw allocates its ring space: this frame's ShadowState (camera space of the world camera -> the map).
void Device::Shadow_Prepare_State(void)
{
	if (!ShadowMapsActive || !ShadowMapValid || !HaveWorldCamera || !World_Redirect()) {
		return;
	}
	if (ShadowStateFrame == FrameNumber && memcmp(&ShadowStateView, &WorldView, sizeof(D3DMATRIX)) == 0) {
		return;
	}
	D3DMATRIX inverse_view;
	if (!Rt_Invert(WorldView, inverse_view)) {
		return;
	}
	VkDeviceSize offset = 0;
	uint8_t *ptr = Allocate_Ring(sizeof(ShadowStateData), UniformAlignment, offset);
	if (ptr == nullptr) {
		return;
	}
	ShadowStateData data = {};
	for (int c = 0; c < SHADOW_CASCADES; ++c) {
		data.matrix[c] = Multiply4(inverse_view, ShadowLight[c]);
		data.roof = Multiply4(inverse_view, ShadowRoof);
		data.splits[c] = ShadowSplits[c];
		data.offsets[c] = ShadowOffsets[c];
	}
	data.splits[3] = ShadowSplits[SHADOW_CASCADES - 1] * (1.0f - SHADOW_FADE);
	data.params[0] = Prelit_Strength(WeatherValid && Weather.night, ShadowDayShare);
	data.params[1] = RT_SHADOW_FLOOR;
	data.params[2] = 1.0f / float(std::max(ShadowMapSize, 1));
	data.params[3] = SHADOW_ROOF_MARGIN / (2.0f * SHADOW_DISTANCE + SHADOW_ROOF_REACH);
	memcpy(ptr, &data, sizeof(data));
	ShadowStateOffset = offset;
	ShadowStateFrame = FrameNumber;
	ShadowStateView = WorldView;
}

// Grass and scatter (vk_grass.cpp, vk_scatter.cpp): bindings 3 (map) and 4 (state) of the grass layout. receives: they
// sample the map this frame (Shadow_Clutter_Receives); otherwise the state names a zeroed block that is not read. False
// when the ring is full.
bool Device::Shadow_Clutter_Descriptors(VkDescriptorImageInfo &map, VkDescriptorBufferInfo &state, bool &receives)
{
	Shadow_Prepare_State();
	const bool ready = ShadowStateFrame == FrameNumber && memcmp(&ShadowStateView, &WorldView, sizeof(D3DMATRIX)) == 0;
	receives = Shadow_Clutter_Receives(ShadowMapsActive, ShadowMapValid, ready) && ShadowMap.View != VK_NULL_HANDLE;
	map = { ShadowSampler, ShadowMap.View, VK_IMAGE_LAYOUT_GENERAL };
	if (ready) {
		state = { Frames[FrameIndex].Ring, ShadowStateOffset, sizeof(ShadowStateData) };
		return true;
	}
	VkDeviceSize offset = 0;
	uint8_t *ptr = Allocate_Ring(sizeof(ShadowStateData), UniformAlignment, offset);
	if (ptr == nullptr) {
		receives = false;
		return false;
	}
	memset(ptr, 0, sizeof(ShadowStateData));
	state = { Frames[FrameIndex].Ring, offset, sizeof(ShadowStateData) };
	return true;
}

// Contact shadows (vk_contact_shadows.cpp), after Shadow_End_World: the map now holds this frame's casters and ShadowLight
// its cascades, so a ShadowState of its own is written (the cached one, Shadow_Prepare_State, describes last frame's map for
// the draws of this frame and stays as it is). True when the map is valid; otherwise a zeroed state that is not read.
bool Device::Shadow_Post_World_Descriptors(VkDescriptorImageInfo &map, VkDescriptorBufferInfo &state)
{
	map = { ShadowSampler, ShadowMap.View, VK_IMAGE_LAYOUT_GENERAL };
	state = {};
	VkDeviceSize offset = 0;
	uint8_t *ptr = Allocate_Ring(sizeof(ShadowStateData), UniformAlignment, offset);
	if (ptr == nullptr) {
		return false;
	}
	state = { Frames[FrameIndex].Ring, offset, sizeof(ShadowStateData) };
	ShadowStateData data = {};
	D3DMATRIX inverse_view;
	const bool valid = ShadowMapsActive && ShadowMapValid && HaveWorldCamera && ShadowMap.View != VK_NULL_HANDLE && Rt_Invert(WorldView, inverse_view);
	if (valid) {
		for (int c = 0; c < SHADOW_CASCADES; ++c) {
			data.matrix[c] = Multiply4(inverse_view, ShadowLight[c]);
			data.splits[c] = ShadowSplits[c];
			data.offsets[c] = ShadowOffsets[c];
		}
		data.roof = Multiply4(inverse_view, ShadowRoof);
		data.splits[3] = ShadowSplits[SHADOW_CASCADES - 1] * (1.0f - SHADOW_FADE);
		data.params[0] = Prelit_Strength(WeatherValid && Weather.night, ShadowDayShare);
		data.params[1] = RT_SHADOW_FLOOR;
		data.params[2] = 1.0f / float(std::max(ShadowMapSize, 1));
		data.params[3] = SHADOW_ROOF_MARGIN / (2.0f * SHADOW_DISTANCE + SHADOW_ROOF_REACH);
	}
	memcpy(ptr, &data, sizeof(data));
	return valid;
}

// The descriptors of ffp.frag name the map (or the 1 x 1 dummy) in GENERAL layout on every draw, so a new image leaves
// UNDEFINED as soon as it is made (Shadow_Ensure_Map), even while the pass is off and the map is never sampled. The
// calls before the world pass and in Shadow_End_World are then no-ops kept as a guard.
void Device::Shadow_Init_Layout(VkCommandBuffer cmd)
{
	if (ShadowMap.Image == VK_NULL_HANDLE || ShadowMap.Initialized) {
		return;
	}
	VkImageMemoryBarrier barrier = { VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
	barrier.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
	barrier.newLayout = VK_IMAGE_LAYOUT_GENERAL;
	barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	barrier.image = ShadowMap.Image;
	barrier.subresourceRange = { VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, uint32_t(SHADOW_LAYERS) };
	vkCmdPipelineBarrier(cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
	ShadowMap.Initialized = true;
}

/*
** End of the world pass (vk_scene.cpp, before the RT passes): the cascades around this frame's camera, then the casters into
** them. The next frame samples the result.
*/
void Device::Shadow_End_World(VkCommandBuffer cmd)
{
	ShadowMapValid = false;
	Tree_Shadow_Forget_Dead();
	if (!ShadowMapsActive) {
		TreeShadows.clear();
	}
	if (!ShadowMapsActive || !HaveWorldCamera || !SunValid || SceneColor.Height == 0) {
		ShadowCasters.clear();
		Shadow_Init_Layout(cmd);
		return;
	}
	int size = Shadow_Map_Size(int(SceneColor.Height));
	if (const char *env = getenv("OPENW3D_SHADOW_MAP_SIZE")) {
		size = std::min(std::max(atoi(env), 256), 8192);
	}
	if (!Shadow_Ensure_Map(size)) {
		// Out of memory: stay off rather than fail every frame. Shadow_Ensure_Map already dropped the old map, and the
		// descriptors still need a valid view, so back to the 1 x 1 dummy.
		ShadowMapsActive = false;
		ShadowCasters.clear();
		TreeShadows.clear();
		if (!Shadow_Ensure_Map(1)) {
			Log("Sun shadow maps: 1 x 1 dummy could not be allocated either%c", 10);
		}
		Shadow_Init_Layout(cmd);
		return;
	}
	Shadow_Init_Layout(cmd);

	// Cascades: spheres around the view frustum slices (vk_shadowmap.h), seen from the sun.
	D3DMATRIX inverse_view;
	if (!Rt_Invert(WorldView, inverse_view) || std::fabs(WorldProjection._11) < 1e-6f || std::fabs(WorldProjection._22) < 1e-6f) {
		ShadowCasters.clear();
		return;
	}
	const float forward_sign = WorldProjection._34 < 0.0f ? -1.0f : 1.0f;		// D3D left-handed: +z ahead
	const float eye[3] = { inverse_view._41, inverse_view._42, inverse_view._43 };
	float ahead[3] = { inverse_view._31 * forward_sign, inverse_view._32 * forward_sign, inverse_view._33 * forward_sign };
	const float tan_x = 1.0f / std::fabs(WorldProjection._11), tan_y = 1.0f / std::fabs(WorldProjection._22);
	Cascade_Splits(SHADOW_NEAR, SHADOW_DISTANCE, SHADOW_CASCADES, SHADOW_SPLIT_LAMBDA, ShadowSplits);
	for (int c = 0; c < SHADOW_CASCADES; ++c) {
		const float d0 = c == 0 ? SHADOW_NEAR : ShadowSplits[c - 1];
		float depth = 0.0f, radius = 0.0f;
		Cascade_Sphere(d0, ShadowSplits[c], tan_x, tan_y, &depth, &radius);
		const float centre[3] = { eye[0] + ahead[0] * depth, eye[1] + ahead[1] * depth, eye[2] + ahead[2] * depth };
		float m[16];
		Shadow_Cascade_Matrix(centre, radius, SunDirection, size, SHADOW_CASTER_REACH, m);
		memcpy(&ShadowLight[c], m, sizeof(m));
		ShadowOffsets[c] = SHADOW_NORMAL_OFFSET_TEXELS * 2.0f * radius / float(size);
	}
	// Top-down layer of the static casters over the whole shadow distance: what lies above a surface (Shadow_Prelit_Blocked).
	{
		const float up[3] = { 0.0f, 0.0f, 1.0f };
		float m[16];
		Shadow_Cascade_Matrix(eye, SHADOW_DISTANCE, up, size, SHADOW_ROOF_REACH, m);
		memcpy(&ShadowRoof, m, sizeof(m));
	}

	static const bool tree_shadows = getenv("OPENW3D_TREE_SHADOWS") == nullptr || atoi(getenv("OPENW3D_TREE_SHADOWS")) != 0;
	if (TreesOn && tree_shadows) {
		Tree_Shadow_Casters();		// the trees' crowns, drawn with their own pipeline (vk_trees.cpp)
	}
	const VkBuffer ring = Frames[FrameIndex].Ring;
	ShadowStaticDraws = 0;
	for (int layer = 0; layer < SHADOW_LAYERS; ++layer) {
		const int cascade = layer % SHADOW_CASCADES;
		const bool dynamic_layer = layer >= SHADOW_CASCADES && layer != SHADOW_ROOF_LAYER;
		const D3DMATRIX &light = layer == SHADOW_ROOF_LAYER ? ShadowRoof : ShadowLight[cascade];
		VkRenderingAttachmentInfo depth_attachment = { VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO };
		depth_attachment.imageView = ShadowLayerViews[size_t(layer)];
		depth_attachment.imageLayout = VK_IMAGE_LAYOUT_GENERAL;
		depth_attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		depth_attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		depth_attachment.clearValue.depthStencil = { 1.0f, 0 };
		VkRenderingInfo info = { VK_STRUCTURE_TYPE_RENDERING_INFO };
		info.renderArea = { { 0, 0 }, { unsigned(size), unsigned(size) } };
		info.layerCount = 1;
		info.pDepthAttachment = &depth_attachment;
		vkCmdBeginRendering(cmd, &info);
		const VkViewport vp = { 0.0f, 0.0f, float(size), float(size), 0.0f, 1.0f };
		const VkRect2D scissor = { { 0, 0 }, { unsigned(size), unsigned(size) } };
		vkCmdSetViewport(cmd, 0, 1, &vp);
		vkCmdSetScissor(cmd, 0, 1, &scissor);
		vkCmdSetDepthBias(cmd, SHADOW_BIAS_CONSTANT, 0.0f, SHADOW_BIAS_SLOPE);
		VkPipeline bound = VK_NULL_HANDLE;
		VkIndexType bound_index = VK_INDEX_TYPE_MAX_ENUM;
		VkBuffer bound_buffer = VK_NULL_HANDLE;
		VkDeviceSize bound_index_offset = 0;
		float light_m[16];
		memcpy(light_m, &light, sizeof(light_m));
		if (!dynamic_layer) {
			// Kept static casters whose bounding sphere reaches the layer's box.
			VkPipeline pipeline = Shadow_Pipeline(12, 0);
			if (pipeline != VK_NULL_HANDLE) {
				vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
				bound = pipeline;
			}
			for (const auto &entry : ShadowInstances) {
				const ShadowInstance &instance = entry.second;
				if (pipeline == VK_NULL_HANDLE || Keep_Expired(FrameNumber, instance.LastFrame, instance.LastSeconds) ||
					!Shadow_Sphere_Reaches(light_m, instance.Centre, instance.Radius)) {
					continue;
				}
				auto geometry = ShadowGeometries.find(instance.Geometry);
				if (geometry == ShadowGeometries.end()) {
					continue;
				}
				const ShadowGeometry &g = geometry->second;
				if (g.Moving) {
					continue;
				}
				ShadowPush push;
				push.world_light = Multiply4(instance.World, light);
				push.alpha[0] = push.alpha[1] = push.alpha[2] = push.alpha[3] = 0.0f;
				vkCmdPushConstants(cmd, ShadowLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
				if (g.Buffer != bound_buffer || g.IndexType != bound_index) {
					const VkBuffer buffers[2] = { g.Buffer, DefaultAttributes };
					const VkDeviceSize offsets[2] = { 0, 0 };
					vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
					vkCmdBindIndexBuffer(cmd, g.Buffer, g.IndexOffset, g.IndexType);
					bound_buffer = g.Buffer;
					bound_index = g.IndexType;
				}
				vkCmdDrawIndexed(cmd, g.IndexCount, 1, 0, g.VertexBase, 0);
				++ShadowStaticDraws;
			}
			bound_index = VK_INDEX_TYPE_MAX_ENUM;		// the ring is bound again below
		}
		bound_buffer = VK_NULL_HANDLE;
		for (const ShadowCaster &caster : ShadowCasters) {
			if (caster.Dynamic != dynamic_layer || (caster.Radius > 0.0f && !Shadow_Sphere_Reaches(light_m, caster.Centre, caster.Radius))) {
				continue;
			}
			VkPipeline pipeline = Shadow_Pipeline(caster.Stride, caster.UvOffset);
			if (pipeline == VK_NULL_HANDLE) {
				continue;
			}
			if (pipeline != bound) {
				vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
				bound = pipeline;
			}
			ShadowPush push;
			push.world_light = Multiply4(caster.World, light);
			push.alpha[0] = caster.AlphaRef;
			push.alpha[1] = push.alpha[2] = push.alpha[3] = 0.0f;
			vkCmdPushConstants(cmd, ShadowLayout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
			if (caster.UvOffset != 0) {
				const VkDescriptorImageInfo image = { caster.Sampler, caster.Texture, VK_IMAGE_LAYOUT_GENERAL };
				VkWriteDescriptorSet write = { VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, VK_NULL_HANDLE, 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &image, nullptr, nullptr };
				vkCmdPushDescriptorSetKHR(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, ShadowLayout, 0, 1, &write);
			}
			const VkBuffer source = caster.Buffer != VK_NULL_HANDLE ? caster.Buffer : ring;
			const VkBuffer buffers[2] = { source, DefaultAttributes };
			const VkDeviceSize offsets[2] = { caster.VertexOffset, 0 };
			vkCmdBindVertexBuffers(cmd, 0, 2, buffers, offsets);
			if (caster.IndexType != bound_index || source != bound_buffer || caster.IndexOffset != bound_index_offset) {
				vkCmdBindIndexBuffer(cmd, source, caster.IndexOffset, caster.IndexType);
				bound_index = caster.IndexType;
				bound_buffer = source;
				bound_index_offset = caster.IndexOffset;
			}
			vkCmdDrawIndexed(cmd, caster.IndexCount, 1, caster.FirstIndex, caster.VertexBase, 0);
		}
		vkCmdEndRendering(cmd);
	}
	Barrier_All(cmd);
	Invalidate_Bound_State();
	// Forget what has not been drawn for a while.
	for (auto it = ShadowInstances.begin(); it != ShadowInstances.end();) {
		it = Keep_Expired(FrameNumber, it->second.LastFrame, it->second.LastSeconds) ? ShadowInstances.erase(it) : std::next(it);
	}
	for (auto it = ShadowGeometries.begin(); it != ShadowGeometries.end();) {
		if (Keep_Expired(FrameNumber, it->second.LastFrame, it->second.LastSeconds)) {
			std::lock_guard<std::mutex> lock(DeferredMutex);
			Frames[FrameIndex].DeferredBuffers.emplace_back(it->second.Buffer, it->second.Allocation);
			ShadowGeometryBytes -= std::min<uint64_t>(ShadowGeometryBytes, it->second.IndexOffset + uint64_t(it->second.IndexCount) * (it->second.IndexType == VK_INDEX_TYPE_UINT32 ? 4 : 2));
			it = ShadowGeometries.erase(it);
		} else {
			++it;
		}
	}
	ShadowCasterDraws += ShadowCasters.size();
	++ShadowFrames;
	static const bool debug = getenv("OPENW3D_SHADOW_DEBUG") != nullptr && atoi(getenv("OPENW3D_SHADOW_DEBUG")) != 0;
	if (debug && ShadowFrames % 60 == 0) {
		size_t dynamic = 0;
		for (const ShadowCaster &caster : ShadowCasters) {
			dynamic += caster.Dynamic ? 1 : 0;
		}
		Log("Sun shadow maps: %zu casters from the ring (%zu dynamic, %zu tree crowns), %zu kept static (%zu geometries, %.1f MB, %llu layer draws), splits %.1f / %.1f / %.1f m, map %d%c",
			ShadowCasters.size(), dynamic, TreeShadows.size(), ShadowInstances.size(), ShadowGeometries.size(), double(ShadowGeometryBytes) / (1024.0 * 1024.0),
			(unsigned long long)ShadowStaticDraws, ShadowSplits[0], ShadowSplits[1], ShadowSplits[2], size, 10);
	}
	ShadowCasters.clear();
	ShadowMapValid = true;
}

int Device::Draw_Sun_Light(int *slot, float *ratio) const
{
	*slot = -1;
	*ratio = 0.0f;
	if (!SunValid || RenderStates[D3DRS_LIGHTING] == 0) {
		return -1;
	}
	int enabled = 0;
	for (int i = 0; i < 8; ++i) {
		const D3DLIGHT9 &light = Lights[i];
		if (!LightEnabled[i]) {
			continue;
		}
		const int this_slot = enabled++;
		if (light.Type != D3DLIGHT_DIRECTIONAL) {
			continue;
		}
		const float length = std::sqrt(light.Direction.x * light.Direction.x + light.Direction.y * light.Direction.y + light.Direction.z * light.Direction.z);
		if (length <= 1e-6f || -(light.Direction.x * SunDirection[0] + light.Direction.y * SunDirection[1] + light.Direction.z * SunDirection[2]) <= 0.99f * length) {
			continue;
		}
		// The sun's share of this draw's light, for shadows that take away what it gives: its diffuse over the ambient term
		// plus half the other lights' diffuse (their N.L is unknown). The material diffuse scales the sun and the other
		// lights alike; the ambient term uses the material ambient relative to it.
		const DWORD g = RenderStates[D3DRS_AMBIENT];
		float ambient = (0.299f * float((g >> 16) & 255) + 0.587f * float((g >> 8) & 255) + 0.114f * float(g & 255)) / 255.0f;
		float others = 0.0f;
		for (int j = 0; j < 8; ++j) {
			if (LightEnabled[j]) {
				ambient += Luma(Lights[j].Ambient);
				if (j != i) {
					others += Luma(Lights[j].Diffuse);
				}
			}
		}
		const bool vertex_colors = RenderStates[D3DRS_COLORVERTEX] != 0 && (FVF & D3DFVF_DIFFUSE) != 0;
		const bool material_ratio = !vertex_colors || (RenderStates[D3DRS_AMBIENTMATERIALSOURCE] != D3DMCS_COLOR1 &&
			RenderStates[D3DRS_DIFFUSEMATERIALSOURCE] != D3DMCS_COLOR1);
		if (material_ratio) {
			ambient *= Luma(Material.Ambient) / std::max(Luma(Material.Diffuse), 0.05f);
		}
		*slot = this_slot;
		*ratio = Luma(light.Diffuse) / std::max(ambient + 0.5f * others, 0.02f);
		return i;
	}
	return -1;
}

} // namespace vkrhi
