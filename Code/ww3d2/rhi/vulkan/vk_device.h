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

#pragma once

#include "vk_common.h"
#include "vk_draw_perf.h"
#include "vk_weld.h"
#include "vk_static_buffer.h"
#include "vk_draw_state.h"
#include "vk_soft_particles.h"
#include "vk_detail.h"
#include "vk_water_raster.h"
#include "vk_shore.h"
#include "vk_pipeline_manifest.h"
#include "vk_displace.h"
#include "vk_ceiling_fixture.h"
#include "vk_emissive_pick.h"
#include "vk_prebuild_claims.h"
#include "vk_background_job.h"
#include "vk_rt_defaults.h"
#include "vk_relit_world.h"
#include "vk_shadowmap.h"
#include "vk_filmic.h"
#include "vk_eye_adapt.h"
#include "vk_rt_skin_refit.h"
#include "vk_rt_residency.h"
#include "vk_rt_mover.h"
#include "vk_scatter_place.h"

#include <chrono>
#include <memory>
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <future>
#include <list>
#include <array>
#include <unordered_map>
#include <unordered_set>

namespace vkrhi {

// Push constants of every RT compute pass (128 bytes, the guaranteed minimum).
struct RtPassConstants
{
	D3DMATRIX inverse_vp;
	float eye[4];		// w: debug mode (rt_debug), noise seed (rt_lighting), a-trous step (rt_denoise)
	float render[4];	// width, height, jitter
	float sun[4];		// towards the sun, w: shadow strength
	float params[4];	// x: shadow mode, y: shadow debug view, z: AO strength, w: AO radius
};
static_assert(sizeof(RtPassConstants) == 128, "push constant budget");

class Texture;
struct RockState;		// vk_rocks.cpp
struct ScatterState;	// vk_scatter.cpp
struct ScatterSurface;
struct ScatterItem;
struct ScatterGround;
struct ScatterCursor;	// vk_scatter_place.h
struct RockKind { bool Rock = false; float Bedded = 0.0f, Depth = 0.0f, Snow = 0.0f; };	// what a picture of rock shows (by its name)
bool Rock_Kind(const std::string &name, RockKind &kind);
// A static level draw's triangle in world space, and whether a point lies just below a triangle (vk_grass.cpp).
void Grass_Triangle(const uint8_t *vertices, const uint8_t *indices, bool wide, uint32_t stride, uint32_t count, uint32_t min_index,
	const D3DMATRIX &w, uint32_t triangle, float out[9], const uint8_t *vertex_of[3]);
bool Grass_Covered(const float *t, const float *point);
struct RockDrawData { float Params[2][4] = {}; int PictureStage = 0; };		// (PictureStage: Device::Surface_Picture_Stage)
struct TerrainState;		// rock.glsl fall[0], fall[1]

// Moves a new image from UNDEFINED to GENERAL (once).
void Init_Layout(VkCommandBuffer cmd, GpuImage &image);

/*
** Surface: a standalone surface (offscreen plain, render target, back buffer, depth buffer) or one
** mip level of a Texture. Level surfaces share the texture's reference count, like in D3D9.
*/
class Surface final : public RhiSurface
{
public:
	// Standalone surface. gpu_only: render target / depth surface without CPU storage.
	Surface(Device *device, const D3DSURFACE_DESC &desc, bool gpu_only, bool owned_by_device = false);
	// Mip level of a texture.
	Surface(Texture *parent, UINT level, const D3DSURFACE_DESC &desc);

	ULONG AddRef(void) override;
	ULONG Release(void) override;
	ULONG Ref_Count(void) const { return Refs; }

	HRESULT GetDesc(D3DSURFACE_DESC *desc) override { *desc = Desc; return D3D_OK; }
	HRESULT LockRect(D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override;
	HRESULT UnlockRect(void) override;

	// CPU view of the contents (nullptr for GPU-only surfaces).
	bool Get_Cpu_Image(CpuImage &out);
	// GPU image backing this surface (render targets, depth buffers, render-target texture levels).
	GpuImage *Get_Gpu_Image(void);
	unsigned Get_Gpu_Level(void) const { return Parent ? Level : 0; }
	bool Is_Gpu_Only(void) const;
	void Mark_Cpu_Dirty(void);

	// Recreates the GPU image (back buffer / depth buffer after Reset).
	void Resize_Gpu(const D3DSURFACE_DESC &desc);

	D3DSURFACE_DESC Desc;

private:
	friend class Texture;
	~Surface();

	Device *Dev;
	Texture *Parent = nullptr;
	UINT Level = 0;
	std::atomic<ULONG> Refs{1};
	std::vector<uint8_t> Cpu;
	unsigned Pitch = 0;
	GpuImage Gpu;	// standalone GPU surfaces only
	bool GpuOnly = false;
	bool OwnedByDevice = false;	// back buffer / auto depth: no device reference (avoids a cycle)
};

class Texture final : public RhiTexture
{
public:
	Texture(Device *device, UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool);

	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override;
	ULONG Ref_Count(void) const { return Refs; }

	D3DRESOURCETYPE GetType(void) override { return D3DRTYPE_TEXTURE; }
	DWORD GetLevelCount(void) override { return Levels; }
	DWORD SetLOD(DWORD lod) override { DWORD old = LOD; LOD = lod; return old; }
	DWORD GetLOD(void) override { return LOD; }
	DWORD SetPriority(DWORD priority) override { DWORD old = Priority; Priority = priority; return old; }
	DWORD GetPriority(void) override { return Priority; }

	HRESULT GetLevelDesc(UINT level, D3DSURFACE_DESC *desc) override;
	HRESULT GetSurfaceLevel(UINT level, RhiSurface **surface) override;
	HRESULT LockRect(UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) override;
	HRESULT UnlockRect(UINT level) override;

	bool Is_Render_Target(void) const { return (Usage & D3DUSAGE_RENDERTARGET) != 0; }
	bool Get_Level_Image(UINT level, CpuImage &out);
	GpuImage *Get_Gpu_Image(void) { return &Gpu; }
	void Mark_Dirty(void) { Dirty = true; }
	uint32_t SurfaceClass = 0;	// RT_SURFACE_* from the file name (SetTextureName): glossy reflections
	bool Material = false;		// has a generated material (HDTextures::Find_Material, SetTextureName): ffp.frag's sun highlight
	float Skin = 0.0f;			// share of skin texels in its material map (HDTextures::Find_Skin, SetTextureName; vk_skin.h)
	float Glass = 0.0f;			// share of glass texels in its material map (HDTextures::Find_Glass, SetTextureName; vk_glass.h)
	int DetailTile = -1;		// close-range detail tile (vk_detail.h, SetTextureName from the name): -1 none
	float DetailScale = 1.0f;	// factor on the detail strength (vk_detail.h Detail_Strength_Scale_For_Name)
	float DetailSheen = 0.0f;	// additive sheen of dark polished floors (vk_detail.h Detail_Sheen_For_Name): 0 none

	// The generated per-pixel material map (Data\HD\materials\<stem>_mat.png, vk_png.h), made on first use (main thread,
	// outside rendering); nullptr when the texture has none or it cannot be read.
	GpuImage *Get_Material_Map(void);

	// Makes sure the GPU image exists and holds the current CPU contents (main thread, outside rendering).
	void Prepare_For_Sampling(void);
	// Normal map (surface detail, OPENW3D_BUMP), made once on first use. generated (GeneratedNormalMaps): the setup's map of
	// the texture (Data\HD\normals\<stem>_nrm.png, hdtexture.h Find_Normal_Map; RGB normal, A height) where normals.txt
	// lists one; otherwise the texture's luminance as a height map. Null if the texture has none (render targets, glass,
	// tiny, no CPU copy).
	GpuImage *Get_Normal_Map(float strength, bool generated);
	// The setup's normal map only (the RT relight's surface detail, RtMaterial.normal_texture): null when the texture has
	// none or its normal map was made from the luminance. Main thread, outside rendering (it may upload).
	GpuImage *Get_Generated_Normal_Map(float strength);
	// Drops the normal map made so far (the GeneratedNormalMaps option flipped): the next use makes it again.
	void Drop_Normal_Map(void);
	bool Normal_Is_Generated(void) const { return NormalState == 1 && NormalGenerated; }
	float Normal_Depth_Cm(void) const { return NormalGenerated ? NormalDepthCm : 0.0f; }	// relief depth of the setup's map
	// Mean colour of the texels (vehicle dirt: the map's ground colour, rhi_vehicle_dirt.h), from a small mip level, made
	// once; false if unknown.
	bool Get_Mean_Color(float rgb[3]);
	bool GetMeanColor(float rgb[3]) override { return Get_Mean_Color(rgb); }
	// Average colour of the brightest quarter of the texels (emissive light colour); false if unknown.
	bool Get_Glow_Color(float rgb[3]);
	bool GetGlowColor(float rgb[3]) override { return Get_Glow_Color(rgb); }
	// Share of texels brighter than 3/4 white and their average colour (a lamp's lit part on a larger picture);
	// false if unknown. Made with the glow colour.
	bool Get_Bright_Texels(float &share, float rgb[3]);
	std::string Name;		// file name, lower case (SetTextureName)
	bool Halo = false;		// name says halo or flare: a glow that sits on its lamp, not a particle
	bool Water = false;		// name says water: never tessellated (its open edges would leave the shore)
	bool Fall = false;		// name says waterfall (vk_water.cpp, ffp.frag Fall_Sheet)
	int Sky = 0;			// 1 the sky's scrolling cloud picture, 2 the sun's disc (vk_weather.cpp)
	bool Crystal = false;	// tiberium crystals: the picture of the level's crystal meshes (ffp.frag Crystal_Mesh)
	int Tree = 0;			// foliage (vk_trees.cpp Tree_Kind): 0 none, > 0 leaves, -1 a tree's trunk
	bool Tiberium = false;	// tiberium ground (ffp.frag); crystals grow on it (vk_grass.cpp)
	bool Cracked = false;	// and it is soil: dried out, with glimmering cracks (ffp.frag Cracked_Soil)
	bool Creek = false;		// name says creek: a waterfall where it scrolls down a steep surface
	bool Concrete = false;	// concrete: the bake's violet tint is taken out (Rt_Relight_On)
	bool SelfLit = false;	// control panels, terminals: painted bright as if lit from within, not relit
	float Detail = 0.0f;	// fine detail up close (ffp.frag): > 0 soil and rock, the picture itself repeated finer;
							// < 0 concrete, brick, metal: plain grain (joints and panel lines must not repeat)
	RockKind Rock;			// natural rock: gets a relief (vk_rocks.cpp)
	bool Terrain = false;	// ground (sand, dirt, grass, snow): laid on from the sides on steep slopes (vk_terrain.cpp)
	float BumpScale = 1.0f;	// surface detail from the picture: photographs of rock and soil hold their own shading
	float GeneratedBumpScale = 1.0f;	// the same where the setup's normal map gives the relief (Generated_Bump_Scale)
	bool Glow = false;		// name says it glows (lamp, screen, neon...): a light source when drawn unlit

	D3DFORMAT Format;
	UINT Width;
	UINT Height;
	UINT Levels;
	DWORD Usage;
	D3DPOOL Pool;

private:
	~Texture();

	Device *Dev;
	std::atomic<ULONG> Refs{1};
	std::vector<std::vector<uint8_t>> CpuLevels;
	std::vector<Surface *> LevelSurfaces;
	GpuImage Gpu;
	GpuImage NormalGpu;
	int NormalState = 0;	// 0 not tried, 1 made, -1 none
	bool NormalGenerated = false;	// NormalGpu is the setup's map (Data\HD\normals), not the luminance estimate
	float NormalDepthCm = 0.0f;		// its relief depth (normals.txt)
	int NormalListed = -1;			// normals.txt lists the texture: -1 not looked up yet, 0 no, 1 yes
	GpuImage MaterialGpu;
	int MaterialState = 0;	// 0 not tried, 1 made, -1 none
	int GlowState = 0;		// 0 not tried, 1 known, -1 none
	float GlowColor[3] = {};
	int MeanState = 0;		// 0 not tried, 1 known, -1 none (Get_Mean_Color)
	float MeanColor[3] = {};
	float BrightShare = 0.0f;
	float BrightColor[3] = {};
	std::atomic<bool> Dirty{true};
	DWORD LOD = 0;
	DWORD Priority = 0;
};

class Buffer
{
public:
	Buffer(UINT length) : Data(length), Id(++NextId) {}
	HRESULT Lock(UINT offset, UINT size, void **data);
	HRESULT Unlock(void) { return D3D_OK; }
	std::vector<uint8_t> Data;
	uint64_t Version = 0;	// bumped on every lock (GPU copy refreshed when it changes)
	size_t LockBegin = 0, LockEnd = 0;	// byte range of the last lock (smooth silhouettes weld only that: vk_weld.h)
	const uint64_t Id;		// unique per buffer (caches keyed by address must not outlive it)
	static inline uint64_t NextId = 0;
};

class VertexBuffer final : public RhiVertexBuffer
{
public:
	VertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool) : Storage(length) { Desc = { D3DFMT_VERTEXDATA, D3DRTYPE_VERTEXBUFFER, usage, pool, length, fvf }; }
	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override { const ULONG r = --Refs; if (r == 0) delete this; return r; }
	HRESULT Lock(UINT offset, UINT size, void **data, DWORD) override { return Storage.Lock(offset, size, data); }
	HRESULT Unlock(void) override { return Storage.Unlock(); }
	HRESULT GetDesc(D3DVERTEXBUFFER_DESC *desc) override { *desc = Desc; return D3D_OK; }
	Buffer Storage;
	D3DVERTEXBUFFER_DESC Desc;
private:
	std::atomic<ULONG> Refs{1};
};

class IndexBuffer final : public RhiIndexBuffer
{
public:
	IndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool) : Storage(length) { Desc = { format, D3DRTYPE_INDEXBUFFER, usage, pool, length }; }
	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override { const ULONG r = --Refs; if (r == 0) delete this; return r; }
	HRESULT Lock(UINT offset, UINT size, void **data, DWORD) override { return Storage.Lock(offset, size, data); }
	HRESULT Unlock(void) override { return Storage.Unlock(); }
	HRESULT GetDesc(D3DINDEXBUFFER_DESC *desc) override { *desc = Desc; return D3D_OK; }
	Buffer Storage;
	D3DINDEXBUFFER_DESC Desc;
private:
	std::atomic<ULONG> Refs{1};
};

/*
** Vulkan instance + physical device, shared by the interface and the device.
*/
class Device;

struct Context
{
	VkInstance Instance = VK_NULL_HANDLE;
	VkDebugUtilsMessengerEXT Messenger = VK_NULL_HANDLE;
	VkPhysicalDevice Physical = VK_NULL_HANDLE;
	VkPhysicalDeviceProperties Properties = {};
	uint32_t QueueFamily = 0;
	// Devices created on this instance that are still alive. A device lives as long as any texture or
	// surface holds a reference to it, so a leaked resource keeps it (and its VkDevice) alive.
	std::vector<Device *> Devices;

	bool Create(void);
	void Destroy(void);
};

/*
** The device.
*/
class Device final : public RhiDevice
{
public:
	Device(Context *context, HWND window, D3DPRESENT_PARAMETERS *params, HRESULT *result);

	ULONG AddRef(void) override { return ++Refs; }
	ULONG Release(void) override;
	ULONG Ref_Count(void) const { return Refs; }
	// Context::Destroy with this device leaked (still referenced at exit): waits for the GPU and shuts
	// Streamline down while the VkDevice still exists, since ~Device never runs to do it.
	void Shutdown_Streamline_Leaked(void);
	// Textures and standalone surfaces that hold a reference to this device (not the back buffer and auto depth,
	// which do not). Context::Destroy lists the ones still alive when the device leaks, so the holder can be found.
	void Track_Texture(Texture *texture, bool alive);
	void Track_Surface(Surface *surface, bool alive);
	void Log_Leaked_Resources(void);

	HRESULT TestCooperativeLevel(void) override { return DeviceLost ? D3DERR_DEVICELOST : D3D_OK; }
	bool DeviceLost = false;		// for good: the driver was reset, or refused a frame (Check_Lost)
	bool Check_Lost(VkResult result, const char *where);
	HRESULT Reset(D3DPRESENT_PARAMETERS *params) override;
	HRESULT Present(const RECT *src, const RECT *dst, HWND dest_window, const RGNDATA *dirty) override;
	HRESULT BeginScene(void) override { return D3D_OK; }
	HRESULT EndScene(void) override { return D3D_OK; }
	HRESULT Clear(DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) override;
	HRESULT SetViewport(const D3DVIEWPORT9 *viewport) override { Viewport = *viewport; return D3D_OK; }
	void SetGammaRamp(UINT, DWORD, const D3DGAMMARAMP *ramp) override { GammaRamp = *ramp; }
	HRESULT GetDisplayMode(UINT swap_chain, D3DDISPLAYMODE *mode) override;
	HRESULT GetDeviceCaps(D3DCAPS9 *caps) override { *caps = Reference_Caps(); return D3D_OK; }
	UINT GetAvailableTextureMem(void) override;
	HRESULT EvictManagedResources(void) override { return D3D_OK; }
	HRESULT ValidateDevice(DWORD *num_passes) override { *num_passes = 1; return D3D_OK; }

