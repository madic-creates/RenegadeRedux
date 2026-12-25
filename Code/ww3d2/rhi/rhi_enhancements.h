#pragma once

// Vulkan rendering enhancements: one table row per option with its INI key (Options registry), command-line
// flag (followed by on|off), code default and whether it needs ray queries or a restart. A new toggle is one
// enum value plus one row. Portable, no Vulkan: the option loading (useroptions.cpp) and the tests use it.

#include <cstring>

// Values are read when the device is created (see Rhi_Set_Enhancement in rhi.h).
enum class RhiEnhancement {
	BUMP_MAPS, SMOOTH_SILHOUETTES, SOFT_PARTICLES, VOLUMETRIC_FOG, DYNAMIC_LIGHTS, HDR, EMISSIVE_LIGHTS, WATER,
	MOTION_BLUR, DEPTH_OF_FIELD, VOLUMETRIC_SMOKE, GRASS,
	// Visual upgrade phase 2 (docs/plans/2026-12-25-visual-upgrade-phase2.md); each task wires its own value.
	FILMIC, CLOUDS, AERIAL_HAZE, SHADOW_MAPS, SCREEN_SPACE_AO, MATERIALS, DETAIL_TEXTURES, LENS,
	COUNT
};

struct RhiEnhancementInfo {
	RhiEnhancement which;
	const char *ini_key;		// cRegistryInt key under the Options key
	const char *flag;			// command line: <flag> on|off
	bool default_on;			// code default (INI default and --visual-defaults)
	bool needs_ray_query;		// does nothing without ray queries (Enhancement_Effective)
	bool restart;				// read when the device is created; false: applies at once
};

inline constexpr RhiEnhancementInfo RhiEnhancementTable[] = {
	{ RhiEnhancement::BUMP_MAPS,          "BumpMaps",          "--bump-maps",          false, false, true  },
	{ RhiEnhancement::SMOOTH_SILHOUETTES, "SmoothSilhouettes", "--smooth-silhouettes", false, false, true  },
	{ RhiEnhancement::SOFT_PARTICLES,     "SoftParticles",     "--soft-particles",     false, false, true  },
	{ RhiEnhancement::VOLUMETRIC_FOG,     "VolumetricFog",     "--volumetric-fog",     false, true,  true  },
	{ RhiEnhancement::DYNAMIC_LIGHTS,     "DynamicLights",     "--dynamic-lights",     false, true,  true  },
	{ RhiEnhancement::HDR,                "HDR",               "--hdr",                true,  false, true  },
	{ RhiEnhancement::EMISSIVE_LIGHTS,    "EmissiveLights",    "--emissive-lights",    false, true,  true  },
	{ RhiEnhancement::WATER,              "Water",             "--water",              false, false, true  },
	{ RhiEnhancement::MOTION_BLUR,        "MotionBlur",        "--motion-blur",        false, false, false },
	{ RhiEnhancement::DEPTH_OF_FIELD,     "DepthOfField",      "--depth-of-field",     false, false, false },
	{ RhiEnhancement::VOLUMETRIC_SMOKE,   "VolumetricSmoke",   "--volumetric-smoke",   true,  true,  true  },
	{ RhiEnhancement::GRASS,              "Grass",             "--grass",              true,  false, true  },
	{ RhiEnhancement::FILMIC,             "Filmic",            "--filmic",             true,  false, true  },
	{ RhiEnhancement::CLOUDS,             "Clouds",            "--clouds",             true,  false, true  },
	{ RhiEnhancement::AERIAL_HAZE,        "AerialHaze",        "--aerial-haze",        true,  false, true  },
	{ RhiEnhancement::SHADOW_MAPS,        "ShadowMaps",        "--shadow-maps",        true,  false, true  },
	{ RhiEnhancement::SCREEN_SPACE_AO,    "ScreenSpaceAO",     "--ssao",               true,  false, true  },
	{ RhiEnhancement::MATERIALS,          "Materials",         "--materials",          true,  false, true  },
	{ RhiEnhancement::DETAIL_TEXTURES,    "DetailTextures",    "--detail-textures",    true,  false, true  },
	{ RhiEnhancement::LENS,               "Lens",              "--lens",               false, false, true  },
};

static_assert(sizeof(RhiEnhancementTable) / sizeof(RhiEnhancementTable[0]) == size_t(RhiEnhancement::COUNT),
	"one RhiEnhancementTable row per RhiEnhancement value");

constexpr bool Rhi_Enhancement_Table_In_Order()
{
	for (int i = 0; i < int(RhiEnhancement::COUNT); ++i) {
		if (int(RhiEnhancementTable[i].which) != i) {
			return false;
		}
	}
	return true;
}
static_assert(Rhi_Enhancement_Table_In_Order(), "RhiEnhancementTable rows in enum order");

constexpr const RhiEnhancementInfo &Rhi_Enhancement_Info(RhiEnhancement which)
{
	return RhiEnhancementTable[int(which)];
}

// The row of a command-line flag ("--ssao"), nullptr if it is no enhancement flag.
inline const RhiEnhancementInfo *Rhi_Enhancement_By_Flag(const char *flag)
{
	if (flag == nullptr) {
		return nullptr;
	}
	for (const RhiEnhancementInfo &info : RhiEnhancementTable) {
		if (std::strcmp(info.flag, flag) == 0) {
			return &info;
		}
	}
	return nullptr;
}

// Whether an enhancement does anything: off when switched off, or when it needs ray queries the device lacks.
constexpr bool Enhancement_Effective(bool option_on, bool needs_ray_query, bool has_ray_query)
{
	return option_on && (!needs_ray_query || has_ray_query);
}
