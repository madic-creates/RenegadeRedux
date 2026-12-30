// Relit world light probe bake at level load (lightprobebake.h, docs/specs/relit-world.md decision 4).
//
// Why a copy and not PhysicsSceneClass::Cast_Ray from the job: the engine's ray casts are not thread safe (static scratch
// normals in meshgeometry.cpp, transforms of doors and elevators the game thread moves, objects freed at level unload), and
// the bake must never block the game thread. The copy is taken once on the game thread (a few ms) and the job works on it alone.

#include "lightprobebake.h"

#include "rhi/rhi.h"
#include "rhi/rhi_enhancements.h"
#include "rhi/rhi_light_probe_bake.h"
#include "rhi/rhi_glow.h"
#include "rhi/rhi_live_options.h"
#include "rhi/vulkan/vk_relit_world.h"
#include "backgroundmgr.h"
#include "dx8wrapper.h"
#include "combat.h"
#include "pscene.h"
#include "phys.h"
#include "staticphys.h"
#include "lightphys.h"
#include "light.h"
#include "lightenvironment.h"
#include "mesh.h"
#include "meshmdl.h"
#include "texture.h"
#include "vertmaterial.h"
#include "shader.h"
#include "wwdebug.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace {

// Where a mesh's colour comes from; read on the game thread once its textures have loaded (they load on demand: on the
// first frame of a level most are not yet, so the copy asks them to load and waits up to TEXTURE_WAIT_FRAMES frames).
struct MaterialSource
{
	TextureClass *Albedo = nullptr;		// referenced while waiting
	TextureClass *Light = nullptr;		// the lightmap of the multi-texture or multi-pass modes, without vertex colours
	float Bake[3] = { 1.0f, 1.0f, 1.0f };
	bool BakeKnown = false;			// vertex colours
};

// A glowing surface (lamp, light panel, screen): the polygons of one mesh drawn with one glowing texture. Its light colour is the
// texture's glow colour, known once the texture has loaded (Wait_For_Textures); then it becomes a bake light.
struct GlowSource
{
	TextureClass *Texture = nullptr;	// referenced while waiting
	float Tint[3] = { 1.0f, 1.0f, 1.0f };
	RhiProbeBakeGlow Shape = {};
	float Axis[3][3] = {};			// the mesh's axes in the world, unit (the RT path's level list, RhiLevelGlow)
	int Kind = 0;					// 0 static, 1 static anim (screens, doors: a light only), 2 dynamic (OPENW3D_PROBE_GLOW_LOG only)
};

// OPENW3D_RELIT_PROBE_GLOW_GAIN overrides the glowing surfaces' gain in the bake (0..16).
float Glow_Gain(void)
{
	const char *env = getenv("OPENW3D_RELIT_PROBE_GLOW_GAIN");
	if (env == nullptr || env[0] == 0) return LIGHT_PROBE_GLOW_GAIN;
	const float value = float(atof(env));
	return std::isfinite(value) ? std::min(std::max(value, 0.0f), 16.0f) : LIGHT_PROBE_GLOW_GAIN;
}

// OPENW3D_RELIT_PROBE_GLOW_CAP overrides the cap the bake rolls a probe's summed glowing-surface light off towards (0 = no
// roll-off, up to 16; Light_Probe_Bake_Glow_Roll_Off).
float Glow_Cap(void);

// OPENW3D_RELIT_PROBE_LIFT=0 bakes probes just inside a floor where they are (invalid) instead of above it (comparisons).
bool Probe_Lift(void)
{
	return Env_Switch_On(getenv("OPENW3D_RELIT_PROBE_LIFT"), true);
}

float Glow_Cap(void)
{
	const char *env = getenv("OPENW3D_RELIT_PROBE_GLOW_CAP");
	if (env == nullptr || env[0] == 0) return LIGHT_PROBE_GLOW_CAP;
	const float value = float(atof(env));
	return std::isfinite(value) ? std::min(std::max(value, 0.0f), 16.0f) : LIGHT_PROBE_GLOW_CAP;
}

bool Glow_Log(void)
{
	static const bool on = Env_Switch_On(getenv("OPENW3D_PROBE_GLOW_LOG"), false);
	return on;
}

constexpr int TEXTURE_WAIT_FRAMES = 240;

struct BakeJob
{
	std::vector<MaterialSource> Sources;
	std::vector<GlowSource> Glows;
	int WaitFrames = 0;
	RhiProbeBakeScene Scene;
	std::string Level;
	std::string Path;
	uint64_t Hash = 0;
	RhiLightProbes Probes;
	std::atomic<bool> Cancel{ false };
	std::atomic<bool> Done{ false };
	bool Ok = false;
	bool FromCache = false;
	double Seconds = 0.0;
	int Threads = 0;
};

enum class State { IDLE, WAITING, BAKING, HANDED, NONE };

State Current = State::IDLE;
std::string CurrentLevel;
bool SkipLogged = false;	// "no bake, the RT relight shades the world" written for this level
std::unique_ptr<BakeJob> Job;
std::thread Worker;

void Log(const char *format, ...)
{
	static FILE *file = fopen("_relit_probes.log", "a");
	if (file == nullptr) return;
	va_list args;
	va_start(args, format);
	vfprintf(file, format, args);
	va_end(args);
	fputc('\n', file);
	fflush(file);
}