	HRESULT CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture, HANDLE *shared_handle) override;
	HRESULT CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, RhiVertexBuffer **buffer, HANDLE *shared_handle) override;
	HRESULT CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiIndexBuffer **buffer, HANDLE *shared_handle) override;
	HRESULT CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE multisample, DWORD quality, BOOL lockable, RhiSurface **surface, HANDLE *shared_handle) override;
	HRESULT CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, RhiSurface **surface, HANDLE *shared_handle) override;
	HRESULT CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS *, RhiSwapChain **swap_chain) override { *swap_chain = nullptr; return D3DERR_NOTAVAILABLE; }

	HRESULT UpdateTexture(RhiBaseTexture *src, RhiBaseTexture *dst) override;
	HRESULT UpdateSurface(RhiSurface *src, const RECT *src_rect, RhiSurface *dst, const POINT *dst_point) override;
	HRESULT GetRenderTargetData(RhiSurface *render_target, RhiSurface *dst) override;
	HRESULT GetFrontBufferData(UINT swap_chain, RhiSurface *dst) override;
	HRESULT StretchRect(RhiSurface *src, const RECT *src_rect, RhiSurface *dst, const RECT *dst_rect, D3DTEXTUREFILTERTYPE filter) override;

	HRESULT GetBackBuffer(UINT swap_chain, UINT index, D3DBACKBUFFER_TYPE type, RhiSurface **surface) override;
	HRESULT GetRenderTarget(DWORD index, RhiSurface **surface) override;
	HRESULT SetRenderTarget(DWORD index, RhiSurface *surface) override;
	HRESULT GetDepthStencilSurface(RhiSurface **surface) override;
	HRESULT SetDepthStencilSurface(RhiSurface *surface) override;

	HRESULT SetTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX *matrix) override;
	HRESULT GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix) override;
	HRESULT SetMaterial(const D3DMATERIAL9 *material) override { Material = *material; return D3D_OK; }
	HRESULT SetLight(DWORD index, const D3DLIGHT9 *light) override;
	HRESULT LightEnable(DWORD index, BOOL enable) override;
	HRESULT SetRenderState(D3DRENDERSTATETYPE state, DWORD value) override;
	HRESULT SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) override;
	HRESULT SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) override;
	HRESULT SetTexture(DWORD stage, RhiBaseTexture *texture) override;
	HRESULT SetNPatchMode(float) override { return D3D_OK; }
	HRESULT SetSoftwareVertexProcessing(BOOL) override { return D3D_OK; }

	HRESULT SetFVF(DWORD fvf) override { FVF = fvf; return D3D_OK; }
	HRESULT SetVertexShader(void *) override { return D3D_OK; }
	HRESULT SetStreamSource(UINT stream, RhiVertexBuffer *buffer, UINT offset, UINT stride) override;
	HRESULT SetIndices(RhiIndexBuffer *buffer) override;
	HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count) override;

	HRESULT LoadSurfaceFromSurface(RhiSurface *dst, const RECT *dst_rect, RhiSurface *src, const RECT *src_rect, DWORD filter, D3DCOLOR color_key) override;
	HRESULT SaveSurfaceToFile(const char *path, RhiImageFileFormat format, RhiSurface *surface) override;
	HRESULT CreateTextureChecked(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture) override;
	HRESULT CreateTextureFromFile(const char *, UINT, RhiTexture **texture) override { *texture = nullptr; return D3DERR_NOTAVAILABLE; }
	HRESULT FilterTexture(RhiBaseTexture *texture, UINT src_level, DWORD filter) override;

	void SetRenderPhase(RhiRenderPhase phase) override;
	void SetWorldCamera(const D3DMATRIX &view, const D3DMATRIX &projection) override;
	void SetMotionObject(const void *key, const D3DMATRIX *transform) override;
	void SetVertexMotion(UINT first_vertex, UINT count, const float *xyz) override;
	void SetSunLight(const float *toward_sun) override;
	void SetSunColor(const float *rgb) override;
	void SetLightProbes(const RhiLightProbes *probes) override;		// vk_light_probes.cpp
	bool RelightsWorldByTracing() const override { return Rt_Relight_Lights_World(RtLayout != VK_NULL_HANDLE, RtRelightStrength); }
	void SetLevelGlows(UINT count, const RhiLevelGlow *glows) override;	// vk_raytrace.cpp
	void SetDrawLighting(RhiDrawLighting lighting) override;
	void SetLightSources(UINT count, const RhiLightSource *sources) override;
	void SetSceneLights(UINT count, const RhiLightSource *lights) override;
	void SetDynamicLights(UINT count, const RhiLightSource *lights) override;
	void SetTextureName(RhiBaseTexture *texture, const char *name) override;
	// Per-pixel sun shadows (RT or shadow maps): the engine then drops its projected shadows of dynamic objects and keeps the sun
	// on objects across a shadow edge.
	bool HasRayTracedShadows() const override { return (RtEnabled && RtShadowMode != 0) || ShadowMapsActive; }
	void OpaqueWorldDone(void) override;
	void SetTraceMode(RhiTraceMode mode) override { TraceMode = mode; }
	void SetDrawLevel(bool level) override { DrawLevel = level; }
	void SetDrawDetailNormal(bool detail) override { DrawDetailNormal = detail; }
	void SetDrawDirt(const RhiVehicleDirt *dirt) override { DirtDraw = dirt != nullptr; if (dirt != nullptr) { DrawDirt = *dirt; } }
	void LevelChanged(void) override;
	bool WantsVolumeParticles(const D3DMATRIX &view) const override;
	void AddVolumeParticles(RhiBaseTexture *texture, UINT count, const RhiVolumeParticle *particles) override;
	int WantsWeather(void) const override;
	void SetWeather(const RhiWeather &weather) override;
	float GetSunThroughClouds(const float *eye) const override;
	bool WantsFireParticles(const D3DMATRIX &view) const override;
	void AddBlast(const RhiBlast &blast) override;
	void SetEffectTime(float seconds) override;
	void RestartFrameSequence() override;
	void SetSpreadWorkAtOnce(bool at_once) override { GrassPlantAtOnce = at_once; }
	bool Rt_Lighting_On(void) const { return RtShadowMode != 0 || RtAoStrength > 0.0f; }
	bool Rt_Reflections_On(void) const { return RtReflectStrength > 0.0f; }
	bool Rt_Gi_On(void) const { return RtGiStrength > 0.0f; }
	// Relighting, or its surface detail alone (bump maps on prelit level geometry). Whether it lights the world:
	// RelightsWorldByTracing.
	bool Rt_Relight_On(void) const { return RtRelightStrength > 0.0f || RtRelightBump > 0.0f; }

	/*
	** Backend internals (used by resources)
	*/
	VkDevice Get_Device(void) const { return Dev; }
	VmaAllocator Get_Allocator(void) const { return Allocator; }
	bool Create_Image(GpuImage &image, VkFormat format, unsigned width, unsigned height, unsigned levels, VkImageUsageFlags usage);
	void Destroy_Image_Deferred(GpuImage &image);
	// vmaDestroyImage for an image made by Create_Image (immediately; the GPU must be done with it), counted.
	void Destroy_Vma_Image(VkImage image, VmaAllocation allocation);
	std::atomic<int> LiveImages{0};		// images made by Create_Image and not destroyed yet (live options leak check)

	/*
	** Live graphics options (vk_options.cpp, docs/specs/live-graphics-options.md)
	*/
	void ApplyOptions(RhiApplyResult &result) override { Apply_Options(result); }
	uint32_t PendingOptionsRebuild() const override { return Live_Rebuild_Set(AppliedOptions, Rhi_Current_Option_State(), RayTracingSupported) | RequestedRebuild; }
	void RequestOptionsRebuild(uint32_t groups) override { RequestedRebuild |= groups; }
	void Apply_Options(RhiApplyResult &result);
	// The cached option flags and strengths that need no resources of their own (smooth silhouettes, filmic,
	// the RT switches and strengths, RtEnabled), each followed by its environment override as at creation.
	void Read_Option_Flags(void);
	void Read_Rt_Option_Flags(void);		// part of it, also called by Create_Rt_Resources
	void Update_Relit_World_Level(void);	// RelitRelight for the current level (Rhi_Get_Level_Name); logs a change
	void Read_Filmic_Flag(void);			// part of it, also called by Create_Hdr_Resources (even with HDR off)
	void Read_Surface_Flags(void);			// part of it: BumpStrength, GroundDetail, SoftParticles
	bool Rt_Enabled_Wanted(void) const;		// RtEnabled from the current flags
	// Temporal histories and the world pass targets start over (they are re-created by their Ensure checks).
	void Invalidate_Histories(void);
	// Group rebuilds (vk_options.cpp): destroy the group's objects (the device is idle), re-read its options, make them
	// again. False when a wanted feature could not be made: it is switched off (Fail_Enhancements).
	bool Rebuild_Hdr(RhiApplyResult &result);
	bool Rebuild_Smoke_Fire(RhiApplyResult &result);
	bool Rebuild_Volumetric(RhiApplyResult &result);
	bool Rebuild_Dynlight(RhiApplyResult &result);
	bool Rebuild_Water_Weather(RhiApplyResult &result);
	bool Rebuild_Clouds(RhiApplyResult &result);
	bool Rebuild_Traces_Rocks(RhiApplyResult &result);
	bool Rebuild_Relight_Pipelines(RhiApplyResult &result);
	bool Rebuild_Particle_Lighting(RhiApplyResult &result);
	bool Rebuild_Grass_Trees(RhiApplyResult &result);
	bool Rebuild_Scatter(RhiApplyResult &result);
	// FSR (REBUILD_FSR): load the FidelityFX loader if that was not done at start; failure: upscaler TAAU.
	bool Rebuild_Fsr(RhiApplyResult &result);
	// Not in the group table: before the groups when the upscaler changed. Frees what the old upscaler held (DLSS
	// feature, FSR context) and checks that DLSS can run (Upscaler_Switch): without Streamline loaded at start TAAU runs
	// until the next start (result.restart_upscaler); Streamline loaded but DLSS unsupported: upscaler TAAU, failed.
	void Switch_Upscaler(RhiApplyResult &result, int old_upscaler);
	// Not in the group table: runs after the final flag read, since any group may switch RtEnabled (RT sun shadows win).
	bool Rebuild_Shadow_Maps(RhiApplyResult &result);
	// The failure contract: each enhancement in 'failed' (Enhancement_Bit) is switched off in the options and marked in
	// the result. False when there was one.
	bool Fail_Enhancements(RhiApplyResult &result, uint64_t failed);
	// OPENW3D_TEST_FAIL_GROUP=<name>: that group's live rebuild fails (test hook for the failure path).
	static bool Test_Fail_Group(const char *name);
	static constexpr uint64_t Enhancement_Bit(RhiEnhancement which) { return uint64_t(1) << int(which); }
	static bool Enhancement_Wanted(RhiEnhancement which);	// the option, overridden by its environment variable
	// The ray traced features (vk_raytrace.cpp), from Create_Rt_Resources and their group rebuild; each returns the
	// enhancements that were wanted but could not be made.
	uint64_t Create_Volumetric(void);
	uint64_t Create_Smoke_Fire(void);
	uint64_t Create_Dynamic_Lights(void);
	uint64_t Create_Water_Weather(void);
	uint32_t RequestedRebuild = 0;			// RequestOptionsRebuild, added to the next apply's set
	RhiOptionState AppliedOptions = {};		// what the resources were made for (end of Create_Draw_Resources, each apply)
	// Copies CPU data into a GPU image level (recorded into the upload command buffer).
	void Upload_Level(GpuImage &image, unsigned level, D3DFORMAT format, const uint8_t *bits, unsigned pitch, unsigned width, unsigned height);
	bool Is_Main_Thread(void) const;

