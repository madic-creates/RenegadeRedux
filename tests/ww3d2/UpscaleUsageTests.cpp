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

// Image usage of the temporal upscaler's images (vk_upscale_usage.h). The history image is the DLSS/FSR output, and
// NGX clears that output with vkCmdClearColorImage (seen under the validation layer), so it needs TRANSFER_DST.

#include "vk_upscale_usage.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "FAIL: " << what << "\n";
		++Failures;
	}
}

bool Has(uint32_t usage, uint32_t bit)
{
	return (usage & bit) == bit;
}

} // namespace

int main()
{
	using namespace vkrhi;

	Check(Has(UPSCALE_HISTORY_USAGE, IMAGE_USAGE_TRANSFER_DST), "history (the DLSS output) can be cleared by NGX");
	Check(Has(UPSCALE_HISTORY_USAGE, IMAGE_USAGE_STORAGE), "history is written by the TAAU compute pass");
	Check(Has(UPSCALE_HISTORY_USAGE, IMAGE_USAGE_SAMPLED), "history is read by the next frame");
	Check(Has(UPSCALE_HISTORY_USAGE, IMAGE_USAGE_TRANSFER_SRC), "history is copied to the back buffer");
	Check(Has(UPSCALE_MOTION_USAGE, IMAGE_USAGE_STORAGE | IMAGE_USAGE_SAMPLED), "motion vectors are written and read");

	if (Failures == 0) {
		std::cout << "upscale usage tests passed\n";
	}
	return Failures == 0 ? 0 : 1;
}
