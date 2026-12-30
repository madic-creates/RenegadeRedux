# Relit World Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Light prelit world geometry with the renderer's own sun, sky, bounce and local lights instead of the baked vertex colours and lightmaps, on RT GPUs by extending the RT relight and on non-RT GPUs with irradiance probes baked on the player's PC, behind one `RelitWorld` toggle with a per-level blend.

**Architecture:** The RT path extends `rt_relight.comp` / `rt_relight_apply.comp` with a Relit world specialization: full-colour ratio with clamps instead of luminance only, absolute exposure times a per-level gain instead of the per-screen normalisation to the bake, and lightmapped prelit draws recorded with their lightmap as the bake. The non-RT path adds a CPU probe bake in the game layer (physics ray casts, background job, cached in the game folder), hands the probes to the RHI, and shades prelit draws in `ffp.frag` from albedo x (sun x shadow map + probe irradiance). Portable logic (blend table, clamps, probe layout, SH, cache format) lives in headers with unit tests.

**Tech Stack:** C++ / Vulkan backend (`Code/ww3d2/rhi/vulkan/`, GLSL), game layer (`Code/Combat/`, `Code/wwphys/`), Commando options (`Code/Commando/`), tests in `tests/ww3d2/` (`w3d_tests`), capture harness (`tools/linux/rrtest.py`, `tests/render/rendiff.py`), Python 3 for region metrics.

**Spec:** `docs/specs/relit-world.md` (builds on `docs/specs/visual-upgrade.md`, `docs/specs/eye-adaptation.md`, `docs/specs/live-graphics-options.md`).

## Global Constraints

- No budget cap (user decision 2026-12-29); every cost is measured and documented in `docs/BENCHMARK.md` (new section "Relit world").
- Visible by eye (user decision 2026-12-25): side-by-sides must show the change clearly. Readability is protected by the toggle and the per-level blend.
- With `RelitWorld` off, the image is bit-identical to the parent build (same exe, captures at run noise). Every task checks this.
- No game data in the repo or the setup. Probe caches live only in the player's game folder (`Data/Cache/relit/`).
- NEVER overwrite or delete the installed `renegade.exe`, `scripts.dll`, `bandtest.dll`, `openw3d.ini` or the player's saves; test builds are `renegade_xwin.exe`. One game at a time (`rrtest` takes the lock).
- Captures depend on the player's INI (memory note): every capture-set run passes its flags explicitly, and `PrelitMode` is passed or recorded per run (Task 1 decides which modes the checks cover).
- Reference settings `REF="--upscaler dlss --render-scale 0.67 --visual-defaults --fov 110"`; non-RT adds `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`. Python runs with `python -I`.
- Labels `visual`: captures, rendiff reports and side-by-sides in `~/renegade-captures/<task-id>/` (`before/`, `after/`, `rendiff/`, `bench/`), path logged in td.
- Commit a WIP state and `td log` after each verified step (`.claude/orchestrator.md`). No attribution lines in commits. Every renderer change gets a dated `docs/RHI_DESIGN.md` section.
- Check disk space on `/` before capture runs (memory note: captures write TGAs to the game folder).

## How a visual task is verified (referenced as "the standard verification")

With `<id>` the task's td id, `<tag>` a short name and `<only>` the entries the task names:

1. Build and deploy: `python -I tools/linux/rrtest.py build && python -I tools/linux/rrtest.py deploy`.
2. Same exe, off vs on: `capture-set <id>_<tag>_off -- $REF --relit-world off` and `capture-set <id>_<tag>_on -- $REF --relit-world on`, RT and (where the task covers it) non-RT, `--only <only>`.
3. `diff-set` of off vs on, and of off against the Task 1 baseline (must be at run noise). Side-by-sides looked at one by one.
4. Region numbers: `python -I tests/render/relit_metrics.py <off-set> <on-set>` (Task 1) and compare against the checks of the spec.
5. Copy everything to `~/renegade-captures/<id>/`, `td log -i <id> "captures: ~/renegade-captures/<id>/"`.

## Review Focus