RhiDevice *Device(void);

bool Bake_Wanted(const std::string &level)
{
	const char *env = getenv(Rhi_Enhancement_Info(RhiEnhancement::RELIT_WORLD).env);
	const bool relit_world = Env_Switch_On(env != nullptr && env[0] != 0 ? env : nullptr, Rhi_Get_Enhancement(RhiEnhancement::RELIT_WORLD));
	RhiDevice *device = Device();
	const bool rt_relights = device != nullptr && device->RelightsWorldByTracing();
	const char *force = getenv("OPENW3D_PROBE_BAKE");
	const bool wanted = Light_Probe_Bake_Wanted(force, relit_world, rt_relights);
	if (!wanted && relit_world && rt_relights && !SkipLogged) {
		Log("Relit probes: %s: no bake, the RT relight shades the world (switching it off starts the bake)", level.c_str());
		SkipLogged = true;
	}
	return wanted;
}

bool Texture_Mean(TextureClass *texture, float rgb[3])
{
	if (texture == nullptr) return false;
	RhiTexture *rhi = texture->Peek_DX8_Texture();
	return rhi != nullptr && rhi->GetMeanColor(rgb);
}

bool Texture_Glow(TextureClass *texture, float rgb[3])
{
	if (texture == nullptr) return false;
	RhiTexture *rhi = texture->Peek_DX8_Texture();
	return rhi != nullptr && rhi->GetGlowColor(rgb);
}

// Mean of the packed 0xAARRGGBB colours.
bool Colour_Mean(const unsigned *colours, int count, float rgb[3])
{
	if (colours == nullptr || count <= 0) return false;
	double sum[3] = {};
	for (int i = 0; i < count; ++i) {
		sum[0] += (colours[i] >> 16) & 0xff;
		sum[1] += (colours[i] >> 8) & 0xff;
		sum[2] += colours[i] & 0xff;
	}
	for (int c = 0; c < 3; ++c) rgb[c] = float(sum[c] / (255.0 * count));
	return true;
}

struct CopyStats
{
	std::unordered_map<TextureClass *, bool> GlowNames;	// texture -> its name is a light source's (Rhi_Is_Glow_Name)
	int GlowKind = 0;			// not 0: only the glowing surfaces are taken (GlowSource::Kind), no geometry
	int Meshes = 0;
	int Hidden = 0, Translucent = 0, Empty = 0;	// skipped meshes (hidden: mostly the inactive LODs of an HLOD)
	int NotInitialized = 0;						// textures asked to load
};

// The picture of polygon p: stage 0's, or stage 1's on a mesh with multi-texture lightmaps (PrelitMode 2: stage 0 is the lightmap).
TextureClass *Polygon_Picture(MeshModelClass *model, int p)
{
	if (model->Get_Flag(MeshGeometryClass::PRELIT_MASK) == MeshGeometryClass::PRELIT_LIGHTMAP_MULTI_TEXTURE) {
		if (TextureClass *picture = model->Peek_Texture(p, 0, 1)) return picture;
	}
	return model->Peek_Texture(p, 0, 0);
}

// Whether polygon p glows, by the RT path's rule (rhi_glow.h Rhi_Surface_Glows): an opaque draw (no blending, no alpha test)
// that is unlit or prelit with a glowing picture name, or lit and self-lit (emissive vertex colours, or a material emissive
// over 0.2, which is then the tint). Not when a later pass multiplies it down (a purchase terminal's bars under their gradient).
bool Polygon_Glows(MeshModelClass *model, int p, const TriIndex &tri, TextureClass *picture, CopyStats &stats, float tint[3])
{
	const ShaderClass shader = model->Get_Shader(p, 0);
	if (shader.Get_Alpha_Test() != ShaderClass::ALPHATEST_DISABLE || shader.Get_Src_Blend_Func() != ShaderClass::SRCBLEND_ONE ||
		shader.Get_Dst_Blend_Func() != ShaderClass::DSTBLEND_ZERO) {
		return false;
	}
	RhiGlowSurface surface = {};
	surface.Prelit = model->Get_Flag(MeshGeometryClass::PRELIT_MASK) != 0;
	VertexMaterialClass *material = model->Peek_Material(tri[0], 0);
	if (material != nullptr && material->Get_Lighting()) {
		surface.Lighting = true;
		surface.EmissiveFromVertex = material->Get_Emissive_Color_Source() == VertexMaterialClass::COLOR1 && model->Get_DCG_Array(0) != nullptr;
		Vector3 emissive;
		material->Get_Emissive(&emissive);
		surface.Emissive[0] = emissive.X;
		surface.Emissive[1] = emissive.Y;
		surface.Emissive[2] = emissive.Z;
	}
	auto known = stats.GlowNames.find(picture);
	if (known == stats.GlowNames.end()) {
		known = stats.GlowNames.emplace(picture, Rhi_Is_Glow_Name(picture->Get_Texture_Name().Peek_Buffer())).first;
	}
	surface.GlowName = known->second;
	for (int pass = 1; pass < model->Get_Pass_Count() && !surface.Darkened; ++pass) {
		const ShaderClass later = model->Get_Shader(p, pass);
		surface.Darkened = later.Get_Src_Blend_Func() == ShaderClass::SRCBLEND_ZERO && later.Get_Dst_Blend_Func() == ShaderClass::DSTBLEND_SRC_COLOR;
	}
	return Rhi_Surface_Glows(surface, tint);
}

