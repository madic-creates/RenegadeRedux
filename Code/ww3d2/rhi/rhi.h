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

/*
** Render Hardware Interface
**
** Abstract GPU device and resource objects. Engine code talks to these instead of Direct3D
** objects; each graphics API provides a backend (ww3d2/rhi/d3d9 today, Vulkan next).
**
** The interface deliberately mirrors the subset of the Direct3D 9 COM API that the engine uses
** (same method names and semantics), and uses the D3D9 enums/PODs/HRESULT purely as data
** vocabulary. A Vulkan backend implements these semantics (fixed-function emulation); it does
** not need Direct3D at runtime, only these header definitions. See docs/RHI_DESIGN.md.
**
** Reference counting follows COM rules: creators return objects with one reference; the caller
** Release()s them. GetSurfaceLevel/GetBackBuffer/Get* return an AddRef'd object.
*/

#include "always.h"
#include <d3d9.h>

// BC7 (DXGI_FORMAT_BC7_UNORM) has no D3D9 format code: the RHI uses this private FourCC for it. DDS files carry BC7 in a
// DX10 header (ddsheader.h); Direct3D 9 never sees the code.
static constexpr D3DFORMAT D3DFMT_RHI_BC7 = D3DFORMAT(unsigned('B') | unsigned('C') << 8 | unsigned('7') << 16 | unsigned('U') << 24);
#include "rhi_enhancements.h"
#include "rhi_live_options.h"
#include "rhi_vehicle_dirt.h"

// Image file formats for RhiDevice::SaveSurfaceToFile (values match D3DXIMAGE_FILEFORMAT).
// Filters for LoadSurfaceFromSurface/FilterTexture (values match D3DX_FILTER_*).
enum
{
	RHI_FILTER_NONE = 1,
	RHI_FILTER_POINT = 2,
	RHI_FILTER_LINEAR = 3,
	RHI_FILTER_TRIANGLE = 4,
	RHI_FILTER_BOX = 5,
	RHI_DEFAULT = 0xFFFFFFFF,		// D3DX_DEFAULT
};

enum RhiImageFileFormat
{
	RHI_IFF_BMP = 0,
	RHI_IFF_JPG = 1,
	RHI_IFF_TGA = 2,
	RHI_IFF_PNG = 3,
	RHI_IFF_DDS = 4,
};

class RhiUnknown
{
public:
	virtual ULONG AddRef(void) = 0;
	virtual ULONG Release(void) = 0;

protected:
	virtual ~RhiUnknown() = default;
};

class RhiSurface : public RhiUnknown
{
public:
	virtual HRESULT GetDesc(D3DSURFACE_DESC *desc) = 0;
	virtual HRESULT LockRect(D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) = 0;
	virtual HRESULT UnlockRect(void) = 0;
};

class RhiBaseTexture : public RhiUnknown
{
public:
	virtual D3DRESOURCETYPE GetType(void) = 0;
	virtual DWORD GetLevelCount(void) = 0;
	virtual DWORD SetLOD(DWORD lod) = 0;
	virtual DWORD GetLOD(void) = 0;
	virtual DWORD SetPriority(DWORD priority) = 0;
	virtual DWORD GetPriority(void) = 0;
};

class RhiTexture : public RhiBaseTexture
{
public:
	virtual HRESULT GetLevelDesc(UINT level, D3DSURFACE_DESC *desc) = 0;
	virtual HRESULT GetSurfaceLevel(UINT level, RhiSurface **surface) = 0;
	virtual HRESULT LockRect(UINT level, D3DLOCKED_RECT *locked, const RECT *rect, DWORD flags) = 0;
	virtual HRESULT UnlockRect(UINT level) = 0;
	// Mean colour of the picture (0..1 rgb), from a small mip of its CPU copy; false when there is none (render targets,
	// backends without CPU copies). The Relit world probe bake takes it as a mesh's average albedo.
	virtual bool GetMeanColor(float /*rgb*/[3]) { return false; }
	// Mean colour of the brightest quarter of the texels (a lamp's or screen's lit part), as the RT glowing-surface lights take
	// it; false when unknown. The probe bake takes it as a glowing surface's light colour.
	virtual bool GetGlowColor(float /*rgb*/[3]) { return false; }
};

class RhiVertexBuffer : public RhiUnknown
{
public:
	virtual HRESULT Lock(UINT offset, UINT size, void **data, DWORD flags) = 0;
	virtual HRESULT Unlock(void) = 0;
	virtual HRESULT GetDesc(D3DVERTEXBUFFER_DESC *desc) = 0;
};

