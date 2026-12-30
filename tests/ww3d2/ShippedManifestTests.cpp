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

	unsigned rock = 0, displaced = 0, displaced_tagged = 0, terrain_tagged = 0, parallax_tagged = 0;
	for (const vkrhi::PipelineManifestEntry &entry : shipped.Entries()) {
		vkrhi::FfpPipelineDesc desc = {};
		if (!vkrhi::Ffp_From_Manifest_Entry(entry, desc)) continue;
		if (desc.Flags & vkrhi::FFP_ROCK) {
			++rock;
			// Terrain mapping (vk_terrain.cpp) draws ground with the rock shader's pipelines, never displaced.
			if (!(desc.Flags & vkrhi::FFP_DISPLACE) && !entry.Maps.empty()) ++terrain_tagged;
		}
		if ((desc.Flags & vkrhi::FFP_PARALLAX) && !entry.Maps.empty()) ++parallax_tagged;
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

	if (Failures == 0) {
		std::cout << "shipped manifest: " << shipped.Entries().size() << " entries, " << rock << " rock, " << displaced
			<< " displaced, " << terrain_tagged
			<< " terrain tagged, " << parallax_tagged << " parallax tagged\n";
	}
	return Failures == 0 ? 0 : 1;
}