// The glowing surfaces of a mesh, one per glowing texture and tint: their bounds in the mesh's own axes (as the RT path takes
// a draw's), the world normal of the thinnest axis and which way their faces look.
void Copy_Glows(MeshClass *mesh, MeshModelClass *model, const TriIndex *poly, int polys, int verts, uint32_t material, std::vector<GlowSource> &glows, CopyStats &stats)
{
	struct Group
	{
		TextureClass *Texture;
		float Tint[3];
		float Lo[3], Hi[3];
		double Normal[3];
	};
	std::vector<Group> groups;
	const Vector3 *vertex = model->Get_Vertex_Array();
	const Matrix3D &tm = mesh->Get_Transform();
	for (int p = 0; p < polys; ++p) {
		TextureClass *texture = Polygon_Picture(model, p);
		if (texture == nullptr) continue;
		const TriIndex &tri = poly[p];
		if (tri[0] < 0 || tri[0] >= verts || tri[1] < 0 || tri[1] >= verts || tri[2] < 0 || tri[2] >= verts) continue;
		float tint[3];
		if (!Polygon_Glows(model, p, tri, texture, stats, tint)) continue;
		Group *group = nullptr;
		for (Group &g : groups) {
			if (g.Texture == texture && g.Tint[0] == tint[0] && g.Tint[1] == tint[1] && g.Tint[2] == tint[2]) group = &g;
		}
		if (group == nullptr) {
			groups.push_back(Group{ texture, { tint[0], tint[1], tint[2] }, { 1e30f, 1e30f, 1e30f }, { -1e30f, -1e30f, -1e30f }, { 0.0, 0.0, 0.0 } });
			group = &groups.back();
		}
		for (int v = 0; v < 3; ++v) {
			const Vector3 &l = vertex[tri[v]];
			const float c[3] = { l.X, l.Y, l.Z };
			for (int a = 0; a < 3; ++a) {
				group->Lo[a] = std::min(group->Lo[a], c[a]);
				group->Hi[a] = std::max(group->Hi[a], c[a]);
			}
		}
		const Vector3 w0 = tm * vertex[tri[0]], w1 = tm * vertex[tri[1]], w2 = tm * vertex[tri[2]];
		Vector3 n;
		Vector3::Cross_Product(w1 - w0, w2 - w0, &n);	// the W3D face normal (rhi_light_probe_bake.h trace)
		group->Normal[0] += n.X;
		group->Normal[1] += n.Y;
		group->Normal[2] += n.Z;
	}
	const Vector3 axes[3] = { tm.Get_X_Vector(), tm.Get_Y_Vector(), tm.Get_Z_Vector() };
	for (const Group &g : groups) {
		GlowSource source;
		source.Texture = g.Texture;
		source.Kind = stats.GlowKind;
		for (int a = 0; a < 3; ++a) source.Tint[a] = g.Tint[a];
		RhiProbeBakeGlow &shape = source.Shape;
		const Vector3 centre = tm * Vector3((g.Lo[0] + g.Hi[0]) * 0.5f, (g.Lo[1] + g.Hi[1]) * 0.5f, (g.Lo[2] + g.Hi[2]) * 0.5f);
		shape.Center[0] = centre.X;
		shape.Center[1] = centre.Y;
		shape.Center[2] = centre.Z;
		for (int a = 0; a < 3; ++a) shape.Half[a] = (g.Hi[a] - g.Lo[a]) * 0.5f * axes[a].Length();
		for (int a = 0; a < 3; ++a) {
			const float l = axes[a].Length();
			source.Axis[a][0] = l > 1e-6f ? axes[a].X / l : (a == 0 ? 1.0f : 0.0f);
			source.Axis[a][1] = l > 1e-6f ? axes[a].Y / l : (a == 1 ? 1.0f : 0.0f);
			source.Axis[a][2] = l > 1e-6f ? axes[a].Z / l : (a == 2 ? 1.0f : 0.0f);
		}
		const int thin = shape.Half[0] <= shape.Half[1] && shape.Half[0] <= shape.Half[2] ? 0 : (shape.Half[1] <= shape.Half[2] ? 1 : 2);
		const float length = axes[thin].Length();
		shape.Normal[0] = length > 1e-6f ? axes[thin].X / length : 0.0f;
		shape.Normal[1] = length > 1e-6f ? axes[thin].Y / length : 0.0f;
		shape.Normal[2] = length > 1e-6f ? axes[thin].Z / length : 1.0f;
		shape.FacesDown = g.Normal[2] < 0.0;
		shape.Material = material;
		g.Texture->Add_Ref();
		if (!g.Texture->Is_Initialized()) {
			++stats.NotInitialized;
			g.Texture->Init();
		}
		glows.push_back(source);
	}
}