class RhiIndexBuffer : public RhiUnknown
{
public:
	virtual HRESULT Lock(UINT offset, UINT size, void **data, DWORD flags) = 0;
	virtual HRESULT Unlock(void) = 0;
	virtual HRESULT GetDesc(D3DINDEXBUFFER_DESC *desc) = 0;
};

class RhiSwapChain : public RhiUnknown
{
public:
	virtual HRESULT Present(const RECT *src, const RECT *dst, HWND dest_window, const RGNDATA *dirty, DWORD flags) = 0;
	virtual HRESULT GetBackBuffer(UINT index, D3DBACKBUFFER_TYPE type, RhiSurface **surface) = 0;
};

/*
** RhiDevice: one rendering device (IDirect3DDevice9 equivalent).
*/
enum class RhiRenderPhase
{
	DEFAULT,	// back buffer at native resolution: 2D, HUD, menus
	WORLD,		// the 3D world of a frame
};

// Where a light slot's (directional) light comes from (see RhiDevice::SetLightSources). The engine
// lights dynamic objects with up to four directional lights per object, one per point/spot light near it.
struct RhiLightSource
{
	enum Type { NONE = 0, POINT = 1, SPOT = 2 };	// NONE: a directional light (e.g. the sun)
	int type;
	float position[3];		// world
	float diffuse[3];			// unattenuated colour
	float atten_start, atten_end;	// linear fall-off from 1 at atten_start to 0 at atten_end (world units)
	float spot_direction[3];	// SPOT: world direction the light shines in
	float spot_cos;			// SPOT: cosine of the cone's half angle
};

// One glowing surface of the level (lamp, light panel, screen; see RhiDevice::SetLevelGlows): the polygons of one static mesh
// drawn with one glowing texture, as the ray traced path takes them from a draw.
struct RhiLevelGlow
{
	float Center[3];		// world centre of their bounds in the mesh's own axes
	float Axis[3][3];		// the mesh's axes in the world (unit)
	float Half[3];			// half extents along them, in metres
	float Glow[3];			// the texture's glow colour x the draw's tint (each at most 1)
};

// How the surfaces of the following draws are lit (see RhiDevice::SetDrawLighting).
enum class RhiTraceMode { NORMAL, SHADOW_ONLY, VIEW_MODEL };

enum class RhiDrawLighting
{
	UNKNOWN,	// not reported
	BAKED,		// prelit (vertex colours / lightmaps): static shadows are already in the lighting
	DYNAMIC,	// lit at run time by the scene's lights (characters, vehicles)
};

// Sky and weather of a frame (RhiDevice::SetWeather; Combat/skyweather.cpp).
struct RhiWeather
{
	static const int SHELTER_SIZE = 128;			// cells each way
	static constexpr float SHELTER_CELL = 0.75f;	// metres
	float cloud_cover = 0.0f, cloud_gloom = 0.0f;	// the level's, 0..1
	float cloud_time = 0.0f;						// seconds: the clouds change slowly
	float cloud_offset[2] = {};						// metres the air has moved
	float cloud_warm[3] = {}, cloud_cold[3] = {};	// colour of the clouds towards the sun and away from it
	float horizon[3] = {}, sky[3] = {};				// colour of the haze and of the sky above it
	bool night = false;								// the light is the moon's
	float wetness = 0.0f, puddles = 0.0f, rain = 0.0f;	// 0..1
	// What falling rain hits around the camera: world z per cell (cell x, y at [(y & 127) * 128 + (x & 127)], covering
	// x * SHELTER_CELL ..), below -1e8 where it is not known; valid from cell shelter_first on. nullptr: none.
	const float *shelter = nullptr;
	int shelter_first[2] = {};
};

// A mark on the level's surfaces (RhiDevice::AddTrace): a piece of a tyre track, a footprint, a scorch mark, a
// bullet hole. It lies between two cross-sections, so pieces that share one join without a gap in curves.
// CRATER: the ground of a heavy blast (rhi_crater.h), shaded in trace.frag without a picture of the atlas.
enum class RhiTraceKind : int { TYRE, TRACK, BOOT, SCORCH, SCORCH_2, STONE, STONE_2, STONE_3, METAL, METAL_2, WOOD, WOOD_2, SOIL, SOIL_2, BURN, RUBBER, CRATER };
enum class RhiTraceGround : int { NEUTRAL, SAND, DIRT, MUD, GRASS, SNOW };
struct RhiTrace
{
	float Start[3], HalfWidth;				// the middle of both cross-sections
	float End[3], HalfThickness;			// how far above and below it still marks things
	float StartSide[3], StartV;				// unit vectors across; the pattern's place along (1 = one repeat)
	float EndSide[3], EndV;
	float StartNormal[3], StartStrength;	// 0..1
	float EndNormal[3], EndStrength;
	float Kind, Ground, Life, Mirror;		// RhiTraceKind, RhiTraceGround, seconds, 1 = left-right reversed
};