- Off is untouched: with `RelitWorld` off the relight still uses luminance only and per-screen exposure, `ffp.frag` keeps texture x bake, the shadow-map shares still apply. Test: `RelitWorldTests` "off keeps today's constants" (Task 2) and the off-vs-parent diff in every task.
- No NaN or explosion where the bake is black or near black (floor and ratio clamps): `RelitWorldTests` clamp cases (Task 3) and the `int_*` views by eye.
- Lightmap draws: the lightmap's UV set and texture really are the ones the draw multiplies (multi-texture stage 1, multi-pass second pass); a draw is never divided twice. Test: Task 4 step 1, and the debug view 3 (bake) against the parent's look.
- Probe cache: a stale cache (other level file, other bake version) is never used; an interrupted bake leaves no file the next load would read; the bake never blocks the render thread. Tests: `LightProbeTests` cache cases (Task 7), Task 8 step 5.
- Leaking: probe light does not come through walls into a closed room (validity and normal weighting). Check: Task 9 interior views by eye.

---

### Task 1: Baseline, band sources and region metrics

Find where the named bands and the green wash come from before changing anything, and build the measuring stick every later task uses.

**Files:**
- Create: `tests/render/relit_metrics.py`, `tests/render/relit_regions.json`, `tests/render/test_relit_metrics.py`
- Modify: `Code/ww3d2/rhi/vulkan/vk_raytrace.cpp` (diagnostic `OPENW3D_RELIT_LOG=1`: once per mesh the prelit mode as the draw shows it (stage setup, lightmap stage present, pass count), whether `record.Relight` is set, texture names)
- Modify: `docs/RHI_DESIGN.md` (section "Relit world: where the bake's bands come from (2026-12-29 or the date of the work)")

