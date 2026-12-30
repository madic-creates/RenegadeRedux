// The shipped default pipeline manifest (setup/installer/files/vk_pipeline_manifest_default.txt, made by
// rrtest.py default-manifest): it must parse with this exe's PIPELINE_MANIFEST_VERSION and cover the pipeline kinds the
// default settings draw with, so a new install does not compile them on the spot.

#include "vk_pipeline_manifest.h"

#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	std::ifstream file(SHIPPED_MANIFEST_PATH, std::ios::binary);
	Expect(file.good(), "shipped manifest exists");
	std::stringstream text;
	text << file.rdbuf();

	vkrhi::PipelineManifest shipped;
	Expect(shipped.Parse(text.str()), "shipped manifest parses with this version");

	// The marks' pipelines with the reactive attachment (upscaler or RT, the default): not built at the first shot.
	bool traces_masked = false, traces_plain = false;
	for (const vkrhi::PipelineManifestEntry &entry : shipped.Entries()) {
		traces_masked = traces_masked || (entry.Kind == "traces" && entry.Params.size() == 4 && entry.Params[2] == 0 && entry.Params[3] == 1);
		traces_plain = traces_plain || (entry.Kind == "traces" && entry.Params.size() == 4 && entry.Params[2] == 0 && entry.Params[3] == 0);
	}
	Expect(traces_masked, "the masked trace pipeline is shipped");
	// Without an upscaler and RT the marks draw without the masks. No default-manifest run fires a gun in that setting, so a
	// regenerated list lacks this entry: carry it over by hand.
	Expect(traces_plain, "the trace pipeline without masks is shipped");

	// Lightmapped draws (PrelitMode 2, multi-texture lightmaps: the options menu's and WWConfig's value, not the setup INI's)
	// have a vertex format of their own: a normal and two UV sets, no vertex colour. With RT and with shadow maps.
	const uint32_t FVF_LIGHTMAPPED = 0x212;	// XYZ | NORMAL | TEX2
	unsigned rock_lightmapped_rt = 0, rock_lightmapped_maps = 0, rock_lightmapped_displaced = 0;

	unsigned rock = 0, displaced = 0, displaced_tagged = 0, terrain_tagged = 0, parallax_tagged = 0, wear_tagged = 0, relit_probes = 0, relit_probes_lightmapped = 0;
	for (const vkrhi::PipelineManifestEntry &entry : shipped.Entries()) {
		vkrhi::FfpPipelineDesc desc = {};
		if (!vkrhi::Ffp_From_Manifest_Entry(entry, desc)) continue;
		if (desc.Flags & vkrhi::FFP_ROCK) {
			++rock;
			if (desc.Fvf == FVF_LIGHTMAPPED) {
				++((desc.Flags & vkrhi::FFP_SHADOW_MAPS) ? rock_lightmapped_maps : rock_lightmapped_rt);
				if (desc.Flags & vkrhi::FFP_DISPLACE) ++rock_lightmapped_displaced;
			}
			// Terrain mapping (vk_terrain.cpp) draws ground with the rock shader's pipelines, never displaced.
			if (!(desc.Flags & vkrhi::FFP_DISPLACE) && !entry.Maps.empty()) ++terrain_tagged;
		}
		if ((desc.Flags & vkrhi::FFP_PARALLAX) && !entry.Maps.empty()) ++parallax_tagged;
		if ((desc.Flags & vkrhi::FFP_WEAR) && !entry.Maps.empty()) ++wear_tagged;
		if (desc.Flags & vkrhi::FFP_RELIT_PROBES) {
			++relit_probes;
			// Smoothed models (FFP_PN) share the vertex format, only level geometry is lightmapped.
			if (desc.Fvf == FVF_LIGHTMAPPED && !(desc.Flags & vkrhi::FFP_PN)) ++relit_probes_lightmapped;
		}
		if (desc.Flags & vkrhi::FFP_DISPLACE) {
			++displaced;
			Expect((desc.Flags & vkrhi::FFP_ROCK) != 0, "displaced entries are rock entries");
			if (!entry.Maps.empty()) ++displaced_tagged;
		}
	}
	Expect(rock > 0, "rock pipelines are shipped");
	// The setup's openw3d.ini has Bump maps on, so RockDisplacement (on by default) draws rock displaced.
	Expect(displaced > 0, "displaced rock pipelines (FFP_DISPLACE) are shipped");
	Expect(displaced_tagged > 0, "displaced rock pipelines carry map tags (default-settings runs built them)");
	// TerrainMapping is on by default: its ground draws use FFP_ROCK pipelines without FFP_DISPLACE.
	Expect(terrain_tagged > 0, "terrain mapping pipelines (FFP_ROCK without FFP_DISPLACE) carry map tags");

	// ParallaxMapping is on by default (with Bump maps and Generated normal maps): its draws use FFP_PARALLAX pipelines.
	Expect(parallax_tagged > 0, "parallax pipelines (FFP_PARALLAX) carry map tags (default-settings runs built them)");

	// SurfaceWear is on by default: its static prelit world draws use FFP_WEAR pipelines.
	Expect(wear_tagged > 0, "surface wear pipelines (FFP_WEAR) carry map tags (default-settings runs built them)");

	Expect(rock_lightmapped_rt > 0, "rock pipelines of lightmapped draws are shipped (RT)");
	Expect(rock_lightmapped_maps > 0, "rock pipelines of lightmapped draws are shipped (RT off, FFP_SHADOW_MAPS)");
	Expect(rock_lightmapped_displaced > 0, "displaced rock pipelines of lightmapped draws are shipped");

	// RelitWorld is on by default: without RT relighting (no ray queries, or the option off) every world draw uses
	// FFP_RELIT_PROBES pipelines. The OPENW3D_RT=0 and RT-options-off runs of rrtest.py default-manifest build them; a
	// setting's entries, so without map tags.
	Expect(relit_probes > 0, "light probe pipelines (FFP_RELIT_PROBES) are shipped");
	Expect(relit_probes_lightmapped > 0, "light probe pipelines of lightmapped draws are shipped (PrelitMode 2)");

	if (Failures == 0) {
		std::cout << "shipped manifest: " << shipped.Entries().size() << " entries, " << rock << " rock, " << displaced
			<< " displaced, " << terrain_tagged
			<< " terrain tagged, " << parallax_tagged << " parallax tagged, " << wear_tagged << " wear tagged, " << relit_probes << " light probe\n";
	}
	return Failures == 0 ? 0 : 1;
}