// One alpha-blended particle for volumetric smoke (RhiDevice::AddVolumeParticles).
struct RhiVolumeParticle
{
	float Position[3];	// centre, world space
	float Radius;			// metres: the sprite's visible extent
	float Color[4];		// vertex colour and opacity (0..1)
	float Uv[4];			// the sprite's cell of the texture: u0, v0, du, dv
	float Glow;			// 1: drawn with the "screen" blend (it only brightened the scene), 0: alpha blend
	float Fire;			// 0 smoke, 1 fireball, 2 flame, 3 jet, 4 dust (Color[3] = its heat: 1 fresh .. 0 gone)
	float Seed;			// fire: noise offset; flames of one emitter share it
	float Scale;			// fire: the emitter's largest particle (m), constant
	float Clean;			// fireball: 1 = a muzzle flash or an exhaust, without soot
};

// An explosion, for its purely visual sparks, chunks and ring of dust (RhiDevice::AddBlast).
struct RhiBlast
{
	float Position[3];
	float Radius;			// size of the blast (m)
	float Ground[3];		// the ground below it and its normal (GroundValid)
	float Normal[3];
	bool GroundValid;
	float Dust[3];			// colour of the ground's dust
	float Sparks;			// how many sparks and chunks: 1 = usual
	float Chunks;
};

// What a live option apply (RhiDevice::ApplyOptions) did: the RhiRebuild groups re-created and those that failed (their
// feature was switched off), which enhancements and whether the upscaler fell back for that, and how long it took.
struct RhiApplyResult
{
	uint32_t rebuilt;
	uint32_t failed;
	bool failed_enhancement[int(RhiEnhancement::COUNT)];
	bool failed_upscaler;
	bool restart_upscaler;		// DLSS chosen but Streamline was not loaded at start: TAAU runs until the next start
	float ms;
};

struct RhiLightProbes;	// rhi_light_probes.h

class RhiDevice : public RhiUnknown
{
public:
	// Device state / presentation
	virtual HRESULT TestCooperativeLevel(void) = 0;
	virtual HRESULT Reset(D3DPRESENT_PARAMETERS *params) = 0;
	virtual HRESULT Present(const RECT *src, const RECT *dst, HWND dest_window, const RGNDATA *dirty) = 0;
	virtual HRESULT BeginScene(void) = 0;
	virtual HRESULT EndScene(void) = 0;
	virtual HRESULT Clear(DWORD count, const D3DRECT *rects, DWORD flags, D3DCOLOR color, float z, DWORD stencil) = 0;
	virtual HRESULT SetViewport(const D3DVIEWPORT9 *viewport) = 0;
	virtual void SetGammaRamp(UINT swap_chain, DWORD flags, const D3DGAMMARAMP *ramp) = 0;
	virtual HRESULT GetDisplayMode(UINT swap_chain, D3DDISPLAYMODE *mode) = 0;
	virtual HRESULT GetDeviceCaps(D3DCAPS9 *caps) = 0;
	virtual UINT GetAvailableTextureMem(void) = 0;
	virtual HRESULT EvictManagedResources(void) = 0;
	virtual HRESULT ValidateDevice(DWORD *num_passes) = 0;

	// Resource creation
	virtual HRESULT CreateTexture(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture, HANDLE *shared_handle) = 0;
	virtual HRESULT CreateVertexBuffer(UINT length, DWORD usage, DWORD fvf, D3DPOOL pool, RhiVertexBuffer **buffer, HANDLE *shared_handle) = 0;
	virtual HRESULT CreateIndexBuffer(UINT length, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiIndexBuffer **buffer, HANDLE *shared_handle) = 0;
	virtual HRESULT CreateRenderTarget(UINT width, UINT height, D3DFORMAT format, D3DMULTISAMPLE_TYPE multisample, DWORD quality, BOOL lockable, RhiSurface **surface, HANDLE *shared_handle) = 0;
	virtual HRESULT CreateOffscreenPlainSurface(UINT width, UINT height, D3DFORMAT format, D3DPOOL pool, RhiSurface **surface, HANDLE *shared_handle) = 0;
	virtual HRESULT CreateAdditionalSwapChain(D3DPRESENT_PARAMETERS *params, RhiSwapChain **swap_chain) = 0;