void Copy_Mesh(MeshClass *mesh, RhiProbeBakeScene &scene, std::vector<MaterialSource> &sources, std::vector<GlowSource> &glows, CopyStats &stats)
{
	MeshModelClass *model = mesh->Peek_Model();
	if (model == nullptr) return;
	if (mesh->Is_Translucent()) { ++stats.Translucent; return; }
	if (!mesh->Is_Not_Hidden_At_All()) { ++stats.Hidden; return; }
	const int polys = model->Get_Polygon_Count();
	const int verts = model->Get_Vertex_Count();
	if (polys <= 0 || verts <= 0) { ++stats.Empty; return; }

	const Vector3 *vertex = model->Get_Vertex_Array();
	const TriIndex *poly = static_cast<MeshGeometryClass *>(model)->Get_Polygon_Array();
	if (vertex == nullptr || poly == nullptr) return;
	if (stats.GlowKind != 0) {
		Copy_Glows(mesh, model, poly, polys, verts, LIGHT_PROBE_BAKE_NO_MATERIAL, glows, stats);
		return;
	}

	// What the prelit draw shows, on average: texture x bake (vertex colours, or the lightmap of the multi-texture or
	// multi-pass modes). Unknown parts count as mid grey (albedo) and white (bake). Filled in by Fill_Colors.
	MaterialSource source;
	source.Albedo = model->Peek_Texture(0, 0, 0);
	source.BakeKnown = Colour_Mean(model->Get_DCG_Array(0), verts, source.Bake);
	if (!source.BakeKnown) {
		source.Light = model->Peek_Texture(0, 0, 1);
		if (source.Light == nullptr && model->Get_Pass_Count() > 1) source.Light = model->Peek_Texture(0, 1, 0);
	}
	for (TextureClass *t : { source.Albedo, source.Light }) {
		if (t == nullptr) continue;
		t->Add_Ref();
		if (!t->Is_Initialized()) {
			++stats.NotInitialized;
			t->Init();
		}
	}
	const uint32_t material = uint32_t(sources.size());
	sources.push_back(source);
	for (int c = 0; c < 3; ++c) scene.Colors.push_back(0.5f);

	const Matrix3D &tm = mesh->Get_Transform();
	const uint32_t two_sided = model->Get_Flag(MeshGeometryClass::TWO_SIDED) ? 1u : 0u;
	for (int p = 0; p < polys; ++p) {
		RhiProbeBakeTriangle tri;
		bool ok = true;
		for (int v = 0; v < 3; ++v) {
			const int index = poly[p][v];
			if (index < 0 || index >= verts) { ok = false; break; }
			const Vector3 world = tm * vertex[index];
			tri.V[v][0] = world.X;
			tri.V[v][1] = world.Y;
			tri.V[v][2] = world.Z;
		}
		if (!ok) continue;
		tri.Material = material;
		tri.TwoSided = two_sided;
		scene.Triangles.push_back(tri);
	}
	Copy_Glows(mesh, model, poly, polys, verts, material, glows, stats);
	++stats.Meshes;
}

void Copy_Render_Object(RenderObjClass *obj, RhiProbeBakeScene &scene, std::vector<MaterialSource> &sources, std::vector<GlowSource> &glows, CopyStats &stats, int depth)
{
	if (obj == nullptr || depth > 16) return;
	if (obj->Class_ID() == RenderObjClass::CLASSID_MESH) {
		Copy_Mesh(static_cast<MeshClass *>(obj), scene, sources, glows, stats);
		return;
	}
	const int count = obj->Get_Num_Sub_Objects();
	for (int i = 0; i < count; ++i) {
		RenderObjClass *sub = obj->Get_Sub_Object(i);
		Copy_Render_Object(sub, scene, sources, glows, stats, depth + 1);
		if (sub != nullptr) sub->Release_Ref();
	}
}

// What the level's lights were before they followed the RT path's rule (OPENW3D_PROBE_GLOW_LOG and the copy's log line).
struct LightStats
{
	int Taken = 0, Disabled = 0, NoRange = 0, Dim = 0, Directional = 0, Intensity = 0;
	float IntensityMax = 0.0f;
};

// A level light as the RT relight takes it (Light_Probe_Bake_Level_Light): what combat.cpp hands to SetSceneLights.
void Copy_Light(PhysClass *obj, LightClass *light, RhiProbeBakeScene &scene, LightStats &stats)
{
	if (light == nullptr) return;
	if (light->Get_Type() == LightClass::DIRECTIONAL) { ++stats.Directional; return; }
	const float intensity = light->Get_Intensity();
	if (intensity != 1.0f) {
		++stats.Intensity;
		stats.IntensityMax = std::max(stats.IntensityMax, intensity);
	}
	if (obj != nullptr && obj->Is_Disabled()) { ++stats.Disabled; return; }
	RhiLightSource source;
	if (!LightEnvironmentClass::Describe_Light(*light, source)) { ++stats.NoRange; return; }
	RhiProbeBakeLight out;
	if (!Light_Probe_Bake_Level_Light(source.position, source.diffuse, source.atten_start, source.atten_end,
		source.type == RhiLightSource::SPOT, source.spot_direction, source.spot_cos, out)) {
		if (source.atten_end > source.atten_start) ++stats.Dim;
		else ++stats.NoRange;
		return;
	}
	if (Glow_Log()) {
		Log("  level light at %.1f %.1f %.1f diffuse %.2f %.2f %.2f intensity %.2f range %.1f..%.1f%s", out.Position[0], out.Position[1],
			out.Position[2], source.diffuse[0], source.diffuse[1], source.diffuse[2], intensity, out.FarStart, out.FarEnd, out.Spot ? " spot" : "");
	}
	scene.Lights.push_back(out);
	++stats.Taken;
}

