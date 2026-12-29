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
** Vulkan backend: the world pass (RhiRenderPhase::WORLD).
**
** The engine brackets the 3D world of a frame with SetRenderPhase(WORLD) ... SetRenderPhase(DEFAULT).
** While the phase is active and the engine renders to the back buffer (with the automatic depth
** buffer), draws and clears go to SceneColor/SceneDepth instead, which have the render resolution
** (Rhi_Get_Render_Scale() x back buffer). Viewports and clear rectangles are scaled to match.
**
**   enter: back buffer -> scene targets (keeps what was drawn/cleared before, e.g. Begin_Render's clear)
**   leave: scene targets -> back buffer (the upscale; DLSS/FSR replace this step later)
**
** Both boundaries avoid full-resolution copies where they would move nothing (measured 0.2 ms per frame
** at 3440x1440 with DLSS): if the back buffer or depth buffer holds only a full clear since its last
** other write, entering clears the scene target to the same value instead of copying. Leaving defers the
** SceneDepth -> depth buffer copy until something outside the world uses that depth (a draw with depth
** test or stencil, a partial depth clear, a copy); a full depth clear first drops it. OPENW3D_VK_BOUNDARY_CLEARS=0
** copies at both boundaries as before.
**
** Render-to-texture passes inside the world phase (other render targets) are not redirected.
*/

#include "vk_boundary.h"
#include "vk_device.h"
#include "vk_dlss.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <vector>

namespace vkrhi {

bool Device::World_Redirect(void) const
{
	return Phase == RhiRenderPhase::WORLD && SceneColor.Image != VK_NULL_HANDLE && RenderTarget == BackBuffer &&
		(DepthStencil == nullptr || DepthStencil == AutoDepth);
}

GpuImage *Device::Color_Target(void)
{
	return World_Redirect() ? &SceneColor : RenderTarget->Get_Gpu_Image();
}

GpuImage *Device::Depth_Target(void)
{
	if (DepthStencil == nullptr) {
		return nullptr;
	}
	if (World_Redirect() && SceneDepth.Image != VK_NULL_HANDLE) {
		return &SceneDepth;
	}
	return DepthStencil->Get_Gpu_Image();
}

void Device::Target_Scale(float &x, float &y) const
{
	x = y = 1.0f;
	if (World_Redirect()) {
		x = float(SceneColor.Width) / float(std::max<UINT>(1, BackBuffer->Desc.Width));
		y = float(SceneColor.Height) / float(std::max<UINT>(1, BackBuffer->Desc.Height));
	}
}

D3DVIEWPORT9 Device::Effective_Viewport(void) const
{
	float sx, sy;
	Target_Scale(sx, sy);
	if (sx == 1.0f && sy == 1.0f) {
		return Viewport;
	}
	D3DVIEWPORT9 v = Viewport;
	const long x0 = std::lround(Viewport.X * sx), y0 = std::lround(Viewport.Y * sy);
	const long x1 = std::lround((Viewport.X + Viewport.Width) * sx), y1 = std::lround((Viewport.Y + Viewport.Height) * sy);
	v.X = DWORD(x0);
	v.Y = DWORD(y0);
	v.Width = DWORD(std::max(1L, x1 - x0));
	v.Height = DWORD(std::max(1L, y1 - y0));
	return v;
}

bool Device::Ensure_Scene_Targets(void)
{
	GpuImage *back = BackBuffer->Get_Gpu_Image();
	if (back == nullptr || back->Image == VK_NULL_HANDLE) {
		return false;
	}
	const float scale = Rhi_Get_Render_Scale();
	unsigned width = std::max(1u, unsigned(std::lround(back->Width * scale)));
	unsigned height = std::max(1u, unsigned(std::lround(back->Height * scale)));
	if (Rhi_Get_Upscaler() == RhiUpscaler::DLSS) {
		Dlss_Render_Size(back->Width, back->Height, scale, width, height);	// DLSS picks its render size
	}
	GpuImage *depth = AutoDepth ? AutoDepth->Get_Gpu_Image() : nullptr;

	// HDR: light above 1 survives in a float image until Hdr_Resolve tone maps it.
	const VkFormat color_format = HdrOn ? VK_FORMAT_R16G16B16A16_SFLOAT : back->Format;
	const bool color_ok = SceneColor.Image != VK_NULL_HANDLE && SceneColor.Width == width && SceneColor.Height == height &&
		SceneColor.Format == color_format;
	const bool depth_ok = depth == nullptr ||
		(SceneDepth.Image != VK_NULL_HANDLE && SceneDepth.Width == width && SceneDepth.Height == height && SceneDepth.Format == depth->Format);
	const bool masks = vkrhi::World_Masks_Wanted(Rhi_Get_Upscaler() != RhiUpscaler::NONE, RtEnabled);
	const bool motion_ok = !masks ||
		(ObjectMotion.Image != VK_NULL_HANDLE && ObjectMotion.Width == width && ObjectMotion.Height == height);
	if (color_ok && depth_ok && motion_ok) {
		return true;
	}
	Destroy_Image_Deferred(SceneColor);
	Destroy_Image_Deferred(SceneDepth);
	Destroy_Image_Deferred(ObjectMotion);
	Destroy_Image_Deferred(Reactive);
	SceneStorage = (RtEnabled || SsaoActive || ContactActive || HeadlightsActive) && color_format == VK_FORMAT_R16G16B16A16_SFLOAT;		// (Rt_In_Place; SSAO, contact shadows and the headlight pass apply in place)
	if (!Create_Image(SceneColor, color_format, width, height, 1,
			(SceneStorage ? VK_IMAGE_USAGE_STORAGE_BIT : 0) | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		return false;
	}
	if (depth && !Create_Image(SceneDepth, depth->Format, width, height, 1,
			VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
			VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		Destroy_Image_Deferred(SceneColor);
		return false;
	}
	if (masks &&
		!Create_Image(ObjectMotion, VK_FORMAT_R16G16B16A16_SFLOAT, width, height, 1,
			VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		Log("Object motion target could not be created%c", 10);
	}
	if (ObjectMotion.Image != VK_NULL_HANDLE &&
		!Create_Image(Reactive, VK_FORMAT_R8G8B8A8_UNORM, width, height, 1,
			VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT)) {
		Destroy_Image_Deferred(ObjectMotion);
		Log("Reactive mask target could not be created%c", 10);
	}
	Log("World pass targets: %ux%u (render scale %.3f of %ux%u)%c", width, height, scale, back->Width, back->Height, 10);
	return true;
}

// Same size and format: exact copy. Otherwise a linear (colour) or nearest (depth) blit; depth
// formats that can't be blitted are cleared to the far plane instead.
void Device::Copy_Image(VkCommandBuffer cmd, GpuImage &src, GpuImage &dst)
{
	Init_Layout(cmd, src);
	Init_Layout(cmd, dst);
	const VkImageAspectFlags aspect = src.Aspect;
	if (src.Width == dst.Width && src.Height == dst.Height && src.Format == dst.Format) {
		VkImageCopy copy = {};
		copy.srcSubresource = { aspect, 0, 0, 1 };
		copy.dstSubresource = { aspect, 0, 0, 1 };
		copy.extent = { src.Width, src.Height, 1 };
		vkCmdCopyImage(cmd, src.Image, VK_IMAGE_LAYOUT_GENERAL, dst.Image, VK_IMAGE_LAYOUT_GENERAL, 1, &copy);
		return;
	}
	const bool is_depth = (aspect & VK_IMAGE_ASPECT_DEPTH_BIT) != 0;
	if (is_depth) {
		VkFormatProperties props;
		vkGetPhysicalDeviceFormatProperties(Ctx->Physical, src.Format, &props);
		const VkFormatFeatureFlags needed = VK_FORMAT_FEATURE_BLIT_SRC_BIT | VK_FORMAT_FEATURE_BLIT_DST_BIT;
		if ((props.optimalTilingFeatures & needed) != needed) {
			VkClearDepthStencilValue value = { 1.0f, 0 };
			VkImageSubresourceRange range = { dst.Aspect, 0, 1, 0, 1 };
			vkCmdClearDepthStencilImage(cmd, dst.Image, VK_IMAGE_LAYOUT_GENERAL, &value, 1, &range);
			return;
		}
	}
	VkImageBlit blit = {};
	blit.srcSubresource = { aspect, 0, 0, 1 };
	blit.srcOffsets[1] = { int32_t(src.Width), int32_t(src.Height), 1 };
	blit.dstSubresource = { aspect, 0, 0, 1 };
	blit.dstOffsets[1] = { int32_t(dst.Width), int32_t(dst.Height), 1 };
	vkCmdBlitImage(cmd, src.Image, VK_IMAGE_LAYOUT_GENERAL, dst.Image, VK_IMAGE_LAYOUT_GENERAL, 1, &blit,
		is_depth ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
}

static bool Boundary_Clears(void)
{
	static const bool on = Boundary_Clears_Enabled(getenv("OPENW3D_VK_BOUNDARY_CLEARS"));
	return on;
}

void Device::Reset_Native_Tracking(void)
{
	BackCleared = DepthCleared = NativeDepthPending = false;
}

void Device::Restore_Native_Depth(void)
{
	if (!NativeDepthPending) {
		return;
	}
	NativeDepthPending = false;
	GpuImage *depth = AutoDepth ? AutoDepth->Get_Gpu_Image() : nullptr;
	if (depth == nullptr || depth->Image == VK_NULL_HANDLE || SceneDepth.Image == VK_NULL_HANDLE) {
		return;
	}
	End_Rendering();
	VkCommandBuffer cmd = Frames[FrameIndex].Main;
	Barrier_All(cmd);
	Copy_Image(cmd, SceneDepth, *depth);
	depth->WrittenByGpu = true;
	Barrier_All(cmd);
}

void Device::Native_Access(const GpuImage *image, bool write)
{
	if (image == nullptr) {
		return;
	}
	if (BackBuffer && image == BackBuffer->Get_Gpu_Image() && write) {
		BackCleared = false;
	}
	if (AutoDepth && image == AutoDepth->Get_Gpu_Image()) {
		Restore_Native_Depth();
		if (write) {
			DepthCleared = false;
		}
	}
}

// Before a Clear outside the world redirect: a full clear of the back buffer or depth buffer is
// remembered (and replaces a pending depth copy); anything partial counts as a write.
void Device::Track_Clear(DWORD count, const D3DRECT *rects, DWORD flags, const VkClearColorValue &color, float z, DWORD stencil)
{
	if (World_Redirect() || RenderTarget == nullptr) {
		return;
	}
	const BoundaryRect viewport = { long(Viewport.X), long(Viewport.Y), long(Viewport.X + Viewport.Width), long(Viewport.Y + Viewport.Height) };
	std::vector<BoundaryRect> clear_rects;
	for (DWORD i = 0; rects != nullptr && i < count; ++i) {
		clear_rects.push_back({ long(rects[i].x1), long(rects[i].y1), long(rects[i].x2), long(rects[i].y2) });
	}
	const auto covers = [&](const GpuImage *image) {
		return Clear_Covers_Image(viewport, clear_rects.size(), clear_rects.data(), image->Width, image->Height);
	};
	GpuImage *target = RenderTarget->Get_Gpu_Image();
	if ((flags & D3DCLEAR_TARGET) && target != nullptr && BackBuffer && target == BackBuffer->Get_Gpu_Image()) {
		BackCleared = covers(target);
		BackClearValue = color;
	}
	GpuImage *depth = DepthStencil ? DepthStencil->Get_Gpu_Image() : nullptr;
	if ((flags & (D3DCLEAR_ZBUFFER | D3DCLEAR_STENCIL)) && depth != nullptr && AutoDepth && depth == AutoDepth->Get_Gpu_Image()) {
		const bool all_aspects = (flags & D3DCLEAR_ZBUFFER) && ((flags & D3DCLEAR_STENCIL) || (depth->Aspect & VK_IMAGE_ASPECT_STENCIL_BIT) == 0);
		if (all_aspects && covers(depth)) {
			NativeDepthPending = false;		// the clear replaces it
			DepthCleared = true;
			DepthClearValue = { z, stencil };
		} else {
			Native_Access(depth, true);
		}
	}
}

void Device::SetRenderPhase(RhiRenderPhase phase)
{
	if (phase == Phase) {
		return;
	}
	Fall_Draw_Spray();
	End_Rendering();
	VkCommandBuffer cmd = Frames[FrameIndex].Main;
	GpuImage *back = BackBuffer->Get_Gpu_Image();
	GpuImage *depth = AutoDepth ? AutoDepth->Get_Gpu_Image() : nullptr;

	if (phase == RhiRenderPhase::WORLD) {
		Restore_Native_Depth();		// last frame's world depth was never used: Ensure_Scene_Targets may replace SceneDepth
		if (!Ensure_Scene_Targets()) {
			return;		// stays in DEFAULT: the world renders natively
		}
		if (Boundary_Clears() && BackCleared) {
			Init_Layout(cmd, SceneColor);
			const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			vkCmdClearColorImage(cmd, SceneColor.Image, VK_IMAGE_LAYOUT_GENERAL, &BackClearValue, 1, &range);
		} else {
			Copy_Image(cmd, *back, SceneColor);
		}
		if (depth && SceneDepth.Image) {
			if (Boundary_Clears() && DepthCleared) {
				Init_Layout(cmd, SceneDepth);
				const VkImageSubresourceRange range = { SceneDepth.Aspect, 0, 1, 0, 1 };
				vkCmdClearDepthStencilImage(cmd, SceneDepth.Image, VK_IMAGE_LAYOUT_GENERAL, &DepthClearValue, 1, &range);
			} else {
				Copy_Image(cmd, *depth, SceneDepth);
			}
		}
		if (ObjectMotion.Image != VK_NULL_HANDLE) {
			// Pixels no world draw covers (sky, clears) have no object motion.
			Init_Layout(cmd, ObjectMotion);
			const VkClearColorValue zero = {};
			const VkImageSubresourceRange range = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			vkCmdClearColorImage(cmd, ObjectMotion.Image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
			ObjectMotion.WrittenByGpu = true;
			Init_Layout(cmd, Reactive);
			vkCmdClearColorImage(cmd, Reactive.Image, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &range);
			Reactive.WrittenByGpu = true;
		}
		Shadow_Init_Layout(cmd);	// the world draws name the shadow map (or its dummy) in GENERAL layout
		Begin_World_Frame();
		Rt_Mark_World(cmd);		// OPENW3D_RT_PROFILE: world raster time
	} else if (SceneColor.Image != VK_NULL_HANDLE) {
		Barrier_All(cmd);
		Shadow_End_World(cmd);	// sun shadow maps without RT: this frame's casters, sampled by the next frame
		Ssao_Pass(cmd);			// screen-space AO without RT AO (in place, before the RT passes and the haze)
		Contact_Pass(cmd);		// screen-space contact shadows without RT sun shadows (in place, reads this frame's shadow map)
		Headlight_Pass(cmd);	// vehicle headlights on screen: surfaces without the RT dynamic light pass, the beam in the air
		Shadow_Fog_Pass(cmd);	// volumetric fog shadowed by the shadow maps, in frames without the RT fog (in place)
		Rt_End_World(cmd);		// acceleration structures for this frame + ray traced passes
		Hdr_Resolve(cmd);		// HDR: bloom + tone map back into 0..1
		if (!Run_Temporal_Upscaler(cmd)) {
			Copy_Image(cmd, Post_Process(cmd, SceneColor, false), *back);	// motion blur, sharpening, lens
		}
		if (depth && SceneDepth.Image) {
			if (Boundary_Clears()) {
				NativeDepthPending = true;
			} else {
				Copy_Image(cmd, SceneDepth, *depth);
			}
			DepthCleared = false;
		}
		back->WrittenByGpu = true;
		BackCleared = false;
	}
	Barrier_All(cmd);
	Phase = phase;
}

} // namespace vkrhi