- [x] **Step 1: Baseline sets.** On the current main build, `capture-set relit_base_rt -- $REF` and `capture-set relit_base_nort -- $REF <non-RT flags>` over the whole visual set. Record the `PrelitMode` the runs used (player INI) in the td log.
- [x] **Step 2: Region file and script (TDD).** Write `tests/render/test_relit_metrics.py` first: a synthetic TGA with known region means gives the expected table; a missing view is reported, not crashed. Then `relit_metrics.py`: reads `relit_regions.json` (per view: named rectangles, kind `band` / `band_ref` / `wall` / `floor` / `light` / `shade` / `sun` / `unit` / `unit_surround`), prints per view the frame mean, region means, band/ref ratio, shade/sun ratio and unit contrast for one or two sets, and the on/off ratios. Regions: the `int_ref_mct` diagonal band and the wall beside it, `int_hon_mct` (wall 30-43 vs 113 per the issue), floor and wall next to the screens and strip lights in `interior`, `interior_more`, `interior_power`, Islands shade/sun regions from the RHI_DESIGN shadow sections (`islands_nod_ref` 1100x140+400+1220 vs 500x140+2000+1000 and the others listed there), unit and surround regions in the `readability_*` views (pick them from the baseline captures). Run `python -I tests/render/test_relit_metrics.py`, expect pass.
- [x] **Step 3: Band sources.** For `int_ref_mct` and `int_hon_mct`, capture with `OPENW3D_RT_RELIGHT_DEBUG=3` (bake), `=1` (new light) and `OPENW3D_RELIT_LOG=1`, once with `PrelitMode=0` and once with `PrelitMode=2` (temporary INI copy per run; restore the player's INI from `openw3d.ini.bench-backup` rules, never edit `openw3d.ini` in place without restoring). Decide per band: vertex colour (visible in debug 3), lightmap stage (log says lightmap, band missing in debug 3), diffuse texture (band visible with relight debug 1 multiplied back, or in the raw texture), or not relit (log says `Relight` false and why).
- [x] **Step 4: Green wash source.** Same for the green tint in `interior` / `interior_power`: bake chroma (debug 3 green) vs texture.
- [x] **Step 5: Document** the findings table (band, mesh, texture, prelit mode, source, which later task removes it) in the RHI_DESIGN section. If a band is texture-painted, say so plainly there and in `td log`: Relit world will not remove it, and the user decides later. Commit.

### Task 2: `RelitWorld` toggle, per-level blend and gain

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_relit_world.h` (portable: `Relit_World_Blend(level_name, env)`, `Relit_World_Gain(level_name, env)`, the per-level table (empty at first, every level 1), the clamp constants of the spec `RELIT_RATIO_MAX` 8, `RELIT_BAKE_FLOOR` 0.04, `RELIT_CHROMA_MAX` 2, `RELIT_EMISSIVE_GAIN` 1 for now)
- Create: `tests/ww3d2/RelitWorldTests.cpp`; Modify: `tests/CMakeLists.txt`
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h` (row `RELIT_WORLD`, `"RelitWorld"`, `"--relit-world"`, `"OPENW3D_RELIT_WORLD"`, default **off** until Task 11), `Code/ww3d2/rhi/rhi_live_options.h` (`REBUILD_RELIGHT_PIPELINES | REBUILD_FLAGS`), `Code/ww3d2/rhi/vulkan/vk_device.h`, `vk_raytrace.cpp` (read the option, pass level name to the blend and gain)
- Modify: `Code/Commando/useroptions.cpp`, `useroptions.h`, `liveoptions.cpp`, `dlgconfigvideotab.cpp`, `renegadedialog.cpp`, `renegadedialog.h` (checkbox "Relit world" on the Visual upgrade tab, through `enhancementcheck.h` like the other rows)
- Test: `tests/ww3d2/EnhancementTableTests.cpp`, `tests/ww3d2/LiveOptionsTests.cpp`

- [x] **Step 1: Tests first.** `RelitWorldTests`: unknown level gives blend 1 and gain 1; `OPENW3D_RELIT_WORLD_BLEND=0.3` gives 0.3 for any level, out-of-range values clamp to 0..1, garbage is ignored; table entries match case-insensitively on the level file name (`C&C_Field.mix` and `c&c_field`); "off keeps today's constants" (the relight constants used with Relit world off equal today's `vk_rt_defaults.h` values). Enhancement table test: the new row's names, default off, live. Run `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release --output-on-failure -R "RelitWorld|EnhancementTable|LiveOptions"`, expect failures.
- [x] **Step 2: Implement** the header, the row, the option plumbing and the dialog checkbox (pattern: the eye adaptation commit `4af09bd1`, the HUD-text fix `2546218e`). Nothing renders differently yet. Run the tests, expect pass. Full gate: `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release --output-on-failure`.
- [x] **Step 3: Live check.** Build, deploy, start a level, toggle the checkbox in Options and confirm in `_vulkan.log` that the relight pipelines are rebuilt and the option state follows; captures off vs on are identical (no effect yet). Commit.

### Task 3: RT relight in Relit world mode (colour, exposure, blend)

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/shaders/rt_relight_apply.comp` (specialization constant `RELIT_WORLD`: per-channel ratio with the floor and clamps, chroma clamp against the texture's own saturation where known, absolute exposure `= gain` instead of `params.w`, final mix with the bake result by `blend`), `rt_relight_finish.glsl` if the roll-off needs the wider range
- Modify: `Code/ww3d2/rhi/vulkan/shaders/rt_relight.comp` (in Relit world the constant ambient-like term is the sky colour only; write the bake with its colour, not luminance; debug views `OPENW3D_RELIT_DEBUG` 1 albedo, 2 new light, 3 bake)
- Modify: `Code/ww3d2/rhi/vulkan/vk_raytrace.cpp` (specialization, push constants for gain and blend, skip the exposure readback in Relit world), `vk_rt_exposure.h` only if the readback skip needs a helper
- Modify: `vk_relit_world.h` (portable `Relit_Ratio(new_rgb, bake_rgb)` and `Relit_Chroma_Clamp` used by the tests; the shader mirrors them, comment says so)
- Test: `tests/ww3d2/RelitWorldTests.cpp`

- [x] **Step 1: Tests first** for `Relit_Ratio` and `Relit_Chroma_Clamp`: black bake gives a finite ratio at the floor; a ratio above 8 clamps; a green bake (0.2, 0.5, 0.2) with white new light gives an albedo whose green bias is removed; the chroma clamp limits a grey texture under a saturated ratio to 2x its saturation; NaN inputs give 1. Expect failures, implement, expect pass.
- [x] **Step 2: Shader change**, both specializations built (Relit world off must compile to today's code path). Build and deploy.
- [x] **Step 3: Off is untouched:** `capture-set <id>_off -- $REF --relit-world off` against the Task 1 baseline, at run noise.
- [x] **Step 4: Standard verification**, `<only>` = interior, interior_more, interior_power, islands, field, snow, readability_*. Look at the debug views on `int_ref_mct` and `interior_power` to see the green wash gone from the bake share. Note which views come out too dark or too bright overall; first-pass per-level gains go into the table with the measurement as the comment. A vertex-colour band from Task 1 must be gone here.
- [x] **Step 5:** RHI_DESIGN section "Relit world: RT colour and absolute exposure", commit.

### Task 4: Lightmapped prelit draws as relight receivers

Skip to the documentation step if Task 1 found no lightmapped prelit draws in any `PrelitMode` the game offers (then log why).

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_raytrace.cpp` (record lightmapped prelit draws: multi-texture with stage 1 modulating a lightmap; multi-pass where a later pass multiplies a lightmap over the base pass; store the lightmap texture and its UV set in the record and `RtMaterial`, flag `RT_MATERIAL_LIGHTMAP`; the multi-pass lightmap pass's pixels must not be divided twice), `rt_common.glsl` (`rt_bake(m, tri, w)`: vertex colour or lightmap texel at the interpolated second UV)
- Modify: `rt_relight.comp` (use `rt_bake` for the bake in Relit world)
- Modify: the RT vertex data upload if the second UV set is not in the BLAS vertex streams today (check `RT_MATERIAL_UV` handling first)
- Test: a portable helper for the draw classification (stage states in, bake source out) in `vk_relit_world.h`, cases in `RelitWorldTests.cpp`

- [x] **Step 1: Tests first** for the classification: texture x diffuse gives vertex bake; stage 1 `MODULATE` of `TEXTURE` and `CURRENT` with a second texture gives lightmap bake with UV index; a self-lit texture gives none; a dynamically lit draw gives none. Expect failures, implement, expect pass.
- [x] **Step 2: Implement** recording and `rt_bake`; build and deploy; `OPENW3D_RELIT_LOG=1` shows the lightmapped meshes as relit.
- [x] **Step 3: Standard verification** with `PrelitMode` set to the lightmap mode(s) Task 1 found, `<only>` = interior, interior_more, interior_power. A lightmap band from Task 1 must be gone (region numbers: band within 15 % of its neighbouring wall). Off vs parent at run noise in both prelit modes.
- [x] **Step 4:** RHI_DESIGN section, commit.

### Task 5: Interior light: level lights, glowing surfaces, doorways

Make rooms take their light from their visible sources at a usable brightness.

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/shaders/rt_relight.comp` (in Relit world, the light pick also draws from the glowing-surface and ceiling-fixture lights of `rt_dynlight` if they are not already in the cell list; bounce ray count by specialization)
- Modify: `vk_raytrace.cpp`, `vk_ceiling_fixture.h` (gain `RELIT_EMISSIVE_GAIN` applied in Relit world only), `vk_rt_defaults.h` (`RT_RELIGHT_SAMPLES_RELIT` if more rays are needed), `vk_relit_world.h`
- Test: `tests/ww3d2/CeilingFixtureTests.cpp` (gain only in Relit world), `RelitWorldTests.cpp`

- [x] **Step 1:** Measure with Task 3/4 on: per interior view, frame mean against Task 1 (80 % floor), contrast near screens and strip lights (`relit_metrics.py`). List the views under the floor and why (no level light nearby, fixture too weak, doorway light only).
- [x] **Step 2: Tests first** for the gain switch; implement; expect pass.
- [x] **Step 3: Tune** `RELIT_EMISSIVE_GAIN`, bounce rays and per-level gain on the interior views until every interior view is at least 80 % of today's mean or listed as intentionally darker (reason in the table comment), and screens and strip lights visibly light their surroundings. Watch noise and temporal lag in a moving capture (`dolly_*` sets or a held-view sequence, `OPENW3D_CAPTURE_SEQUENCE_VIEW=1`); raise rays rather than smear. Record each tried value and its numbers in the td log.
- [x] **Step 4: Standard verification** on interior, interior_more, interior_power, readability_night; RHI_DESIGN section with the chosen constants and why; commit.

### Task 6: RT verification, readability and cost

**Files:**
- Modify: `docs/BENCHMARK.md` (section "Relit world", RT rows), `docs/RHI_DESIGN.md`, `vk_relit_world.h` (per-level blend entries found here)

- [x] **Step 1: Whole visual set**, RT, off vs on (standard verification with all entries). Side-by-sides for the user in `~/renegade-captures/<id>/sidebyside/`.
- [x] **Step 2: Checks of the spec:** bands, interior floor, Islands shade/sun ratios, readability unit contrast at least today's in every `readability_*` view. A failing view: fix in this task if it is a constant, else log a blocker with numbers.
- [x] **Step 3: Levels whose look is the bake** (cutscene sets, M-missions in the set, the M01 intro via `OPENW3D_CAPTURE_CAMPAIGN`): capture, judge, add blend entries with the reason.
- [x] (30 s benches of the regression batches, BENCHMARK.md "Relit world") **Step 4: Cost:** `bench` 60 s at Islands `beach_n`, Field spawn and the worst interior, on and off, reference settings; GPU pass times and frame time on minus off into BENCHMARK.md with date and build hash.
- [x] **Step 5:** Live toggle check in a running level (Options checkbox on and off, the image follows without restart). Commit.

### Task 7: Probe grid layout, SH and cache format (portable)

**Files:**
- Create: `Code/ww3d2/rhi/rhi_light_probes.h` (portable: grid description (origin, 2 m spacing, sparse brick map of 4x4x4 probes, cap 262 144), probe = L1 SH RGB (12 floats, stored as half) + validity, `Sh_Add_Radiance(dir, rgb)`, `Sh_Irradiance(normal)`, trilinear lookup with validity and normal weights, cache header (magic, bake version, level file hash, grid) with read and write that reject mismatches and write via a temp file then rename)
- Modify: `Code/ww3d2/rhi/rhi.h` (`RhiDevice::SetLightProbes(const RhiLightProbes *)`, nullptr = none), `tests/CMakeLists.txt`
- Create: `tests/ww3d2/LightProbeTests.cpp`

- [ ] **Step 1: Tests first:** SH of a uniform sky gives the same irradiance for every normal; a single directional light gives the cosine lobe within 10 %; lookup between two valid probes interpolates, an invalid probe is skipped, a probe behind the surface is down-weighted; cache round trip; a header with another level hash or bake version is rejected; a truncated file is rejected; the cap is enforced. Expect failures.
- [ ] **Step 2: Implement**, expect pass, full gate. Commit.

### Task 8: CPU probe bake at level load

**Files:**
- Create: `Code/Combat/lightprobebake.cpp`, `Code/Combat/lightprobebake.h` (background bake: place probes in cells within 4 m of static geometry (physics scene's static objects' bounds), per probe 64 rays (stratified sphere) through `PhysicsSceneClass::Cast_Ray` on static geometry only; miss = sky colour of the level; hit back face counts towards invalid; hit front face = bounce: hit mesh's average texture x bake colour times the hit's direct light estimate from its bake; level lights: one visibility ray per light within range, W3D fall-off; sun excluded)
- Modify: the level-load path in `Code/Combat/` that already knows the level file (find where `RhiDevice::SetWeather` or the level light list is set up), the game's background job facility (check `vk_background_job.h` and any game-side job queue; the bake must not run on the render thread)
- Modify: `Code/Combat/CMakeLists.txt` or the right target list
- Test: placement and ray-count logic as portable functions in `rhi_light_probes.h` or a small header next to the bake, cases in `LightProbeTests.cpp` (a closed box gives probes inside valid and outside none; a probe in a wall is invalid)

- [x] **Step 1: Tests first** for placement and validity on synthetic geometry (portable ray callback). Expect failures, implement, expect pass.
- [x] **Step 2: Bake in the game:** at level load, read the cache (`Data/Cache/relit/<level>_<hash>.probes`); if missing or stale, start the bake in the background and hand the probes to the device when done (`SetLightProbes`). Log bake time and probe count to the game log file in the game folder (memory note: stderr is lost under Proton).
- [x] **Step 3:** Run on Islands, Field, the snow map and an interior-heavy level; record bake times and probe counts in the td log. If a bake takes over 60 s, reduce rays or add a coarser first pass and record it.
- [ ] **Step 4:** Kill-safety: interrupt the game during a bake (quit to menu, then exit), confirm no partial cache file is read on the next start. (Covered by code and tests, not by an interrupted game run: bakes finish in under 0.6 s, too fast to interrupt by hand; `Reset` cancels and joins at unload and exit, the write is temp file + rename, `LightProbeTests` checks that a lone temp file is never read.)
- [x] **Step 5:** RHI_DESIGN section (bake method, time, cache), commit.

### Task 9: Non-RT shading from probes

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/shaders/ffp.frag`, `ffp_common.glsl` (prelit draws with Relit world on and probes present: albedo recovered as in Task 3 (same clamps, constants mirrored), light = sun x N.L x shadow-map visibility (the shadow maps shade only this term) + probe irradiance at the pixel; blend and gain), `grass.frag` and scatter only if they read the prelit share
- Create: `Code/ww3d2/rhi/vulkan/vk_light_probes.cpp` (upload the probe bricks to a storage buffer / 3D texture, descriptor binding for the ffp pipelines, release on level change)
- Modify: `Code/ww3d2/rhi/vulkan/vk_device.h`, `vk_shadowmap.h` (`Shadow_Prelit_Strength` not applied when Relit world shades the pixel), the ffp pipeline layout, `Code/ww3d2/CMakeLists.txt`
- Test: `tests/ww3d2/ShadowMapTests.cpp` (shares unchanged with Relit world off), `LightProbeTests.cpp`

- [x] **Step 1: Tests first** for the shadow share switch; implement; expect pass.
- [x] **Step 2: Shader and upload**; with Relit world off or no probes, `ffp.frag` takes today's path (captures at run noise against Task 1 non-RT baseline).
- [x] **Step 3: Standard verification**, non-RT, `<only>` = interior, interior_more, interior_power, islands, field, snow, readability_*. Look for light leaks through walls and probe-grid blotches; fix with weighting before tuning brightness.
- [x] **Step 4:** RHI_DESIGN section, commit.

### Task 10: Non-RT verification, readability and cost

**Files:**
- Modify: `docs/BENCHMARK.md` ("Relit world", non-RT rows and bake times), `docs/RHI_DESIGN.md`, `vk_relit_world.h`

- [x] **Step 1:** Whole visual set, non-RT, off vs on, side-by-sides.
- [x] **Step 2:** The spec's checks on non-RT; fix constants or log a blocker with numbers. (Fails: Hourglass power plant floor, night readability; no constant fixes it, issues td-5463f9, td-24bfe5, td-a4e495, td-c52bd1. RHI_DESIGN "Relit world: non-RT verification".)
- [ ] **Step 3:** Cost: bench non-RT at the same places as Task 6, plus the bake time per level. (Bench deferred to the regression batch: no budget, decides no default. Bake times 0.24..0.56 s in RHI_DESIGN.)
- [x] **Step 4:** Live toggle check without RT. Commit.

### Task 11: Defaults and final captures

**Files:**
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h` (default per the spec's rule), `vk_relit_world.h`, `docs/specs/relit-world.md` (status: implemented, with the final constants), `docs/BENCHMARK.md`, `docs/RHI_DESIGN.md`
- Test: `tests/ww3d2/EnhancementTableTests.cpp`

- [x] (2026-12-30: on, after the lightmap fill made RT pass in PrelitMode 2; RHI_DESIGN "Relit world: the default") **Step 1:** Apply the default rule from the spec: on for RT if Task 6 passed every check; on for non-RT only if Task 10 passed with probes. If on for RT but not non-RT, the row's default is on and non-RT falls back to the bake while probes are missing or fail (state which in the spec). Update the table test.
- [x] (with the option on: all still views in PrelitMode 0, the entries the checks need in PrelitMode 2; no motion sequences) **Step 2:** Final whole-set captures, RT and non-RT, default settings (no `--relit-world` flag), against Task 1's baseline: side-by-sides in `~/renegade-captures/<id>/final/` for the user to judge.
- [x] **Step 3:** Full gate, docs, commit.
