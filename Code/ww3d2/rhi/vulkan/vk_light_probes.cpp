/*
** Relit world on GPUs without ray tracing (docs/specs/relit-world.md decision 4, plan Task 9, docs/RHI_DESIGN.md "Relit world:
** non-RT shading from probes"). The game hands the level's irradiance probes over (SetLightProbes, after the bake or the cache
** read; nullptr at level unload); they are packed (rhi_light_probes.h Light_Probes_Gpu_Pack) and uploaded into one storage
** buffer that ffp.frag reads at binding 9 (light_probes.glsl). Without probes a tiny buffer whose brick count is 0 is bound,
** so the lookup finds nothing and prelit draws keep the bake. The packed words stay on the CPU: the GPU buffer is made on the
** next draw that needs it, also after an options rebuild destroyed the draw resources.
**
** Prelit draws use the probes (RELIT_PROBES pipelines, relit constants per draw) while Relit world is wanted, the RT relight
** does not run (RT GPUs trace instead) and the sun shadow maps run (they give the sun term its visibility). Per level gain and
** blend as the RT path (vk_relit_world.h), the night tint on the moon (Relit_Night_Tint; the probes' sky took it in the bake, Relit_Probe_Bake_Sky), at night the moon strength
** (Relit_Night_Probe_Moon) and the probe light bounded by the bake (Relit_Night_Probe_Bake).
*/

#include "vk_device.h"
#include "vk_relit_world.h"
#include "vk_shadowmap.h"
#include "../rhi_light_probes.h"

#include <cstdlib>
#include <cstring>