	// Copies
	virtual HRESULT UpdateTexture(RhiBaseTexture *src, RhiBaseTexture *dst) = 0;
	virtual HRESULT UpdateSurface(RhiSurface *src, const RECT *src_rect, RhiSurface *dst, const POINT *dst_point) = 0;
	virtual HRESULT GetRenderTargetData(RhiSurface *render_target, RhiSurface *dst) = 0;
	virtual HRESULT GetFrontBufferData(UINT swap_chain, RhiSurface *dst) = 0;
	virtual HRESULT StretchRect(RhiSurface *src, const RECT *src_rect, RhiSurface *dst, const RECT *dst_rect, D3DTEXTUREFILTERTYPE filter) = 0;

	// Render targets
	virtual HRESULT GetBackBuffer(UINT swap_chain, UINT index, D3DBACKBUFFER_TYPE type, RhiSurface **surface) = 0;
	virtual HRESULT GetRenderTarget(DWORD index, RhiSurface **surface) = 0;
	virtual HRESULT SetRenderTarget(DWORD index, RhiSurface *surface) = 0;
	virtual HRESULT GetDepthStencilSurface(RhiSurface **surface) = 0;
	virtual HRESULT SetDepthStencilSurface(RhiSurface *surface) = 0;

	// Fixed-function state
	virtual HRESULT SetTransform(D3DTRANSFORMSTATETYPE state, const D3DMATRIX *matrix) = 0;
	virtual HRESULT GetTransform(D3DTRANSFORMSTATETYPE state, D3DMATRIX *matrix) = 0;
	virtual HRESULT SetMaterial(const D3DMATERIAL9 *material) = 0;
	virtual HRESULT SetLight(DWORD index, const D3DLIGHT9 *light) = 0;
	virtual HRESULT LightEnable(DWORD index, BOOL enable) = 0;
	virtual HRESULT SetRenderState(D3DRENDERSTATETYPE state, DWORD value) = 0;
	virtual HRESULT SetTextureStageState(DWORD stage, D3DTEXTURESTAGESTATETYPE type, DWORD value) = 0;
	virtual HRESULT SetSamplerState(DWORD sampler, D3DSAMPLERSTATETYPE type, DWORD value) = 0;
	virtual HRESULT SetTexture(DWORD stage, RhiBaseTexture *texture) = 0;
	virtual HRESULT SetNPatchMode(float segments) = 0;
	virtual HRESULT SetSoftwareVertexProcessing(BOOL software) = 0;

	// Geometry
	virtual HRESULT SetFVF(DWORD fvf) = 0;
	virtual HRESULT SetVertexShader(void *shader) = 0;		// only ever nullptr (fixed function)
	virtual HRESULT SetStreamSource(UINT stream, RhiVertexBuffer *buffer, UINT offset, UINT stride) = 0;
	virtual HRESULT SetIndices(RhiIndexBuffer *buffer) = 0;
	virtual HRESULT DrawIndexedPrimitive(D3DPRIMITIVETYPE type, INT base_vertex, UINT min_index, UINT num_vertices, UINT start_index, UINT prim_count) = 0;

	/*
	** Helpers replacing D3DX (implemented per backend).
	*/
	// D3DXLoadSurfaceFromSurface: copy with format conversion and optional filtering.
	virtual HRESULT LoadSurfaceFromSurface(RhiSurface *dst, const RECT *dst_rect, RhiSurface *src, const RECT *src_rect, DWORD filter, D3DCOLOR color_key) = 0;
	// D3DXSaveSurfaceToFile (TGA/BMP etc.).
	virtual HRESULT SaveSurfaceToFile(const char *path, RhiImageFileFormat format, RhiSurface *surface) = 0;
	// D3DXCreateTexture: like CreateTexture, but adjusts size/format/levels to what the device supports.
	virtual HRESULT CreateTextureChecked(UINT width, UINT height, UINT levels, DWORD usage, D3DFORMAT format, D3DPOOL pool, RhiTexture **texture) = 0;
	// D3DXCreateTextureFromFileEx with default parameters except levels.
	virtual HRESULT CreateTextureFromFile(const char *path, UINT levels, RhiTexture **texture) = 0;
	// D3DXFilterTexture: regenerate mip levels below 'src_level' with a box filter.
	virtual HRESULT FilterTexture(RhiBaseTexture *texture, UINT src_level, DWORD filter) = 0;