// The level's identity for the cache: its geometry, lights, glowing surfaces (their place and shape) and ambient (not the
// colours: textures may still be streaming in on the first frame, and a colour change alone is no reason to bake again).
uint64_t Scene_Hash(const RhiProbeBakeScene &scene, const std::vector<GlowSource> &glows, const std::string &level)
{
	uint64_t h = Light_Probe_Hash(level.data(), level.size());
	for (const RhiProbeBakeTriangle &t : scene.Triangles) {
		h = Light_Probe_Hash(t.V, sizeof(t.V), h);
		h = Light_Probe_Hash(&t.TwoSided, sizeof(t.TwoSided), h);
	}
	for (const RhiProbeBakeLight &l : scene.Lights) {
		h = Light_Probe_Hash(l.Position, sizeof(l.Position), h);
		h = Light_Probe_Hash(l.Rgb, sizeof(l.Rgb), h);
		h = Light_Probe_Hash(&l.FarStart, sizeof(float) * 2, h);
	}
	for (const GlowSource &g : glows) {
		if (g.Kind == 2) continue;	// only logged
		h = Light_Probe_Hash(g.Shape.Center, sizeof(g.Shape.Center), h);
		h = Light_Probe_Hash(g.Shape.Half, sizeof(g.Shape.Half), h);
		h = Light_Probe_Hash(g.Shape.Normal, sizeof(g.Shape.Normal), h);
		h = Light_Probe_Hash(g.Tint, sizeof(g.Tint), h);
		const uint8_t down = g.Shape.FacesDown ? 1 : 0;
		h = Light_Probe_Hash(&down, 1, h);
	}
	const float glow_gain = Glow_Gain();
	h = Light_Probe_Hash(&glow_gain, sizeof(glow_gain), h);
	const float glow_cap = Glow_Cap();
	h = Light_Probe_Hash(&glow_cap, sizeof(glow_cap), h);
	const uint8_t lift = scene.Lift ? 1 : 0;
	h = Light_Probe_Hash(&lift, 1, h);
	h = Light_Probe_Hash(scene.Sky, sizeof(scene.Sky), h);
	return h;
}

void Run_Job(BakeJob *job)
{
	const auto start = std::chrono::steady_clock::now();
	if (Light_Probes_Read_File(job->Path.c_str(), LIGHT_PROBE_BAKE_VERSION, job->Hash, job->Probes)) {
		job->Ok = true;
		job->FromCache = true;
	} else if (Light_Probe_Bake_Place(job->Scene, job->Probes)) {
		Light_Probe_Bake_Build(job->Scene);
		const unsigned hw = std::max(1u, std::thread::hardware_concurrency());
		job->Threads = int(std::max(1u, std::min(8u, hw / 2)));	// leave the game its share of the CPU
		const size_t total = job->Probes.Probes.size();
		std::atomic<size_t> next{ 0 };
		std::atomic<bool> cancelled{ false };
		auto work = [&]() {
			const size_t chunk = LIGHT_PROBE_BRICK_PROBES * 4;
			for (size_t first; (first = next.fetch_add(chunk)) < total;) {
				if (!Light_Probe_Bake_Range(job->Scene, job->Probes, first, first + chunk, &job->Cancel)) {
					cancelled = true;
					return;
				}
			}
		};
		std::vector<std::thread> helpers;
		for (int i = 1; i < job->Threads; ++i) helpers.emplace_back(work);
		work();
		for (std::thread &t : helpers) t.join();
		if (!cancelled && !job->Cancel) {
			std::error_code error;
			std::filesystem::create_directories(std::filesystem::path(job->Path).parent_path(), error);
			if (!Light_Probes_Write_File(job->Path.c_str(), job->Probes, LIGHT_PROBE_BAKE_VERSION, job->Hash)) {
				Log("Relit probes: could not write %s", job->Path.c_str());
			}
			job->Ok = true;
		}
	}
	job->Seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
	job->Done = true;
}

void Release_Sources(BakeJob &job)
{
	for (MaterialSource &m : job.Sources) {
		if (m.Albedo != nullptr) m.Albedo->Release_Ref();
		if (m.Light != nullptr) m.Light->Release_Ref();
		m.Albedo = m.Light = nullptr;
	}
	job.Sources.clear();
	for (GlowSource &g : job.Glows) {
		if (g.Texture != nullptr) g.Texture->Release_Ref();
		g.Texture = nullptr;
	}
	job.Glows.clear();
}