namespace vkrhi {

void Device::SetLightProbes(const RhiLightProbes *probes)
{
	Release_Relit_Probe_Buffer(true);
	RelitProbeWords.clear();
	RelitProbeCount = 0;
	RelitProbeUploadFailed = false;
	if (probes != nullptr && !probes->Probes.empty()) {
		RelitProbeWords = Light_Probes_Gpu_Pack(*probes);
		RelitProbeCount = probes->Probes.size();
	}
	Log("Relit probes: %s%zu probes (%.2f MB on the GPU)%c", RelitProbeCount != 0 ? "" : "none, ", RelitProbeCount,
		double(RelitProbeWords.size() * 4) / (1024.0 * 1024.0), 10);
}

void Device::Release_Relit_Probe_Buffer(bool deferred)
{
	RtBuffer *buffers[2] = { &RelitProbeBuffer, &RelitProbeDummy };
	for (int i = 0; i < (deferred ? 1 : 2); ++i) {
		RtBuffer &b = *buffers[i];
		if (b.Buffer != VK_NULL_HANDLE) {
			if (deferred) {
				std::lock_guard<std::mutex> lock(DeferredMutex);
				Frames[FrameIndex].DeferredBuffers.emplace_back(b.Buffer, b.Allocation);
			} else {
				vmaDestroyBuffer(Allocator, b.Buffer, b.Allocation);
			}
		}
		b = RtBuffer();
	}
}

bool Device::Upload_Relit_Probe_Words(const std::vector<uint32_t> &words, RtBuffer &out)
{
	const VkDeviceSize bytes = std::max<VkDeviceSize>(words.size() * 4, 256);
	if (!Create_Static_Buffer(bytes, VK_BUFFER_USAGE_STORAGE_BUFFER_BIT, 0, -1, out.Buffer, out.Allocation, out.Mapped)) {
		out = RtBuffer();
		return false;
	}
	out.Size = bytes;
	std::memset(out.Mapped, 0, size_t(bytes));
	std::memcpy(out.Mapped, words.data(), words.size() * 4);
	vmaFlushAllocation(Allocator, out.Allocation, 0, VK_WHOLE_SIZE);
	return true;
}

// The buffer to bind at binding 9: the level's probes, or the empty one.
VkDescriptorBufferInfo Device::Relit_Probe_Descriptor(void)
{
	if (!RelitProbeWords.empty() && RelitProbeBuffer.Buffer == VK_NULL_HANDLE && !RelitProbeUploadFailed) {
		RelitProbeUploadFailed = !Upload_Relit_Probe_Words(RelitProbeWords, RelitProbeBuffer);
		if (RelitProbeUploadFailed) {
			Log("Relit probes: the probe buffer could not be made; prelit draws keep the bake%c", 10);
		}
	}
	if (RelitProbeBuffer.Buffer != VK_NULL_HANDLE) {
		return { RelitProbeBuffer.Buffer, 0, VK_WHOLE_SIZE };
	}
	if (RelitProbeDummy.Buffer == VK_NULL_HANDLE) {
		Upload_Relit_Probe_Words(std::vector<uint32_t>(LIGHT_PROBE_GPU_HEADER, 0u), RelitProbeDummy);
	}
	return { RelitProbeDummy.Buffer, 0, VK_WHOLE_SIZE };
}

// PrelitMode 1 on the probe path: notes a base pass of the multi-pass lightmaps, and says whether the current draw is the lightmap
// pass over one noted this frame. Only over such a base: a multiplied stain on an unlit mesh is no lightmap.
bool Device::Relit_Note_Pass(uint32_t first_vertex, uint32_t num_vertices)
{
	if (!RelitProbePath || !ShadowMapsActive || RelitProbeCount == 0 || !World_Redirect() || DrawLighting != RhiDrawLighting::BAKED ||
		Stream == nullptr || (Stream->Desc.Usage & D3DUSAGE_DYNAMIC) != 0 || (FVF & D3DFVF_POSITION_MASK) == D3DFVF_XYZRHW) {
		return false;
	}
	if (RenderStates[D3DRS_ALPHABLENDENABLE] == 0) {
		if (RenderStates[D3DRS_ZWRITEENABLE] != 0 && RenderStates[D3DRS_LIGHTING] != 0 && StageStates[0][D3DTSS_TEXTURETRANSFORMFLAGS] == 0) {
			const RelitMultiPassBase base = Relit_Multi_Pass_Base(Rt_Draw_Stages((FVF & D3DFVF_DIFFUSE) != 0),
				(FVF & D3DFVF_TEXCOUNT_MASK) >> D3DFVF_TEXCOUNT_SHIFT);
			if (base.ok) {
				RelitPassBases[Relit_Pass_Key()].push_back({ first_vertex, num_vertices, base.lightmap_uv });
			}
		}
		return false;
	}
	const RelitLightmapPass pass = Relit_Lightmap_Pass(Rt_Pass_States());
	// (Not the 2x modulate: the factor's own headroom uses that blend. The game's lightmap passes are all ZERO / SRCCOLOR.)
	if (!pass.ok || pass.scale != 1.0f) {
		return false;
	}
	const auto bases = RelitPassBases.find(Relit_Pass_Key());
	return bases != RelitPassBases.end() && std::any_of(bases->second.begin(), bases->second.end(), [&](const RelitPassBase &b) {
		return b.Uv == pass.uv && Relit_Ranges_Meet(b.First, b.Count, first_vertex, num_vertices);
	});
}

// Once per frame: whether prelit draws are shaded from the probes (the pipelines' RELIT_PROBES), and the level's gain, blend
// and night tint.
void Device::Update_Relit_Probe_Frame(void)
{
	if (RelitProbeFrame == FrameNumber) {
		return;
	}
	RelitProbeFrame = FrameNumber;
	RelitPassBases.clear();
	const bool wanted = Enhancement_Wanted(RhiEnhancement::RELIT_WORLD);
	const bool rt_relight = RtLayout != VK_NULL_HANDLE && Rt_Relight_On();
	RelitProbePath = wanted && !rt_relight && ShadowMapsActive;
	const char *level = Rhi_Get_Level_Name();
	if (!RelitProbeLevelSet || RelitProbeLevel != level) {
		RelitProbeLevel = level;
		RelitProbeLevelSet = true;
		RelitProbeGain = Relit_World_Gain(level, getenv("OPENW3D_RELIT_WORLD_GAIN"));
		RelitProbeBlend = Relit_World_Blend(level, getenv("OPENW3D_RELIT_WORLD_BLEND"));
		if (wanted && !rt_relight) {
			Log("Relit world (probes): level '%s', gain %.3f, blend %.3f, %s%c", level, RelitProbeGain, RelitProbeBlend,
				ShadowMapsActive ? "sun shadow maps on" : "no sun shadow maps: the world keeps the bake", 10);
		}
	}
	static const char *tint_env = getenv("OPENW3D_RELIT_NIGHT_TINT");
	const RelitRgb tint = Relit_Night_Tint(true, WeatherValid && Weather.night, tint_env);
	RelitProbeTint[0] = tint.r;
	RelitProbeTint[1] = tint.g;
	RelitProbeTint[2] = tint.b;
	// At night the direct moon at its probe path strength and the probe light bounded by the bake (vk_relit_world.h
	// Relit_Night_Probe_Bake: the probes' sky lit the shade past the night bake).
	const bool night = WeatherValid && Weather.night;
	static const float moon = Relit_Night_Probe_Moon(getenv("OPENW3D_RELIT_NIGHT_PROBE_MOON"));
	static const float bound = Relit_Night_Probe_Bake(getenv("OPENW3D_RELIT_NIGHT_PROBE_BAKE"));
	static const float keep = Relit_Night_Probe_Keep(getenv("OPENW3D_RELIT_NIGHT_PROBE_KEEP"));
	RelitProbeMoon = night ? moon : 1.0f;
	RelitProbeKeep = night ? keep : 1.0f;
	// By day the same rule in rooms only (Relit_Room_Probe_Bake), handed to the shader as a negative bound.
	static const float room_bound = Relit_Room_Probe_Bake(getenv("OPENW3D_RELIT_ROOM_BAKE"));
	static const float room_floor = Relit_Room_Probe_Floor(getenv("OPENW3D_RELIT_ROOM_FLOOR"));
	RelitProbeBound = night ? bound : -room_bound;
	static const float floor_value = Relit_Night_Probe_Floor(getenv("OPENW3D_RELIT_NIGHT_PROBE_FLOOR"));
	RelitProbeFloor = night ? floor_value : (room_bound > 0.0f ? room_floor : 0.0f);
}

} // namespace vkrhi