	/*
	** Extensions beyond D3D9 (no-ops where a backend has no use for them).
	*/
	// Marks the 3D world pass of a frame (scene, sky, effects), as opposed to HUD/2D. Backends that
	// upscale (render scale, DLSS/FSR) render the world pass at the render resolution and compose
	// it into the back buffer when the phase ends.
	virtual void SetRenderPhase(RhiRenderPhase) {}
	// The main camera of the world pass (unjittered view and projection, D3D layout), used for
	// motion vectors and history reprojection by temporal upscalers. Called once per frame.
	virtual void SetWorldCamera(const D3DMATRIX &, const D3DMATRIX &) {}
	// Per-object motion: the draws that follow belong to the object 'key' whose transform this frame
	// is 'transform' (D3D layout). The backend remembers last frame's transform per key and derives the
	// object's world-space motion from it. nullptr = static geometry (no object motion).
	virtual void SetMotionObject(const void * /*key*/, const D3DMATRIX * /*transform*/) {}
	// Per-vertex world-space motion (previous - current position, xyz floats) for buffer vertices
	// [first_vertex, first_vertex + count) of the stream drawn next, e.g. CPU-skinned meshes.
	// Stays set until called with count 0. Added to the object motion above.
	virtual void SetVertexMotion(UINT /*first_vertex*/, UINT /*count*/, const float * /*xyz*/) {}
	// The scene's sun: unit world-space direction towards the sun, nullptr = no sun. Called once per
	// frame before the world pass; used by ray traced shadows.
	virtual void SetSunLight(const float * /*toward_sun*/) {}
	// The sun light's colour (the diffuse the engine lights dynamic objects with), for ray traced relighting.
	virtual void SetSunColor(const float * /*rgb*/) {}
	// Lighting class of the draws that follow (until changed). Ray traced shadows use it so prelit
	// surfaces, whose baked lighting has the static shadows already, only get shadows of dynamic objects.
	virtual void SetDrawLighting(RhiDrawLighting) {}
	// Whether the draws that follow (until changed) are static level geometry (terrain, cave walls, tiles: not
	// units, not animated level objects). Ray tracing counts them as static occluders even when they are lit at
	// run time, like Glacier's mountain and ice cave.
	virtual void SetDrawLevel(bool) {}
	// Whether the vertex normals of the draws that follow (until changed) are for surface detail only: prelit meshes carry
	// their stored normals (meshvertexnormals.h) for surface detail, but their light is baked (SurfaceWear also takes it as
	// its "static prelit mesh" mark). The backend treats
	// such a draw as one without normals for everything else (vertex lighting, ray tracing, bump maps, grass placement).
	virtual void SetDrawDetailNormal(bool) {}
	// The following draws (until called with nullptr) belong to a vehicle with this ground contact (rhi_vehicle_dirt.h): the
	// backend puts dust and mud on its lower part (RhiEnhancement::VEHICLE_DIRT). The data is copied.
	virtual void SetDrawDirt(const RhiVehicleDirt * /*dirt*/) {}
	// Sources of light slots 0..count-1 just set with SetLight (directional stand-ins for point and spot
	// lights); slots from count on have none. Used by ray traced local light shadows.
	virtual void SetLightSources(UINT /*count*/, const RhiLightSource * /*sources*/) {}
	// All point and spot lights of the level that are on (static lights, switched by building power),
	// once per frame before the world pass. Used by ray traced local light shadows.
	virtual void SetSceneLights(UINT /*count*/, const RhiLightSource * /*lights*/) {}
	// Short-lived point lights of this frame (muzzle flashes, explosions) and the vehicles' headlights (spots): ray
	// traced backends light the whole view with them, the Vulkan backend without RT a screen-space pass
	// (RhiEnhancement::DYNAMIC_LIGHTS, HEADLIGHTS). At most 48 are kept.
	virtual void SetDynamicLights(UINT /*count*/, const RhiLightSource * /*lights*/) {}
	// The file name a texture was loaded from: ray traced reflections derive the surface's material
	// (metal, polished floor, ...) from it.
	virtual void SetTextureName(RhiBaseTexture * /*texture*/, const char * /*name*/) {}
	// True while the backend draws ray traced sun shadows: the engine then skips its projected
	// shadow textures of dynamic objects, which would double them.
	virtual bool HasRayTracedShadows() const { return false; }
	// How the following draws take part in ray traced effects: normally; SHADOW_ONLY: not drawn at all, but
	// they cast shadows and show in reflections (the player's own body in first person); VIEW_MODEL: drawn,
	// but they cast nothing (the weapon in first person).
	virtual void SetTraceMode(RhiTraceMode /*mode*/) {}
	// The opaque meshes of a scene are drawn, the transparent ones follow (the Vulkan backend draws its
	// grass here).
	virtual void OpaqueWorldDone() {}
	// Marks on the level's surfaces, drawn into the opaque picture before it is lit (the "Bump maps" option):
	// false = use the old decals. AddTrace returns an id; a later call with it changes that mark (a track that is
	// still being laid) while it exists.
	virtual bool HasTraces() const { return false; }
	virtual int AddTrace(const RhiTrace & /*trace*/, int /*id*/ = -1) { return -1; }
	// A level is being unloaded: forget what was kept about its geometry.
	virtual void LevelChanged() {}
	// Volumetric smoke (RhiEnhancement::VOLUMETRIC_SMOKE): true while the backend takes alpha-blended
	// particles of the world camera (view: the current view, D3D layout) as volumes instead of sprites (then the engine doesn't draw them).
	virtual bool WantsVolumeParticles(const D3DMATRIX & /*view*/) const { return false; }
	// Alpha-blended particles of one emitter: world-space centres, their sprite's cell of 'texture'.
	virtual void AddVolumeParticles(RhiBaseTexture * /*texture*/, UINT /*count*/, const RhiVolumeParticle * /*particles*/) {}
	// Sky and weather: what the backend draws of it (1 clouds and their shadows, 2 wet ground); its state, every frame;
	// how much of the sun the clouds leave at a place (0..1).
	virtual int WantsWeather() const { return 0; }
	virtual void SetWeather(const RhiWeather & /*weather*/) {}
	virtual float GetSunThroughClouds(const float * /*eye*/) const { return 1.0f; }
	// Relit world on non-RT GPUs (docs/specs/relit-world.md decision 4): the level's baked irradiance probes, nullptr = none
	// (level change, bake not done yet: the world keeps its bake). The device copies what it needs during the call.
	virtual void SetLightProbes(const RhiLightProbes * /*probes*/) {}
	// Whether the ray traced relight shades the world (Relit world's RT path): then the probes are never read, and the game
	// skips their bake (rhi_light_probe_bake.h Light_Probe_Bake_Wanted).
	virtual bool RelightsWorldByTracing() const { return false; }
	// The level's glowing surfaces (static and static anim meshes, at their place at level load), once their textures have
	// loaded; 0 / nullptr = none (level change). Ray traced backends make the ones near the eye lights whether or not they are
	// drawn in the frame (a ceiling lamp overhead lights the room). The device copies them during the call.
	virtual void SetLevelGlows(UINT /*count*/, const RhiLevelGlow * /*glows*/) {}

