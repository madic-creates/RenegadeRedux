// Depth of field and motion blur (vk_post.h): when depth of field runs (scope, cutscene, never in play unless forced),
// its blur shape per mode, and the per-object motion blur decisions and reconstruction weights of post_mblur.comp.

#include "vk_post.h"

#include <cmath>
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

bool Near(float a, float b, float eps = 1e-4f)
{
	return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
	using namespace vkrhi;

	// The game's camera state -> view mode: the scope wins over a cutscene.
	Check(Rhi_View_Mode_For(false, false) == RhiViewMode::PLAY, "play");
	Check(Rhi_View_Mode_For(true, false) == RhiViewMode::SCOPED, "scoped");
	Check(Rhi_View_Mode_For(false, true) == RhiViewMode::CINEMATIC, "cinematic");
	Check(Rhi_View_Mode_For(true, true) == RhiViewMode::SCOPED, "scripted scope in a cutscene");

	// Depth of field runs through a scope and in cutscenes, never in plain play.
	const DofContextOverride none = Dof_Parse_Context(nullptr);
	Check(Dof_Mode_For(RhiViewMode::PLAY, none) == DofMode::OFF, "no depth of field in play");
	Check(Dof_Mode_For(RhiViewMode::SCOPED, none) == DofMode::SCOPED, "scope");
	Check(Dof_Mode_For(RhiViewMode::CINEMATIC, none) == DofMode::CINEMATIC, "cutscene");
	Check(Dof_Mode_For(RhiViewMode::PLAY, Dof_Parse_Context("")) == DofMode::OFF, "empty override follows the game");
	Check(Dof_Mode_For(RhiViewMode::SCOPED, Dof_Parse_Context("bogus")) == DofMode::SCOPED, "unknown override follows the game");
	// OPENW3D_DOF_CONTEXT forces a mode (captures) or keeps the far blur in play.
	Check(Dof_Mode_For(RhiViewMode::PLAY, Dof_Parse_Context("scoped")) == DofMode::SCOPED, "forced scope");
	Check(Dof_Mode_For(RhiViewMode::PLAY, Dof_Parse_Context("cinematic")) == DofMode::CINEMATIC, "forced cutscene");
	Check(Dof_Mode_For(RhiViewMode::SCOPED, Dof_Parse_Context("play")) == DofMode::OFF, "forced play");
	Check(Dof_Mode_For(RhiViewMode::PLAY, Dof_Parse_Context("always")) == DofMode::FAR_ONLY, "always: far blur in play");
	Check(Dof_Mode_For(RhiViewMode::SCOPED, Dof_Parse_Context("always")) == DofMode::SCOPED, "always keeps the scope look");

	// Autofocus: the weapon is skipped in play only; a wall right in front of the scope is a target.
	Check(Near(Dof_Focus_Min_Distance(DofMode::FAR_ONLY), 1.5f), "play focus skips the weapon");
	Check(Dof_Focus_Min_Distance(DofMode::SCOPED) < 0.1f && Dof_Focus_Min_Distance(DofMode::CINEMATIC) < 0.1f, "scope focuses close");

	// Blur shapes. Play (always): behind the focus only, weapon sharp, the old numbers.
	const float max_px = 1080.0f * Dof_Shape(DofMode::FAR_ONLY).radius;
	Check(Near(max_px, 8.64f), "far-only radius ~8.6 px at 1080p");
	Check(Dof_Blur_Radius(DofMode::FAR_ONLY, 1.0f, 20.0f, max_px, 1.0f) == 0.0f, "weapon sharp");
	Check(Dof_Blur_Radius(DofMode::FAR_ONLY, 5.0f, 20.0f, max_px, 1.0f) == 0.0f, "in front never blurs in play");
	Check(Dof_Blur_Radius(DofMode::FAR_ONLY, 25.0f, 20.0f, max_px, 1.0f) == 0.0f, "just behind the focus sharp");
	Check(Near(Dof_Blur_Radius(DofMode::FAR_ONLY, 500.0f, 20.0f, max_px, 1.0f), max_px), "far away full");

	// Scope: a tight band. At 100 m focus: sharp 75..111 m, full blur in front at 35 m and behind at 166 m.
	const float scope_px = 1080.0f * Dof_Shape(DofMode::SCOPED).radius;
	Check(scope_px > max_px, "scope blurs more than the play look");
	Check(Dof_Blur_Radius(DofMode::SCOPED, 100.0f, 100.0f, scope_px, 1.0f) == 0.0f, "focus sharp");
	Check(Dof_Blur_Radius(DofMode::SCOPED, 80.0f, 100.0f, scope_px, 1.0f) == 0.0f, "inside the band sharp");
	Check(Near(Dof_Blur_Radius(DofMode::SCOPED, 30.0f, 100.0f, scope_px, 1.0f), scope_px), "in front full");
	Check(Near(Dof_Blur_Radius(DofMode::SCOPED, 1.0f, 100.0f, scope_px, 1.0f), scope_px), "no weapon in the scope: near blurs");
	Check(Near(Dof_Blur_Radius(DofMode::SCOPED, 170.0f, 100.0f, scope_px, 1.0f), scope_px), "behind full");
	const float mid = Dof_Blur_Radius(DofMode::SCOPED, 55.0f, 100.0f, scope_px, 1.0f);
	Check(mid > 0.0f && mid < scope_px, "ramp in front");
	Check(Near(Dof_Blur_Radius(DofMode::SCOPED, 30.0f, 100.0f, scope_px, 2.0f), 2.0f * scope_px), "strength scales");

	// Cutscene: wider band than the scope, both sides blur.
	const float cine_px = 1080.0f * Dof_Shape(DofMode::CINEMATIC).radius;
	Check(Dof_Blur_Radius(DofMode::CINEMATIC, 8.0f, 10.0f, cine_px, 1.0f) == 0.0f, "cutscene focus band");
	Check(Dof_Blur_Radius(DofMode::CINEMATIC, 2.0f, 10.0f, cine_px, 1.0f) > 0.0f, "cutscene near blur");
	Check(Near(Dof_Blur_Radius(DofMode::CINEMATIC, 100.0f, 10.0f, cine_px, 1.0f), cine_px), "cutscene far blur");

	// Motion blur: per object. Camera share default 0, env clamps to 0..1.
	Check(Mblur_Camera_Share(nullptr) == 0.0f, "camera share default 0");
	Check(Near(Mblur_Camera_Share("0.3"), 0.3f) && Mblur_Camera_Share("5") == 1.0f && Mblur_Camera_Share("-1") == 0.0f, "share clamped");

	// Still world, camera turning: no blur at share 0, scaled at a share.
	const PostVec2 turn = { 30.0f, 0.0f };
	PostVec2 v = Mblur_Pixel_Motion(turn, turn, 0.0f);
	Check(v.x == 0.0f && v.y == 0.0f, "still world does not smear on a turn");
	v = Mblur_Pixel_Motion({ 30.5f, 0.4f }, turn, 0.5f);
	Check(Near(v.x, 15.0f) && Near(v.y, 0.0f), "camera share; sub-threshold difference is the still world");
	// A moving object: its full screen motion. Tracked by the camera (still on screen): stays sharp.
	v = Mblur_Pixel_Motion({ 0.0f, 12.0f }, { 0.0f, 0.0f }, 0.0f);
	Check(Near(v.y, 12.0f), "moving object blurs by its own motion");
	v = Mblur_Pixel_Motion({ 0.0f, 0.0f }, turn, 0.0f);
	Check(v.x == 0.0f && v.y == 0.0f, "object the camera follows stays sharp");

	// Exposure: 1/60 s shutter, half a frame at 30 fps and below, up to 3 frames.
	Check(Near(Mblur_Exposure(1.0 / 30.0), 0.5f) && Near(Mblur_Exposure(0.5), 0.5f), "half a frame at 30 fps and slower");
	Check(Near(Mblur_Exposure(1.0 / 60.0), 1.0f) && Near(Mblur_Exposure(1.0 / 144.0), 2.4f), "1/60 s shutter");
	Check(Near(Mblur_Exposure(1.0 / 1000.0), 3.0f) && Near(Mblur_Exposure(0.0), 0.5f), "capped; no time yet");

	// Reconstruction weights.
	Check(Near(Mblur_Cone(0.0f, 10.0f), 1.0f) && Near(Mblur_Cone(5.0f, 10.0f), 0.5f) && Mblur_Cone(12.0f, 10.0f) == 0.0f, "cone");
	Check(Near(Mblur_Cylinder(5.0f, 10.0f), 1.0f) && Mblur_Cylinder(11.0f, 10.0f) == 0.0f, "cylinder");
	Check(Mblur_Cylinder(3.0f, 0.0f) == 0.0f, "a still pixel has no cylinder");
	// A moving object in front smears onto the still background next to it.
	const float onto_background = Mblur_Sample_Weight(4.0f, 50.0f, 0.0f, 20.0f, 10.0f);
	Check(Near(onto_background, 0.6f), "object in front reaches the background pixel");
	// The background behind does not smear onto a still object in front of it.
	Check(Mblur_Sample_Weight(4.0f, 20.0f, 0.0f, 50.0f, 10.0f) == 0.0f, "background stays behind a still object");
	// Inside one moving object: full weight.
	Check(Mblur_Sample_Weight(4.0f, 20.0f, 10.0f, 20.0f, 10.0f) > 2.0f, "moving object blurs with itself");

	if (Failures != 0) {
		std::cerr << Failures << " failure(s)\n";
		return 1;
	}
	std::cout << "post effects tests passed\n";
	return 0;
}