void Start(const std::string &level)
{
	PhysicsSceneClass *scene = COMBAT_SCENE;
	if (scene == nullptr) return;
	const auto start = std::chrono::steady_clock::now();
	std::unique_ptr<BakeJob> job(new BakeJob);
	job->Level = level;
	CopyStats stats;
	int objects = 0;
	RefPhysListIterator it = scene->Get_Static_Object_Iterator();
	for (; !it.Is_Done(); it.Next()) {
		PhysClass *obj = it.Peek_Obj();
		// Doors and elevators move: no light is baked against them.
		if (obj == nullptr || obj->As_StaticAnimPhysClass() != nullptr) continue;
		Copy_Render_Object(obj->Peek_Model(), job->Scene, job->Sources, job->Glows, stats, 0);
		++objects;
	}
	// Static anim objects (animated screens and consoles, doors, elevators): their glowing surfaces light the room, at the
	// place they have at level load, but their geometry blocks nothing (it moves).
	const CopyStats geometry_stats = stats;
	stats.GlowKind = 1;
	for (RefPhysListIterator anim = scene->Get_Static_Anim_Object_Iterator(); !anim.Is_Done(); anim.Next()) {
		if (PhysClass *obj = anim.Peek_Obj()) Copy_Render_Object(obj->Peek_Model(), job->Scene, job->Sources, job->Glows, stats, 0);
	}
	if (Glow_Log()) {
		stats.GlowKind = 2;
		for (RefPhysListIterator dyn = scene->Get_Dynamic_Object_Iterator(); !dyn.Is_Done(); dyn.Next()) {
			if (PhysClass *obj = dyn.Peek_Obj()) Copy_Render_Object(obj->Peek_Model(), job->Scene, job->Sources, job->Glows, stats, 0);
		}
	}
	stats.Meshes = geometry_stats.Meshes;
	stats.Hidden = geometry_stats.Hidden;
	stats.Translucent = geometry_stats.Translucent;
	stats.Empty = geometry_stats.Empty;
	LightStats light_stats;
	RefPhysListIterator lights = scene->Get_Static_Light_Iterator();
	for (; !lights.Is_Done(); lights.Next()) {
		PhysClass *obj = lights.Peek_Obj();
		RenderObjClass *model = obj != nullptr ? obj->Peek_Model() : nullptr;
		if (model != nullptr && model->Class_ID() == RenderObjClass::CLASSID_LIGHT) {
			Copy_Light(obj, static_cast<LightClass *>(model), job->Scene, light_stats);
		}
	}
	Log("Relit probes: %s: %d level lights as the RT relight takes them (skipped: %d switched off, %d without a range, %d dimmer than %.2f, %d directional); %d had an intensity other than 1 (up to %.2f), which the bake no longer applies",
		level.c_str(), light_stats.Taken, light_stats.Disabled, light_stats.NoRange, light_stats.Dim, LIGHT_PROBE_LEVEL_LIGHT_MIN_DIFFUSE,
		light_stats.Directional, light_stats.Intensity, light_stats.IntensityMax);
	// At night the sky takes the moonlight tint here (vk_relit_world.h Relit_Probe_Bake_Sky), so the shader tints only the moon
	// and the level lights keep their colour, as on the RT relight. The tinted sky is part of the hash: day and night bakes differ.
	const Vector3 &ambient = scene->Get_Ambient_Light();
	const bool night = BackgroundMgrClass::Get_Light_Source_Type() == BackgroundMgrClass::LIGHT_SOURCE_TYPE_MOON;
	const vkrhi::RelitRgb sky = vkrhi::Relit_Probe_Bake_Sky({ ambient.X, ambient.Y, ambient.Z }, night, getenv("OPENW3D_RELIT_NIGHT_TINT"));
	job->Scene.Sky[0] = sky.r;
	job->Scene.Sky[1] = sky.g;
	job->Scene.Sky[2] = sky.b;
	job->Scene.GlowGain = Glow_Gain();
	job->Scene.GlowCap = Glow_Cap();
	job->Scene.Lift = Probe_Lift();
	job->Hash = Scene_Hash(job->Scene, job->Glows, level);
	job->Path = std::string("Data/Cache/relit/") + Light_Probe_Cache_Name(level.c_str(), job->Hash);
	const double copy_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	Log("Relit probes: %s: copied %d static objects, %d meshes (skipped: %d hidden, %d translucent, %d empty), %zu triangles, %zu lights, ambient %.3f %.3f %.3f (sky %.3f %.3f %.3f, %s) in %.1f ms (game thread), %d textures asked to load",
		level.c_str(), objects, stats.Meshes, stats.Hidden, stats.Translucent, stats.Empty, job->Scene.Triangles.size(),
		job->Scene.Lights.size(), ambient.X, ambient.Y, ambient.Z, sky.r, sky.g, sky.b, night ? "night" : "day", copy_ms, stats.NotInitialized);
	Job = std::move(job);
	if (Job->Scene.Triangles.empty()) {
		Release_Sources(*Job);
		Current = State::NONE;
		return;
	}
	Current = State::WAITING;
}

