#pragma once

// Relit world light probes on non-RT GPUs (docs/specs/relit-world.md decision 4, plan Task 8): the CPU bake at level load.
// On the first game frame of a level with Relit world on and the RT relight not shading the world (RT GPUs trace instead,
// RhiDevice::RelightsWorldByTracing; switching it off live starts the bake then; OPENW3D_PROBE_BAKE=1 bakes either way, =0
// never), Update copies
// the level's static triangles, the level lights and the ambient on the game thread, asks the meshes' textures to load and
// takes their mean colours once they have (at most 240 frames later), then a background job
// reads the cache (Data/Cache/relit/<level>_<hash>.probes) or bakes and writes it (rhi_light_probe_bake.h), and a later Update
// hands the probes to the device (RhiDevice::SetLightProbes). The game thread never waits for the bake; Reset (level unload,
// exit) cancels it and joins the job, and a cancelled bake writes nothing. Log: _relit_probes.log in the game folder.
// With or without Relit world, Update also hands the level's glowing surfaces (static and static anim meshes, the bake's rule)
// to the device once their textures have loaded (RhiDevice::SetLevelGlows): the RT path lights rooms with the lamps near the
// eye whether or not they are drawn in the frame. Reset takes them back.

namespace LightProbeBake
{
	void Update(void);		// every game frame (CombatManager::Think)
	void Reset(void);		// level unload: cancel and join the job, take the probes from the device
}
