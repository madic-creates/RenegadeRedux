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

// Instance extensions the renderer enables (vk_instance_extensions.h). Streamline/NGX record debug labels
// (vkCmdBeginDebugUtilsLabelEXT) on our command buffers, so VK_EXT_debug_utils must be enabled whenever the instance
// offers it, not only when the renderer itself found the validation layer (under Proton it never does).

#include "vk_instance_extensions.h"

#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

int Count(const std::vector<const char *> &list, const char *name)
{
	int count = 0;
	for (const char *entry : list) {
		count += strcmp(entry, name) == 0 ? 1 : 0;
	}
	return count;
}

} // namespace

int main()
{
	using namespace vkrhi;
	const std::vector<const char *> surface = { "VK_KHR_surface", "VK_KHR_win32_surface" };

	// Offered by the instance, no validation layer found (Proton with a host-forced layer, or a plain run).
	{
		const std::vector<std::string> available = { "VK_KHR_surface", "VK_KHR_win32_surface", DEBUG_UTILS_EXTENSION };
		const std::vector<const char *> list = Instance_Extensions_To_Enable(surface, available, false);
		Check(Count(list, DEBUG_UTILS_EXTENSION) == 1, "debug_utils enabled when offered, without the layer");
		Check(Count(list, "VK_KHR_surface") == 1 && Count(list, "VK_KHR_win32_surface") == 1, "required kept");
		Check(list.size() == 3, "nothing else added");
	}
	// Not offered and no layer: not enabled (vkCreateInstance would fail with EXTENSION_NOT_PRESENT).
	{
		const std::vector<std::string> available = { "VK_KHR_surface", "VK_KHR_win32_surface" };
		const std::vector<const char *> list = Instance_Extensions_To_Enable(surface, available, false);
		Check(Count(list, DEBUG_UTILS_EXTENSION) == 0, "debug_utils not enabled when not offered");
		Check(list.size() == 2, "only the required ones");
	}
	// Validation layer found: the layer provides debug_utils even if the implementation list lacks it.
	{
		const std::vector<std::string> available = { "VK_KHR_surface", "VK_KHR_win32_surface" };
		const std::vector<const char *> list = Instance_Extensions_To_Enable(surface, available, true);
		Check(Count(list, DEBUG_UTILS_EXTENSION) == 1, "debug_utils enabled with the validation layer");
	}
	// Layer found and offered: still only once.
	{
		const std::vector<std::string> available = { DEBUG_UTILS_EXTENSION };
		const std::vector<const char *> list = Instance_Extensions_To_Enable(surface, available, true);
		Check(Count(list, DEBUG_UTILS_EXTENSION) == 1, "debug_utils enabled once");
	}
	// Already in the required list: not duplicated.
	{
		const std::vector<const char *> required = { "VK_KHR_surface", DEBUG_UTILS_EXTENSION };
		const std::vector<std::string> available = { DEBUG_UTILS_EXTENSION };
		const std::vector<const char *> list = Instance_Extensions_To_Enable(required, available, true);
		Check(Count(list, DEBUG_UTILS_EXTENSION) == 1, "debug_utils not duplicated");
	}

	static_assert(Same_Name(DEBUG_UTILS_EXTENSION, "VK_EXT_debug_utils"), "same name");
	static_assert(!Same_Name(DEBUG_UTILS_EXTENSION, "VK_EXT_debug_util"), "prefix differs");
	static_assert(!Same_Name("VK_EXT_debug_utils_", DEBUG_UTILS_EXTENSION), "longer differs");

	if (Failures == 0) {
		std::cout << "instance extensions tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