private:
	~Device();

	struct Frame
	{
		VkCommandPool Pool = VK_NULL_HANDLE;
		VkCommandBuffer Upload = VK_NULL_HANDLE;
		VkCommandBuffer Main = VK_NULL_HANDLE;
		VkFence Fence = VK_NULL_HANDLE;
		VkSemaphore Acquired = VK_NULL_HANDLE;
		VkBuffer Staging = VK_NULL_HANDLE;
		VmaAllocation StagingAllocation = nullptr;
		uint8_t *StagingPtr = nullptr;
		VkDeviceSize StagingUsed = 0;
		bool HasUploads = false;
		// Per-frame ring for vertices, indices and draw constants (host-visible).
		VkBuffer Ring = VK_NULL_HANDLE;
		VmaAllocation RingAllocation = nullptr;
		uint8_t *RingPtr = nullptr;
		VkDeviceSize RingUsed = 0;
		std::vector<GpuImage> DeferredImages;
		std::vector<std::pair<VkBuffer, VmaAllocation>> DeferredBuffers;
	};
	static const unsigned FRAME_COUNT = 2;
	static const VkDeviceSize STAGING_SIZE = 64ull << 20;
	static const VkDeviceSize RING_SIZE = 64ull << 20;

	bool Create_Device_Objects(void);
	void Set_Default_State(void);
	bool Create_Swapchain(void);
	void Destroy_Swapchain(void);
	bool Create_Default_Targets(void);
	void Begin_Frame(void);
	void Submit_Frame(VkSemaphore wait, VkSemaphore signal);
	void Flush_And_Wait(void);
	void Release_Deferred(Frame &frame);

	// Staging memory in the current frame. May flush the GPU if the staging buffer is full.
	uint8_t *Allocate_Staging(VkDeviceSize size, VkBuffer &buffer, VkDeviceSize &offset);
	// Highest frame ring / staging use and the mid-frame flushes (Flush_And_Wait) a full ring or staging
	// buffer caused, since the last OPENW3D_PERF_LOG line.
	VkDeviceSize PerfRingPeak = 0;
	VkDeviceSize PerfStagingPeak = 0;
	unsigned PerfRingFlushes = 0;
	unsigned PerfStagingFlushes = 0;
	// Draws that copy into the frame ring, the bytes they copy (vertices, indices, constants, motion, normals) and the
	// CPU time spent in DrawIndexedPrimitive, since the last OPENW3D_PERF_LOG line (counted only with that log on).
	DrawPerf PerfDraw;
	// The memory type VMA picked for a buffer, with its heap and that heap's budget, logged once at startup.
	void Log_Memory_Placement(const char *what, VmaAllocation allocation);

	// Write-once GPU data (grass tufts, tree meshes, static BLAS inputs; vk_static_buffer.h): mapped, written once, read
	// by the GPU every frame. Where it landed is counted per class and logged per level (Log_Static_Placement).
	enum { STATIC_GRASS, STATIC_TREES, STATIC_BLAS_INPUT, STATIC_CLASSES };
	struct StaticClassStats { uint64_t Bytes[3] = {}; uint32_t Count[3] = {}; };	// BAR / ReBAR, other device-local, host
	StaticClassStats StaticStats[STATIC_CLASSES];
	bool StaticNoBar = false;			// OPENW3D_STATIC_MEMORY=host (proxy for a full BAR window)
	uint32_t StaticBarBits = 0;			// memory types that are device-local and host-visible
	uint64_t StaticLogFrame = 600;		// frame of the next Log_Static_Placement (600 after each level change)
	void Init_Static_Memory(void);
	bool Create_Static_Buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkDeviceSize alignment, int what, VkBuffer &buffer,
		VmaAllocation &allocation, uint8_t *&mapped);
	void Log_Static_Placement(const char *when);

	void Begin_Rendering(void);
	void End_Rendering(void);
	void Barrier_All(VkCommandBuffer cmd);
	HRESULT Read_Gpu_Surface(Surface *surface, std::vector<uint32_t> &argb);

	/*
	** World pass (vk_scene.cpp): while the world phase renders to the back buffer, it renders into
	** SceneColor/SceneDepth at the render resolution instead; leaving the phase composes them into
	** the back buffer.
	*/
	bool World_Redirect(void) const;
	GpuImage *Color_Target(void);
	GpuImage *Depth_Target(void);
	void Target_Scale(float &x, float &y) const;
	D3DVIEWPORT9 Effective_Viewport(void) const;
	bool Ensure_Scene_Targets(void);
	void Copy_Image(VkCommandBuffer cmd, GpuImage &src, GpuImage &dst);
	// The phase boundaries skip copies of images that hold only a clear (OPENW3D_VK_BOUNDARY_CLEARS=0: always copy).
	// Native_Access: 'image' is about to be read or written outside the world redirect (full clears: Track_Clear).
	void Native_Access(const GpuImage *image, bool write);
	void Track_Clear(DWORD count, const D3DRECT *rects, DWORD flags, const VkClearColorValue &color, float z, DWORD stencil);
	void Restore_Native_Depth(void);		// the deferred SceneDepth -> depth buffer copy, if pending
	void Reset_Native_Tracking(void);
	bool BackCleared = false;		// the back buffer holds only a full clear to BackClearValue
	bool DepthCleared = false;		// the depth buffer holds only a full clear to DepthClearValue
	bool NativeDepthPending = false;	// the depth buffer's content is in SceneDepth (copied back on first use)
	VkClearColorValue BackClearValue = {};
	VkClearDepthStencilValue DepthClearValue = {};

	RhiRenderPhase Phase = RhiRenderPhase::DEFAULT;
	GpuImage SceneColor;
	GpuImage SceneDepth;

	/*
	** Temporal upscaling (vk_upscale.cpp): jitter, camera motion vectors, built-in TAAU.
	*/
	bool Temporal_Active(void) const;
	bool Create_Upscale_Resources(void);
	void Destroy_Upscale_Resources(void);
	void Begin_World_Frame(void);				// picks this frame's jitter
	bool Run_Temporal_Upscaler(VkCommandBuffer cmd);	// scene targets -> back buffer; false: not run
	GpuImage *Apply_Gamma(VkCommandBuffer cmd, GpuImage &back);	// gamma ramp pass; returns the image to present
	VkPipeline GammaPipeline = VK_NULL_HANDLE;
	GpuImage GammaOutput;		// back buffer size, RGBA8: back buffer through the gamma ramp
	// HDR world image, tone mapping, bloom (vk_hdr.cpp, --hdr / OPENW3D_HDR).
	static const int HDR_BLOOM_LEVELS = 6;
	bool HdrOn = false;
	float HdrBloomStrength = BLOOM_STRENGTH;		// OPENW3D_BLOOM (vk_filmic.h)
	float HdrBloomThreshold = BLOOM_THRESHOLD;		// OPENW3D_BLOOM_THRESHOLD: light above this blooms (soft knee BLOOM_KNEE above it)
	float HdrBloomGlowThreshold = BLOOM_GLOW_THRESHOLD;	// OPENW3D_BLOOM_GLOW_THRESHOLD: self-lit surfaces (vk_filmic.h)
	float HdrBloomGlowGain = BLOOM_GLOW_GAIN;			// OPENW3D_BLOOM_GLOW_GAIN
	float HdrSunDiscGain = SUN_DISC_HDR_GAIN;			// OPENW3D_SUN_DISC_GAIN: the sun's disc in the world image (vk_weather.cpp)
	float HdrShoulder = 0.9f;			// OPENW3D_HDR_SHOULDER: tone curve is the identity below this
	float HdrExposure = 1.0f;			// OPENW3D_HDR_EXPOSURE
	// Filmic tone mapping and per-level grade (vk_filmic.h, RhiEnhancement::FILMIC, OPENW3D_FILMIC): only with HDR.
	bool FilmicOn = false;
	float FilmicSaturation = -1.0f, FilmicContrast = -1.0f;	// OPENW3D_GRADE_SATURATION / _CONTRAST, < 0: the level's
	std::string FilmicLevel;			// map the grade below was picked for
	float FilmicGrade[4] = {}, FilmicBalance[4] = {}, FilmicExposure = 1.0f;
	void Update_Filmic_Grade(void);
	// Per-map colour look after the grade (vk_level_look.h, RhiEnhancement::LEVEL_GRADES, OPENW3D_LEVEL_GRADES).
	float LookStrength = -1.0f;			// strength the constants below were made with: 0 = neutral, 1 = the authored look
	bool LookStrengthEnvSet = false;	// OPENW3D_LEVEL_GRADES_STRENGTH, read once (wins over INI LevelGradesStrength)
	std::string LookStrengthEnv;
	std::string LookLevel;				// map and weather blend the constants below were made for
	float LookWeather = -1.0f;
	float LookConstants[16] = {};		// hdr_tonemap.comp look0, look1, shadow, light
	const float *Update_Level_Look(void);	// nullptr: off
	VkPipeline BloomDownPipeline = VK_NULL_HANDLE, BloomUpPipeline = VK_NULL_HANDLE, TonemapPipeline = VK_NULL_HANDLE;
	GpuImage BloomDown[HDR_BLOOM_LEVELS], BloomUp[HDR_BLOOM_LEVELS], HdrOutput;
	bool Create_Hdr_Resources(void);
	void Destroy_Hdr_Resources(void);
	bool Hdr_Ensure(GpuImage &image, unsigned width, unsigned height);
	void Hdr_Dispatch(VkCommandBuffer cmd, VkPipeline pipeline, GpuImage &input, VkSampler sampler, GpuImage *second, GpuImage &output,
		const float size[4], const float params[4], const float grade[4] = nullptr, const float balance[4] = nullptr, GpuImage *depth = nullptr,
		GpuImage *extra = nullptr, const float look[16] = nullptr);
	void Hdr_Resolve(VkCommandBuffer cmd);
	// Eye adaptation (vk_eye_adapt.h, RhiEnhancement::EYE_ADAPTATION, OPENW3D_EYE_ADAPTATION): with HDR, before the bloom.
	VkPipeline EyeHistogramPipeline = VK_NULL_HANDLE, EyeAdaptPipeline = VK_NULL_HANDLE;
	GpuImage EyeHistogram;				// EYE_BINS x 1 R32UI, cleared by the adapt pass after reading
	GpuImage EyeState;					// 1x1 RGBA32F: EV, valid, target EV, measured log2 mean (the tone map reads x)
	float EyeMaxFactor = EYE_MAX_FACTOR;	// OPENW3D_EYE_ADAPTATION_RANGE: highest gain over the grade's exposure
	float EyeNightMaxFactor = EYE_NIGHT_MAX_FACTOR;	// OPENW3D_EYE_ADAPTATION_NIGHT_RANGE: the same on night levels (Eye_Max_Factor)
	float EyeSpeed = 1.0f;				// OPENW3D_EYE_ADAPTATION_SPEED: multiplies the easing speed
	float EyeLastTime = 0.0f;			// FireTime (game time) of the last adapted frame
	bool EyeHaveTime = false;			// EyeLastTime is valid: the next frame eases (otherwise it takes the target at once)
	bool EyeCameraValid = false;		// EyeCameraEye / EyeCameraForward hold the last adapted frame's camera
	float EyeCameraEye[3] = {}, EyeCameraForward[3] = {};
	VkBuffer EyeLogBuffer = VK_NULL_HANDLE;		// OPENW3D_EYE_ADAPTATION_LOG=1: the state copied for the log
	VmaAllocation EyeLogAllocation = VK_NULL_HANDLE;
	void *EyeLogMapped = nullptr;
	unsigned EyeLogFrame = 0;
	bool Create_Eye_Resources(void);
	void Destroy_Eye_Resources(void);
	bool Eye_Pass(VkCommandBuffer cmd, GpuImage &scene, float exposure);	// true: the tone map applies the adapted gain
	// Aerial perspective (vk_haze.cpp, RhiEnhancement::AERIAL_HAZE, OPENW3D_HAZE): only with HDR, at the start of Hdr_Resolve.
	bool HazeOn = false;
	float HazeDensity = 0.0f, HazeFalloff = 0.0f;	// per metre (vk_haze.h, OPENW3D_HAZE_DENSITY / _FALLOFF)
	bool VolumetricInFrame = false;		// the volumetric fog ran this frame (it has its own haze)
	VkPipeline HazePipeline = VK_NULL_HANDLE;
	GpuImage HazeOutput;				// render size RGBA16F
	bool Create_Haze_Resources(void);
	void Destroy_Haze_Resources(void);
	GpuImage &Haze_Pass(VkCommandBuffer cmd);
	// Screen-space sun shafts (vk_sun_shafts.cpp, RhiEnhancement::SUN_SHAFTS, OPENW3D_SUN_SHAFTS): only with HDR, after the
	// haze in Hdr_Resolve; skipped in frames where the volumetric fog ran.
	bool ShaftsOn = false;
	float ShaftStrength = 0.0f;			// vk_sun_shafts.h SUN_SHAFT_STRENGTH, OPENW3D_SUN_SHAFT_STRENGTH
	VkPipeline ShaftPipeline = VK_NULL_HANDLE;
	GpuImage ShaftMask;					// half render size RGBA16F (r: the sky mask)
	GpuImage ShaftHalf;					// half render size RGBA16F (the blurred shafts)
	GpuImage ShaftOutput;				// render size RGBA16F
	bool Create_Shaft_Resources(void);
	void Destroy_Shaft_Resources(void);
	GpuImage &Shaft_Pass(VkCommandBuffer cmd, GpuImage &input, bool fog_ran);
	// Screen-space AO without ray tracing (vk_ssao.cpp, RhiEnhancement::SCREEN_SPACE_AO, vk_ssao.h): only with HDR and when
	// the RT AO does not run; after the world pass, before the RT passes, haze and tone mapping, in place on SceneColor.
	bool SsaoActive = false;			// option on, HDR on, no RT AO (Ssao_Active)
	float SsaoStrength = 0.0f, SsaoRadius = 0.0f;	// vk_ssao.h, OPENW3D_SSAO_STRENGTH / _RADIUS
	bool SsaoDebug = false;				// OPENW3D_SSAO_DEBUG=1: shows the AO factor as grey
	uint32_t SsaoFrame = 0;				// noise seed under a temporal upscaler
	VkPipeline SsaoPipeline = VK_NULL_HANDLE, SsaoBlurPipeline = VK_NULL_HANDLE, SsaoApplyPipeline = VK_NULL_HANDLE;
	GpuImage SsaoRaw, SsaoBlur;			// half render size RGBA16F: occlusion, distance
	bool Create_Ssao_Resources(void);
	void Destroy_Ssao_Resources(void);
	void Ssao_Pass(VkCommandBuffer cmd);
	// Screen-space contact shadows toward the sun (vk_contact_shadows.cpp, RhiEnhancement::CONTACT_SHADOWS,
	// vk_contact_shadows.h): only with HDR and when RT sun shadows do not run; after SSAO, in place on SceneColor.
	bool ContactActive = false;			// option on, HDR on, no RT sun shadows (Contact_Shadows_Active)
	float ContactStrength = 0.0f;		// OPENW3D_CONTACT_STRENGTH
	bool ContactDebug = false;			// OPENW3D_CONTACT_DEBUG=1: shows the factor as grey
	int ContactLightCap = 0;			// local lights marched toward per frame (CONTACT_MAX_LIGHTS, OPENW3D_CONTACT_LIGHTS)
	uint32_t ContactFrame = 0;			// noise seed under a temporal upscaler
	VkDescriptorSetLayout ContactSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout ContactLayout = VK_NULL_HANDLE;
	VkPipeline ContactPipeline = VK_NULL_HANDLE, ContactApplyPipeline = VK_NULL_HANDLE;
	GpuImage ContactRaw;				// render size RGBA16F: occlusion, distance
	bool Create_Contact_Resources(void);
	void Destroy_Contact_Resources(void);
	void Contact_Pass(VkCommandBuffer cmd);
	// Vehicle headlights as spot lights on screen (vk_headlights.cpp, RhiEnhancement::HEADLIGHTS, vk_headlights.h): with HDR;
	// after the contact shadows, in place on SceneColor. Lights the surfaces when the RT dynamic light pass does not, and
	// draws the beam in the air.
	bool HeadlightsActive = false;		// option on, HDR on (Headlights_Pass_Active)
	float HeadlightStrength = 0.0f;		// OPENW3D_HEADLIGHT_STRENGTH
	float HeadlightBeam = 0.0f;			// OPENW3D_HEADLIGHT_BEAM
	bool HeadlightShadows = true;		// OPENW3D_HEADLIGHT_SHADOWS=0: no screen-space shadow march
	bool HeadlightDebug = false;		// OPENW3D_HEADLIGHT_DEBUG=1: the added light alone
	bool PointLightsWanted = false;		// Weapon lights on: the pass lights the flashes and blasts when RT does not
	float PointLightStrength = 1.0f;	// OPENW3D_DYNAMIC_LIGHT_STRENGTH x HEADLIGHT_POINT_STRENGTH
	uint32_t HeadlightFrame = 0;		// noise seed under a temporal upscaler
	VkDescriptorSetLayout HeadlightSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout HeadlightLayout = VK_NULL_HANDLE;
	VkPipeline HeadlightPipeline = VK_NULL_HANDLE;
	bool Headlights_Wanted(void);			// the option with its environment override
	bool Rt_Lights_Headlights(void) const;	// the RT dynamic light pass lights the beams on the surfaces
	bool Rt_Lights_Points(void) const;		// the RT dynamic light pass lights the flashes and blasts
	bool Create_Headlight_Resources(void);
	void Destroy_Headlight_Resources(void);
	void Headlight_Pass(VkCommandBuffer cmd);
	// Sun shadow maps without ray tracing (vk_shadowmap.cpp, RhiEnhancement::SHADOW_MAPS, vk_shadowmap.h): the world pass's
	// opaque casters are drawn into a cascaded map when it ends; the next frame's ffp.frag samples it (SHADOW_MAPS).
	struct ShadowCaster {
		VkDeviceSize VertexOffset;	// in this frame's ring
		uint32_t FirstIndex, IndexCount;
		int32_t VertexBase;
		uint32_t Stride, UvOffset;	// UvOffset 0: opaque (no fragment shader)
		VkIndexType IndexType;
		bool Dynamic;				// characters, vehicles, doors (dynamic layers 3..5)
		float AlphaRef;
		VkImageView Texture;
		VkSampler Sampler;
		D3DMATRIX World;
		VkBuffer Buffer;			// its own vertex and index buffer (a tree's crown); null: this frame's ring
		VkDeviceSize IndexOffset;	// of the indices in Buffer
		float Centre[3], Radius;	// world bounding sphere; Radius > 0: culled per layer (Shadow_Sphere_Reaches)
	};
	bool ShadowMapsOption = false;		// the option (ShadowMaps, --shadow-maps)
	bool ShadowMapsActive = false;		// option on and no RT sun shadows (Shadow_Maps_Active)
	float ShadowDayShare = SHADOW_DAY_PRELIT_SHARE;	// share of the RT strength on prelit receivers by day (OPENW3D_SHADOW_DAY_SHARE)
	bool ShadowMapValid = false;		// the map holds last frame's casters and ShadowLight matches it
	bool ShadowLinearFilter = true;		// D16 comparison with linear filtering (hardware 2 x 2 PCF)
	int ShadowMapSize = 0;				// texels per side of each layer (1: the dummy while inactive)
	GpuImage ShadowMap;					// D16 2D array: static and dynamic casters per cascade, then the top-down roof layer
	std::vector<VkImageView> ShadowLayerViews;
	VkSampler ShadowSampler = VK_NULL_HANDLE;
	VkDescriptorSetLayout ShadowSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout ShadowLayout = VK_NULL_HANDLE;
	VkShaderModule ShadowVertexShader = VK_NULL_HANDLE, ShadowFragmentShader = VK_NULL_HANDLE;
	std::unordered_map<uint64_t, VkPipeline> ShadowPipelines;
	std::vector<ShadowCaster> ShadowCasters;
	// Opaque static casters stay for the keep window (Keep_Expired) after they were last drawn, in buffers of their own (positions,
	// then indices), as the RT scene keeps prelit instances: the engine culls a building's roof while the camera is inside it.
	struct ShadowGeometry {
		VkBuffer Buffer = VK_NULL_HANDLE;
		VmaAllocation Allocation = nullptr;
		VkDeviceSize IndexOffset = 0;
		uint32_t IndexCount = 0;
		int32_t VertexBase = 0;
		VkIndexType IndexType = VK_INDEX_TYPE_UINT16;
		float Lo[3] = {}, Hi[3] = {};
		uint64_t LastFrame = 0;
		uint64_t LastNewPlace = 0;		// frame of its last new placement
		int NewPlaceRun = 0;			// consecutive frames with a new placement
		bool Moving = false;			// a prelit thing that moves: cast from the ring only, never kept
		double LastSeconds = 0.0;		// RtFrameSeconds of LastFrame
	};
	struct ShadowInstance {
		uint64_t Geometry = 0;
		D3DMATRIX World = {};
		float Centre[3] = {}, Radius = 0.0f;	// world bounding sphere (cascade culling)
		uint64_t LastFrame = 0;
		double LastSeconds = 0.0;		// RtFrameSeconds of LastFrame
	};
	std::unordered_map<uint64_t, ShadowGeometry> ShadowGeometries;
	std::unordered_map<uint64_t, ShadowInstance> ShadowInstances;
	uint64_t ShadowGeometryBytes = 0, ShadowStaticDraws = 0;
	bool Shadow_Keep_Static(size_t vertex_begin, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count);
	void Shadow_Clear_Static(bool deferred);
	D3DMATRIX ShadowLight[3] = {};		// world -> light clip of each cascade (the map's)
	D3DMATRIX ShadowRoof = {};			// world -> the top-down layer of static casters (roofs)
	float ShadowSplits[3] = {}, ShadowOffsets[3] = {};
	VkDeviceSize ShadowStateOffset = 0;	// this frame's ShadowState in the ring
	uint64_t ShadowStateFrame = ~0ull;
	D3DMATRIX ShadowStateView = {};
	uint64_t ShadowCasterDraws = 0, ShadowFrames = 0;
	bool Create_Shadow_Resources(void);
	void Destroy_Shadow_Resources(void);
	void Read_Shadow_Map_Option(void);	// ShadowMapsOption from the option and OPENW3D_SHADOW_MAPS
	bool Shadow_Ensure_Map(int size);
	VkPipeline Shadow_Pipeline(uint32_t stride, uint32_t uv_offset);
	void Shadow_Record_Caster(VkDeviceSize vertex_offset, uint32_t first_index, uint32_t index_count, int32_t vertex_base, VkIndexType index_type,
		size_t vertex_begin, UINT num_vertices, UINT min_index, UINT start_index);
	int Shadow_Receiver_Flags(bool other_camera, bool special, bool relit_pass);
	void Shadow_Descriptors(VkDeviceSize constants_offset, VkDescriptorImageInfo &map, VkDescriptorBufferInfo &state);
	void Shadow_Prepare_State(void);
	// After Shadow_End_World: the map and a ShadowState for this frame's casters and camera (the contact shadows sample it
	// in a compute pass). False (dummy state, map view still valid if any) when the map is not valid this frame.
	bool Shadow_Post_World_Descriptors(VkDescriptorImageInfo &map, VkDescriptorBufferInfo &state);
	bool Shadow_Clutter_Descriptors(VkDescriptorImageInfo &map, VkDescriptorBufferInfo &state, bool &receives);
	void Shadow_Init_Layout(VkCommandBuffer cmd);
	void Shadow_End_World(VkCommandBuffer cmd);
	// The sun among the draw's enabled lights: its D3D light index (-1 none), slot among the enabled lights (ffp.frag's
	// lights[]) and its share of the draw's light (diffuse over ambient + half the others').
	int Draw_Sun_Light(int *slot, float *ratio) const;
	// Motion blur (vk_post.cpp, --motion-blur).
	VkPipeline PostBlurPipeline = VK_NULL_HANDLE;
	GpuImage PostColor;	// output size RGBA16F
	D3DMATRIX PostPreviousViewProjection = {}, PostPreviousView = {};
	bool PostHavePrevious = false, PostHaveTime = false;
	std::chrono::steady_clock::time_point PostLastTime;
	bool Create_Post_Resources(void);
	void Destroy_Post_Resources(void);
	void Post_Dispatch(VkCommandBuffer cmd, VkPipeline pipeline, GpuImage &input, GpuImage *motion, GpuImage &output,
		const void *constants, unsigned width, unsigned height);
	// Motion blur, then the sharpening and the lens pass; returns the image to copy into the back buffer.
	GpuImage &Post_Process(VkCommandBuffer cmd, GpuImage &input, bool motion_valid);
	GpuImage &Post_Motion_Blur(VkCommandBuffer cmd, GpuImage &input, bool motion_valid);
	// Sharpening (vk_sharpen.cpp, RhiEnhancement::SHARPEN, OPENW3D_SHARPEN): Clarity + CAS, the last step of Post_Process.
	VkPipeline SharpenBlurPipeline = VK_NULL_HANDLE, SharpenPipeline = VK_NULL_HANDLE;
	GpuImage SharpenBlur[2], SharpenOutput;	// half-size blurred luma (horizontal, vertical); output size result
	void Create_Sharpen_Resources(void);
	void Destroy_Sharpen_Resources(void);
	GpuImage &Sharpen_Pass(VkCommandBuffer cmd, GpuImage &input, bool temporal);
	// Lens (vk_lens.cpp, RhiEnhancement::LENS, OPENW3D_LENS): vignette and film grain, the last step of Post_Process.
	VkPipeline LensPipeline = VK_NULL_HANDLE;
	GpuImage LensOutput;
	void Create_Lens_Resources(void);
	void Destroy_Lens_Resources(void);
	GpuImage &Lens_Pass(VkCommandBuffer cmd, GpuImage &input);

	VkDescriptorSetLayout ComputeSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout ComputeLayout = VK_NULL_HANDLE;
	VkPipeline MotionPipeline = VK_NULL_HANDLE;
	VkPipeline TaauPipeline = VK_NULL_HANDLE;
	VkSampler PointClamp = VK_NULL_HANDLE;
	VkSampler LinearClamp = VK_NULL_HANDLE;
	// Per-object motion (vk_upscale.cpp): world draws write each pixel's world-space object motion
	// (previous - current) into ObjectMotion; motion.comp adds it to the camera reprojection.
	struct MotionObjectState
	{
		D3DMATRIX Current;
		D3DMATRIX Previous;
		uint32_t Frame = 0;
		bool Moved = false;		// ever (traces)
	};
	bool MotionHasMoved = false;
	std::unordered_map<const void *, MotionObjectState> MotionObjects;
	uint32_t MotionFrame = 2;
	uint32_t MotionLogged = 0;
	bool MotionMoving = false;
	D3DMATRIX MotionDelta = {};		// inverse(current) * previous - identity, for the current object
	std::vector<float> VertexMotion;	// per-vertex world motion (xyz) of buffer vertices from VertexMotionFirst
	UINT VertexMotionFirst = 0;
	bool VertexMotionDraw = false;
	bool RayTracingSupported = false;	// VK_KHR_acceleration_structure + VK_KHR_ray_query enabled (Phase 4)
	bool MemoryBudgetSupported = false;	// VK_EXT_memory_budget enabled: VMA reads the driver's heap budgets

	// Ray tracing scene (vk_raytrace.cpp)
	struct RtBuffer
	{
		VkBuffer Buffer = VK_NULL_HANDLE;
		VmaAllocation Allocation = nullptr;
		VkDeviceSize Size = 0;
		VkDeviceAddress Address = 0;
		uint8_t *Mapped = nullptr;
	};
	struct RtBlas
	{
		VkAccelerationStructureKHR As = VK_NULL_HANDLE;
		RtBuffer Storage;
		VkDeviceAddress Address = 0;
		uint32_t Triangles = 0;
		uint32_t LastFrame = 0;
		double LastSeconds = 0.0;	// RtFrameSeconds of LastFrame (vk_rt_residency.h)
		bool Transient = false;		// dynamic vertex buffer: built for one frame only
		bool Alpha = false;			// alpha-tested: not opaque (the any-hit test reads its UVs)
		RtBuffer Attributes;		// positions, indices (uint32), UVs (float2), colours (D3DCOLOR): hit shading
		VkDeviceSize IndexOffset = 0, UvOffset = 0, ColorOffset = 0, NormalOffset = 0, Uv1Offset = 0;
		bool HasUv = false, HasColor = false, HasNormal = false;
		bool HasUv1 = false;		// the albedo's UVs of a lightmapped prelit draw (Relit world; RtInstanceRecord.Bake)
		float Lo[3] = {}, Hi[3] = {};	// object-space bounds
		// Skinned mesh kept across frames and refitted (Transient too; vk_raytrace.cpp "skin refit"). As/Storage/Attributes
		// are the slot of the frame that last built it, the Skin* ones the other slot: two frames in flight never share one.
		bool Skin = false;
		VkAccelerationStructureKHR SkinOtherAs = VK_NULL_HANDLE;
		RtBuffer SkinOtherStorage, SkinOtherAttributes;
		VkDeviceSize SkinBuildScratch = 0, SkinUpdateScratch = 0;
		uint32_t SkinFrame = 0;		// frame of its last build or refit (0: none valid)
	};
	struct RtPendingBuild
	{
		uint64_t Key = 0;
		std::vector<float> Positions;
		std::vector<uint32_t> Indices;
		std::vector<float> Uvs;		// stage 0 texture coordinates (if the draw has plain ones)
		std::vector<uint32_t> Colors;	// diffuse vertex colours (if the vertices have them)
		std::vector<float> Normals;		// object-space vertex normals (if the vertices have them)
		std::vector<float> Uvs1;		// a lightmapped prelit draw's albedo (stage 1) texture coordinates (Relit world)
		bool Update = false;			// a built skin's new pose: Positions and Normals only
	};
	struct RtInstanceRecord
	{
		const void *Object = nullptr;	// the mesh it belongs to
		bool SelfLit = false;			// has a self-lit panel's texture
		uint64_t Key = 0;
		VkTransformMatrixKHR Transform = {};
		uint32_t Flags = 0;		// VkGeometryInstanceFlagsKHR: facing as the raster culls it
		uint32_t Mask = 1;		// RT_MASK_*
		uint32_t Custom = 0;		// RT_CUSTOM_* bits (instanceCustomIndex)
		VkImageView Texture = VK_NULL_HANDLE;	// stage 0 texture (hit shading; alpha-tested: its alpha test)
		bool Alpha = false;
		uint32_t AlphaFunc = 0;
		float AlphaRef = 0.0f;
		uint32_t Reflect = 0;		// RT_REFLECT_*: reflective surface kind
		uint32_t Surface = 0;		// RT_SURFACE_* (RT_REFLECT_GLOSSY)
		uint64_t ReflectKey = 0;	// geometry + transform: matches the surface's environment-map pass
		VkImageView GlassMap = VK_NULL_HANDLE;	// material map whose alpha flags glass texels (vk_glass.h Glass_Rt_Traced)
		float GlassStrength = 0.0f;	// their reflection's strength (OPENW3D_GLASS)
		float Dirt[24] = {};		// vehicle dirt (DrawRtDirt; Dirt[0] 0 = none)
		bool Relight = false;		// prelit, colour = texture x vertex colour (baked light): level relighting receiver
		RelitBake Bake = RelitBake::NONE;	// LIGHTMAP: a lightmapped prelit draw (receiver in Relit world; Relight is for VERTEX)
		bool PictureOnly = false;			// Bake LIGHTMAP of a self-lit draw: its picture is kept, but it is no receiver (Relit_Lightmap_Picture)
		VkImageView Albedo = VK_NULL_HANDLE;	// LIGHTMAP: stage 1's picture (Texture is stage 0's, the lightmap)
		float BakeScale[3] = { 1.0f, 1.0f, 1.0f };	// LIGHTMAP(_PASS): the lit material's colour the lightmap is multiplied with
		uint64_t PassKey = 0;		// LIGHTMAP_PASS: vertex buffer + transform (Relit_Pass_Key): finds the passes over it
		uint64_t PassGeometry = 0;	// LIGHTMAP_PASS: its triangles (RtRelitTriangles)
		uint32_t PassFirst = 0, PassCount = 0;	// LIGHTMAP_PASS: its vertex range in the buffer
		uint32_t PassUv = 0;		// LIGHTMAP_PASS: the UV set the BLAS keeps as its second set (the lightmap pass must use it)
		bool Gi = false;			// dynamically lit with the FFP ambient term ray traced indirect lighting replaces
		uint32_t GiFlags = 0;		// RT_MATERIAL_*_VERTEX: material colours taken from the vertex colour
		float BumpScale = 1.0f;
		VkImageView NormalMap = VK_NULL_HANDLE;	// the setup's normal map of the relit picture (Generated normal maps; RtMaterial.normal_texture)
		float ParallaxDepth = 0.0f;	// its relief depth (the setup's cm, stage 0 only; Rt_Write_Materials makes RtMaterial.parallax_depth in m)
		float SunRatio = 0.0f;		// sunlit dynamic draws: sun diffuse / the rest of the draw's light
		float Skin = 0.0f;			// skin share of its picture (vk_skin.h; 0 with SkinShading off): RtMaterial.flags bits 16-23
		float Diffuse[3] = {}, Ambient[3] = {};	// FFP material diffuse, ambient term (global ambient x material ambient)
	};
	struct RtFrameData
	{
		VkAccelerationStructureKHR Tlas = VK_NULL_HANDLE;
		RtBuffer TlasStorage;
		RtBuffer Scratch;
		RtBuffer BlasScratch;	// BLAS batch scratch, kept while it stays small (RT_BLAS_SCRATCH_POOL)
		RtBuffer Instances;
		RtBuffer Materials;		// RtMaterial per instance (set 1, binding 0)
		RtBuffer Lights;			// header + RtLight per local light (set 1, binding 2)
		RtBuffer LightGrid;		// RtLightGrid (set 1, binding 3)
		RtBuffer Stats;			// relighting exposure sums (set 1, binding 4)
		RtBuffer StatsRead;		// a copy of them for the CPU, read when the slot comes round
		unsigned StatsCut = 0;	// RtCameraCuts when those sums were measured (vk_rt_exposure.h)
		RtBuffer Smoke;			// volumetric smoke particles (rt_smoke.comp, by device address)
		VkDescriptorSet MaterialSet = VK_NULL_HANDLE;
		bool TlasBuilt = false;	// the TLAS holds a scene (lit particles read it until the next rebuild)
		std::vector<std::pair<VkAccelerationStructureKHR, RtBuffer>> DeferredAs;	// freed when this slot comes round again
	};
	struct RtFrameStats
	{
		uint32_t Instances = 0, Triangles = 0, BuiltBlases = 0, Refits = 0, BuiltTriangles = 0, DeferredBlases = 0, AlphaTested = 0, Dynamic = 0, BadTransforms = 0, BadVertices = 0, OtherCamera = 0, Transient = 0, Persistent = 0, Sunlit = 0, AlphaInstances = 0, AlphaTextures = 0, EnvDraws = 0, EnvMarked = 0, EnvSkipped = 0, Water = 0, Reflective = 0, Textures = 0, GiInstances = 0, LightmapReceivers = 0, LightmapSplits = 0, Lights = 0, Emissive = 0;
		uint64_t BuiltScratch = 0;		// scratch bytes of this frame's BLAS batch
	};
	bool RtEnabled = false;
	int RtDebugView = 0;			// OPENW3D_RT_DEBUG: 1 colour check, 2 numbers
	bool RtTlasValid = false;
	bool RtIdleSkip = true;			// OPENW3D_RT_IDLE_SKIP=0: build the TLAS every frame, even when no pass traces
	uint32_t RtFrameCounter = 0;
	double RtFrameSeconds = 0.0;		// steady clock at Rt_Begin_Frame: how long the RT scene keeps geometry (vk_rt_residency.h)
	bool RtKeepPressure = false;		// a device-local heap is near its budget: the short keep window
	// How long geometry the camera stopped drawing is kept (the RT scene, the kept shadow casters, the tree crowns, the
	// geometry names): seconds, OPENW3D_RT_KEEP_SECONDS (vk_rt_residency.h).
	RtKeepPolicy RtKeep = Rt_Keep_Policy(getenv("OPENW3D_RT_KEEP_SECONDS"));
	// Has something last used at frame last_frame (of the counter frame counts), at RtFrameSeconds last_seconds, expired?
	bool Keep_Expired(uint64_t frame, uint64_t last_frame, double last_seconds, bool pressure = false) const
	{
		return Rt_Keep_Expired(RtKeep, pressure, uint32_t(frame), uint32_t(last_frame), RtFrameSeconds, last_seconds);
	}
	double RtKeepLogSeconds = 0.0;		// last "RT keep" log line
	// Static BLASes freed by the keep window, and how many of them were drawn again and rebuilt (since the RT start).
	uint32_t RtEvictedStatic = 0, RtRebuiltStatic = 0;
	std::unordered_set<uint64_t> RtEvictedKeys;
	VkDeviceSize RtScratchAlignment = 256;
	uint64_t RtScratchBudget = 0;		// BLAS batch scratch per frame (vk_rt_blas_batch.h), 0 = unlimited; halved when a batch gets none
	std::unordered_map<uint64_t, RtBlas> RtBlases;
	std::vector<RtPendingBuild> RtPending;
	std::vector<RtInstanceRecord> RtFrameInstances;
	std::unordered_set<uint64_t> RtInstanceKeys;
	RtFrameData RtFrames[FRAME_COUNT];
	RtFrameStats RtStats;
	GpuImage RtOutput;
	VkDescriptorSetLayout RtSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout RtLayout = VK_NULL_HANDLE;
	VkPipeline RtDebugPipeline = VK_NULL_HANDLE;
	VkPipeline RtLightingPipeline = VK_NULL_HANDLE;	// rt_lighting.comp: shadow + AO rays -> RtMask[0]
	VkPipeline RtLightingPipelineTemporal = VK_NULL_HANDLE;	// the same with the AO ray count for a temporal upscaler
	VkPipeline RtDenoisePipeline = VK_NULL_HANDLE;	// rt_denoise.comp: depth-aware a-trous filter of the mask
	VkPipeline RtCompositePipeline = VK_NULL_HANDLE;	// rt_composite.comp: world colour x mask
	VkDescriptorSetLayout RtMaterialSetLayout = VK_NULL_HANDLE;	// set 1: materials + alpha textures
	VkDescriptorPool RtMaterialPool = VK_NULL_HANDLE;
	VkSampler RtTextureSampler = VK_NULL_HANDLE;	// trilinear, repeat: alpha tests and hit shading
	VkPipeline RtReflectPipeline = VK_NULL_HANDLE;	// rt_reflect.comp: mirror reflections of flagged surfaces
	VkPipeline RtGiPipeline = VK_NULL_HANDLE;		// rt_gi.comp: indirect light on dynamically lit surfaces -> RtGi[0], RtGiTexture
	VkPipeline RtGiDenoisePipeline = VK_NULL_HANDLE;	// rt_denoise.comp in GI mode
	VkPipeline RtGiApplyPipeline = VK_NULL_HANDLE;	// rt_gi_apply.comp: colour + texture x (indirect - ambient)
	GpuImage RtGi[2];				// render res, RGBA16F: rgb indirect - ambient (demodulated), a view distance (-1: none)
	GpuImage RtGiTexture;			// render res, RGBA16F: the surface's texture colour (remodulation)
	float RtGiStrength = 0.0f;		// OPENW3D_RT_GI: indirect lighting strength (0 = off)
	int RtGiSamples = RT_GI_SAMPLES;	// OPENW3D_RT_GI_SAMPLES: rays per pixel (1 with a temporal upscaler, Rt_Gi_Samples)
	float RtGiRange = RT_GI_RANGE;	// OPENW3D_RT_GI_RANGE: ray length (metres)
	int RtGiDebug = 0;				// OPENW3D_RT_GI_DEBUG=1: show the indirect term
	uint32_t RtGlobalAmbient = 0;	// D3DCOLOR of this frame's global ambient (sky radiance of GI misses)
	// Ray traced level lighting (vk_raytrace.cpp, rt_relight.comp): the light on prelit level geometry is
	// recomputed (sun, level lights, one bounce) and the pixel rescaled by new / baked light.
	VkPipeline RtRelightPipeline = VK_NULL_HANDLE;		// rt_relight.comp -> RtRelight[0] (light), RtRelightBaked
	VkPipeline RtRelightApplyPipeline = VK_NULL_HANDLE;	// rt_relight_apply.comp
	VkPipeline RtRelightDetailInPlace = VK_NULL_HANDLE;	// rt_relight.comp DETAIL_ONLY: surface detail straight into the world image
	bool RtRelightDetailOnly = true;	// OPENW3D_RT_RELIGHT_DETAIL_ONLY=0: relighting off goes through the full passes as before
	GpuImage RtRelight[2];			// render res, RGBA16F: rgb light (FFP units), a view distance (-1: not relit)
	GpuImage RtRelightBaked;		// render res, RGBA16F: rgb baked light (vertex colour)
	float RtRelightStrength = 0.0f;	// OPENW3D_RT_RELIGHT: 0 off, 1 full replacement of the bake
	int RtRelightSamples = RT_RELIGHT_SAMPLES;	// OPENW3D_RT_RELIGHT_SAMPLES: bounce rays per pixel (1 with a temporal upscaler, Rt_Relight_Samples)
	float RtRelightBump = 8.0f;		// OPENW3D_RT_RELIGHT_BUMP: surface detail from the textures (0 off)
	float RtRelightAverted = RT_RELIGHT_AVERTED;	// OPENW3D_RT_RELIGHT_AVERTED: sun-averted contrast of relighting (vk_rt_defaults.h, 0 off)
	float RtRelightAvertedFloor = RT_RELIGHT_AVERTED_FLOOR;	// OPENW3D_RT_RELIGHT_AVERTED_FLOOR
	float RtRelightAvertedSky = RT_RELIGHT_AVERTED_SKY;	// OPENW3D_RT_RELIGHT_AVERTED_SKY: sky fill of averted faces
	int RtRelightDebug = 0;			// OPENW3D_RT_RELIGHT_DEBUG: 1 light, 2 new / baked ratio
	// Relit world (RhiEnhancement::RELIT_WORLD, vk_relit_world.h, docs/specs/relit-world.md). RelitWorldOn: the option as the
	// relight runs it (RT only, Read_Rt_Option_Flags); RelitRelight: the relight constants of the mode, with the level's gain
	// (OPENW3D_RELIT_WORLD_GAIN) and blend (OPENW3D_RELIT_WORLD_BLEND), re-evaluated when the level changes
	// (Update_Relit_World_Level). With the option off they are today's constants.
	bool RelitWorldOn = false;
	bool RelitRoomsLit = false;		// Relit world on and RT relighting running (Relit_Rooms_Lit): glowing-light gain and rays
	RelitRelightConstants RelitRelight = Relit_Relight_Constants(false, 1.0f, 0.0f);
	std::string RelitWorldLevel;	// the level RelitRelight was evaluated for; cleared to re-evaluate (and log)
	bool RelitWorldLevelSet = false;
	bool RelitPacked = false;		// the relight pipelines were made with RELIT_WORLD (baked alpha = detail and saturation packed)
	// relit pixels' 1 albedo, 2 new light x gain, 3 bake (Relit world on, RT and probe path)
	int RelitDebug = Relit_Debug_View(std::getenv("OPENW3D_RELIT_DEBUG"));
	float SunColor[3] = { 1.0f, 1.0f, 1.0f };	// SetSunColor
	// Relit world without ray tracing (vk_light_probes.cpp, plan Task 9): the level's probes packed for the GPU
	// (Light_Probes_Gpu_Pack; empty: none), their buffer (made on the next draw that binds it) and an empty one for draws
	// without probes; per frame whether prelit draws use them (RelitProbePath: wanted, no RT relight, sun shadow maps on) and
	// the level's gain, blend and night tint.
	std::vector<uint32_t> RelitProbeWords;
	size_t RelitProbeCount = 0;
	RtBuffer RelitProbeBuffer;
	RtBuffer RelitProbeDummy;
	bool RelitProbeUploadFailed = false;
	bool RelitProbePath = false;
	// PrelitMode 1 on that path: this frame's base passes (Relit_Multi_Pass_Base) as vertex ranges by Relit_Pass_Key. A lightmap
	// pass over one is drawn as the new light instead (Relit_Probe_Pass_Factor; RelitPassDraw while its pipeline is picked).
	struct RelitPassBase { uint32_t First = 0, Count = 0, Uv = 0; };
	std::unordered_map<uint64_t, std::vector<RelitPassBase>> RelitPassBases;
	bool RelitPassDraw = false;
	bool Relit_Note_Pass(uint32_t first_vertex, uint32_t num_vertices);	// true: the current draw is such a lightmap pass
	uint64_t RelitProbeFrame = ~0ull;
	std::string RelitProbeLevel;
	bool RelitProbeLevelSet = false;
	float RelitProbeGain = 1.0f;
	float RelitProbeBlend = 1.0f;
	float RelitProbeTint[3] = { 1.0f, 1.0f, 1.0f };
	float RelitProbeMoon = 1.0f;		// direct term's strength (Relit_Night_Probe_Moon at night)
	float RelitProbeKeep = 1.0f;		// least share of the probe light left without the moon the bake holds (Relit_Night_Probe_Keep at night)
	float RelitProbeFloor = 0.0f;		// probe light at least this x the bake (Relit_Night_Probe_Floor; by day Relit_Room_Probe_Floor)
	float RelitProbeBound = 0.0f;		// probe light at most this x the bake (Relit_Night_Probe_Bake at night, 0 = none; negative by day: rooms only, Relit_Room_Probe_Bake)
	void Release_Relit_Probe_Buffer(bool deferred);		// deferred: the probe buffer only (level change); else both (draw resources gone)
	bool Upload_Relit_Probe_Words(const std::vector<uint32_t> &words, RtBuffer &out);
	VkDescriptorBufferInfo Relit_Probe_Descriptor(void);
	void Update_Relit_Probe_Frame(void);
	// Volumetric fog (vk_volumetric.cpp, --volumetric-fog / OPENW3D_VOLUMETRIC).
	VkPipeline RtVolumetricPipeline = VK_NULL_HANDLE;
	bool VolumetricOn = false;
	float VolumetricDensity = 0.0f;		// extinction per metre (from the level's fog each frame)
	float VolumetricStrength = 2.0f;	// OPENW3D_VOLUMETRIC_STRENGTH
	uint32_t VolumetricFogColor = 0;
	int VolumetricFogQuality = RHI_VOLUMETRIC_FOG_QUALITY_DEFAULT;	// 1 low, 2 medium, 3 high (Rhi_Get_Volumetric_Fog_Quality at creation)
	float VolumetricMaxDistance = 300.0f;
	float RtFogStart = 0.0f, RtFogEnd = 0.0f;	// this frame's world fog range
	// Temporal accumulation of the half-resolution fog (OPENW3D_VOLUMETRIC_TEMPORAL, on by default): per half-res cell
	// the left half holds rgb in-scatter, a transmittance; the right half r the view depth (sky -1), g the frames averaged.
	bool VolumetricTemporal = true;
	GpuImage RtFogHistory[2];
	unsigned RtFogHistoryIndex = 0;
	bool RtFogHistoryValid = false;
	uint32_t RtFogHistoryFrame = 0;		// RtFrameCounter of the frame that wrote it
	unsigned RtFogHistoryCuts = 0;		// RtCameraCuts then (Fog_History_Reusable: no history across a camera cut)
	D3DMATRIX RtFogPreviousVp = {};		// that frame's view-projection
	bool Rt_Ensure_Fog_History(GpuImage &image);
	bool Create_Volumetric_Pipeline(void);
	void Destroy_Volumetric_Pipeline(void);
	void Rt_Volumetric_Pass(VkCommandBuffer cmd);
	void Update_Volumetric_Medium(void);
	// Volumetric fog without ray queries (vk_shadow_fog.cpp): the sun shadowed by the shadow-map cascades, where the RT fog
	// does not run.
	bool ShadowFogOn = false;			// the option (Create_Shadow_Fog_Resources)
	bool ShadowFogTemporal = true;		// OPENW3D_VOLUMETRIC_TEMPORAL
	float ShadowFogStrength = 2.0f;		// OPENW3D_VOLUMETRIC_STRENGTH
	VkDescriptorSetLayout ShadowFogSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout ShadowFogLayout = VK_NULL_HANDLE;
	VkPipeline ShadowFogPipeline = VK_NULL_HANDLE;
	GpuImage ShadowFogHalf;				// the march, one texel per 2 x 2 pixels
	GpuImage ShadowFogHistory[2];		// as RtFogHistory
	unsigned ShadowFogHistoryIndex = 0;
	bool ShadowFogHistoryValid = false;
	uint64_t ShadowFogHistoryFrame = 0;	// FrameNumber of the frame that wrote it
	D3DMATRIX ShadowFogPreviousVp = {};
	float ShadowFogCutEye[3] = {}, ShadowFogCutForward[3] = {};	// last frame's camera (Camera_Cut)
	bool ShadowFogCutValid = false;
	unsigned ShadowFogFrame = 0;		// noise seed
	bool ShadowFogValid = false;		// this frame's world fog (Shadow_Fog_Record_Fog)
	DWORD ShadowFogColor = 0;
	float ShadowFogStart = 0.0f, ShadowFogEnd = 0.0f;
	bool Create_Shadow_Fog_Resources(void);
	void Destroy_Shadow_Fog_Resources(void);
	void Shadow_Fog_Record_Fog(void);
	bool Shadow_Fog_Ensure(GpuImage &image, unsigned width, unsigned height);
	void Shadow_Fog_Pass(VkCommandBuffer cmd);
	// Volumetric smoke (vk_smoke.cpp, --volumetric-smoke / OPENW3D_SMOKE): smoke / dust particles as volumes.
	VkPipeline RtSmokePipeline = VK_NULL_HANDLE;
	bool SmokeOn = false;
	float SmokeDensity = 3.5f;		// OPENW3D_SMOKE_DENSITY: extinction scale (a view ray crosses fewer particles than stacked sprites)
	float SmokeAlbedo = 0.85f;		// OPENW3D_SMOKE_ALBEDO
	float SmokeSunG = 0.35f;		// OPENW3D_SMOKE_SUN_G: forward scattering of sunlight
	float SmokeNoiseScale = 1.1f;	// OPENW3D_SMOKE_NOISE_SCALE: billow frequency per metre
	float SmokeCoverage = 1.5f;		// OPENW3D_SMOKE_COVERAGE: how fast the plume turns solid inwards
	float SmokeErosion = 1.0f;		// OPENW3D_SMOKE_EROSION: how much the noise eats into it
	float SmokeContrast = 0.9f;		// OPENW3D_SMOKE_CONTRAST: density / brightness variation of the billows
	float SmokeFlashShadow = 1.0f;	// OPENW3D_SMOKE_FLASH_SHADOW: blast light dimmed by the plume between (0 = off, vk_smoke_flash.h)
	float SmokeFlashShadowDay = 1.0f;	// OPENW3D_SMOKE_FLASH_SHADOW_DAY: share of that occlusion by day (0 = the old daytime look)
	float SmokeSunDepth = 0.05f;		// OPENW3D_SMOKE_SUN_DEPTH: falloff of the sun into a deep cloud (0 = off, vk_smoke_sun.h)
	float SmokeSunSide = 1.0f;		// OPENW3D_SMOKE_SUN_SIDE: light and dark side of the billows by day (0 = off, vk_smoke_sun.h)
	uint32_t SmokeFrames = 0;
