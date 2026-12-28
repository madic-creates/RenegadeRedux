#pragma once

// What the world camera is doing this frame, for the post effects that depend on it (depth of field, vk_post.h): the
// game sets it every frame (CombatManager, from the camera), the renderer reads it. Portable, no Vulkan.
enum class RhiViewMode {
	PLAY,		// normal play: first or third person, in a vehicle
	SCOPED,		// looking through a sniper scope (also the scope of a scripted cinematic)
	CINEMATIC,	// an in-engine cutscene: the camera rides a scripted host model
};

void Rhi_Set_View_Mode(RhiViewMode mode);
RhiViewMode Rhi_Get_View_Mode(void);

// The mode for the camera state the game has: the scope wins over the cutscene (a scripted cinematic can look
// through the scope).
inline RhiViewMode Rhi_View_Mode_For(bool scoped, bool cinematic)
{
	return scoped ? RhiViewMode::SCOPED : cinematic ? RhiViewMode::CINEMATIC : RhiViewMode::PLAY;
}