	// The same for fire (additive fireballs and flames; AddVolumeParticles takes them too).
	virtual bool WantsFireParticles(const D3DMATRIX & /*view*/) const { return false; }
	virtual void AddBlast(const RhiBlast & /*blast*/) {}
	// Game time (s) of the frame being drawn: what AddBlast started, and the flames, move with it.
	virtual void SetEffectTime(float /*seconds*/) {}

	// Render capture harness: start the frame counters that pick noise patterns and upscaler jitter
	// (and the blast seeds) from zero, so frame N of a level is drawn the same in every run however
	// many menu and loading frames came before.
	virtual void RestartFrameSequence() {}

	// Render capture harness, still views: work the renderer spreads over frames to keep frame times even (grass
	// planting within a time budget per frame) is done at once, so a view captured a few frames after the camera
	// jumped there shows it complete. Not for --capture-play, which measures frame times.
	virtual void SetSpreadWorkAtOnce(bool /*at_once*/) {}

	// Live graphics options: compare the current option values (Rhi_Current_Option_State) with those the resources
	// were made for, wait for the GPU and re-create only the affected resource groups (Live_Rebuild_Set). Called
	// between frames on the main thread. Without a backend that supports it: nothing happens.
	virtual void ApplyOptions(RhiApplyResult &result) { result = {}; }
	// The RhiRebuild groups ApplyOptions would re-create now; 0 = nothing to do (no wait message needed).
	virtual uint32_t PendingOptionsRebuild() const { return 0; }
	// Groups the next ApplyOptions rebuilds whatever the option snapshot says (game-side options outside RhiOptionState,
	// such as HD textures: REBUILD_TEXTURES).
	virtual void RequestOptionsRebuild(uint32_t groups) { (void)groups; }
};

