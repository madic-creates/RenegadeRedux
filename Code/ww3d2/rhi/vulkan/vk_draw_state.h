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
** Shadow of the dynamic state and the index buffer bind that the draw path (vk_draw.cpp) recorded last into the main
** command buffer. Each vkCmd* is a call through winevulkan under Proton, so DrawIndexedPrimitive records only the
** commands whose value changed. Values are stored as raw bits (floats via Float_Bits, handles as 64-bit integers);
** a value that compares equal is skipped. Invalidate() whenever anything else may have changed that state: a new
** command buffer (Begin_Frame, Flush_And_Wait), another pass recording its own pipeline and state (every place that
** resets BoundPipeline), a new rendering scope. Header-only and free of Vulkan headers, so it is testable without the
** renderer (tests/ww3d2/DrawStateTests.cpp).
*/

#pragma once

#include <cstdint>
#include <cstring>

namespace vkrhi {

inline uint32_t Float_Bits(float value)
{
	uint32_t bits;
	memcpy(&bits, &value, sizeof(bits));
	return bits;
}

template <typename T, unsigned N>
struct ShadowSlot
{
	T Value[N] = {};
	bool Valid = false;

	// True if the command must be recorded (unknown or changed value); the value becomes the shadow.
	bool Update(const T (&value)[N])
	{
		if (Valid && memcmp(Value, value, sizeof(Value)) == 0) {
			return false;
		}
		memcpy(Value, value, sizeof(Value));
		Valid = true;
		return true;
	}
	void Invalidate(void) { Valid = false; }
};

struct DrawStateShadow
{
	ShadowSlot<uint32_t, 6> Viewport;			// x, y, width, height, minDepth, maxDepth (float bits)
	ShadowSlot<uint32_t, 4> Scissor;			// offset x, y, extent width, height
	ShadowSlot<uint32_t, 1> CullMode;
	ShadowSlot<uint32_t, 1> FrontFace;
	ShadowSlot<uint32_t, 1> DepthTest;
	ShadowSlot<uint32_t, 1> DepthWrite;
	ShadowSlot<uint32_t, 1> DepthCompare;
	ShadowSlot<uint32_t, 1> DepthBiasEnable;
	ShadowSlot<uint32_t, 3> DepthBias;			// constant, clamp, slope (float bits)
	ShadowSlot<uint32_t, 1> StencilTest;
	ShadowSlot<uint32_t, 4> StencilOp;			// fail, pass, depth fail, compare
	ShadowSlot<uint32_t, 1> StencilCompareMask;
	ShadowSlot<uint32_t, 1> StencilWriteMask;
	ShadowSlot<uint32_t, 1> StencilReference;
	ShadowSlot<uint32_t, 4> BlendConstants;		// float bits
	ShadowSlot<uint64_t, 2> IndexBuffer;		// buffer handle, index type (bound at offset 0)

	void Invalidate(void)
	{
		Viewport.Invalidate();
		Scissor.Invalidate();
		CullMode.Invalidate();
		FrontFace.Invalidate();
		DepthTest.Invalidate();
		DepthWrite.Invalidate();
		DepthCompare.Invalidate();
		DepthBiasEnable.Invalidate();
		DepthBias.Invalidate();
		StencilTest.Invalidate();
		StencilOp.Invalidate();
		StencilCompareMask.Invalidate();
		StencilWriteMask.Invalidate();
		StencilReference.Invalidate();
		BlendConstants.Invalidate();
		IndexBuffer.Invalidate();
	}
};

// Which stencil commands a draw must record. Every pipeline declares the stencil op, compare and write masks and
// reference as dynamic state, and Vulkan requires them set in the command buffer before a draw with such a pipeline
// whether the stencil test is enabled or not (VUID-vkCmdDrawIndexed-None-07848). So the values are tracked (and
// recorded on change) regardless of the enable; with the shadow, a draw with the test off costs nothing extra.
struct StencilRecord
{
	bool Test;
	bool Op;
	bool CompareMask;
	bool WriteMask;
	bool Reference;
};

inline StencilRecord Stencil_Updates(DrawStateShadow &shadow, bool test, const uint32_t (&op)[4], uint32_t compare_mask,
	uint32_t write_mask, uint32_t reference)
{
	StencilRecord record;
	record.Test = shadow.StencilTest.Update({ uint32_t(test) });
	record.Op = shadow.StencilOp.Update(op);
	record.CompareMask = shadow.StencilCompareMask.Update({ compare_mask });
	record.WriteMask = shadow.StencilWriteMask.Update({ write_mask });
	record.Reference = shadow.StencilReference.Update({ reference });
	return record;
}

} // namespace vkrhi