bool SmokeHalf = false;			// last frame marched at half resolution (vk_smoke_half.h hysteresis)
	std::vector<RhiVolumeParticle> RtSmokeParticles;	// this frame's, from AddVolumeParticles
	GpuImage RtFogHalf;				// half res each way (Rt_Ensure_Half_Image): volumetric fog / smoke march, in-scatter, transmittance (a)
	bool Create_Smoke_Pipeline(void);
	void Destroy_Smoke_Pipeline(void);
	void Rt_Smoke_Pass(VkCommandBuffer cmd);
bool Smoke_Half_Resolution(const float *eye, float &fire, float &smoke);
	// Fire, sparks, dust rings, heat shimmer (vk_fire.cpp, with --hdr / OPENW3D_FIRE).
	struct FireRing { RhiBlast Blast; float Born; uint32_t Seed; };
	bool FireOn = false;
	float FireTime = 0.0f;			// game time (s)
	float FireSparkTime = 0.0f;		// the sparks have moved up to here
	float FireSparksUntil = 0.0f;	// some may be alive until then
	float FireShimmer = 1.0f;		// OPENW3D_FIRE_SHIMMER
	uint32_t FireNextSpark = 0, FireSeed = 0;
	uint32_t FireParticles = 0;		// in this frame's smoke buffer, if any of them is fire
	std::vector<FireRing> FireRings;
	std::vector<RhiBlast> FireBlasts;	// new ones, waiting for their sparks
	RtBuffer FireNoise;					// value noise lattice (rt_smoke.comp NoiseRef)
	RtBuffer FireSparks;				// the sparks' state (rt_sparks.comp)
	RtBuffer FireSpawns[FRAME_COUNT];	// this frame's new ones
	VkPipeline FireSparkSim = VK_NULL_HANDLE;
	VkPipelineLayout FireLayout = VK_NULL_HANDLE;
	std::unordered_map<uint64_t, VkPipeline> FirePipelines;
	VkQueryPool FireQueries = VK_NULL_HANDLE;	// OPENW3D_RT_LOG: GPU time of the smoke and fire passes
	bool FireQueryWritten[FRAME_COUNT] = {};
	void Fire_Timestamp(VkCommandBuffer cmd, bool end);
	void Create_Fire(void);
	void Destroy_Fire(void);
	void Fire_Add_Dust(void);
	VkPipeline Fire_Spark_Pipeline(void);
	void Fire_Sparks_Pass(VkCommandBuffer cmd);
	// Grass (vk_grass.cpp, --grass / OPENW3D_GRASS).
