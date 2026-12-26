// Pipeline manifest (vk_pipeline_manifest.h): the list of graphics pipelines a player's sessions built, saved next to
// the pipeline cache and prebuilt on worker threads at the next level load.

#include "vk_pipeline_manifest.h"

#include <cstdint>
#include <iostream>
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

vkrhi::PipelineManifestEntry Entry(const char *kind, std::vector<uint32_t> params)
{
	vkrhi::PipelineManifestEntry entry;
	entry.Kind = kind;
	entry.Params = params;
	return entry;
}

} // namespace

int main()
{
	using vkrhi::PipelineManifest;

	// Adding: new entries are kept in order, duplicates are not added twice.
	PipelineManifest manifest;
	Expect(manifest.Add(Entry("ffp", { 0x142u, 32u, 4u })), "first entry is new");
	Expect(manifest.Add(Entry("traces", { 97u, 1u })), "other kind is new");
	Expect(!manifest.Add(Entry("ffp", { 0x142u, 32u, 4u })), "same entry again is not new");
	Expect(manifest.Add(Entry("ffp", { 0x142u, 32u, 5u })), "other params are new");
	Expect(manifest.Entries().size() == 3, "three entries");
	Expect(manifest.Dirty(), "added entries make it dirty");

	// Round trip through the text form.
	const std::string text = manifest.Format();
	Expect(text.rfind("OpenW3D pipeline manifest ", 0) == 0, "text starts with the header");
	PipelineManifest loaded;
	Expect(loaded.Parse(text), "own text parses");
	Expect(loaded.Entries() == manifest.Entries(), "round trip keeps the entries in order");
	Expect(!loaded.Dirty(), "a freshly loaded manifest is not dirty");
	Expect(!loaded.Add(Entry("traces", { 97u, 1u })), "loaded entries count as known");

	// Another version: everything is dropped (the state description changed meaning).
	std::string other = text;
	other.replace(0, other.find('\n'), "OpenW3D pipeline manifest 99999");
	PipelineManifest stale;
	Expect(!stale.Parse(other), "other version is rejected");
	Expect(stale.Entries().empty(), "other version keeps nothing");

	// Garbage: no header means nothing; malformed lines are skipped, the rest kept.
	PipelineManifest junk;
	Expect(!junk.Parse("not a manifest\nffp 1 2 3\n"), "no header is rejected");
	Expect(junk.Entries().empty(), "no header keeps nothing");
	std::string mixed = text + "ffp 12 zz 3\n\nbad\nfire 5 6\n";
	PipelineManifest partial;
	Expect(partial.Parse(mixed), "mixed text parses");
	Expect(partial.Entries().size() == 4, "malformed lines skipped, good ones kept");
	Expect(partial.Entries().back() == Entry("fire", { 5u, 6u }), "line after junk kept");
	PipelineManifest empty;
	Expect(!empty.Parse(""), "empty text is rejected");
	Expect(empty.Entries().empty(), "empty text keeps nothing");

	// Windows line ends (the file is written in text mode on Windows).
	std::string crlf;
	for (char c : text) {
		if (c == '\n') crlf += '\r';
		crlf += c;
	}
	PipelineManifest from_crlf;
	Expect(from_crlf.Parse(crlf) && from_crlf.Entries() == manifest.Entries(), "CRLF line ends parse");

	// Size cap: a manifest never grows past MAX_ENTRIES.
	PipelineManifest capped;
	for (uint32_t i = 0; i < PipelineManifest::MAX_ENTRIES + 10; ++i) {
		capped.Add(Entry("ffp", { i }));
	}
	Expect(capped.Entries().size() == PipelineManifest::MAX_ENTRIES, "capped at MAX_ENTRIES");

	// Shipped default manifest: the prebuild list is the player's own entries first, then the shipped ones they lack.
	PipelineManifest own;
	own.Add(Entry("ffp", { 1u }));
	own.Add(Entry("traces", { 2u }));
	PipelineManifest shipped;
	shipped.Add(Entry("traces", { 2u }));
	shipped.Add(Entry("grass", { 3u }));
	shipped.Add(Entry("ffp", { 4u }));
	const std::vector<vkrhi::PipelineManifestEntry> list = vkrhi::Prebuild_Entries(own, shipped);
	Expect(list.size() == 4, "merged list has own plus the new shipped entries");
	Expect(list.size() == 4 && list[0] == Entry("ffp", { 1u }) && list[1] == Entry("traces", { 2u }),
		"own entries first, in order");
	Expect(list.size() == 4 && list[2] == Entry("grass", { 3u }) && list[3] == Entry("ffp", { 4u }),
		"shipped entries after, duplicates dropped");
	Expect(vkrhi::Prebuild_Entries(PipelineManifest(), shipped) == shipped.Entries(), "first session: the shipped list");
	Expect(vkrhi::Prebuild_Entries(own, PipelineManifest()) == own.Entries(), "nothing shipped: the own list");
	Expect(own.Entries().size() == 2 && !shipped.Entries().empty(), "merging changes neither manifest");
	PipelineManifest big;
	PipelineManifest big_shipped;
	for (uint32_t i = 0; i < PipelineManifest::MAX_ENTRIES; ++i) {
		big.Add(Entry("ffp", { i }));
		big_shipped.Add(Entry("ffp", { i + PipelineManifest::MAX_ENTRIES }));
	}
	Expect(vkrhi::Prebuild_Entries(big, big_shipped).size() == 2 * PipelineManifest::MAX_ENTRIES,
		"own and shipped each keep their own cap");

	// The FFP state description: the key is stable and depends on every field.
	vkrhi::FfpPipelineDesc desc = {};
	desc.Fvf = 0x142;
	desc.Stride = 32;
	desc.Type = 4;
	desc.ColorFormat = 97;
	desc.DepthFormat = 129;
	const uint64_t key = vkrhi::Ffp_Pipeline_Key(desc);
	Expect(key == vkrhi::Ffp_Pipeline_Key(desc), "key is stable");
	for (unsigned i = 0; i < vkrhi::FfpPipelineDesc::FIELD_COUNT; ++i) {
		vkrhi::FfpPipelineDesc changed = desc;
		(&changed.Fvf)[i] ^= 0x10u;
		Expect(vkrhi::Ffp_Pipeline_Key(changed) != key, "every field changes the key");
	}
	vkrhi::FfpPipelineDesc back = {};
	const vkrhi::PipelineManifestEntry ffp_entry = vkrhi::Ffp_Manifest_Entry(desc);
	Expect(ffp_entry.Kind == "ffp", "ffp entry kind");
	Expect(vkrhi::Ffp_From_Manifest_Entry(ffp_entry, back) && vkrhi::Ffp_Pipeline_Key(back) == key, "ffp entry round trip");
	Expect(!vkrhi::Ffp_From_Manifest_Entry(Entry("ffp", { 1u, 2u }), back), "short ffp entry rejected");
	Expect(!vkrhi::Ffp_From_Manifest_Entry(Entry("fire", ffp_entry.Params), back), "other kind rejected");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "pipeline manifest tests passed\n";
	return 0;
}
