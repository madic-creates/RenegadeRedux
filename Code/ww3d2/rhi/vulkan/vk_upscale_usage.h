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
** Image usage of the temporal upscaler's own images (vk_upscale.cpp), also declared to Streamline (vk_dlss.cpp).
** Header-only so it is testable without Vulkan headers (tests/ww3d2/UpscaleUsageTests.cpp); the values mirror
** VkImageUsageFlagBits (static_assert in vk_upscale.cpp).
*/

#pragma once

#include <cstdint>

namespace vkrhi {

constexpr uint32_t IMAGE_USAGE_TRANSFER_SRC = 0x00000001;	// VK_IMAGE_USAGE_TRANSFER_SRC_BIT
constexpr uint32_t IMAGE_USAGE_TRANSFER_DST = 0x00000002;	// VK_IMAGE_USAGE_TRANSFER_DST_BIT
constexpr uint32_t IMAGE_USAGE_SAMPLED = 0x00000004;		// VK_IMAGE_USAGE_SAMPLED_BIT
constexpr uint32_t IMAGE_USAGE_STORAGE = 0x00000008;		// VK_IMAGE_USAGE_STORAGE_BIT

// Motion vectors: written by the motion pass, read by TAAU/DLSS/FSR.
constexpr uint32_t UPSCALE_MOTION_USAGE = IMAGE_USAGE_STORAGE | IMAGE_USAGE_SAMPLED | IMAGE_USAGE_TRANSFER_SRC;

// History pair: written by TAAU or as the DLSS/FSR output, read next frame, copied to the back buffer. NGX clears
// the DLSS output with vkCmdClearColorImage, so it also needs TRANSFER_DST (VUID-vkCmdClearColorImage-image-00002).
constexpr uint32_t UPSCALE_HISTORY_USAGE = UPSCALE_MOTION_USAGE | IMAGE_USAGE_TRANSFER_DST;

} // namespace vkrhi
