# Eye adaptation

Status: implemented 2026-12-29 (`vk_eye_adapt.h`, `vk_hdr.cpp`, `hdr_eye_histogram.comp`, `hdr_eye_adapt.comp`, `hdr_tonemap.comp`).

## Goal

The camera adapts like an eye. Stepping from a sunlit exterior into a barracks or refinery, the room first looks dark and opens up over about a second; looking out of a dark room, the doorway is bright and briefly over-exposed. Before this, every view was tone mapped at one fixed exposure per level (the grade's), so interiors stayed as dark as the 2002 lightmaps. Pillar "Camera" of `docs/specs/visual-upgrade.md`.

## Method

- **Where.** In the HDR resolve (`Device::Hdr_Resolve`), after the aerial haze and before the bloom chain, on the world-phase scene colour (the HUD is drawn later at native resolution and is never measured or adapted). Both paths: HDR and the tone map run with and without ray tracing, so non-RT GPUs get exactly the same.
- **Measure.** `hdr_eye_histogram.comp` samples the scene on a grid of one sample per 4x4 pixels, takes Rec. 709 luminance times the grade's exposure and bins its log2 into 64 bins from 2^-8 to 2^2 (a flash brighter than 4 counts as 4). Samples are centre weighted (4 at the screen centre falling to 1 at the edge middles and beyond). Each group counts into shared memory and adds its bins once with image atomics on an R32UI 64x1 image.
- **Average.** `hdr_eye_adapt.comp`, one group of 64, reads and clears the histogram and takes the mean log2 luminance between the 50th and 95th percentile: the darkest half (shadowed corners, the night sky) and the brightest 5 % (muzzle flashes, explosion cores, the sun disc) do not count.
- **Target.** `EV = clamp(key - mean, log2(0.95), log2(range))`, key 2^-1.9 (see "Range and key"). The grade's exposure stays the anchor; adaptation only moves around it.
- **Easing.** `EV += (target - EV) * (1 - exp(-dt / tau))`, tau 1.5 s when the exposure rises (into the dark) and 0.7 s when it falls (into the light). dt is the game time step (`SetEffectTime`, the clock fire, smoke and water use), capped at 0.1 s per frame: it stands still in a pause and follows the capture harness's fixed step. A camera cut (`Camera_Cut` of `vk_rt_exposure.h`, more than 10 m or 60 degrees in one frame, the rule the relight exposure and the temporal upscaler use), a backward or more-than-1 s jump of game time (level change, load) and the first adapted frame take the target at once.
- **Apply.** The state stays on the GPU (1x1 RGBA32F: EV, valid, target, measured mean); `hdr_tonemap.comp` multiplies both the scene and the bloom by 2^EV. No CPU readback: no frame of latency and no hitch.

## Interplay

- **RT relight exposure** (`vk_rt_exposure.h`): runs earlier in the frame and scales relit light so the screen keeps the baked level's log-average brightness. It normalises relit against baked light; it is not adaptation. Eye adaptation works on the final scene colour after it, so the two stay independent. The relight exposure eases 15 % a frame (about 0.1 s at 60 fps) and jumps on a cut; adaptation is about ten times slower, so it follows the settled relight result instead of hunting against it.
- **Bloom.** The bloom is extracted from the unadapted scene (its threshold stays in scene units) and the tone map applies the gain to the bloom as well as to the scene, like a camera gain on all light. A lifted interior therefore does not start blooming on surfaces that did not bloom before; what blooms gets brighter with the room.
- **Filmic grade.** The gain multiplies the exposure in front of the curve, so contrast, saturation, white balance and the black floor apply as before.

## Range and key

- Lower factor 0.95 (fixed): bright views are darkened by at most 5 %, so sunlit exteriors stay as graded and a blast cannot pull the exposure down by more (0.9 took 10 % off every Islands view).
- Upper factor 1.8 (`OPENW3D_EYE_ADAPTATION_RANGE`, 1..4): interiors lift by up to +0.85 EV.
- Night levels (the level's light is the moon's, `RhiWeather::night`, e.g. C&C_Field): upper factor at most 1.2 (+0.26 EV, `OPENW3D_EYE_ADAPTATION_NIGHT_RANGE`, 1..4, capped by the day range), so the night keeps its darkness and only interiors open up a little (user decision 2026-12-29: smaller range at night, not a lower key). `Eye_Max_Factor` in `vk_eye_adapt.h`.
- Key 2^-1.9 (0.27): the luminance (after the grade's exposure) that is left alone. Measured on the capture set with `OPENW3D_EYE_ADAPTATION_LOG=1`; numbers in `docs/BENCHMARK.md` (Eye adaptation).

## Switches

- Option row `EyeAdaptation` / `--eye-adaptation on|off` / `OPENW3D_EYE_ADAPTATION`, default on, RT and non-RT, applies live (read every frame), checkbox "Eye adaptation" on the Enhancements tab, under "Camera and scene" (until 2026-12-30 on the Visual upgrade tab). Needs HDR.
- `OPENW3D_EYE_ADAPTATION_RANGE`: upper factor (strength), default 1.8; 1 keeps only the slight darkening of bright views.
- `OPENW3D_EYE_ADAPTATION_NIGHT_RANGE`: upper factor on night levels, default 1.2; never above the day range.
- `OPENW3D_EYE_ADAPTATION_SPEED`: multiplies both easing speeds, default 1.
- `OPENW3D_EYE_ADAPTATION_LOG=1`: logs gain, target and measured mean every 30 frames to `_vulkan.log`.

## Menus, movies, captures

- Menus and movies: no world camera, so the tone map keeps the fixed exposure, and the next world frame starts at its target.
- Render captures (`--capture-map`): adaptation is on like in play. The harness freezes game time after its settle and then jumps from view to view; while game time stands still a camera that moved takes its target at once (`Eye_Take_Target`), so every view shows its own converged exposure whatever view came before it, and the result is deterministic. The stills go on taking the target on every frame up to the captured one, because the first frame after a jump can be brighter than the settled view. A still camera in a pause in play keeps its exposure.
- Time series: `OPENW3D_CAPTURE_SEQUENCE_VIEW=1` holds the views file's first view during the settle (game time running) and `OPENW3D_CAPTURE_SEQUENCE_SWITCH=<frame>` turns it to the second view at that frame; with `OPENW3D_CAPTURE_SEQUENCE` frames before and after the switch the easing is captured (pick two views that are no camera cut, under 10 m and 60 degrees apart).