public:
	struct GrassDraw			// a static level draw of this frame
	{
		uint64_t Key;			// its geometry and place: layers of one surface share it
		uint64_t Shape;			// its geometry alone
		bool Blend, Wide;
		int Type;				// GRASS_TYPES index, -1: neither grass nor tiberium
		Texture *Ground;
		const Buffer *Vertices, *Indices;
		uint32_t Stride, FirstVertex, NumVertices, MinIndex, StartIndex, IndexCount;
		uint32_t ColorOffset, UvOffset;		// 0: none
		D3DMATRIX World;
		// Lit at run time, not prelit (only recorded with the scatter probe on, for C&C_Glacier_Flying): grows no grass;
		// scatter takes the light of the ground from its lamps and material (vk_scatter_place.h Scatter_Lit_Light).
		bool Lit = false;
		uint32_t NormalOffset = 0;		// 0: none (then the triangle's normal)
		uint32_t VertexColorOffset = 0;	// 0: none; its vertex colour (material colours, a blended layer's alpha)
		std::shared_ptr<const ScatterLighting> Lighting;	// captured while scatter still plants it
	};
public:
	struct GrassTuft			// grass.vert, tiberium.vert inputs
	{
		float position[3];
		int8_t normal[4];	// w: grass only, the share of the height cut at a wall foot (127 = all; vk_scatter_place.h)
		float uv[2];
		uint32_t color;		// ground vertex colour (D3DCOLOR), alpha = how much grass grows here (tiberium: size)
		uint16_t rank;		// place in its cell's drawing order: distance thins out the last ones
		uint16_t seed;
	};
	// A ground clutter instance (scatter.vert): the tuft and, on opaque rock, the smooth normal and reach of the rock at
	// its place (snorm, vk_displace.h Displace_Pack_Place; all 0 elsewhere), so it rides on displaced rock (td-3972f5).
	struct ScatterInstance
	{
		GrassTuft Tuft;
		int8_t Rock[4];
	};
