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

	// Map tags: the shipped manifest says which maps built an entry ("... @ map map"), so a level load prebuilds that
	// level's entries first. Tags take part in neither equality nor the own manifest.
	PipelineManifest tagged;
	Expect(tagged.Parse("OpenW3D pipeline manifest 1\nffp 1 2 @ C&C_Field.mix C&C_Canyon.mix\ngrass 3\n"
		"traces 4 @ C&C_Canyon.mix\nffp 5 @\nffp 6 @ \nffp 7 @ a  b\n"), "tagged text parses");
	Expect(tagged.Entries().size() == 3, "tagged and untagged lines kept, bad tag lists skipped");
	Expect(tagged.Entries().size() == 3 && tagged.Entries()[0] == Entry("ffp", { 1u, 2u }), "tag is not a param");
	Expect(tagged.Entries().size() == 3 && tagged.Entries()[0].Maps.size() == 2
		&& tagged.Entries()[0].Maps[0].Name == "C&C_Field.mix" && tagged.Entries()[0].Maps[1].Name == "C&C_Canyon.mix",
		"maps read in order");
	Expect(tagged.Entries().size() == 3 && tagged.Entries()[0].Maps[0].Rank == vkrhi::PipelineMapTag::NO_RANK,
		"a map without a place has none");
	Expect(tagged.Entries().size() == 3 && tagged.Entries()[1].Maps.empty(), "untagged entry has no maps");
	PipelineManifest tagged_again;
	Expect(tagged_again.Parse(tagged.Format()) && tagged_again.Entries() == tagged.Entries()
		&& tagged_again.Entries()[0].Maps == tagged.Entries()[0].Maps, "tags survive a round trip");
	Expect(manifest.Format().find('@') == std::string::npos, "untagged entries are written without a tag");
	PipelineManifest merged_tags;
	merged_tags.Parse("OpenW3D pipeline manifest 1\nffp 1 @ A.mix\nffp 1 @ B.mix a.MIX\n");
	Expect(merged_tags.Entries().size() == 1 && merged_tags.Entries()[0].Maps.size() == 2,
		"a repeated entry gathers its maps, same name once");

	// Places in a map's build order: "map:<decimal>"; a repeated map keeps the earlier place; bad places drop the line.
	PipelineManifest ranked;
	Expect(ranked.Parse("OpenW3D pipeline manifest 1\nffp 1 @ A.mix:12 B.mix\nffp 1 @ a.mix:3 B.mix:20\n"
		"ffp 2 @ A.mix:\nffp 3 @ A.mix:x\nffp 4 @ :5\nffp 5 @ A.mix:-1\nffp 6 @ A.mix:10\n"), "ranked text parses");
	Expect(ranked.Entries().size() == 2, "lines with bad places skipped");
	Expect(ranked.Entries().size() == 2 && ranked.Entries()[0].Maps.size() == 2
		&& ranked.Entries()[0].Maps[0].Rank == 3 && ranked.Entries()[0].Maps[1].Rank == 20,
		"repeated maps keep the earlier place, an unknown place takes a known one");
	PipelineManifest ranked_again;
	Expect(ranked_again.Parse(ranked.Format()) && ranked_again.Entries().size() == 2
		&& ranked_again.Entries()[0].Maps == ranked.Entries()[0].Maps, "places survive a round trip");
	Expect(ranked.Format().find("ffp 1 @ A.mix:3 B.mix:20\n") != std::string::npos, "places written as name:place");
	uint32_t rank = 0;
	Expect(vkrhi::Built_On(ranked.Entries()[0], "b.MIX", &rank) && rank == 20, "Built_On reports the place");

	Expect(vkrhi::Built_On(tagged.Entries()[0], "C&C_Canyon.mix"), "tagged map matches");
	Expect(vkrhi::Built_On(tagged.Entries()[0], "data\\C&C_FIELD.MIX"), "case and directory ignored");
	Expect(vkrhi::Built_On(tagged.Entries()[0], "levels/c&c_field.mix"), "forward slash directory ignored");
	Expect(!vkrhi::Built_On(tagged.Entries()[0], "C&C_Islands.mix"), "other map does not match");
	Expect(!vkrhi::Built_On(tagged.Entries()[0], ""), "no level matches nothing");
	Expect(!vkrhi::Built_On(tagged.Entries()[0], nullptr), "null level matches nothing");
	Expect(!vkrhi::Built_On(tagged.Entries()[1], "C&C_Canyon.mix"), "untagged entry matches no level");

	// Level first, in the level's build order (unknown places after, in shipped order).
	PipelineManifest by_rank;
	by_rank.Parse("OpenW3D pipeline manifest 1\nffp 1 @ C&C_Field.mix:7\nffp 2 @ C&C_Field.mix\nffp 3 @ C&C_Field.mix:2 "
		"C&C_Canyon.mix:9\nffp 4 @ C&C_Canyon.mix:0\nffp 5 @ C&C_Field.mix:0\nffp 6 @ C&C_Field.mix\n");
	size_t rank_count = 0;
	const std::vector<vkrhi::PipelineManifestEntry> field_order =
		vkrhi::Prebuild_Entries(PipelineManifest(), by_rank, "C&C_Field.mix", &rank_count);
	const std::vector<vkrhi::PipelineManifestEntry> field_want = { Entry("ffp", { 5u }), Entry("ffp", { 3u }),
		Entry("ffp", { 1u }), Entry("ffp", { 2u }), Entry("ffp", { 6u }), Entry("ffp", { 4u }) };
	Expect(field_order == field_want && rank_count == 5, "level entries by place, unknown places last, then the rest");

	// Level first: the shipped entries of the loading level, then the own ones, then the rest of the shipped list.
	PipelineManifest level_shipped;
	level_shipped.Parse("OpenW3D pipeline manifest 1\nffp 10 @ C&C_Field.mix\nffp 11 @ C&C_Canyon.mix\n"
		"ffp 1 @ C&C_Canyon.mix\nffp 12\nffp 13 @ C&C_Canyon.mix C&C_Field.mix\n");
	PipelineManifest level_own;
	level_own.Add(Entry("ffp", { 1u }));
	level_own.Add(Entry("ffp", { 2u }));
	size_t level_count = 99;
	const std::vector<vkrhi::PipelineManifestEntry> canyon =
		vkrhi::Prebuild_Entries(level_own, level_shipped, "C&C_Canyon.mix", &level_count);
	const std::vector<vkrhi::PipelineManifestEntry> canyon_want = { Entry("ffp", { 0x11u }), Entry("ffp", { 1u }),
		Entry("ffp", { 0x13u }), Entry("ffp", { 2u }), Entry("ffp", { 0x10u }), Entry("ffp", { 0x12u }) };
	Expect(canyon == canyon_want, "level entries first (own ones among them), then own, then the rest");
	Expect(level_count == 3, "level entry count reported");
	Expect(vkrhi::Prebuild_Entries(level_own, level_shipped, "C&C_Islands.mix", &level_count)
		== vkrhi::Prebuild_Entries(level_own, level_shipped), "unknown level: the old order");
	Expect(level_count == 0, "unknown level: no level entries");
	Expect(vkrhi::Prebuild_Entries(PipelineManifest(), level_shipped, "C&C_Field.mix").size() == 5,
		"first session on a level: every shipped entry once");
	Expect(vkrhi::Prebuild_Entries(PipelineManifest(), level_shipped, "C&C_Field.mix")[1] == Entry("ffp", { 0x13u }),
		"first session: level entries in shipped order");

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

	// Prebuild workers from the logical core count: two left for the loader and the main thread, one per physical
	// core (half the logical ones) but never fewer than 4 where the old rule gave 4, at most 8.
	Expect(vkrhi::Prebuild_Thread_Count(0) == 1, "unknown core count: one worker");
	Expect(vkrhi::Prebuild_Thread_Count(2) == 1, "2 threads: one worker");
	Expect(vkrhi::Prebuild_Thread_Count(4) == 2, "4 threads: two workers");
	Expect(vkrhi::Prebuild_Thread_Count(6) == 4, "6 threads: four workers");
	Expect(vkrhi::Prebuild_Thread_Count(8) == 4, "8 threads: four workers, as before");
	Expect(vkrhi::Prebuild_Thread_Count(12) == 6, "12 threads: one per physical core");
	Expect(vkrhi::Prebuild_Thread_Count(16) == 8, "16 threads: eight workers");
	Expect(vkrhi::Prebuild_Thread_Count(32) == 8, "32 threads: capped at eight");

	// The emissive share specializations of ffp.frag, from the desc alone: opaque draws into the HDR world image write
	// the share (AO_SHARE); additive blends into it (DESTBLEND ONE, op ADD, SRCBLEND ONE = 1 or SRCALPHA = 2) raise it.
	{
		vkrhi::FfpPipelineDesc world = {};
		world.ColorFormat = 97;
		Expect(vkrhi::Ffp_Ao_Share(world) && vkrhi::Ffp_Add_Share(world) == 0, "opaque world draw writes the share");
		vkrhi::FfpPipelineDesc ldr = world;
		ldr.ColorFormat = 44;
		Expect(!vkrhi::Ffp_Ao_Share(ldr), "other targets have no share");
		vkrhi::FfpPipelineDesc add = world;
		add.Blend = 1;
		add.SrcBlend = 2;
		add.DestBlend = 2;
		add.BlendOp = 1;
		Expect(!vkrhi::Ffp_Ao_Share(add) && vkrhi::Ffp_Add_Share(add) == 1, "ONE/ONE add raises the share");
		add.SrcBlend = 5;
		Expect(vkrhi::Ffp_Add_Share(add) == 2, "SRCALPHA/ONE add raises it weighted by alpha");
		add.BlendOp = 0;
		Expect(vkrhi::Ffp_Add_Share(add) == 2, "an unset op blends with ADD");
		add.BlendOp = 4;
		Expect(vkrhi::Ffp_Add_Share(add) == 0, "MIN is no additive blend");
		add.BlendOp = 1;
		add.DestBlend = 6;
		Expect(vkrhi::Ffp_Add_Share(add) == 0, "INVSRCALPHA destination is no additive blend");
		add.DestBlend = 2;
		add.ColorFormat = 44;
		Expect(vkrhi::Ffp_Add_Share(add) == 0, "additive into another target: no share");
	}

	// Fragment variants: what the driver compiles the fragment stage from. Vertex layout, topology, depth target and
	// the PN bit do not matter; the module, its specialization constants, the colour outputs and blending do.
	vkrhi::FfpPipelineDesc lean = {};
	lean.Fvf = 0x252;
	lean.Stride = 0x2c;
	lean.Type = 4;
	lean.ColorWrite = 0xf;
	lean.FillMode = 3;
	lean.ColorFormat = 97;		// the HDR world image
	lean.DepthFormat = 129;
	lean.DepthStencil = 1;
	lean.Flags = 0x1a01;		// lean, shadow maps, materials, detail, object motion
	const vkrhi::PrebuildVariant lean_variant = vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(lean));
	{
		vkrhi::FfpPipelineDesc twin = lean;
		twin.Fvf = 0x142;
		twin.Stride = 0x18;
		twin.Type = 5;
		twin.DepthFormat = 126;
		twin.DepthStencil = 0;
		twin.FillMode = 2;
		twin.Flags |= vkrhi::FFP_PN;
		Expect(vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(twin)) == lean_variant,
			"vertex layout, topology, depth target and PN bit share the fragment variant");
	}
	{
		// Blend factors that give the same shader (no additive overlay into the world image) share it (Canyon's
		// places 23 and 30: ZERO/SRCCOLOR and ONE/SRCCOLOR, 130 ms and 0 ms with one worker).
		vkrhi::FfpPipelineDesc a = lean, b = lean;
		a.Blend = b.Blend = 1;
		a.SrcBlend = 1;
		b.SrcBlend = 2;
		a.DestBlend = b.DestBlend = 3;
		a.BlendOp = b.BlendOp = 1;
		Expect(vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(a))
			== vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(b)), "blend factors alone share the variant");
		Expect(!(vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(a)) == lean_variant),
			"blending on is another variant (no emissive share)");
		vkrhi::FfpPipelineDesc additive = a;
		additive.SrcBlend = 2;
		additive.DestBlend = 2;		// ONE/ONE add: the additive overlay share
		Expect(!(vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(additive))
			== vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(a))), "additive overlay is another variant");
	}
	{
		const uint32_t other_flags[] = { vkrhi::FFP_ROCK, vkrhi::FFP_LEAN, vkrhi::FFP_SHADOW_MAPS, vkrhi::FFP_MATERIALS,
			vkrhi::FFP_DETAIL, vkrhi::FFP_OBJECT_MOTION, vkrhi::FFP_WRITES_MOTION, 4u << vkrhi::FFP_REACTIVE_SHIFT,
			vkrhi::FFP_PARTICLE_LIT, vkrhi::FFP_RELIT_PROBES, vkrhi::FFP_PARALLAX, vkrhi::FFP_WEAR };
		for (uint32_t flag : other_flags) {
			vkrhi::FfpPipelineDesc changed = lean;
			changed.Flags ^= flag;
			Expect(!(vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(changed)) == lean_variant),
				"module, specialization and outputs make another variant");
		}
		vkrhi::FfpPipelineDesc format = lean;
		format.ColorFormat = 44;
		Expect(!(vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(format)) == lean_variant),
			"colour format makes another variant");
		vkrhi::FfpPipelineDesc mask = lean;
		mask.ColorWrite = 0x7;
		Expect(!(vkrhi::Prebuild_Fragment_Variant(vkrhi::Ffp_Manifest_Entry(mask)) == lean_variant),
			"colour write mask makes another variant");
	}
	Expect(!(vkrhi::Prebuild_Fragment_Variant(Entry("grass", { 1u, 2u }))
		== vkrhi::Prebuild_Fragment_Variant(Entry("grass", { 1u, 3u }))), "other kinds: each entry its own variant");

	// Expected compile cost of a cold entry (td-1d70eb, NVIDIA): new rock, full and lean fragment variants, other kinds;
	// an entry whose variant came earlier costs at most the vertex stage.
	vkrhi::FfpPipelineDesc rock = lean, full = lean;
	rock.Flags = (lean.Flags & ~vkrhi::FFP_LEAN) | vkrhi::FFP_ROCK;
	full.Flags = lean.Flags & ~vkrhi::FFP_LEAN;
	Expect(vkrhi::Prebuild_Cost_Ms(vkrhi::Ffp_Manifest_Entry(rock), true) == 440, "new rock variant ~440 ms");
	Expect(vkrhi::Prebuild_Cost_Ms(vkrhi::Ffp_Manifest_Entry(full), true) == 330, "new full ffp variant ~330 ms");
	Expect(vkrhi::Prebuild_Cost_Ms(vkrhi::Ffp_Manifest_Entry(lean), true) == 130, "new lean variant ~130 ms");
	Expect(vkrhi::Prebuild_Cost_Ms(Entry("traces", { 97u, 37u, 0u, 0u }), true) == 40, "other kinds ~40 ms");
	Expect(vkrhi::Prebuild_Cost_Ms(vkrhi::Ffp_Manifest_Entry(rock), false) == 10, "known variant ~10 ms");

	// Ordering the level's block by cost: long new variants start earlier, by more places the more workers run at
	// once; twins never before their variant; the rest of the list and a single worker keep the build order.
	{
		vkrhi::FfpPipelineDesc twin_of_lean = lean;
		twin_of_lean.Flags |= vkrhi::FFP_PN;
		vkrhi::FfpPipelineDesc base = lean;
		base.Flags &= ~vkrhi::FFP_MATERIALS;							// another lean variant
		auto twin_of_base = [&](uint32_t i) {
			vkrhi::FfpPipelineDesc twin = base;
			twin.Fvf = 0x100u + i;
			return vkrhi::Ffp_Manifest_Entry(twin);
		};
		std::vector<vkrhi::PipelineManifestEntry> block;
		block.push_back(vkrhi::Ffp_Manifest_Entry(base));				// 0
		for (uint32_t i = 1; i < 12; ++i) {
			block.push_back(twin_of_base(i));							// 1-11: its twins, cheap
		}
		block.push_back(vkrhi::Ffp_Manifest_Entry(lean));				// 12
		block.push_back(vkrhi::Ffp_Manifest_Entry(twin_of_lean));		// 13: its twin
		block.push_back(vkrhi::Ffp_Manifest_Entry(rock));				// 14
		block.push_back(Entry("trees", { 1u }));						// 15: after the level block
		block.push_back(vkrhi::Ffp_Manifest_Entry(full));				// 16: after the level block

		std::vector<vkrhi::PipelineManifestEntry> one = block;
		vkrhi::Order_By_Compile_Cost(one, 15, 1);
		Expect(one == block, "one worker: build order kept");

		// 4 workers: an entry moves 3 x 3 x cost / 400 places earlier: rock 9.9 (440 ms), lean 2.9, twins 0.2.
		std::vector<vkrhi::PipelineManifestEntry> four = block;
		vkrhi::Order_By_Compile_Cost(four, 15, 4);
		const std::vector<vkrhi::PipelineManifestEntry> four_want = { block[0], block[1], block[2], block[3], block[4],
			block[14], block[5], block[6], block[7], block[8], block[9], block[12], block[10], block[11], block[13],
			block[15], block[16] };
		Expect(four == four_want, "4 workers: rock nine places earlier, new lean variant two, twins in order after it");

		std::vector<vkrhi::PipelineManifestEntry> eight = block;
		vkrhi::Order_By_Compile_Cost(eight, 15, 8);
		Expect(eight[0] == vkrhi::Ffp_Manifest_Entry(rock), "8 workers: rock first");

		std::vector<vkrhi::PipelineManifestEntry> beyond = block;
		vkrhi::Order_By_Compile_Cost(beyond, 99, 4);
		Expect(beyond.size() == block.size(), "a level count past the end is clamped");
	}

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "pipeline manifest tests passed\n";
	return 0;
}
