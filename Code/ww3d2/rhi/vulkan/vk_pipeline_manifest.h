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
** Pipeline manifest: the state descriptions of the graphics pipelines the player's sessions built, saved as text next
** to the pipeline cache (vk_pipeline_manifest.txt). At the next level load worker threads build them all into the
** VkPipelineCache, so a draw that needs one later finds it there instead of compiling it on the spot (~100-400 ms
** each with a cold cache). Unlike the cache data, the manifest survives a driver or GPU change and a game update.
**
** An entry is a kind ("ffp", "traces", ...) plus a list of numbers that fully describe that kind's pipeline. An entry
** of the shipped default manifest may end in " @ " and the map files that built it, each with the entry's place in
** that map's build order ("ffp ... @ C&C_Canyon.mix:12 C&C_Field.mix:3"; the place is optional), so a level load
** prebuilds that level's entries first, in the order its first frames need them. The tags are no part of the entry's
** identity and the player's own manifest never has them, so they need no version bump. Bump
** PIPELINE_MANIFEST_VERSION whenever the meaning of any kind's numbers changes: a manifest of another version is
** dropped whole. Header-only and free of Vulkan headers, so it is testable without the renderer
** (tests/ww3d2/PipelineManifestTests.cpp).
*/

#pragma once

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace vkrhi {

// Map file names compare without their directory and case ("data\\C&C_FIELD.MIX" is "C&C_Field.mix").
inline bool Same_Map_Name(const std::string &a, const char *b)
{
	auto base = [](const char *name) {
		const char *start = name;
		for (const char *p = name; *p != '\0'; ++p) {
			if (*p == '/' || *p == '\\') start = p + 1;
		}
		return start;
	};
	const char *x = base(a.c_str());
	const char *y = base(b);
	for (; *x != '\0' && *y != '\0'; ++x, ++y) {
		const char cx = (*x >= 'A' && *x <= 'Z') ? char(*x - 'A' + 'a') : *x;
		const char cy = (*y >= 'A' && *y <= 'Z') ? char(*y - 'A' + 'a') : *y;
		if (cx != cy) return false;
	}
	return *x == '\0' && *y == '\0';
}

static const unsigned PIPELINE_MANIFEST_VERSION = 1;

// A map that built a shipped entry, and where in that map's build order (NO_RANK: not known, after all ranked ones).
struct PipelineMapTag
{
	static const uint32_t NO_RANK = 0xFFFFFFFFu;

	std::string Name;
	uint32_t Rank = NO_RANK;

	bool operator==(const PipelineMapTag &other) const { return Name == other.Name && Rank == other.Rank; }
};

struct PipelineManifestEntry
{
	std::string Kind;
	std::vector<uint32_t> Params;
	std::vector<PipelineMapTag> Maps;	// maps that built it (shipped manifest only); not part of the identity

	bool operator==(const PipelineManifestEntry &other) const { return Kind == other.Kind && Params == other.Params; }
};

class PipelineManifest
{
public:
	static const unsigned MAX_ENTRIES = 1024;	// a session builds 1 to ~50; this is many maps and settings

	const std::vector<PipelineManifestEntry> &Entries() const { return List; }
	bool Dirty() const { return Changed; }
	void Clear_Dirty() { Changed = false; }
	void Mark_Dirty() { Changed = true; }		// a write of it failed: try again at the next save

	// True if the entry was new (and fit under MAX_ENTRIES). A known entry gathers the new entry's maps.
	bool Add(const PipelineManifestEntry &entry)
	{
		for (PipelineManifestEntry &known : List) {
			if (known == entry) {
				for (const PipelineMapTag &map : entry.Maps) {
					Changed = Add_Map(known.Maps, map) || Changed;
				}
				return false;
			}
		}
		if (List.size() >= MAX_ENTRIES) {
			return false;
		}
		List.push_back(entry);
		Changed = true;
		return true;
	}

	std::string Format() const
	{
		char line[64];
		snprintf(line, sizeof(line), "OpenW3D pipeline manifest %u\n", PIPELINE_MANIFEST_VERSION);
		std::string text = line;
		for (const PipelineManifestEntry &entry : List) {
			text += entry.Kind;
			for (uint32_t value : entry.Params) {
				snprintf(line, sizeof(line), " %x", (unsigned)value);
				text += line;
			}
			if (!entry.Maps.empty()) {
				text += " @";
				for (const PipelineMapTag &map : entry.Maps) {
					text += ' ';
					text += map.Name;
					if (map.Rank != PipelineMapTag::NO_RANK) {
						snprintf(line, sizeof(line), ":%u", (unsigned)map.Rank);
						text += line;
					}
				}
			}
			text += '\n';
		}
		return text;
	}

	// Replaces the entries with those of 'text'. False (and empty) without the header of this version; malformed
	// lines are skipped.
	bool Parse(const std::string &text)
	{
		List.clear();
		Changed = false;
		std::vector<std::string> lines;
		size_t start = 0;
		while (start < text.size()) {
			size_t end = text.find('\n', start);
			if (end == std::string::npos) end = text.size();
			std::string line = text.substr(start, end - start);
			if (!line.empty() && line.back() == '\r') line.pop_back();
			lines.push_back(line);
			start = end + 1;
		}
		char header[64];
		snprintf(header, sizeof(header), "OpenW3D pipeline manifest %u", PIPELINE_MANIFEST_VERSION);
		if (lines.empty() || lines[0] != header) {
			return false;
		}
		for (size_t i = 1; i < lines.size(); ++i) {
			PipelineManifestEntry entry;
			if (Parse_Line(lines[i], entry)) {
				Add(entry);
			}
		}
		Changed = false;
		return true;
	}

private:
	// Adds 'map' to 'maps' or, if that map is there already, keeps the earlier of the two ranks. True if it changed.
	static bool Add_Map(std::vector<PipelineMapTag> &maps, const PipelineMapTag &map)
	{
		for (PipelineMapTag &mine : maps) {
			if (Same_Map_Name(mine.Name, map.Name.c_str())) {
				if (map.Rank < mine.Rank) {
					mine.Rank = map.Rank;
					return true;
				}
				return false;
			}
		}
		maps.push_back(map);
		return true;
	}

	// "name" or "name:<decimal rank>".
	static bool Parse_Map_Tag(const std::string &word, PipelineMapTag &map)
	{
		const size_t colon = word.rfind(':');
		map.Name = word.substr(0, colon);
		map.Rank = PipelineMapTag::NO_RANK;
		if (map.Name.empty()) return false;
		if (colon == std::string::npos) return true;
		const std::string rank = word.substr(colon + 1);
		if (rank.empty() || rank.size() > 9) return false;
		for (char c : rank) {
			if (c < '0' || c > '9') return false;
		}
		map.Rank = uint32_t(strtoul(rank.c_str(), nullptr, 10));
		return true;
	}

	static bool Parse_Line(const std::string &full, PipelineManifestEntry &entry)
	{
		std::string line = full;
		const size_t tag = full.find(" @");
		if (tag != std::string::npos) {
			line = full.substr(0, tag);
			const std::string maps = full.substr(tag + 2);
			if (maps.size() < 2 || maps[0] != ' ') return false;
			size_t begin = 1;
			while (begin <= maps.size()) {
				size_t end = maps.find(' ', begin);
				if (end == std::string::npos) end = maps.size();
				if (end == begin) return false;		// empty name: a doubled or trailing space
				PipelineMapTag map;
				if (!Parse_Map_Tag(maps.substr(begin, end - begin), map)) return false;
				Add_Map(entry.Maps, map);
				begin = end + 1;
			}
		}
		size_t pos = line.find(' ');
		entry.Kind = line.substr(0, pos);
		if (entry.Kind.empty()) {
			return false;
		}
		for (char c : entry.Kind) {
			if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
		}
		while (pos != std::string::npos && pos < line.size()) {
			const size_t begin = pos + 1;
			pos = line.find(' ', begin);
			const std::string word = line.substr(begin, pos == std::string::npos ? std::string::npos : pos - begin);
			if (word.empty() || word.size() > 8) return false;
			char *end = nullptr;
			const unsigned long value = strtoul(word.c_str(), &end, 16);
			if (end == nullptr || *end != '\0') return false;
			entry.Params.push_back(uint32_t(value));
		}
		return !entry.Params.empty();
	}

	std::vector<PipelineManifestEntry> List;
	bool Changed = false;
};

// True if the shipped manifest says 'level' (a map file name, any case and directory) built this entry; 'rank' then
// gets its place in that level's build order (PipelineMapTag::NO_RANK if not known).
inline bool Built_On(const PipelineManifestEntry &entry, const char *level, uint32_t *rank = nullptr)
{
	if (level == nullptr || level[0] == '\0') {
		return false;
	}
	for (const PipelineMapTag &map : entry.Maps) {
		if (Same_Map_Name(map.Name, level)) {
			if (rank != nullptr) *rank = map.Rank;
			return true;
		}
	}
	return false;
}

/*
** What a level load prebuilds, in order: the shipped entries tagged with the loading level (its map file name) in that
** level's build order, then the player's own manifest (their maps and settings), then the rest of the default
** manifest shipped in the game folder. The shipped one covers the first session after install, when the own manifest
** is still empty; it takes far longer to prebuild cold than the loading screen lasts (about 3 s against under 1 s), so
** the pipelines the level's first frames draw with go first. Each entry once.
** Neither manifest changes: the shipped entries are never written to the player's file, so each keeps its own
** MAX_ENTRIES and an updated shipped list replaces the old one whole. 'level_count' gets how many level entries lead.
*/
inline std::vector<PipelineManifestEntry> Prebuild_Entries(const PipelineManifest &own, const PipelineManifest &shipped,
	const char *level = nullptr, size_t *level_count = nullptr)
{
	std::vector<PipelineManifestEntry> list;
	std::set<std::pair<std::string, std::vector<uint32_t>>> seen;
	auto add = [&](const PipelineManifestEntry &entry) {
		if (seen.insert(std::make_pair(entry.Kind, entry.Params)).second) {
			list.push_back(entry);
		}
	};
	std::vector<std::pair<uint32_t, size_t>> ranked;	// (rank, index in shipped): stable for equal ranks
	for (size_t i = 0; i < shipped.Entries().size(); ++i) {
		uint32_t rank = PipelineMapTag::NO_RANK;
		if (Built_On(shipped.Entries()[i], level, &rank)) {
			ranked.emplace_back(rank, i);
		}
	}
	std::sort(ranked.begin(), ranked.end());
	for (const std::pair<uint32_t, size_t> &item : ranked) {
		add(shipped.Entries()[item.second]);
	}
	if (level_count != nullptr) {
		*level_count = list.size();
	}
	for (const PipelineManifestEntry &entry : own.Entries()) {
		add(entry);
	}
	for (const PipelineManifestEntry &entry : shipped.Entries()) {
		add(entry);
	}
	return list;
}

/*
** How many prebuild workers for 'logical_cores' (std::thread::hardware_concurrency, 0 if unknown): two logical cores
** stay free for the loader and the main thread; at most one worker per physical core (half the logical ones with SMT),
** but never fewer than 4 where cores allow; at most 8. A cold compile costs the same on a worker as on the render
** thread (rock ~440 ms, 1 or 4 workers alike, td-1d70eb), so more workers only start the level's long compiles sooner:
** on Canyon 4 workers left the first in-game frame waiting ~216 ms for two rock pipelines, 8 left nothing.
*/
inline unsigned Prebuild_Thread_Count(unsigned logical_cores)
{
	const unsigned free_cores = logical_cores > 2 ? logical_cores - 2 : 1;
	const unsigned physical = std::max(4u, logical_cores / 2);
	return std::min(std::min(free_cores, physical), 8u);
}

/*
** What Device::Get_Pipeline (vk_draw.cpp) builds an FFP pipeline from: the state Vulkan cannot change dynamically.
** The draw path and the prebuild both build from this, so a prebuilt pipeline matches the live one in the cache.
*/
struct FfpPipelineDesc
{
	uint32_t Fvf;
	uint32_t Stride;
	uint32_t Type;			// D3DPRIMITIVETYPE
	uint32_t Blend;			// alpha blending on; the three below are 0 when off
	uint32_t SrcBlend;
	uint32_t DestBlend;
	uint32_t BlendOp;
	uint32_t ColorWrite;	// D3DRS_COLORWRITEENABLE
	uint32_t FillMode;
	uint32_t ColorFormat;	// VkFormat of the colour target
	uint32_t DepthFormat;	// VkFormat of the depth target, 0 without one
	uint32_t DepthStencil;	// the depth target has a stencil aspect
	uint32_t Flags;			// FFP_* below

	static const unsigned FIELD_COUNT = 13;
};

// A new flag (or a new manifest kind) makes the shipped default manifest miss those pipelines: make it again with
// rrtest.py default-manifest (setup/README.md, "Shipped pipeline manifest").
enum : uint32_t {
	FFP_OBJECT_MOTION = 1,		// motion vector and reactive attachments
	FFP_WRITES_MOTION = 2,
	FFP_REACTIVE_SHIFT = 2,		// 3 bits of reactive mode
	FFP_VERTEX_MOTION = 32,
	FFP_PN = 64,				// tessellated (smooth silhouettes)
	FFP_PARTICLE_LIT = 128,
	FFP_ROCK = 256,
	FFP_LEAN = 512,
	FFP_SHADOW_MAPS = 1024,
	FFP_MATERIALS = 2048,		// generated materials (ffp.frag specialization constant 1)
	FFP_DETAIL = 4096,			// close-range detail tiles (ffp.frag specialization constant 2)
	FFP_DISPLACE = 8192,		// tessellated and displaced rock (RockDisplacement, vk_displace.h)
	FFP_RELIT_PROBES = 16384,	// Relit world from the light probes on non-RT GPUs (ffp.frag specialization constant 5)
	FFP_PARALLAX = 32768,		// parallax mapping (ffp.frag specialization constant 6, vk_parallax.h)
	FFP_WEAR = 65536,			// surface wear (ffp.frag specialization constant 7, vk_wear.h)
};

inline uint64_t Ffp_Pipeline_Key(const FfpPipelineDesc &desc)
{
	const uint32_t *fields = &desc.Fvf;
	uint64_t h = 0;
	for (unsigned i = 0; i < FfpPipelineDesc::FIELD_COUNT; ++i) {
		h ^= fields[i] + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
	}
	return h;
}

inline PipelineManifestEntry Ffp_Manifest_Entry(const FfpPipelineDesc &desc)
{
	PipelineManifestEntry entry;
	entry.Kind = "ffp";
	entry.Params.assign(&desc.Fvf, &desc.Fvf + FfpPipelineDesc::FIELD_COUNT);
	return entry;
}

inline bool Ffp_From_Manifest_Entry(const PipelineManifestEntry &entry, FfpPipelineDesc &desc)
{
	if (entry.Kind != "ffp" || entry.Params.size() != FfpPipelineDesc::FIELD_COUNT) {
		return false;
	}
	uint32_t *fields = &desc.Fvf;
	for (unsigned i = 0; i < FfpPipelineDesc::FIELD_COUNT; ++i) {
		fields[i] = entry.Params[i];
	}
	return true;
}

// The values of the Vulkan and D3D9 enums the FFP desc holds that the shader choice below reads (this header includes
// neither; vk_draw.cpp checks them with static_asserts).
enum : uint32_t {
	FFP_FORMAT_HDR_WORLD = 97,		// VK_FORMAT_R16G16B16A16_SFLOAT, only the HDR world image
	FFP_D3DBLEND_ONE = 2,
	FFP_D3DBLEND_SRCALPHA = 5,
	FFP_D3DBLENDOP_SUBTRACT = 2,	// SUBTRACT, REVSUBTRACT, MIN and MAX are 2-5; anything else blends with ADD
	FFP_D3DBLENDOP_MAX = 5,
};

// ffp.frag AO_SHARE: opaque draws into the HDR world image write 1 - the emissive share into its alpha.
inline bool Ffp_Ao_Share(const FfpPipelineDesc &desc)
{
	return desc.ColorFormat == FFP_FORMAT_HDR_WORLD && desc.Blend == 0;
}

// ffp.frag ADD_SHARE: additive blends (DESTBLEND ONE, op ADD, SRCBLEND ONE = 1 or SRCALPHA = 2) into the world image.
inline int Ffp_Add_Share(const FfpPipelineDesc &desc)
{
	const bool additive_op = desc.BlendOp < FFP_D3DBLENDOP_SUBTRACT || desc.BlendOp > FFP_D3DBLENDOP_MAX;
	if (desc.ColorFormat != FFP_FORMAT_HDR_WORLD || desc.Blend == 0 || desc.DestBlend != FFP_D3DBLEND_ONE || !additive_op) {
		return 0;
	}
	return desc.SrcBlend == FFP_D3DBLEND_ONE ? 1 : (desc.SrcBlend == FFP_D3DBLEND_SRCALPHA ? 2 : 0);
}

/*
** A pipeline's fragment variant: what the driver compiles its fragment stage from. NVIDIA keeps a compiled stage and
** reuses it for later pipelines with the same one: such an entry costs 0-25 ms (the vertex stage at most), a new
** variant ~130 ms lean, ~320-350 ms full ffp.frag, ~440 ms rock, cold (td-1d70eb). For FFP entries: the module, the
** specialization constants, the colour outputs (format, write masks, motion and reactive attachments), blending on
** and the pipeline layout (lit particles); vertex layout, topology, depth target and the PN bit do not count. Other
** kinds are each their own variant. Only the NVIDIA behaviour is measured; elsewhere this only orders, it builds the
** same pipelines.
*/
typedef std::pair<std::string, std::vector<uint32_t>> PrebuildVariant;

inline PrebuildVariant Prebuild_Fragment_Variant(const PipelineManifestEntry &entry)
{
	FfpPipelineDesc desc = {};
	if (!Ffp_From_Manifest_Entry(entry, desc)) {
		return PrebuildVariant(entry.Kind, entry.Params);
	}
	const uint32_t module = (desc.Flags & FFP_ROCK) ? 2u : ((desc.Flags & FFP_LEAN) ? 1u : 0u);
	const uint32_t specialization = desc.Flags & (FFP_SHADOW_MAPS | FFP_MATERIALS | FFP_DETAIL | FFP_PARTICLE_LIT | FFP_RELIT_PROBES | FFP_PARALLAX | FFP_WEAR);
	const uint32_t outputs = desc.Flags & (FFP_OBJECT_MOTION | FFP_WRITES_MOTION | (7u << FFP_REACTIVE_SHIFT));
	return PrebuildVariant("ffp", { module, specialization, outputs, desc.ColorFormat, desc.ColorWrite & 0xFu,
		desc.Blend != 0 ? 1u : 0u, Ffp_Ao_Share(desc) ? 1u : 0u, uint32_t(Ffp_Add_Share(desc)) });
}

// Expected cold compile time in ms of an entry (td-1d70eb, NVIDIA): 'new_variant' if no entry before it in the build
// order has its fragment variant.
inline unsigned Prebuild_Cost_Ms(const PipelineManifestEntry &entry, bool new_variant)
{
	if (!new_variant) return 10;
	FfpPipelineDesc desc = {};
	if (!Ffp_From_Manifest_Entry(entry, desc)) return 40;	// grass, trees, traces, ...: 20-65 ms
	if (desc.Flags & FFP_ROCK) return 440;
	return (desc.Flags & FFP_LEAN) ? 130 : 330;
}

/*
** Reorders the first 'count' entries of a prebuild list (the loading level's block, in the order its first frames
** need them) so that long compiles start sooner: each entry moves (workers - 1) x its expected cost / 400 places
** earlier (a rock pipeline ~10 places with 4 workers, a new lean variant 3, an entry whose variant came before it
** ~0). A long compile started late is what keeps the first frame waiting (Canyon, 4 workers: two rock pipelines at
** places 15 and 19 started at 295 and 498 ms, the first in-game frame at ~682 ms); moving entries further pulls
** in entries the first frames do not need. The factor grows with the workers: with few of them the first frames
** wait for the sum of the compiles anyway. Tuned by simulation over every map's shipped block with the costs above,
** 1-8 workers: summed over the maps, the first half and the first two thirds of each block are done sooner than in
** build order for every worker count; Canyon with 4 workers ~765 ms instead of ~903 for its first 31 entries. A twin stays after its variant, so it finds the variant compiled.
*/
inline void Order_By_Compile_Cost(std::vector<PipelineManifestEntry> &list, size_t count, unsigned workers)
{
	count = std::min(count, list.size());
	if (workers < 2 || count < 2) {
		return;
	}
	std::set<PrebuildVariant> seen;
	std::vector<std::pair<int64_t, size_t>> keyed;	// (place x 400 - moved, place): stable for equal keys
	keyed.reserve(count);
	for (size_t i = 0; i < count; ++i) {
		const bool new_variant = seen.insert(Prebuild_Fragment_Variant(list[i])).second;
		const int64_t moved = int64_t(workers - 1) * 3 * Prebuild_Cost_Ms(list[i], new_variant);
		keyed.emplace_back(int64_t(i) * 400 - moved, i);
	}
	std::sort(keyed.begin(), keyed.end());
	std::vector<PipelineManifestEntry> ordered;
	ordered.reserve(count);
	for (const std::pair<int64_t, size_t> &item : keyed) {
		ordered.push_back(list[item.second]);
	}
	std::copy(ordered.begin(), ordered.end(), list.begin());
}

} // namespace vkrhi
