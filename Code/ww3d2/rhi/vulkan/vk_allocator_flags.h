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
** Creation flags of the VMA allocator (Device::Create_Device_Objects). VK_EXT_memory_budget gives VMA the driver's real
** per-heap usage and budget (the level log, the BAR heap log and the free-VRAM check read them); without it VMA estimates
** them from its own allocations. Buffer device address is needed by ray tracing. Each flag is set only when the device
** enabled the matching extension or feature, and the two are combined. Portable, no Vulkan headers: the values mirror
** VmaAllocatorCreateFlagBits, checked by static_assert in vk_device.cpp.
*/

#pragma once

#include <cstdint>

namespace vkrhi {

constexpr uint32_t ALLOCATOR_MEMORY_BUDGET = 0x00000008;			// VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT
constexpr uint32_t ALLOCATOR_BUFFER_DEVICE_ADDRESS = 0x00000020;	// VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT

constexpr uint32_t Allocator_Flags(bool memory_budget, bool buffer_device_address)
{
	return (memory_budget ? ALLOCATOR_MEMORY_BUDGET : 0u) | (buffer_device_address ? ALLOCATOR_BUFFER_DEVICE_ADDRESS : 0u);
}

} // namespace vkrhi
