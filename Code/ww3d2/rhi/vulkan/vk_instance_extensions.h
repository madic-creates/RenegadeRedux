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
** Instance extensions the renderer enables (vk_device.cpp, Context::Create). Header-only so it is testable without
** Vulkan headers (tests/ww3d2/InstanceExtensionsTests.cpp).
**
** VK_EXT_debug_utils is enabled whenever the instance offers it, not only with the validation layer: Streamline/NGX
** record debug labels (vkCmdBeginDebugUtilsLabelEXT) on our command buffers. Without the extension that is invalid
** usage, and the old Steam runtime validation layer (1.3.284), forced in by the host loader under Proton where the
** renderer never sees the layer itself, exits the game (code 3) at world start under DLSS.
*/

#pragma once

#include <cstring>
#include <string>
#include <vector>

namespace vkrhi {

constexpr const char *DEBUG_UTILS_EXTENSION = "VK_EXT_debug_utils";	// VK_EXT_DEBUG_UTILS_EXTENSION_NAME

// Compile-time string compare, for the static_assert against VK_EXT_DEBUG_UTILS_EXTENSION_NAME in vk_device.cpp.
constexpr bool Same_Name(const char *a, const char *b)
{
	return *a == *b && (*a == 0 || Same_Name(a + 1, b + 1));
}

// required: always enabled. available: what vkEnumerateInstanceExtensionProperties reports for the implementation
// and implicit layers. validation_layer: the renderer enables VK_LAYER_KHRONOS_validation, which provides debug_utils.
inline std::vector<const char *> Instance_Extensions_To_Enable(const std::vector<const char *> &required,
	const std::vector<std::string> &available, bool validation_layer)
{
	std::vector<const char *> list = required;
	bool listed = false;
	for (const char *name : list) {
		listed = listed || strcmp(name, DEBUG_UTILS_EXTENSION) == 0;
	}
	bool offered = validation_layer;
	for (const std::string &name : available) {
		offered = offered || name == DEBUG_UTILS_EXTENSION;
	}
	if (offered && !listed) {
		list.push_back(DEBUG_UTILS_EXTENSION);
	}
	return list;
}

} // namespace vkrhi