/*
** RhiInterface: adapter enumeration and device creation (IDirect3D9 equivalent).
*/
class RhiInterface : public RhiUnknown
{
public:
	virtual UINT GetAdapterCount(void) = 0;
	virtual HRESULT GetAdapterIdentifier(UINT adapter, DWORD flags, D3DADAPTER_IDENTIFIER9 *identifier) = 0;
	virtual UINT GetAdapterModeCount(UINT adapter, D3DFORMAT format) = 0;
	virtual HRESULT EnumAdapterModes(UINT adapter, D3DFORMAT format, UINT mode, D3DDISPLAYMODE *display_mode) = 0;
	virtual HRESULT GetAdapterDisplayMode(UINT adapter, D3DDISPLAYMODE *mode) = 0;
	virtual HRESULT GetDeviceCaps(UINT adapter, D3DDEVTYPE type, D3DCAPS9 *caps) = 0;
	virtual HRESULT CheckDeviceFormat(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapter_format, DWORD usage, D3DRESOURCETYPE resource_type, D3DFORMAT check_format) = 0;
	virtual HRESULT CheckDepthStencilMatch(UINT adapter, D3DDEVTYPE type, D3DFORMAT adapter_format, D3DFORMAT render_target_format, D3DFORMAT depth_stencil_format) = 0;
	virtual HRESULT CreateDevice(UINT adapter, D3DDEVTYPE type, HWND focus_window, DWORD behavior_flags, D3DPRESENT_PARAMETERS *params, RhiDevice **device) = 0;
};

// World render resolution relative to the back buffer (Vulkan backend; 1.0 = native). Set from
// --render-scale <0.25..1>; the environment variable OPENW3D_RENDER_SCALE overrides it.
void Rhi_Set_Render_Scale(float scale);
float Rhi_Get_Render_Scale(void);

// How the world pass gets from the render resolution to the back buffer (Vulkan backend). The values
// (enum class RhiUpscaler: NONE, TAAU, DLSS, FSR) are in rhi_live_options.h, portable for its tests.
void Rhi_Set_Upscaler(RhiUpscaler upscaler);
RhiUpscaler Rhi_Get_Upscaler(void);
bool Rhi_Parse_Upscaler(const char *name, RhiUpscaler &upscaler);	// "dlaa" gives DLSS (see below)
// DLAA: DLSS at the full resolution (anti-aliasing only). Forces the render scale to 1.
void Rhi_Set_Dlaa(bool dlaa);
bool Rhi_Get_Dlaa(void);		// set, or OPENW3D_UPSCALER=dlaa
bool Rhi_Is_Dlaa_Name(const char *name);
// Streamline was loaded at start (Windows, its DLL next to the game, not OPENW3D_STREAMLINE=0): only then can DLSS
// be switched on without a restart (Live_Upscaler_Possible).
bool Rhi_Streamline_Loaded(void);

// NVIDIA Reflex low latency (Vulkan, through Streamline; no frame generation). 0 off, 1 on, 2 on + boost.
// Set before the renderer starts (turning it on later needs a restart); OPENW3D_REFLEX overrides.
void Rhi_Set_Reflex_Mode(int mode);
// Game loop markers: simulation start (Reflex sleeps here), simulation end / render submit start.
void Rhi_Reflex_Simulation_Start(void);
void Rhi_Reflex_Simulation_End(void);