private:
	struct GrassCell { float Centre[3]; float Radius; uint32_t First, Count; };
	struct GrassPatch			// the tufts of one grass layer
	{
		VkBuffer Buffer = VK_NULL_HANDLE;
		VmaAllocation Allocation = nullptr;
		uint8_t *Mapped = nullptr;	// write only
		bool Crystal = false;		// tiberium shards, not grass
		bool Touched = false;		// written since the last flush
		float Lo[2] = {}, Hi[2] = {};
		std::vector<GrassCell> Cells;
		std::vector<float> Roots;	// positions, for geometry that turns up later and covers them
		std::vector<uint8_t> Alive;
		std::vector<int8_t> Short;	// each tuft's normal[3]: the share of its height cut at a wall foot (Scatter_Grass_Shorten)
		// Planting spread over frames (vk_grass_budget.h): drawn only once complete.
		bool Planting = false;		// begun, not complete
		uint32_t NextTriangle = 0;	// where the next step goes on
		uint32_t Random = 0;		// the random sequence, carried over between steps
		size_t CoverStart = 0;		// GrassCover when planting began: cover that turns up later is applied at the end
		double PlantMs = 0.0;		// CPU time of all steps (logged)
		std::vector<GrassTuft> Planted;	// so far
		std::vector<uint32_t> PlantedRock;	// each one's rock (GrassRock), as Planted
		// The fringe at the foot of steep green faces (vk_grass_foot.h, Grass_Plant_Foot): a patch of its own per layer.
		bool Foot = false;
		bool FootStale = true;		// to be planted (again): grassy ground near it turned up since
		float FootLo[3] = {}, FootHi[3] = {};	// box of the layer's steep faces, grown by the reach
	};
	struct GrassTriangle { float P[9]; };
	bool GrassOn = false;
	bool MaterialsOn = false;		// RhiEnhancement::MATERIALS / OPENW3D_MATERIALS: generated materials in shading (vk_materials.h)
	unsigned MaterialTextures = 0;	// textures named so far that have a generated material (logged)
	bool ViewModelShadowsOn = true;	// RhiEnhancement::VIEWMODEL_SHADOWS, read each frame (vk_rt_instance.h Rt_Contains_Eye, Shadow_Map_Casts)
	bool SkinOn = false;			// RhiEnhancement::SKIN_SHADING / OPENW3D_SKIN_SHADING: subsurface scattering on skin (vk_skin.h)
	unsigned SkinTextures = 0;		// textures named so far whose material map has skin (logged)
	bool DetailOn = false;			// RhiEnhancement::DETAIL_TEXTURES / OPENW3D_DETAIL_TEXTURES: close-range detail tiles (vk_detail.h)
	unsigned DetailTextures = 0;	// textures named so far that get a detail tile (logged)
	float GroundDetail = 0.0f;		// OPENW3D_GROUND_DETAIL: strength of the fine detail on soil and rock up close
	float GrassDensity = 30.0f;		// OPENW3D_GRASS_DENSITY: tufts per square metre
	float GrassDistance = 110.0f;	// OPENW3D_GRASS_DISTANCE (m)
	float GrassHeightScale = 1.0f;	// OPENW3D_GRASS_HEIGHT
	std::vector<GrassDraw> GrassDraws;
	std::unordered_map<uint64_t, GrassPatch> GrassPatches;
	std::unordered_set<uint64_t> GrassSeen;			// cover draws already added
	std::unordered_map<uint64_t, uint32_t> GrassPlaces;	// how many places each cover geometry was seen at
	std::unordered_set<uint64_t> GrassStatic;		// cover draws taken as static (their walls go to the scatter)
	std::vector<GrassTriangle> GrassCover;
	std::unordered_map<int64_t, std::vector<uint32_t>> GrassCoverCells;
	// For the fringe at wall feet (vk_grass_foot.h): the grassy ground seen so far (cells of GRASS_COVER_CELL, each triangle
	// in all its box grown by the reach touches) and the painted weight at the corners of steep green faces.
	std::vector<GrassTriangle> GrassFeet;
	std::unordered_map<int64_t, std::vector<uint32_t>> GrassFeetCells;
	std::unordered_map<uint64_t, float> GrassGreen;		// by place (Grass_Place_Key)
	std::unordered_set<uint64_t> GrassFeetSeen;			// layers taken
	size_t GrassTufts = 0;
	size_t GrassPartialTufts = 0;	// in surfaces planted in part (count against GRASS_MAX_TUFTS)
	double GrassPlantBudget = 3.0;	// OPENW3D_GRASS_PLANT_MS: planting time per frame (vk_grass_budget.h), 0 = all at once
	double GrassPlantSpent = 0.0;	// in GrassPlantFrame
	uint64_t GrassPlantFrame = ~0ull;
	bool GrassPlantBudgetFromEnv = false;	// OPENW3D_GRASS_PLANT_MS set
	bool GrassPlantAtOnce = false;			// SetSpreadWorkAtOnce: render capture stills (also eye adaptation, vk_hdr.cpp)

	// Tiberium fields (vk_grass.cpp): every piece of ground seen so far, and what is made from all of them.
	struct TibTriangle { float P[9]; float Color[9]; float Weight[3]; float N[3]; };
	struct TibSoil { Texture *Image = nullptr; std::string Name; float Map[6] = {}; };	// Map: world xy -> its uv
	struct TibPiece
	{
		std::vector<TibTriangle> Triangles;
		float Lo[3], Hi[3];
		bool Opaque, Cracked;
		int Base = -1, Soil = -1;		// TibSoils: the layer painted under this piece; what the field is made of
		bool Sure = false;				// that is settled
	};
	struct TibCluster { float Position[3]; float Strength; };
	std::vector<TibPiece> TibPieces;
	std::unordered_map<uint64_t, size_t> TibPieceOf;	// by Tib_Piece_Key
	std::vector<TibSoil> TibSoils;
	std::vector<TibCluster> TibClusters;
	std::vector<uint32_t> TibCells;		// one texel per cell of the cluster grid, wrapping around
	GpuImage TibMap;
	bool TibDirty = false, TibMapValid = false;
	uint64_t TibSoilFrame = 0;
	uint32_t TibSoilTries = 0;
	float ShardDistance = 45.0f;	// further away clusters thin out (m); shrinks when there are too many triangles
	// Trees and bushes (vk_trees.cpp, with the Grass option; OPENW3D_TREES).
	static int Tree_Kind(const std::string &name);
	struct TreeMesh				// the fuller crown made from one draw's cards (a trunk: only its box)
	{
		VkBuffer Buffer = VK_NULL_HANDLE;
		VmaAllocation Allocation = nullptr;
		VkDeviceSize IndexOffset = 0;
		uint32_t IndexCount = 0;
		float Lo[3] = {}, Hi[3] = {};
		float Color[3] = { 1.0f, 1.0f, 1.0f };		// average vertex colour
		float Branch = 0.0f;		// movement of the branch tips (m)
		float Cover[8] = {};		// per mip of the picture (Tree_Coverage)
		const Texture *CoverOf = nullptr;
		UINT CoverSize = 0;
		bool Built = false;
		std::vector<float> Positions, Normals, Uvs;		// for the ray traced scene
		std::vector<uint32_t> Indices;
	};
	struct TreeSite { float X = 0.0f, Y = 0.0f, Foot = 1e30f, Sway = 0.0f; bool Leaves = false; };	// one standing tree
	struct TreeDraw				// leaves of this frame
	{
		uint64_t Mesh = 0;
		Texture *Image = nullptr;
		VkSampler Sampler = VK_NULL_HANDLE;
		D3DVIEWPORT9 Viewport = {};
		std::vector<uint8_t> Constants;
	};
	struct TreeShadow			// a tree's crown as a sun shadow map caster, kept while it is out of view (vk_shadowmap.cpp)
	{
		uint64_t Mesh = 0;
		D3DMATRIX World = {};
		TreeSite Site;
		VkImageView Texture = VK_NULL_HANDLE;
		VkSampler Sampler = VK_NULL_HANDLE;
		float AlphaRef = 0.5f;
		uint64_t LastFrame = 0;
		double LastSeconds = 0.0;		// RtFrameSeconds of LastFrame
	};
	struct TreeInstance			// a tree's part in the ray traced scene, kept while it is out of view
	{
		RtInstanceRecord Record;
		D3DMATRIX World = {};
		TreeSite Site;
		uint32_t LastFrame = 0;
		double LastSeconds = 0.0;		// RtFrameSeconds of LastFrame
	};
	class TreeSway				// leans a trunk's draw with the wind while it lives
	{
	public:
		TreeSway(Device &device, UINT first_vertex, UINT num_vertices);
		~TreeSway();
	private:
		Device &Dev;
		TreeSite *Site = nullptr;
		D3DMATRIX World, Delta;
		bool Moving = false;
		size_t Instances = 0;
	};
	bool TreesOn = false;
	std::unordered_map<uint64_t, TreeMesh> TreeMeshes;
	std::unordered_map<uint64_t, TreeSite> TreeSites;
	std::unordered_map<uint64_t, TreeInstance> TreeKept;
	std::vector<TreeDraw> TreeDraws;
	float TreeTime = -100.0f, TreeTimeBefore = 0.0f;
	uint64_t TreeTimeFrame = ~0ull, TreeQueryFrame = ~0ull;
	VkDescriptorSetLayout TreeSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout TreeLayout = VK_NULL_HANDLE;
	std::unordered_map<uint64_t, VkPipeline> TreePipelines;
	VkQueryPool TreeQueries = VK_NULL_HANDLE;	// GPU time of the pass (OPENW3D_TREES_LOG)
	bool TreeQueryWritten[FRAME_COUNT] = {};
	bool Create_Tree_Resources(void);
	void Destroy_Tree_Resources(void);
	void Tree_Clear(void);
	void Tree_Lean(const TreeSite &site, float now[2], float before[2]);
	TreeSite &Tree_Find_Site(const D3DMATRIX &world, const float lo[3], const float hi[3]);
	static void Tree_Coverage(Texture &texture, uint32_t ref, float cover[8]);
	void Tree_Build(TreeMesh &mesh, const uint8_t *vertices, uint32_t stride, uint32_t uv_offset, uint32_t count, const uint8_t *indices,
		bool wide, uint32_t index_count, uint32_t min_index, int kind);
	bool Tree_Draw(UINT first_vertex, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count);
	void Tree_Keep(uint64_t key, const RtInstanceRecord &record, const D3DMATRIX &world, const TreeSite &site);
	void Tree_Trace(void);
	void Tree_Forget_View(VkImageView view);
	void Tree_Shadow_Forget_Dead(void);
	void Tree_Shadow_Casters(void);
	std::unordered_map<uint64_t, TreeShadow> TreeShadows;	// crowns that cast into the sun shadow maps (no RT)
	std::vector<VkImageView> ShadowDeadViews;		// views of images being destroyed while tree crowns cast (DeferredMutex)
	VkPipeline Tree_Pipeline(bool motion);
	void Tree_Draw_All(void);
	uint64_t Grass_Draw_Key(uint32_t start_index, uint32_t index_count) const;
	static uint64_t Tib_Piece_Key(uint64_t draw_key, bool blend) { return draw_key * 31u + (blend ? 1u : 0u); }
	void Tib_Add_Piece(const GrassDraw &draw, const std::vector<const GrassDraw *> &later, const GrassDraw *base);
	int Tib_Add_Soil(const GrassDraw &draw, const float p[9], const uint8_t *const vertex_of[3]);
	void Tib_Open_Edges(std::vector<std::array<float, 5>> &edges) const;
	void Tib_Find_Soils(void);
	void Tib_Rebuild(void);
	void Tib_Add_Lights(const float eye[3]);
	void Tib_Clear(void);
	float GrassTime = -100.0f, GrassTimePrevious = 0.0f;
	uint64_t GrassTimeFrame = ~0ull;
	D3DMATRIX GrassProjection = {};
	uint64_t GrassStateFrame = ~0ull;	// the frame a grass draw set GrassProjection and the fog (else any ground draw for scatter)
	D3DVIEWPORT9 GrassViewport = {};
	DWORD GrassFogColor = 0;
	float GrassFog[4] = {};
	GpuImage GrassHeight;			// render res, R16F: a blade pixel's height above the ground (0: no grass)
	uint64_t GrassHeightFrame = ~0ull;	// the frame it was written in
	VkDescriptorSetLayout GrassSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout GrassLayout = VK_NULL_HANDLE;
	VkSampler GrassSampler = VK_NULL_HANDLE;
	VkBuffer GrassIndices = VK_NULL_HANDLE;
	VmaAllocation GrassIndicesAllocation = nullptr;
	uint32_t GrassFirstIndex[6] = {}, GrassIndexCount[6] = {};	// grass, tiberium: three levels of detail each
	std::unordered_map<uint64_t, VkPipeline> GrassPipelines;
	VkQueryPool GrassQueries = VK_NULL_HANDLE;	// GPU time of the pass (OPENW3D_GRASS_LOG)
	bool GrassQueryWritten[FRAME_COUNT] = {};
	bool Create_Grass_Resources(void);
	void Destroy_Grass_Resources(void);
	bool Grass_Create_Buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkBuffer &buffer, VmaAllocation &allocation, uint8_t *&mapped);
	void Grass_Clear(void);
	void Grass_Record_Draw(UINT first_vertex, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count);
	void Grass_Add_Cover(const GrassDraw &draw);
	void Grass_Store(GrassPatch &patch, std::vector<GrassTuft> &tufts, uint32_t random, std::vector<uint32_t> *rocks = nullptr);
	bool Grass_Plant(GrassPatch &patch, const GrassDraw &draw, const std::vector<const GrassDraw *> &later);
	void Grass_Add_Feet(const GrassDraw &draw, const std::vector<const GrassDraw *> &later);
	bool Grass_Plant_Foot(GrassPatch &patch, const GrassDraw &draw, const std::vector<const GrassDraw *> &later);
	bool Grass_Point_Covered(const float *point) const;
	float Grass_Green_At(const float *place) const;		// painted grass at a corner of a steep face, 0 none
	void Grass_Cover_Patch(GrassPatch &patch, const float *p);
	void Grass_Draw(void);
	// Ground clutter (vk_scatter.cpp; RhiEnhancement::GROUND_CLUTTER, on by default; needs grass on).
	ScatterState *Scatter = nullptr;
	static_assert(FRAME_COUNT == 2, "ScatterState::QueryWritten");
	bool MultiDrawIndirect = false;		// multiDrawIndirect and drawIndirectFirstInstance enabled
	void Create_Scatter(void);
	void Destroy_Scatter(void);
	void Scatter_Clear(void);
	void Scatter_Add_Walls(const GrassDraw &draw);
	bool Scatter_Plant_Surface(ScatterSurface &surface, const GrassDraw &draw, const GrassDraw *const tops[], int top_count);
	void Scatter_Store(std::vector<ScatterItem> &items, uint32_t random);
	void Scatter_Add_Ground(const ScatterGround &ground);
	void Scatter_Near_Walls(const float *p, uint32_t first, std::vector<uint32_t> &out);
	int8_t Scatter_Grass_Short_At(const float *p, uint32_t first) const;
	void Scatter_Shorten_Grass(uint32_t first);
	void Scatter_Unshorten_Grass(void);
	uint32_t Scatter_Band_Step(const ScatterGround &g, const std::vector<uint32_t> &walls, uint32_t &random, ScatterCursor &cursor,
		uint32_t max_candidates, std::vector<ScatterItem> &out);
	uint32_t Scatter_Emit(const ScatterGround &g, const float *point, const float *b, int kind, const uint8_t *wall_color, uint32_t &random,
		std::vector<ScatterItem> &out);
	bool Scatter_Plant(void);
	bool Scatter_Needs_Light(uint64_t key) const;
	std::shared_ptr<const ScatterLighting> Grass_Draw_Lighting(void) const;
	void Scatter_Before_Pass(VkCommandBuffer cmd);
	void Scatter_Draw(VkCommandBuffer cmd, VkPipeline pipeline, VkPipeline shadow_pipeline, VkDeviceSize frame_offset, VkDeviceSize frame_size,
		const VkDescriptorImageInfo &shadow_map, const VkDescriptorBufferInfo &shadow_state, const float eye[3], const D3DMATRIX &v, const D3DMATRIX &proj);

	// Traces: tracks, footprints, scorch marks, bullet holes (vk_traces.cpp; the "Bump maps" option, OPENW3D_TRACES).
	bool HasTraces(void) const override { return TracesOn; }
	int AddTrace(const RhiTrace &trace, int id) override;
	bool TracesOn = false;
	struct TracesState;
	TracesState *TraceData = nullptr;
	void Create_Traces(void);
	void Destroy_Traces(void);
	void Traces_Clear(void);
	void Traces_Draw(void);
	bool Traces_New(void) const;		// this frame drew marks that are new (rhi_trace_fresh.h)
	void Traces_Trample_Upload(void);
	GpuImage *Traces_Trample(void);		// grass pressed flat by tracks and feet (grass.vert); nullptr: none
	VkPipeline Trace_Pipeline(bool embers);

	VkPipeline Grass_Pipeline(int kind);		// 0 grass, 1 tiberium, 2 its mist, 3 scatter (vk_scatter.cpp)
	// Dynamic lights (vk_dynlight.cpp, --dynamic-lights / OPENW3D_DYNAMIC_LIGHTS): muzzle flashes, explosions.
	VkPipeline RtDynLightPipeline = VK_NULL_HANDLE;
	bool DynamicLightsOn = false;
	float DynamicLightStrength = 1.0f;		// OPENW3D_DYNAMIC_LIGHT_STRENGTH
	uint32_t RtFrameDynamicLights = 0;		// how many follow the level's lights in this frame's light buffer
	// Emissive surfaces as lights (--emissive-lights / OPENW3D_EMISSIVE_LIGHTS): self-lit draws (emissive
	// material or vertex colour) and unlit draws of glowing textures, one light each at their centre,
	// the strongest near the camera go with the dynamic lights.
	// vk_emissive_pick.h: the level's (SetLevelGlows) and this frame's draws.
	using RtEmissiveCandidate = vkrhi::RtEmissiveCandidate;
	bool EmissiveLightsOn = false;
	float EmissiveStrength = 0.4f;			// OPENW3D_EMISSIVE_STRENGTH
	float CeilingFixtureGain = RT_CEILING_FIXTURE_GAIN;		// OPENW3D_EMISSIVE_CEILING (vk_ceiling_fixture.h)
	float CeilingFixtureDrop = RT_CEILING_FIXTURE_DROP;		// OPENW3D_EMISSIVE_CEILING_DROP
	float RelitEmissiveGain = RELIT_EMISSIVE_GAIN;			// OPENW3D_RELIT_EMISSIVE_GAIN (Relit world only, Rt_Emissive_Gain)
	float RelitEmissiveCap = RELIT_EMISSIVE_CAP;			// OPENW3D_RELIT_EMISSIVE_CAP (Relit world only, Relit_Glow_Roll_Off; 0 none)
	float RelitGlowBake = RELIT_GLOW_BAKE;					// OPENW3D_RELIT_GLOW_BAKE (Relit world only, Relit_Glow_Bake_Bound; 0 none)
	std::vector<RtEmissiveCandidate> RtEmissive;	// this frame's
	std::vector<RhiLevelGlow> RtLevelGlows;				// the level's glowing surfaces (SetLevelGlows)
	std::vector<RtEmissiveCandidate> RtLevelEmissive;	// their lights, at RtLevelEmissiveStrength
	float RtLevelEmissiveStrength = -1.0f;				// the EmissiveStrength they were made with (-1: to make)
	void Rt_Make_Level_Emissive(void);
	const void *DrawObject = nullptr;	// mesh being drawn (SetMotionObject)
	void Rt_Add_Emissive(Texture *texture, const D3DMATRIX &world, const float lo[3], const float hi[3], const float tint[3]);
	// OPENW3D_EMISSIVE_LOG=1: once per surface near the camera with bright texels, why it is or is not a glowing surface.
	void Rt_Log_Emissive_Candidate(size_t vertex_begin, UINT num_vertices, uint64_t reflect_key);
	// OPENW3D_RELIT_LOG=1: once per unlit surface and pass setup near the camera, its stages, bake and whether it is relit.
	void Rt_Log_Relit_Draw(size_t vertex_begin, UINT num_vertices, uint64_t reflect_key);
	RelitDrawStages Rt_Draw_Stages(bool has_color);	// the current draw's stages as vk_relit_world.h reads them
	RelitBakeSource Rt_Bake_Source(bool has_color);	// which bake the current draw multiplies (vk_relit_world.h)
	bool Relit_Lit_Vertex_Bake(bool has_color);		// Relit world on and a lit level draw whose colour is the vertex colour alone
	RelitPassStates Rt_Pass_States(void);			// the current draw as a later pass of a multi-pass material
	RelitRgb Rt_Lit_Bake_Scale(void);				// the current lit material's colour without its lights' diffuse
	// Water (vk_water.cpp, --water / OPENW3D_WATER).
	VkPipeline RtWaterPipeline = VK_NULL_HANDLE;
	bool WaterOn = false;
	float WaterWaves = 1.0f;		// OPENW3D_WATER_WAVES
	float WaterClarity = 4.0f;		// OPENW3D_WATER_CLARITY (m)
	// Raster water (vk_water_raster.h, ffp.frag special material 9): the option (Read_Surface_Flags), on its own when the ray
	// traced water is not running (Water_Raster_Active). The water planes it found, by draw (Water_Raster_Plane).
	bool WaterWanted = false;
	std::unordered_map<uint64_t, bool> WaterPlanes;
	// Wet sand along shores (vk_shore.h, ffp.frag Shore_Wet): the water bodies of this level, gathered from the water planes
	// Water_Raster_Plane finds (on both water paths), and the strength (OPENW3D_SHORE_WET, 0 off).
	std::vector<ShoreBody> ShoreBodies;
	float ShoreStrength = 1.0f;
	ShoreBody ShorePicked[SHORE_MAX_BODIES] = {};		// the nearest bodies, once per frame (Shore_Pick)
	int ShorePickedCount = 0;
	uint64_t ShorePickedFrame = ~0ull;
	// The distance map (vk_shore.h SHORE_MAP_*, ffp.frag through particle_depth): over all bodies' boxes, which cells have
	// ground under a body's water, from the triangles of the prelit draws (each draw once); the distances as a texture.
	std::unordered_set<uint64_t> ShoreSeenDraws;
	std::vector<uint8_t> ShoreSeeds;
	float ShoreMapOrigin[2] = {};
	float ShoreMapCell = 1.0f;
	int ShoreMapSize[2] = {};
	size_t ShoreMapBodies = 0;		// bodies the grid was laid out for
	bool ShoreMapDirty = false;
	uint64_t ShoreMapNextBuild = 0;
	// The texels are made on a worker (Shore_Make_Map: ~1.5 ms for C&C_Islands, so no hitch while new ground turns up) and
	// uploaded on the render thread; the map as uploaded has its own origin and size (a new body can change the layout).
	struct ShoreMapTexels { std::vector<uint8_t> Texels; int Size[2]; float Origin[2]; float Cell; double Ms; };
	static ShoreMapTexels Shore_Make_Map(std::vector<uint8_t> seeds, int w, int h, float origin_x, float origin_y, float cell);
	std::future<ShoreMapTexels> ShoreMapJob;
	GpuImage ShoreMap;
	float ShoreShownOrigin[2] = {};
	float ShoreShownExtent[2] = { 1.0f, 1.0f };
	void Shore_Update_Map(void);
	void Shore_Upload_Map(const ShoreMapTexels &map);
	void Shore_Reset(void);
	unsigned WaterRasterDraws = 0;		// logged
	bool Water_Raster_Plane(uint64_t key, const uint8_t *vertices, UINT stride, UINT count);
	bool Create_Water_Pipeline(void);
	void Destroy_Water_Pipeline(void);
	void Rt_Water_Pass(VkCommandBuffer cmd);
	// Sky and weather (vk_weather.cpp): clouds with the Clouds option (OPENW3D_CLOUDS), with or without ray tracing; their
	// shadows on the ground and wet ground (WaterOn, OPENW3D_WET) in the RT weather pass.
	VkSampler CloudSampler = VK_NULL_HANDLE;	// trilinear, repeat: the noise picture in the sky shader
	VkDescriptorSetLayout WeatherSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout WeatherLayout = VK_NULL_HANDLE;
	VkPipeline WeatherPipeline = VK_NULL_HANDLE;
	RtBuffer WeatherBuffers[FRAME_COUNT];
	GpuImage CloudNoise;
	GpuImage CloudBlue;		// the blue noise tile (vk_clouds.h Cloud_Blue_Texels): where each sky pixel's cloud steps start
	std::vector<uint8_t> CloudCoarse;	// a small copy of it for GetSunThroughClouds
	RhiWeather Weather;
	bool CloudsOn = false, WetOn = false, WeatherValid = false;
	uint64_t CloudDrawFrame = ~0ull;
	bool Create_Clouds(void);
	bool Create_Weather(void);
	void Destroy_Weather_Pass(void);
	void Destroy_Weather(void);
	void Destroy_Clouds(void);
	int Weather_Sky_Draw(const Texture *texture);
	bool Sun_Disc_Hdr(void) const;
	void Weather_Sky_Constants(int kind, const float eye[3], float fall[12], float toward[4], float away[4], float clear[8]) const;
	void Weather_Strengths(float &shadow, float &wetness) const;
	void Rt_Weather_Pass(VkCommandBuffer cmd);
	// Waterfalls (vk_water.cpp): what the sheet's shading, its mist and its foam need to know of a mesh.
	static const unsigned FALL_LINES = 5;
	struct FallMesh
	{
		bool Steep = false;				// falls (not a flat stretch of creek)
		bool Moving = false;			// its texture scrolls (some windows use the creek picture too)
		bool FlowV = true;				// the texture axis it flows along
		float Sign = 1.0f;				// +1: that coordinate grows downstream
		float CrossLo = 0.0f, CrossHi = 1.0f, CrossMetres = 1.0f, FlowMetres = 1.0f;	// range and metres per unit
		float Lo[3] = {}, Hi[3] = {};	// world bounds
		float Outward[2] = {};			// horizontal direction it falls towards
		float Light[3] = { 1.0f, 1.0f, 1.0f };	// baked light of its lower part
		std::vector<float> Lines;		// per segment of the lines down the sheet: ends (6), line
		bool Found[FALL_LINES] = {};	// where each line meets the pool or the ground
		bool FoundWater[FALL_LINES] = {};
		int Quality[FALL_LINES] = {};	// of that: 1 the end of a creek's slope, 2 just in front of the sheet, 3 on it
		float Base[FALL_LINES][3] = {};
		std::unordered_set<uint64_t> Tested;	// ground draws already compared with the lines
		unsigned WaterTests = 0;		// the same for sorted draws (new buffers every frame): a few times
		bool Creek = false;
		std::vector<float> Triangles;	// FALL_TRIANGLE floats each: three times position, texture coordinates, colour
		std::unordered_set<uint64_t> Known;	// their hashes: the sorting renderer hands the mesh over in changing pieces
		uint32_t LastFrame = 0, SprayFrame = ~0u;
	};
	struct FallVertex { float Position[3]; uint32_t Color; float Tex[4]; };
	static const unsigned FALL_TRIANGLE = 18;
	std::list<FallMesh> Falls;
public:
	struct FallGeometry	// a draw's triangles
	{
		const uint8_t *Vertices; UINT Stride; UINT Count;		// Count vertices
		const uint8_t *Indices; UINT IndexSize; UINT IndexCount; UINT MinIndex;
		const D3DMATRIX *World;
		int Uv, Color;	// offsets, -1 none
	};
