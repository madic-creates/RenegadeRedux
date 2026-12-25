// World-phase boundaries (vk_boundary.h): when a clear covers the whole image, when a draw uses depth, the switch.

#include "vk_boundary.h"

#include <iostream>

namespace {

int Failures = 0;

void Check(bool got, bool expected, const char *what)
{
	if (got != expected) {
		std::cerr << what << ": got " << got << ", expected " << expected << "\n";
		++Failures;
	}
}

} // namespace

int main()
{
	using vkrhi::BoundaryRect;
	using vkrhi::Clear_Covers_Image;
	using vkrhi::Draw_Uses_Depth;
	using vkrhi::Boundary_Clears_Enabled;

	const BoundaryRect full_view = { 0, 0, 3440, 1440 };

	// Without rects the clear covers the viewport: whole image only if the viewport is.
	Check(Clear_Covers_Image(full_view, 0, nullptr, 3440, 1440), true, "full viewport, no rects");
	Check(Clear_Covers_Image({ 0, 0, 3440, 1000 }, 0, nullptr, 3440, 1440), false, "short viewport");
	Check(Clear_Covers_Image({ 10, 0, 3440, 1440 }, 0, nullptr, 3440, 1440), false, "offset viewport");
	Check(Clear_Covers_Image({ 0, 0, 4000, 2000 }, 0, nullptr, 3440, 1440), true, "viewport larger than the image");

	// Rects (x1, y1, x2, y2): one of them has to cover the whole image.
	const BoundaryRect whole[] = { { 0, 0, 3440, 1440 } };
	const BoundaryRect half[] = { { 0, 0, 1720, 1440 }, { 1720, 0, 3440, 1440 } };
	const BoundaryRect some[] = { { 100, 100, 200, 200 }, { -5, -5, 4000, 1500 } };
	Check(Clear_Covers_Image(full_view, 1, whole, 3440, 1440), true, "one whole rect");
	Check(Clear_Covers_Image(full_view, 2, half, 3440, 1440), false, "two halves (counted as partial)");
	Check(Clear_Covers_Image(full_view, 2, some, 3440, 1440), true, "one rect beyond the image");
	Check(Clear_Covers_Image({ 0, 0, 3440, 1000 }, 1, whole, 3440, 1440), false, "whole rect, short viewport");

	// Depth matters if the draw tests against it, writes it or uses stencil.
	const unsigned ALWAYS = 8, LESSEQUAL = 4;	// D3DCMP_ALWAYS, D3DCMP_LESSEQUAL
	Check(Draw_Uses_Depth(true, LESSEQUAL, true, false), true, "3D draw");
	Check(Draw_Uses_Depth(true, LESSEQUAL, false, false), true, "depth test only");
	Check(Draw_Uses_Depth(true, ALWAYS, true, false), true, "always, with writes");
	Check(Draw_Uses_Depth(true, ALWAYS, false, false), false, "2D draw: always, no writes");
	Check(Draw_Uses_Depth(false, LESSEQUAL, true, false), false, "depth off");
	Check(Draw_Uses_Depth(false, ALWAYS, false, true), true, "stencil");

	// On unless OPENW3D_VK_BOUNDARY_CLEARS starts with 0.
	Check(Boundary_Clears_Enabled(nullptr), true, "unset");
	Check(Boundary_Clears_Enabled(""), true, "empty");
	Check(Boundary_Clears_Enabled("1"), true, "1");
	Check(Boundary_Clears_Enabled("0"), false, "0");
	return Failures == 0 ? 0 : 1;
}