// Game thread, every frame while WAITING: once every texture has loaded (or after TEXTURE_WAIT_FRAMES), the colours are
// filled in and the job starts.
void Wait_For_Textures(void)
{
	bool ready = true;
	for (const MaterialSource &m : Job->Sources) {
		for (TextureClass *t : { m.Albedo, m.Light }) {
			if (t != nullptr && !t->Is_Initialized()) ready = false;
		}
	}
	for (const GlowSource &g : Job->Glows) {
		if (g.Texture != nullptr && !g.Texture->Is_Initialized()) ready = false;
	}
	if (!ready && ++Job->WaitFrames < TEXTURE_WAIT_FRAMES) return;
	int albedo_means = 0, light_means = 0, vertex_bakes = 0;
	for (size_t i = 0; i < Job->Sources.size(); ++i) {
		const MaterialSource &m = Job->Sources[i];
		float albedo[3] = { 0.5f, 0.5f, 0.5f }, bake[3] = { m.Bake[0], m.Bake[1], m.Bake[2] };
		if (Texture_Mean(m.Albedo, albedo)) ++albedo_means;
		if (m.BakeKnown) ++vertex_bakes;
		else if (Texture_Mean(m.Light, bake)) ++light_means;
		for (int c = 0; c < 3; ++c) Job->Scene.Colors[i * 3 + c] = albedo[c] * bake[c];
	}
	Log("Relit probes: %s: colours of %zu meshes after %d frames: %d texture means, %d vertex-colour bakes, %d lightmap bakes",
		Job->Level.c_str(), Job->Sources.size(), Job->WaitFrames, albedo_means, vertex_bakes, light_means);
	// Glowing surfaces become lights (their colours wait for their textures like the meshes'; the cache hash has their place
	// and shape, the bake version their rule).
	int glow_lights = 0, ceiling_lamps = 0, no_colour = 0, anim_lights = 0;
	const size_t level_lights = Job->Scene.Lights.size();
	for (GlowSource &g : Job->Glows) {
		float colour[3];
		const bool known = Texture_Glow(g.Texture, colour);
		RhiProbeBakeLight light;
		bool used = false, own_light = false;
		if (known) {
			for (int c = 0; c < 3; ++c) g.Shape.Glow[c] = colour[c] * std::min(g.Tint[c], 1.0f);
			used = g.Kind != 2 && Light_Probe_Bake_Glow_Light(g.Shape, light, Glow_Gain());
			own_light = used && Light_Probe_Bake_Has_Own_Light(Job->Scene, level_lights, light);
			used = used && !own_light;
		} else {
			++no_colour;
		}
		if (Glow_Log()) {
			Log("  glow %s %s at %.1f %.1f %.1f half %.2f %.2f %.2f n %.2f %.2f %.2f %s colour %.2f %.2f %.2f: %s",
				g.Kind == 0 ? "static" : (g.Kind == 1 ? "anim" : "dynamic"), g.Texture->Get_Texture_Name().Peek_Buffer(),
				g.Shape.Center[0], g.Shape.Center[1], g.Shape.Center[2], g.Shape.Half[0], g.Shape.Half[1], g.Shape.Half[2],
				g.Shape.Normal[0], g.Shape.Normal[1], g.Shape.Normal[2], g.Shape.FacesDown ? "down" : "up", g.Shape.Glow[0], g.Shape.Glow[1],
				g.Shape.Glow[2], !known ? "no glow colour" : (used ? (light.DownLobe ? "ceiling lamp" : "light") : (g.Kind == 2 ? "dynamic, not used" : (own_light ? "a level light stands for it" : "rejected"))));
		}
		if (!used) continue;
		Job->Scene.Lights.push_back(light);
		++glow_lights;
		ceiling_lamps += light.DownLobe ? 1 : 0;
		anim_lights += g.Kind == 1 ? 1 : 0;
	}
	Log("Relit probes: %s: %zu glowing surfaces, %d lights (%d ceiling lamps, %d on static anim objects, gain %.2f, cap %.2f), %d without a glow colour",
		Job->Level.c_str(), Job->Glows.size(), glow_lights, ceiling_lamps, anim_lights, Glow_Gain(), Glow_Cap(), no_colour);
	Release_Sources(*Job);
	Worker = std::thread(Run_Job, Job.get());
	Current = State::BAKING;
}

RhiDevice *Device(void)
{
	return DX8Wrapper::_Get_D3D_Device8();
}

// ---- the level's glowing surfaces for the ray traced path (RhiDevice::SetLevelGlows), with or without Relit world

// The RT path took its glowing-surface lights only from the meshes drawn in the frame, so a room's light changed with where
// the camera looked (a ceiling lamp overhead, out of the frustum, lit nothing). The level's static and static anim meshes give
// the same glowing surfaces the probe bake takes (Copy_Glows, Polygon_Glows: the RT path's rule); once their textures have
// loaded (glow colours), the list goes to the device, which picks the lights near the eye from it.
enum class GlowListState { IDLE, WAITING, HANDED };
GlowListState GlowList = GlowListState::IDLE;
std::vector<GlowSource> GlowListSources;
int GlowListWaitFrames = 0;
double GlowListCopyMs = 0.0;

void Glow_List_Release(void)
{
	for (GlowSource &g : GlowListSources) {
		if (g.Texture != nullptr) g.Texture->Release_Ref();
		g.Texture = nullptr;
	}
	GlowListSources.clear();
}

void Glow_List_Start(void)
{
	PhysicsSceneClass *scene = COMBAT_SCENE;
	if (scene == nullptr) return;
	const auto start = std::chrono::steady_clock::now();
	RhiProbeBakeScene unused_scene;
	std::vector<MaterialSource> unused_sources;
	CopyStats stats;
	stats.GlowKind = 1;		// only the glowing surfaces, no geometry
	for (RefPhysListIterator it = scene->Get_Static_Object_Iterator(); !it.Is_Done(); it.Next()) {
		PhysClass *obj = it.Peek_Obj();
		if (obj != nullptr && obj->As_StaticAnimPhysClass() == nullptr) Copy_Render_Object(obj->Peek_Model(), unused_scene, unused_sources, GlowListSources, stats, 0);
	}
	for (RefPhysListIterator anim = scene->Get_Static_Anim_Object_Iterator(); !anim.Is_Done(); anim.Next()) {
		if (PhysClass *obj = anim.Peek_Obj()) Copy_Render_Object(obj->Peek_Model(), unused_scene, unused_sources, GlowListSources, stats, 0);
	}
	GlowListCopyMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	GlowListWaitFrames = 0;
	GlowList = GlowListState::WAITING;
}