private:
	FallMesh *Fall_Find(const FallGeometry &geometry, bool creek);
	void Fall_Measure(FallMesh &fall);
	void Fall_Test_Ground(uint64_t key, const FallGeometry &geometry, bool water);	// key 0: a sorted draw
	void Shore_Note_Ground(uint64_t key, const FallGeometry &geometry);	// vk_shore.h: a prelit draw's ground under water
	void Fall_Build_Spray(const FallMesh &fall, std::vector<FallVertex> &out, size_t &foam_vertices) const;
	std::vector<FallVertex> FallSpray;		// scratch
	// Mist and foam follow the last piece of their sheet: drawn before the next other draw.
	FallMesh *FallPending = nullptr;
	std::vector<uint8_t> FallPendingConstants;
	std::vector<DWORD> FallPendingStates;
	void Fall_Draw_Spray(void);
	float Rt_Wave_Time(void) const;
	bool Create_Dynlight_Pipeline(void);
	void Destroy_Dynlight_Pipeline(void);
	void Rt_Dynamic_Light_Pass(VkCommandBuffer cmd);
	float RtRelightExposure = 1.0f;	// baked / new light over the screen (measured, smoothed): keeps the level's brightness
	unsigned RtCameraCuts = 0;		// camera cuts seen by the relighting exposure (vk_rt_exposure.h Camera_Cut)
	unsigned RtExposureCut = 0;		// the cut RtRelightExposure follows: sums from after a newer one set it at once
	bool RtCutCameraValid = false;	// RtCutEye / RtCutForward hold last frame's camera
	float RtCutEye[3] = {};
	float RtCutForward[3] = {};
	float RtReflectStrength = 0.0f;	// OPENW3D_RT_REFLECTIONS: reflection strength (0 = off)
	bool RtGlossy = true;			// OPENW3D_RT_GLOSSY: glossy reflections on metal / polished surfaces (material pass)
	int RtReflectDebug = 0;			// OPENW3D_RT_REFLECT_DEBUG=1: colour-coded reflection sources
	std::unordered_set<uint64_t> RtFrameBaseKeys;	// ReflectKeys of this frame's opaque draws
	std::unordered_set<uint64_t> RtEnvMarks;		// ReflectKeys of this frame's environment-map passes
	// Relit world, PrelitMode 1: this frame's multiplicative lightmap passes (vk_relit_world.h Relit_Lightmap_Pass) by
	// RtInstanceRecord.PassKey. Read where the materials are made: the base instance takes the lightmaps of the passes over
	// its triangles as its bake (Rt_Find_Lightmaps).
	struct RtLightmapPassInfo
	{
		uint64_t Geometry = 0;		// its triangles (RtRelitTriangles)
		uint32_t First = 0, Count = 0;	// its vertex range in the buffer
		VkImageView Lightmap = VK_NULL_HANDLE;
		uint32_t Uv = 0;			// its UV set
		float Scale[3] = { 1.0f, 1.0f, 1.0f };	// 2x modulate, x its own lit colour for texture x diffuse
	};
	std::unordered_map<uint64_t, std::vector<RtLightmapPassInfo>> RtLightmapPasses;
	// The triangles of the static draws above by buffers, versions and index range, and which pass covers each triangle of a
	// base draw (Relit_Split_Lightmaps) for the passes last seen over it. Both kept over frames, dropped with the level.
	std::unordered_map<uint64_t, std::vector<RelitTriangle>> RtRelitTriangles;
	struct RtLightmapSplit
	{
		uint64_t Passes = 0;		// the passes it was made for
		bool Ok = false;			// every triangle has exactly one pass
		bool Single = false;		// the same one
		std::vector<uint16_t> PassOf;	// per triangle: index in the passes found over the draw
	};
	std::unordered_map<uint64_t, RtLightmapSplit> RtLightmapSplits;
	// This frame's base draws by Relit_Pass_Key, and whether a picture blended over them lies on them alone (kept like the splits):
	// RelitLayerDraw, SurfaceLayerDraw's counterpart for these bases (drawn with lighting on, so not in OpaqueShapes).
	struct RtRelitBaseInfo
	{
		uint64_t Geometry = 0;		// its triangles (RtRelitTriangles)
		uint32_t First = 0, Count = 0;
	};
	std::unordered_map<uint64_t, std::vector<RtRelitBaseInfo>> RtRelitBases;
	std::unordered_map<uint64_t, bool> RtRelitLayers;
	bool RelitLayerDraw = false;	// this draw: not a transparent thing for the reactive mask
	bool Rt_Relit_Layer(uint32_t first_vertex, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count);
	uint64_t Rt_Note_Relit_Triangles(uint32_t first_vertex, UINT min_index, UINT start_index, UINT index_count);
	const RtLightmapSplit *Rt_Find_Lightmaps(const RtInstanceRecord &record, std::vector<const RtLightmapPassInfo *> &passes);
	uint64_t Relit_Pass_Key(void);
	std::unordered_set<VkImageView> RtPersistentViews;	// textures kept prelit instances refer to
	std::vector<VkImageView> RtDeadViews;			// views of images being destroyed (DeferredMutex)
	bool RtReflectionsInFrame = false;
	uint32_t RtFogColor = 0;		// D3DCOLOR of this frame's world fog (reflection misses with no sky on screen)
	bool RtFogValid = false;
	void Rt_Mark(VkCommandBuffer cmd, const char *name, bool step = false);	// OPENW3D_RT_PROFILE (vk_profile.cpp)
	void Rt_Mark_World(VkCommandBuffer cmd);	// OPENW3D_RT_PROFILE: start of the world raster (its end is Rt_Mark's frame start)
	bool Rt_Mark_Pool(void);
	VkQueryPool RtMarkPool = VK_NULL_HANDLE;	// RT_MARKS per frame slot, then one world raster start per slot
	std::vector<const char *> RtMarks[FRAME_COUNT];
	bool RtWorldMarked[FRAME_COUNT] = {};		// this slot's world raster start is written in the frame being recorded
	bool RtWorldReadable[FRAME_COUNT] = {};		// ... and in the slot's previous frame (the one Rt_Mark reads back)
	VkQueryPool RtQueryPool = VK_NULL_HANDLE;	// GPU timestamps around the RT work, 2 per frame slot
	bool RtQueryWritten[FRAME_COUNT] = {};
	bool RtQueryStaticBuilds[FRAME_COUNT] = {};	// that frame built static BLASes ("RT keep" log: GPU time of build frames)
	double RtBuildGpuMsSum = 0.0, RtBuildGpuMsMax = 0.0;
	uint32_t RtBuildGpuFrames = 0;
	float RtTimestampPeriod = 1.0f;		// ns per tick
	double RtGpuMsSum = 0.0;
	uint32_t RtGpuMsCount = 0;
	GpuImage RtMask[2];			// render res, RGBA16F: r shadow darkening, g AO factor, b view distance, a surface found
	// Temporal accumulation of a ray traced signal before its filter (vk_rt_accumulate.h, Rt_Accumulate): last frame's result.
	struct RtAccumHistory
	{
		GpuImage Image;				// render res, RGBA16F, the layout of the signal
		bool Valid = false;			// written by the frame RtFrameCounter == Frame
		uint32_t Frame = 0;
		unsigned Cuts = 0;			// RtCameraCuts then
		float Jitter[2] = {};		// that frame's jitter
	};
	RtAccumHistory RtMaskHistory, RtGiHistory, RtRelightHistory;
	bool Rt_Accumulate(VkCommandBuffer cmd, VkPipeline pipeline, RtAccumHistory &history, const RtPassConstants &constants,
		GpuImage &signal, GpuImage &output, int tiles);
	float RtAoStrength = 0.0f;		// OPENW3D_RT_AO: how much an occluded pixel darkens (0 = AO off)
	float RtAoRadius = RT_AO_RADIUS;	// OPENW3D_RT_AO_RADIUS (metres)
	float RtAoFloor = RT_AO_FLOOR;	// OPENW3D_RT_AO_FLOOR (tuning only; the shipped floor is the constant)
	float RtAoFalloff = RT_AO_FALLOFF;	// OPENW3D_RT_AO_FALLOFF (tuning)
	int RtShadowSamples = 1;		// OPENW3D_RT_SHADOW_SAMPLES: shadow rays per pixel (sun disc)
	int RtAoSamples = 0;			// OPENW3D_RT_AO_SAMPLES: AO rays per pixel (0 = Rt_Ao_Samples: 1 with a temporal upscaler, 4 without)
	int RtDenoisePasses = 3;		// OPENW3D_RT_DENOISE: a-trous passes (0 = raw)
	float RtSunAngle = 0.02f;		// OPENW3D_RT_SUN_ANGLE: angular radius of the sun disc (radians): penumbra width
	int RtShadowMode = 0;			// OPENW3D_RT_SHADOWS: 0 off, 1 sun shadows (prelit receivers: dynamic casters only), 2 all casters on all
	float RtShadowStrength = RT_SHADOW_STRENGTH;	// OPENW3D_RT_SHADOW_STRENGTH: how much of the colour a shadow removes
	float RtLocalShadowStrength = 0.6f;	// OPENW3D_RT_LOCAL_SHADOWS: shadows of dynamic objects from the level's point/spot lights (0 off)
	struct RtLight		// rt_common.glsl RtLight
	{
		float position[3], atten_start;
		float color[3], atten_end;
		float spot[3], spot_cos;	// spot_cos -2: point light
	};
	std::vector<RtLight> RtFrameLights;	// this frame's local lights: the level's (SetSceneLights), else those dynamic objects were lit with
	std::vector<RtLight> RtSceneLights;	// SetSceneLights
	bool RtSceneLightsValid = false;
	std::vector<RtLight> RtDynamicLights;	// SetDynamicLights (this frame's)
	// World grid over the local lights (set 1, binding 3): per cell the lights whose range reaches it.
	std::vector<uint32_t> RtLightGrid;	// cells + 1 offsets, then light indices
	float RtGridLo[3] = {}, RtGridCell = 4.0f;
	int RtGridDims[3] = {};
	uint64_t RtGridHash = 0;			// of the lights the grid was built for
	bool RtLightsChanged = true;		// this frame's lights differ from the last frame's: no temporal reuse
	GpuImage RtReservoir[2];			// render res, RGBA16F: ReSTIR reservoir (light, W, M, view distance)
	unsigned RtReservoirIndex = 0;
	bool RtReservoirValid = false;
	void Rt_Build_Light_Grid(void);
	std::vector<uint64_t> RtTransientKeys;
	std::unordered_set<uint64_t> RtSkinKeys;		// RtBlases entries with Skin set
	vkrhi::RtSkinCandidates RtSkinCandidateKeys;	// dynamic draws' skin keys of this and last frame (vk_rt_skin_refit.h)
	// The surface each pixel shows and the tiles with work for each pass (vk_surface.cpp, rt_surface.comp)
	enum RtTileList { RT_TILES_LIGHT, RT_TILES_GI, RT_TILES_REFLECT, RT_TILES_WATER, RT_TILES_SMOKE, RT_TILE_LISTS };	// rt_tiles.glsl
	GpuImage RtSurface;				// render res, RGBA32UI
	RtBuffer RtTiles;				// indirect dispatches, tiles
	uint32_t RtTilesRoom = 0;		// tiles per list
	bool SceneStorage = false;		// SceneColor was made with storage usage
	VkPipeline RtSurfacePipeline = VK_NULL_HANDLE, RtGiTilesPipeline = VK_NULL_HANDLE, RtCompositeInPlace = VK_NULL_HANDLE,
		RtGiApplyInPlace = VK_NULL_HANDLE, RtRelightApplyInPlace = VK_NULL_HANDLE, RtReflectTilesPipeline = VK_NULL_HANDLE, RtWaterTilesPipeline = VK_NULL_HANDLE,
		RtDynLightInPlace = VK_NULL_HANDLE, RtCopyReflectTiles = VK_NULL_HANDLE, RtCopyWaterTiles = VK_NULL_HANDLE, RtCopySmokeTiles = VK_NULL_HANDLE;
	// rt_accumulate.comp per signal: the mask (its tile list), indirect light (its tile list), relighting (whole screen).
	VkPipeline RtAccumMaskPipeline = VK_NULL_HANDLE, RtAccumGiPipeline = VK_NULL_HANDLE, RtAccumRelightPipeline = VK_NULL_HANDLE;
	bool Create_Surface_Pipelines(void);
	// Indirect light and level relighting pipelines (their ray counts and the surface detail are specialization
	// constants that follow the upscaler and the bump map option; also re-made by a live apply).
	bool Create_Relight_Pipelines(void);
	void Destroy_Relight_Pipelines(void);
	void Destroy_Surface_Pipelines(void);
	bool Rt_Ensure_Surface(void);
	bool Rt_In_Place(void) const;
	bool Rt_Surface_Pass(VkCommandBuffer cmd);
	void Rt_Dispatch_And_Copy(VkCommandBuffer cmd, VkPipeline whole, VkPipeline tiles, VkPipeline copy, const RtPassConstants &constants, int list, bool all);
	struct GeometryName { uint64_t Key = 0; uint32_t LastFrame = 0; double LastSeconds = 0.0; };	// vk_geometry.cpp
	std::unordered_map<uint64_t, GeometryName> GeometryNames;			// per buffer version and range: the hash of its contents
	uint64_t Geometry_Key(size_t vertex_begin, UINT num_vertices, UINT min_index, UINT start_index, UINT index_count);
	void Forget_Old_Geometry(void);
	struct RtPersistentInstance
	{
		RtInstanceRecord Record;
		uint32_t LastFrame = 0;
		double LastSeconds = 0.0;
	};
	// Prelit (level) instances stay in the scene for a while after they were last drawn, so geometry
	// outside the view (the roof overhead) still blocks the sun.
	std::unordered_map<uint64_t, RtPersistentInstance> RtPersistent;
	// Per BLAS key of kept instances: whether the geometry moves (vk_rt_mover.h); a mover is not kept.
	std::unordered_map<uint64_t, RtMoverState> RtMovers;
	uint32_t RtMovingGeometries = 0;	// of them moving (OPENW3D_RT_LOG keep line)
	int RtShadowDebug = 0;			// OPENW3D_RT_SHADOW_DEBUG=1: show the shadow pass's classification
	RhiDrawLighting DrawLighting = RhiDrawLighting::UNKNOWN;
	RhiTraceMode TraceMode = RhiTraceMode::NORMAL;
	bool DrawLevel = false;		// SetDrawLevel: static level geometry
	bool DrawDetailNormal = false;	// SetDrawDetailNormal: the FVF's normal is for surface detail only (Lit_Normal_In_Fvf)
	// The draw's FVF has a normal that lighting, ray tracing, bump maps and grass placement may use: not a prelit mesh's
	// detail-only normal (SetDrawDetailNormal).
	bool Lit_Normal_In_Fvf(void) const { return (FVF & D3DFVF_NORMAL) != 0 && !DrawDetailNormal; }
	// Vehicle dirt (rhi_vehicle_dirt.h, vk_draw.cpp): the ground contact of the vehicle drawn (SetDrawDirt), the map's ground
	// colour from the level's ground pictures, each draw (SurfaceShape) counted once; both reset per level.
	bool DirtDraw = false;
	RhiVehicleDirt DrawDirt = {};
	VehicleDirtGround DirtGround;
	std::unordered_set<uint64_t> DirtGroundShapes;
	bool DirtOn = false;				// the option this frame (Enhancement_Wanted, read once per frame)
	// The dirt of the draw being made, for its RT instance (Rt_Record_Draw, rt_reflect.comp): DrawConstants' dirt, dirt_ground,
	// dirt_up and world -> the noise's space (3x4 by rows); DrawRtDirt[0] 0 = none.
	float DrawRtDirt[24] = {};
	uint64_t DirtCheckFrame = ~0ull;
	bool SunValid = false;
	float SunDirection[3] = { 0.0f, 0.0f, 1.0f };
	VkDeviceAddress Rt_Address(VkBuffer buffer) const;
	bool Rt_Create_Buffer(VkDeviceSize size, VkBufferUsageFlags usage, bool host, VkDeviceSize alignment, RtBuffer &out);
	// Mapped write-once input (Create_Static_Buffer, counted as BLAS input).
	bool Rt_Create_Static_Buffer(VkDeviceSize size, VkBufferUsageFlags usage, VkDeviceSize alignment, RtBuffer &out);
	void Rt_Destroy_Buffer(RtBuffer &buffer, bool deferred);
	void Rt_Free_Blas(RtBlas &blas, RtFrameData &frame);
	bool Create_Rt_Resources(void);
	void Destroy_Rt_Resources(void);
	bool Rt_Record_Draw(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count);
	void Rt_Begin_Frame(void);
	void Rt_End_World(VkCommandBuffer cmd);
	bool Rt_Scene_Wanted(void) const;
	void Rt_Debug_Pass(VkCommandBuffer cmd);
	void Rt_Lighting_Passes(VkCommandBuffer cmd);
	void Rt_Gather_Lights(void);
	void Rt_Reflection_Pass(VkCommandBuffer cmd);
	void Rt_Gi_Passes(VkCommandBuffer cmd);
	void Rt_Relight_Passes(VkCommandBuffer cmd);
	void Rt_Forget_Dead_Views(void);
	bool Rt_Ensure_Image(GpuImage &image);
	bool Rt_Ensure_Image_Size(GpuImage &image, unsigned width, unsigned height);
	bool Rt_Ensure_Half_Image(GpuImage &image);		// vk_rt_targets.h Rt_Half_Extent each way
	void Rt_Free_Unused_Targets(void);
	void Rt_Log_Target_Bytes(void);
	uint64_t RtTargetBytesLogged = 0;		// the RT targets' VRAM last logged (Rt_Log_Target_Bytes)
	void Rt_Dispatch(VkCommandBuffer cmd, VkPipeline pipeline, const void *constants, GpuImage &output, GpuImage &input_a, GpuImage &input_b, GpuImage *extra = nullptr, int tiles = -1);
	bool Rt_Constants(RtPassConstants &constants);
	void Rt_Write_Materials(std::vector<RtInstanceRecord> &records, std::vector<uint32_t> &material_of_record);
	GpuImage ObjectMotion;			// render res, RGBA16F (rgb world delta, a = written)
	// A level surface's further layers (ground painted over ground: the geometry was drawn opaque earlier this
	// frame) belong to it: not transparent things for the reactive mask.
	std::unordered_set<uint64_t> OpaqueShapes;
	bool SurfaceLayerDraw = false;
	uint64_t SurfaceShape = 0;		// this draw's geometry, the same for all its layers (0: not a level surface)
	// Cliffs and caves (vk_rocks.cpp, rock.glsl).
	RockState *Rocks = nullptr;
	bool RockDrawOn = false;		// this draw (Get_Pipeline key)
	void Create_Rock_Resources(void);
	void Destroy_Rock_Resources(void);
	VkShaderModule Rock_Shader(void) const;
	GpuImage *Rock_Map(void);
	bool Lightmapped_Surface(void);		// a lightmapped level surface (PrelitMode 2) the rock and terrain shaders may take
	int Surface_Picture_Stage(void);		// the picture's stage for rock.glsl and terrain.glsl (vk_rock_layer.h), -1 none
	bool Rock_Draw(D3DPRIMITIVETYPE type, RockDrawData &data);
	const float *Rock_Normals(size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size, UINT index_count);
	bool Rock_Place(const float world[3], DisplacePlace &place) const;
	bool Rock_Places(const float *triangle, DisplacePlace places[3]) const;		// of its three corners; true if any is on rock
	VkImageView Rock_Map_View(void) const;		// the relief once uploaded, else VK_NULL_HANDLE (no upload: inside a pass)
	// Terrain mapping (vk_terrain.cpp, terrain.glsl; RhiEnhancement::TERRAIN_MAPPING): ground draws use the rock shader
	// (ffp.frag compiled with ROCK) in its terrain mode, with smooth normals of their own.
	TerrainState *Terrain = nullptr;
	bool TerrainOn = false;			// the option (Read_Option_Flags)
	void Create_Terrain_Resources(void);
	void Destroy_Terrain_Resources(void);
	VkShaderModule Terrain_Shader(void) const;
	float Terrain_Scale(size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size, UINT index_count, bool layer);
	bool Terrain_Draw(D3DPRIMITIVETYPE type, size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size,
		UINT index_count, RockDrawData &data);
	const float *Terrain_Normals(size_t vertex_begin, UINT num_vertices, UINT min_index, size_t index_begin, unsigned index_size, UINT index_count);
	GpuImage Reactive;				// render res, RGBA8, mask in r (upscaler reactive mask; R8 is not taken by Streamline)
	int Reactive_Mode(void) const;	// 0 none, 1 alpha blend, 2 additive (see ffp.frag)
	bool World_Masks_Attached(void) const;
	bool Fire_Masks(void) const;		// vk_fire.cpp
	bool Object_Motion_Attached(void) const;
	bool Writes_Object_Motion(void) const;
	GpuImage MotionVectors;		// render res, RG16F, render pixels (current -> previous)
	GpuImage History[2];		// output res, RGBA16F
	unsigned HistoryIndex = 0;
	bool HistoryValid = false;
	D3DMATRIX WorldViewProjection = {};
	D3DMATRIX WorldView = {};
	D3DMATRIX PreviousView = {};
	D3DMATRIX WorldProjection = {};
	uint32_t ExternalFrameIndex = 0;
	D3DMATRIX PreviousViewProjection = {};
	bool HaveWorldCamera = false;
	bool HavePreviousCamera = false;
	float JitterX = 0.0f;		// render pixels, applied to world draws
	float JitterY = 0.0f;
	uint32_t JitterIndex = 0;

	/*
	** Draw path (vk_draw.cpp)
	*/
	bool Create_Draw_Resources(void);
	void Destroy_Draw_Resources(void);
	// Space in the current frame's ring. May flush the GPU (and end rendering) if the ring is full.
	uint8_t *Allocate_Ring(VkDeviceSize size, VkDeviceSize alignment, VkDeviceSize &offset);
	VkPipeline Get_Pipeline(D3DPRIMITIVETYPE type);
	void Log_Fragment_Statistics(VkPipeline pipeline, const char *shader, bool object_motion, bool blend);
	VkSampler Get_Sampler(unsigned stage);
	void Prepare_Textures(void);

	VkDescriptorSetLayout SetLayout = VK_NULL_HANDLE;
	VkPipelineLayout PipelineLayout = VK_NULL_HANDLE;
	VkShaderModule VertexShader = VK_NULL_HANDLE;
	VkShaderModule FragmentShader = VK_NULL_HANDLE;
	VkShaderModule LeanFragmentShader = VK_NULL_HANDLE;	// ffp.frag -DLEAN for plain draws; null with OPENW3D_FFP_LEAN=0
	bool LeanDraw = false;			// this draw uses none of ffp.frag's special paths (Get_Pipeline key)
	bool PipelineStats = false;		// OPENW3D_PIPELINE_STATS=1: log the FFP fragment statistics of new pipelines
	VkShaderModule PnControlShader = VK_NULL_HANDLE;	// ffp_pn.tesc / .tese: smooth silhouettes
	VkShaderModule PnEvalShader = VK_NULL_HANDLE;
	bool SmoothSilhouettes = false;	// --smooth-silhouettes / OPENW3D_PN; never without TessellationOn
	bool TessellationOn = false;	// tessellationShader enabled (vk_tessellation.h; OPENW3D_NO_TESSELLATION=1 simulates a GPU without it)
	bool PnDraw = false;			// this draw is tessellated (Get_Pipeline key)
	// Rock displacement (RhiEnhancement::ROCK_DISPLACEMENT, vk_displace.h): Displace.On from the option (Read_Option_Flags);
	// modules whenever TessellationOn; a draw is displaced only while Displace_Effective (Bump maps on, modules there).
	vkrhi::DisplaceSettings Displace;
	static int Displace_Height_Now(void);	// cm, 35..100: OPENW3D_ROCK_DISPLACEMENT_HEIGHT, else RockDisplacementHeight
	static float Displace_Near_Share(void);	// vk_displace.h DISPLACE_NEAR_SHARE, OPENW3D_ROCK_DISPLACEMENT_NEAR for experiments
	VkShaderModule DispControlShader = VK_NULL_HANDLE;	// ffp_disp.tesc / .tese
	VkShaderModule DispEvalShader = VK_NULL_HANDLE;
	bool DisplaceDraw = false;		// this draw is displaced rock (Get_Pipeline key)
	// Welded normals per vertex buffer (object space xyz, w = smoothness weight), rebuilt when the
	// buffer's version changes (skins: once per lock), over the buffer's last lock if the draw lies in it (vk_weld.h).
	struct WeldCache { uint64_t Id = 0, Version = 0; unsigned Stride = 0; size_t First = 0, Count = 0; std::vector<float> Normals;
		KeptWeldGroupsByCount Groups;	// by welded vertex count, bounded (vk_weld.h): the skins' locks move around the buffer, their counts repeat
		uint32_t LastFrame = 0; };
	std::unordered_map<const Buffer *, WeldCache> Welds;
	WeldScratch WeldWork;
	// The welded normals of the draw's vertices from first_vertex (num_vertices of them).
	const float *Get_Welded_Normals(const Buffer &buffer, unsigned stride, size_t first_vertex, size_t num_vertices);
	VkPipelineCache PipelineCache = VK_NULL_HANDLE;
	unsigned PipelineBuilds = 0;		// graphics pipelines created this session
	double PipelineBuildMs = 0.0;		// time spent creating them
	unsigned PipelineBuildsSeen = 0, PipelineBuildsSaved = 0, PipelineQuietFrames = 0;
	void Save_Pipeline_Cache(unsigned builds, double build_ms, bool worker);
	// Cache and manifest saves during play run on PipelineSaveJob, never on the render thread (vkGetPipelineCacheData
	// plus writing ~30 MB was one 15-20 ms frame in the first seconds of every map). Whoever wants a save sets
	// PipelineSavePending; Present starts it once the job is idle. A pipeline cache needs no external sync to be read.
	vkrhi::BackgroundJob PipelineSaveJob;
	bool PipelineSavePending = false;
	std::atomic<bool> ManifestWriteFailed{ false }, SessionManifestWriteFailed{ false };
	void Start_Pipeline_Save(void);
	void Wait_Pipeline_Save(void);		// joins the job; a manifest it failed to write is dirty again
	// Every lazily built graphics pipeline goes through here: counts and times it, logs it with the frame number.
	// 'timed' false (prebuild workers): only creates it, the workers keep their own counts.
	VkResult Create_Graphics_Pipeline(const char *kind, const VkGraphicsPipelineCreateInfo &info, VkPipelineCache cache, VkPipeline *pipeline,
		bool timed = true);
	VkResult Build_Ffp_Pipeline(const vkrhi::FfpPipelineDesc &desc, VkPipelineCache cache, VkPipelineCreateFlags flags,
		bool timed, VkPipeline *pipeline);
	// The other lazily built pipelines, from the numbers their X_Pipeline captured (= the manifest entry's).
	VkResult Build_Trace_Pipeline(const std::vector<uint32_t> &params, VkPipelineCache cache, bool timed, VkPipeline *pipeline);
	VkResult Build_Fire_Spark_Pipeline(const std::vector<uint32_t> &params, VkPipelineCache cache, bool timed, VkPipeline *pipeline);
	VkResult Build_Grass_Pipeline(const std::vector<uint32_t> &params, VkPipelineCache cache, bool timed, VkPipeline *pipeline);
	VkResult Build_Tree_Pipeline(const std::vector<uint32_t> &params, VkPipelineCache cache, bool timed, VkPipeline *pipeline);
	VkResult Build_Shadow_Pipeline(const std::vector<uint32_t> &params, VkPipelineCache cache, bool timed, VkPipeline *pipeline);
	VkResult Build_Manifest_Pipeline(const vkrhi::PipelineManifestEntry &entry, VkPipeline *pipeline);
	// Pipeline manifest (vk_pipeline_manifest.h): what this player's sessions built (plus the shipped default list), prebuilt into PipelineCache by
	// worker threads when a level starts loading. OPENW3D_PIPELINE_PREBUILD=0: recorded, never prebuilt.
	vkrhi::PipelineManifest Manifest;
	vkrhi::PipelineManifest ShippedManifest;	// vk_pipeline_manifest_default.txt of the game folder, read only
	vkrhi::PipelineManifest SessionManifest;	// built this session (OPENW3D_PIPELINE_MANIFEST_OUT), kept across option applies
	void Note_Manifest_Entry(const vkrhi::PipelineManifestEntry &entry);
	void Save_Pipeline_Manifest(void);
	std::vector<std::thread> PrebuildThreads;
	std::vector<vkrhi::PipelineManifestEntry> PrebuildList;
	std::atomic<unsigned> PrebuildNext{ 0 }, PrebuildBuilt{ 0 }, PrebuildFailed{ 0 }, PrebuildRunning{ 0 };
	vkrhi::PrebuildClaims PrebuildClaimed;		// per entry of PrebuildList: pending, a worker's, done or the draw path's
	unsigned PrebuildDrawWaits = 0, PrebuildDrawTaken = 0;	// render thread only
	bool PrebuildTrace = false;		// OPENW3D_PIPELINE_PREBUILD_TRACE=1: one log line per entry (start, end, thread CPU)
	bool PrebuildDrawWait = true;		// OPENW3D_PIPELINE_PREBUILD_WAIT=0: draws compile on their own, as before
	double PrebuildDrawWaitMs = 0.0;
	void Await_Prebuild(const vkrhi::PipelineManifestEntry &entry);	// before a draw path build: see vk_prebuild_claims.h
	std::atomic<bool> PrebuildCancel{ false };
	std::atomic<uint64_t> PrebuildCpuUs{ 0 };
	std::chrono::steady_clock::time_point PrebuildStart;
	std::string PrebuildLevel;		// the level the last prebuild was started for
	std::atomic<size_t> PipelineCacheSize{ 0 };	// cache data size when loaded or last saved: a prebuild that compiled nothing new keeps it
	void Start_Pipeline_Prebuild(void);
	void Prebuild_Worker(void);
	void Finish_Pipeline_Prebuild(bool wait);	// joins the workers once done (or at once, cancelling, with wait)
	std::unordered_map<uint64_t, VkPipeline> Pipelines;
	std::vector<uint64_t> ParticleLitPipelineKeys;		// those of Pipelines made with the particle lighting layout
	std::unordered_map<uint64_t, VkSampler> Samplers;
	VkBuffer DefaultAttributes = VK_NULL_HANDLE;
	VmaAllocation DefaultAttributesAllocation = nullptr;
	GpuImage DummyTexture;
	GpuImage FlatNormal;		// 1x1 (0, 0, 1) normal map for draws without one
	// Soft / lit particles (--soft-particles, OPENW3D_SOFT_PARTICLES, OPENW3D_PARTICLE_LIGHT=0).
	bool SoftParticles = false;
	bool LitParticles = false;			// particle lighting set up (needs ray tracing)
	bool RasterLitParticles = false;	// soft particles lit in ffp.frag by the sun: no ray queries (vk_particle_light.h)
	float ParticleGlowStrength = 1.0f;	// RT lit particles: per-pixel sun light in ffp.frag (OPENW3D_PARTICLE_GLOW, 0 off)
	bool RasterLitLogged = false;		// "Raster lit particles: first draw" written
	bool ParticleLitDraw = false;		// this draw (Get_Pipeline key)
	bool RtWorldEnded = false;			// Rt_End_World ran this frame: the slot's TLAS is being rebuilt
	GpuImage ParticleDepth;				// world depth copied before the first blended draw (again once stale)
	ParticleDepthState ParticleDepthCopy;
	VkShaderModule ParticleVertexShader = VK_NULL_HANDLE;	// ffp_particle.vert
	VkDescriptorSetLayout ParticleSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout ParticlePipelineLayout = VK_NULL_HANDLE;
	VkDescriptorPool ParticlePool = VK_NULL_HANDLE;
	VkDescriptorSet ParticleSets[FRAME_COUNT] = {};
	bool ParticleSetValid[FRAME_COUNT] = {};
	void Create_Particle_Lighting(void);
	void Destroy_Particle_Lighting(void);
	void Rt_Update_Particle_Set(void);
	GpuImage *DrawNormalMap = nullptr;	// this draw's (Prepare_Textures)
	// The setup's normal maps of stage 0 and 1's pictures for the RT relight (Prepare_Textures, Rt_Record_Draw); null without.
	GpuImage *DrawRtNormalMap[2] = {};
	GpuImage *DrawMaterialMap = nullptr;	// this draw's generated material map (Prepare_Textures, MaterialsOn)
	// Parallax mapping (vk_parallax.h): the setup's map of the picture's stage (DrawParallaxStage: 0, or 1 of a lightmapped
	// draw) and its relief depth (m, the setting applied) where the draw's states allow it (Prepare_Textures);
	// DrawParallaxActive where the draw uses it (DrawIndexedPrimitive).
	GpuImage *DrawParallaxMap = nullptr;
	int DrawParallaxStage = 0;
	float DrawParallaxDepth = 0.0f;
	bool DrawParallaxActive = false;
	bool ParallaxDraw = false;		// Get_Pipeline: this draw's pipeline has FFP_PARALLAX
	// Surface wear (vk_wear.h): the stage whose picture the bake multiplies (0, or 1 of a lightmapped draw) and the setup's
	// map of that picture (its height in alpha; null without, or with Generated normal maps off) where the draw's states
	// allow wear (Prepare_Textures); DrawWearActive where the draw uses it (DrawIndexedPrimitive).
	int DrawWearStage = -1;
	GpuImage *DrawWearMap = nullptr;
	bool DrawWearActive = false;
	bool WearDraw = false;			// Get_Pipeline: this draw's pipeline has FFP_WEAR
	// Close-range detail tiles (vk_detail.h, Data\HD\detail\<name>.png), read on first use (main thread, outside rendering);
	// nullptr when the file is missing or cannot be read. Kept until the device goes (Destroy_Detail_Tiles).
	GpuImage *Get_Detail_Tile(int tile);
	void Destroy_Detail_Tiles(void);
	GpuImage DetailTiles[vkrhi::DETAIL_TILE_COUNT];
	int DetailTileState[vkrhi::DETAIL_TILE_COUNT] = {};	// 0 not tried, 1 made, -1 none
	VkSampler DetailSampler = VK_NULL_HANDLE;	// trilinear, 16x anisotropic, repeat
	GpuImage *DrawDetailTile = nullptr;		// this draw's detail tile (Prepare_Textures, DetailOn)
	float BumpStrength = 1.0f;	// OPENW3D_BUMP / --bump: generated normal maps on lit surfaces (0 off)
	// GeneratedNormalMaps (OPENW3D_GENERATED_NORMAL_MAPS): the setup's per-texture normal maps in place of the luminance
	// estimate where they exist (Texture::Get_Normal_Map); a flip drops the made ones (Drop_Normal_Maps).
	bool GeneratedNormalMapsOn = true;
	bool GeneratedNormalMapsRead = false;	// read once: later reads compare with it
	// ParallaxMapping (OPENW3D_PARALLAX_MAPPING, vk_parallax.h): effective with GeneratedNormalMapsOn (it reads their height).
	bool ParallaxOn = true;
	bool BumpLightmappedOn = false;	// OPENW3D_BUMP_LIGHTMAPPED=1: Bump maps on lightmapped draws as before td-8b05c7 (vk_options.cpp)
	bool ParallaxLightmappedOn = true;	// OPENW3D_PARALLAX_LIGHTMAPPED: stage 1 of lightmapped draws (vk_parallax.h Parallax_Stage)
	// Metres of march depth per cm of the setup's relief: PARALLAX_RELIEF_GAIN (OPENW3D_PARALLAX_GAIN) x ParallaxDepth
	// (OPENW3D_PARALLAX_DEPTH, else the setting); read per draw, applies without a rebuild.
	static float Parallax_Depth_Scale(void);
	// SurfaceWear (OPENW3D_SURFACE_WEAR, vk_wear.h): grime on static prelit world mesh draws.
	bool SurfaceWearOn = true;
	// The wear's strength factor (0..2): OPENW3D_SURFACE_WEAR_STRENGTH, else the setting; read per draw, applies without a
	// rebuild.
	static float Surface_Wear_Strength(void);
	void Drop_Normal_Maps(void);
	VkDeviceSize UniformAlignment = 256;
	VkPipeline BoundPipeline = VK_NULL_HANDLE;
	DrawStateShadow DrawShadow;	// dynamic state and index bind the draw path recorded last (vk_draw_state.h)
	// Anything that records its own pipeline or state into the main command buffer, or starts a new one, calls this.
	void Invalidate_Bound_State(void) { BoundPipeline = VK_NULL_HANDLE; DrawShadow.Invalidate(); }
	void Set_Viewport_Scissor(VkCommandBuffer cmd, const VkViewport &vp, const VkRect2D &scissor);
	void Set_Raster_State(VkCommandBuffer cmd, VkCullModeFlags cull);
	void Set_Depth_State(VkCommandBuffer cmd, bool test, bool write, VkCompareOp compare, float bias, float slope);
	void Set_Stencil_State(VkCommandBuffer cmd, bool test, VkStencilOp fail, VkStencilOp pass, VkStencilOp depth_fail,
		VkCompareOp compare, uint32_t compare_mask, uint32_t write_mask, uint32_t reference);
	void Set_Blend_Constants(VkCommandBuffer cmd, float r, float g, float b, float a);
	unsigned DrawCalls = 0;
	unsigned DrawSkips[3] = {};	// no buffers / not rendering / no pipeline (diagnostics)

	Context *Ctx;
	VkDevice Dev = VK_NULL_HANDLE;
	VkQueue Queue = VK_NULL_HANDLE;
	VmaAllocator Allocator = nullptr;
	VkSurfaceKHR WindowSurface = VK_NULL_HANDLE;
	VkSwapchainKHR Swapchain = VK_NULL_HANDLE;
	VkFormat SwapchainFormat = VK_FORMAT_UNDEFINED;
	VkExtent2D SwapchainExtent = {};
	std::vector<VkImage> SwapchainImages;
	std::vector<VkSemaphore> RenderDone;	// per swapchain image
	Frame Frames[FRAME_COUNT];
	std::mutex DeferredMutex;	// resources may be released on other threads
	std::mutex LiveMutex;		// LiveTextures, LiveSurfaces: created and released on any thread
	std::unordered_set<Texture *> LiveTextures;
	std::unordered_set<Surface *> LiveSurfaces;
	unsigned FrameIndex = 0;
	uint64_t FrameNumber = 0;

	HWND Window;
	D3DPRESENT_PARAMETERS Params;
	unsigned long MainThread = 0;
	bool Created = false;			// CreateDevice succeeded (a failed attempt may be retried with Streamline still needed)
	std::atomic<ULONG> Refs{1};

	Surface *BackBuffer = nullptr;
	Surface *AutoDepth = nullptr;
	Surface *RenderTarget = nullptr;
	Surface *DepthStencil = nullptr;
	bool Rendering = false;

	// Fixed-function state (consumed by the draw path)
	D3DVIEWPORT9 Viewport = {};
	D3DGAMMARAMP GammaRamp = {};
	D3DMATERIAL9 Material = {};
	D3DMATRIX Transforms[512];
	D3DLIGHT9 Lights[8] = {};
	BOOL LightEnabled[8] = {};
	RhiLightSource LightSources[8] = {};	// what light slot i stands in for (SetLightSources); type NONE: unknown / directional
	DWORD RenderStates[256] = {};
	DWORD StageStates[8][33] = {};
	DWORD SamplerStates[8][14] = {};
	RhiBaseTexture *Textures[8] = {};
	DWORD FVF = 0;
	VertexBuffer *Stream = nullptr;
	UINT StreamOffset = 0;
	UINT StreamStride = 0;
	IndexBuffer *Indices = nullptr;
};

} // namespace vkrhi