// Ray traced lighting (Vulkan with ray queries): sun shadows, AO, reflections, indirect light. Read when the
// device is created; the OPENW3D_RT_SHADOWS / _AO / _REFLECTIONS environment variables override them.
void Rhi_Set_Ray_Traced_Shadows(bool on);
bool Rhi_Get_Ray_Traced_Shadows(void);
void Rhi_Set_Ray_Traced_AO(bool on);
bool Rhi_Get_Ray_Traced_AO(void);
// AO strength in percent of the default (0..100; RayTracedAOStrength): lighter AO for readability.
void Rhi_Set_Ray_Traced_AO_Strength(int percent);
int Rhi_Get_Ray_Traced_AO_Strength(void);
void Rhi_Set_Ray_Traced_Reflections(bool on);
bool Rhi_Get_Ray_Traced_Reflections(void);
// Sharpening strengths in percent, 0..100 (RhiEnhancement::SHARPEN; INI SharpenStrength / ClarityStrength, 0 turns that
// step off). Read every frame (vk_post.cpp); OPENW3D_SHARPEN_STRENGTH / OPENW3D_CLARITY_STRENGTH override them.
void Rhi_Set_Sharpen_Strength(int percent);
int Rhi_Get_Sharpen_Strength(void);
void Rhi_Set_Clarity_Strength(int percent);
int Rhi_Get_Clarity_Strength(void);
void Rhi_Set_Ray_Traced_GI(bool on);
bool Rhi_Get_Ray_Traced_GI(void);
// Ray traced lighting of the prelit level geometry (sun, level lights and one bounce, replacing the bake).
void Rhi_Set_Ray_Traced_Relight(bool on);
bool Rhi_Get_Ray_Traced_Relight(void);
// Sun-averted contrast of relighting (RayTracedSunContrast, on by default): faces turned away from the sun read darker.
// Read when the relight pipelines are made (device creation, live apply); OPENW3D_RT_RELIGHT_AVERTED overrides the strength.
void Rhi_Set_Ray_Traced_Sun_Contrast(bool on);
bool Rhi_Get_Ray_Traced_Sun_Contrast(void);
// Vulkan rendering enhancements (Video options / command line); read when the device is created.
// RhiEnhancement and its options table (INI key, flag, default) live in rhi_enhancements.h.
void Rhi_Set_Enhancement(RhiEnhancement which, bool on);
bool Rhi_Get_Enhancement(RhiEnhancement which);
void Rhi_Set_Volumetric_Fog_Quality(int quality);		// 1 low, 2 medium, 3 high
int Rhi_Get_Volumetric_Fog_Quality(void);
void Rhi_Set_Ground_Clutter_Density(int level);		// 1 low, 2 high (RhiEnhancement::GROUND_CLUTTER; INI GroundClutterDensity)
int Rhi_Get_Ground_Clutter_Density(void);
// Rock displacement height in cm, clamped 35..100 (RhiEnhancement::ROCK_DISPLACEMENT; INI RockDisplacementHeight). Read
// per draw (vk_draw.cpp), so it applies on Apply without a rebuild; OPENW3D_ROCK_DISPLACEMENT_HEIGHT overrides it.
void Rhi_Set_Rock_Displacement_Height(int cm);
int Rhi_Get_Rock_Displacement_Height(void);
// Parallax depth in percent of the setup's relief, clamped 50..200 (RhiEnhancement::PARALLAX_MAPPING; INI ParallaxDepth).
// Read per draw (vk_draw.cpp), so it applies on Apply without a rebuild; OPENW3D_PARALLAX_DEPTH overrides it.
void Rhi_Set_Parallax_Depth(int percent);
int Rhi_Get_Parallax_Depth(void);

// Level colour look strength in percent, clamped 0..200, default 100 (RhiEnhancement::LEVEL_GRADES; INI LevelGradesStrength;
// 0 = neutral). Read every frame (vk_hdr.cpp Update_Level_Look), so it applies live; OPENW3D_LEVEL_GRADES_STRENGTH (0..2) overrides it.
void Rhi_Set_Level_Grades_Strength(int percent);
int Rhi_Get_Level_Grades_Strength(void);
// Surface wear strength in percent, clamped 0..200 (RhiEnhancement::SURFACE_WEAR; INI SurfaceWearStrength). Read per draw
// (vk_draw.cpp), so it applies on Apply without a rebuild; OPENW3D_SURFACE_WEAR_STRENGTH overrides it.
void Rhi_Set_Surface_Wear_Strength(int percent);
int Rhi_Get_Surface_Wear_Strength(void);
// The map file of the level being loaded ("C&C_Islands.mix"): per-level colour grade (RhiEnhancement::FILMIC).
// Read every frame; "" until a level is loaded.
void Rhi_Set_Level_Name(const char *map_name);
const char *Rhi_Get_Level_Name(void);

// Every renderer option the live apply compares, from the Rhi_Get_* getters (so the environment overrides of render
// scale and upscaler, which the getters apply, are included).
RhiOptionState Rhi_Current_Option_State(void);

// Creates the API entry object (Vulkan, the only backend); nullptr without a usable Vulkan 1.3 device.
RhiInterface *Rhi_Create_Interface(void);
