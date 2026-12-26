// Shadow of the dynamic state and binds a draw recorded last (vk_draw_state.h): DrawIndexedPrimitive skips the
// vkCmdSet* and bind commands whose value did not change since the last draw.

#include "vk_draw_state.h"

#include <cstdint>
#include <iostream>

namespace {

int Failures = 0;

void Expect(bool ok, const char *what)
{
	if (!ok) {
		std::cerr << "failed: " << what << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	vkrhi::DrawStateShadow shadow;

	// Nothing is known at first: every command is recorded once.
	const uint32_t viewport[6] = { vkrhi::Float_Bits(0.0f), vkrhi::Float_Bits(960.0f), vkrhi::Float_Bits(1920.0f),
		vkrhi::Float_Bits(-960.0f), vkrhi::Float_Bits(0.0f), vkrhi::Float_Bits(1.0f) };
	Expect(shadow.Viewport.Update(viewport), "first viewport is recorded");
	Expect(shadow.CullMode.Update({ 2u }), "first cull mode is recorded");
	Expect(shadow.IndexBuffer.Update({ 0x1234u, 0u }), "first index buffer is bound");

	// The same value again is skipped.
	Expect(!shadow.Viewport.Update(viewport), "same viewport is skipped");
	Expect(!shadow.CullMode.Update({ 2u }), "same cull mode is skipped");
	Expect(!shadow.IndexBuffer.Update({ 0x1234u, 0u }), "same index buffer is skipped");

	// Any changed component records again, and the new value becomes the shadow.
	uint32_t moved[6];
	for (int i = 0; i < 6; ++i) moved[i] = viewport[i];
	moved[3] = vkrhi::Float_Bits(-480.0f);
	Expect(shadow.Viewport.Update(moved), "changed viewport height is recorded");
	Expect(!shadow.Viewport.Update(moved), "changed viewport is the new shadow");
	Expect(shadow.Viewport.Update(viewport), "old viewport is recorded again");
	Expect(shadow.CullMode.Update({ 0u }), "changed cull mode is recorded");
	Expect(shadow.IndexBuffer.Update({ 0x1234u, 1u }), "changed index type rebinds");
	Expect(shadow.IndexBuffer.Update({ 0x5678u, 1u }), "other ring rebinds");

	// Floats are compared by their bits: -0 and +0 are recorded as different values (harmless), equal floats skip.
	Expect(vkrhi::Float_Bits(1.5f) == vkrhi::Float_Bits(1.5f), "equal float bits");
	Expect(vkrhi::Float_Bits(0.0f) != vkrhi::Float_Bits(-0.0f), "signed zero differs");

	// Another pass recording into the command buffer (or a new command buffer) invalidates everything.
	shadow.Invalidate();
	Expect(shadow.Viewport.Update(viewport), "viewport after invalidate");
	Expect(shadow.CullMode.Update({ 0u }), "cull mode after invalidate");
	Expect(shadow.IndexBuffer.Update({ 0x5678u, 1u }), "index buffer after invalidate");
	Expect(shadow.Scissor.Update({ 0u, 0u, 1920u, 960u }), "scissor after invalidate");
	Expect(shadow.FrontFace.Update({ 0u }), "front face");
	Expect(shadow.DepthTest.Update({ 1u }), "depth test");
	Expect(shadow.DepthWrite.Update({ 1u }), "depth write");
	Expect(shadow.DepthCompare.Update({ 3u }), "depth compare");
	Expect(shadow.DepthBiasEnable.Update({ 0u }), "depth bias enable");
	Expect(shadow.DepthBias.Update({ 0u, 0u, 0u }), "depth bias");
	Expect(shadow.StencilTest.Update({ 0u }), "stencil test");
	Expect(shadow.StencilOp.Update({ 0u, 0u, 0u, 7u }), "stencil op");
	Expect(shadow.StencilCompareMask.Update({ 0xffu }), "stencil compare mask");
	Expect(shadow.StencilWriteMask.Update({ 0xffu }), "stencil write mask");
	Expect(shadow.StencilReference.Update({ 0u }), "stencil reference");
	Expect(shadow.BlendConstants.Update({ 0u, 0u, 0u, 0u }), "blend constants");
	shadow.Invalidate();
	Expect(shadow.Scissor.Update({ 0u, 0u, 1920u, 960u }) && shadow.FrontFace.Update({ 0u }) && shadow.DepthTest.Update({ 1u })
		&& shadow.DepthWrite.Update({ 1u }) && shadow.DepthCompare.Update({ 3u }) && shadow.DepthBiasEnable.Update({ 0u })
		&& shadow.DepthBias.Update({ 0u, 0u, 0u }) && shadow.StencilTest.Update({ 0u }) && shadow.StencilOp.Update({ 0u, 0u, 0u, 7u })
		&& shadow.StencilCompareMask.Update({ 0xffu }) && shadow.StencilWriteMask.Update({ 0xffu })
		&& shadow.StencilReference.Update({ 0u }) && shadow.BlendConstants.Update({ 0u, 0u, 0u, 0u }),
		"invalidate covers every slot");

	// Pipelines declare the stencil op, masks and reference as dynamic state, so they must be recorded in every
	// command buffer before the first draw, even when the stencil test is off (VUID-vkCmdDrawIndexed-None-07848).
	shadow.Invalidate();
	const uint32_t keep_always[4] = { 1u, 1u, 1u, 7u };
	vkrhi::StencilRecord off = vkrhi::Stencil_Updates(shadow, false, keep_always, 0xffu, 0xffu, 0u);
	Expect(off.Test && off.Op && off.CompareMask && off.WriteMask && off.Reference, "stencil state recorded with the test off");
	off = vkrhi::Stencil_Updates(shadow, false, keep_always, 0xffu, 0xffu, 0u);
	Expect(!off.Test && !off.Op && !off.CompareMask && !off.WriteMask && !off.Reference, "unchanged stencil state is skipped");
	const uint32_t incr[4] = { 1u, 3u, 1u, 3u };
	vkrhi::StencilRecord on = vkrhi::Stencil_Updates(shadow, true, incr, 0xffu, 0x0fu, 1u);
	Expect(on.Test && on.Op && !on.CompareMask && on.WriteMask && on.Reference, "only changed stencil state is recorded");
	return Failures == 0 ? 0 : 1;
}
