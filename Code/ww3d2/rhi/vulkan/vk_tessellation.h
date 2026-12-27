#pragma once

// GPU tessellation is optional (docs/specs/visual-geometry.md, decision 4). Device creation requests tessellationShader
// only when the GPU has it and OPENW3D_NO_TESSELLATION does not turn it off (simulates a GPU without it). Without it the
// device keeps today's look: no PN (smooth silhouettes) shader modules or pipelines are made or bound, and Smooth
// silhouettes counts as a failed enhancement when the player turns it on. Portable, no Vulkan: the tests use it.

#include <cstdlib>

namespace vkrhi {

// May the device enable and use tessellation shaders?
constexpr bool Tessellation_Usable(bool device_supports, bool env_disabled)
{
	return device_supports && !env_disabled;
}

// OPENW3D_NO_TESSELLATION: a number above 0 turns tessellation off; not set, empty or 0 leaves it to the GPU.
inline bool Tessellation_Env_Disabled(const char *text)
{
	return text != nullptr && std::atoi(text) > 0;
}

// Smooth silhouettes need tessellation: wanted without it is a failed enhancement (shown as "could not turn on").
constexpr bool Smooth_Silhouettes_Failed(bool wanted, bool tessellation_usable)
{
	return wanted && !tessellation_usable;
}

} // namespace vkrhi