void Glow_List_Update(const std::string &level)
{
	if (GlowList == GlowListState::IDLE) {
		Glow_List_Start();
		return;
	}
	if (GlowList != GlowListState::WAITING) return;
	bool ready = true;
	for (const GlowSource &g : GlowListSources) {
		if (g.Texture != nullptr && !g.Texture->Is_Initialized()) ready = false;
	}
	if (!ready && ++GlowListWaitFrames < TEXTURE_WAIT_FRAMES) return;
	std::vector<RhiLevelGlow> glows;
	glows.reserve(GlowListSources.size());
	int no_colour = 0;
	for (const GlowSource &g : GlowListSources) {
		float colour[3];
		if (!Texture_Glow(g.Texture, colour)) {
			++no_colour;
			continue;
		}
		RhiLevelGlow out = {};
		for (int a = 0; a < 3; ++a) {
			out.Center[a] = g.Shape.Center[a];
			out.Half[a] = g.Shape.Half[a];
			out.Glow[a] = colour[a] * std::min(g.Tint[a], 1.0f);
			for (int k = 0; k < 3; ++k) out.Axis[a][k] = g.Axis[a][k];
		}
		if (Glow_Log()) {
			Log("  level glow %s at %.1f %.1f %.1f half %.2f %.2f %.2f colour %.2f %.2f %.2f", g.Texture->Get_Texture_Name().Peek_Buffer(), out.Center[0],
				out.Center[1], out.Center[2], out.Half[0], out.Half[1], out.Half[2], out.Glow[0], out.Glow[1], out.Glow[2]);
		}
		glows.push_back(out);
	}
	Log("Level glows: %s: %zu glowing surfaces of static and static anim meshes (copied in %.1f ms, game thread), %d without a glow colour, after %d frames: %zu handed to the renderer",
		level.c_str(), GlowListSources.size(), GlowListCopyMs, no_colour, GlowListWaitFrames, glows.size());
	Glow_List_Release();
	if (RhiDevice *device = Device()) device->SetLevelGlows(UINT(glows.size()), glows.data());
	GlowList = GlowListState::HANDED;
}

void Glow_List_Reset(void)
{
	Glow_List_Release();
	if (GlowList == GlowListState::HANDED) {
		if (RhiDevice *device = Device()) device->SetLevelGlows(0, nullptr);
	}
	GlowList = GlowListState::IDLE;
}

void Cancel_And_Join(void)
{
	if (!Job) return;
	Job->Cancel = true;
	if (Worker.joinable()) {
		if (!Job->Done) Log("Relit probes: %s: bake cancelled (level unload or exit), nothing written", Job->Level.c_str());
		Worker.join();
	}
}

// At exit the job is joined before the process ends (a joinable std::thread must not be destroyed); the device is gone by then.
struct ExitJoin
{
	~ExitJoin() { Cancel_And_Join(); }
} Exit_Join;

} // namespace

void LightProbeBake::Update(void)
{
	const char *level = Rhi_Get_Level_Name();
	if (level == nullptr || level[0] == 0) return;
	if (CurrentLevel != level) {
		Reset();
		CurrentLevel = level;
	}
	Glow_List_Update(CurrentLevel);
	if (Current == State::IDLE) {
		if (Bake_Wanted(CurrentLevel)) Start(CurrentLevel);
		return;
	}
	if (Current == State::WAITING && Job) {
		Wait_For_Textures();
		return;
	}
	if (Current == State::BAKING && Job && Job->Done) {
		Worker.join();
		if (Job->Ok) {
			size_t valid = 0;
			for (const RhiLightProbe &p : Job->Probes.Probes) valid += Light_Probe_Half_To_Float(p.Validity) > 0.0f ? 1 : 0;
			Log("Relit probes: %s: %s %zu probes (%zu valid, %zu bricks, spacing %.0f m, %.0f m between layers) in %.2f s%s%s", Job->Level.c_str(),
				Job->FromCache ? "read" : "baked", Job->Probes.Probes.size(), valid,
				Job->Probes.Probes.size() / LIGHT_PROBE_BRICK_PROBES, Job->Probes.Spacing, Job->Probes.SpacingZ, Job->Seconds,
				Job->FromCache ? " from " : (Job->Threads > 0 ? ", cache " : ""), Job->Path.c_str());
			if (RhiDevice *device = Device()) device->SetLightProbes(&Job->Probes);
			Current = State::HANDED;
		} else {
			Log("Relit probes: %s: no probes (no geometry near or bake failed)", Job->Level.c_str());
			Current = State::NONE;
		}
		Job->Scene = RhiProbeBakeScene();	// the device copied what it needs; the copy of the level is no longer needed
	}
}

void LightProbeBake::Reset(void)
{
	Glow_List_Reset();
	Cancel_And_Join();
	if (Job) Release_Sources(*Job);	// still waiting for textures: give them back
	if (Current == State::HANDED) {
		if (RhiDevice *device = Device()) device->SetLightProbes(nullptr);
	}
	Job.reset();
	Current = State::IDLE;
	CurrentLevel.clear();
	SkipLogged = false;
}
