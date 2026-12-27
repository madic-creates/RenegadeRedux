# Visual Upgrade, Phase 3: Geometry Detail Feasibility Audit Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Find out, with captures and measured costs, which of the four geometry candidates of the spec (tessellation with displacement, offline subdivision on the player's PC, procedural scatter geometry, longer LOD distances) can add visible geometric detail within 2 ms of GPU time and 0.2 ms of CPU time on Islands, and end with a prioritized proposal list the user approves before any improvement issue is created.

**Architecture:** Phase 3 starts like phase 1: geometry close-up entries go into the fixed visual test set (`tests/render/visual_set/`), and a geometry baseline (captures and benches with CPU in draws) is recorded. Then each candidate gets a feasibility probe: the smallest piece of working code that shows the effect in the real game and can be measured. Renderer probes live behind environment variables that default to off (no `RhiEnhancement`, no INI key, no menu entry until the user approves them), so the shipped look does not change in this phase. The offline subdivision probe is a standalone Python script in `tools/geometry/` that follows the W3D chunk code of `setup/hd/hd_monitor.py`; it does not become part of `make_hd.py` in this phase. One real fix is included: device creation must not require GPU tessellation (spec, decision 4). Everything ends in `docs/geometry-audit.md`.

**Tech Stack:** C++ / Vulkan backend (`Code/ww3d2/rhi/vulkan/`, GLSL in `shaders/`), Python 3 (`rrtest.py`, the probe script, `unittest`, numpy as in `setup/hd/`), the capture harness under Proton, Markdown docs.

**Spec:** `docs/specs/visual-geometry.md` (builds on `docs/specs/visual-upgrade.md`)

## Global Constraints

- Budgets (spec, decisions 1 and 2): geometry detail together at most 2 ms of GPU time per frame on the reference machine (RTX 5060 Ti, 3440x1440, `--upscaler dlss --render-scale 0.67`), separate from the 3 ms of phases 1 and 2; at most 0.2 ms of added CPU time per frame on Islands (`CPU in draws` plus any per-frame CPU work such as culling or planting), longer LOD distances included. Islands is CPU-bound (`docs/BENCHMARK.md`: about 1.8 ms CPU in draw calls at `islands_beach_n`), so its frame time alone does not show GPU cost: judge GPU cost by pass times and the Field rows.
- No game data in the repo or the setup. Captures, generated meshes and height maps live outside git (`~/renegade-captures/td-f9ded7/`, `build/rrtest/`, the player's game folder). Anything derived from original meshes is generated at run time or on the player's PC.
- Collision and hit boxes stay unchanged (multiplayer compatibility): no probe changes what physics, collision or hit tests see. A mesh that is also a collision mesh is never replaced by a subdivided one.
- RT (spec, decision 3): RT shadows, AO and GI may trace the undisplaced geometry if no visible errors result (light leaking, floating or detached shadows, self-shadowing acne). Every displacement capture is checked for these with RT on; errors are documented with captures and a proposed fix (bias, limited height, BLAS displacement for specific cases).
- Hardware floor (spec, decision 4): GPU tessellation is not required. Without it the game keeps today's look, without errors. Tessellation-only features are allowed if switchable with the current look as fallback.
- Offline subdivision (spec, decision 5): opt-in, at most a few minutes of generation and about 1 GB of disk on the player's PC. If a later issue moves it into `setup/hd/`, the `setup/hd/` rules apply (bump `hd/hd_version.txt` when the output changes); this phase does not touch `setup/hd/` output.
- Judging (spec, decision 6, and `docs/specs/visual-upgrade.md` sections 2 and 4): fixed test maps, before/after captures with `capture-set` / `diff-set`, plus geometry close-ups (rock faces, building edges and corners, vehicles). The audit ends with a list for the user (`needs-human`); each approved item becomes its own issue.
- Visible by eye (user decision 2026-12-25, `.claude/orchestrator.md`): a probe that only shows in the diff numbers but not in the side-by-sides counts as "no visible gain" in the audit.
- Captures and rendiff reports of every task go to `~/renegade-captures/td-f9ded7/<step>/` (the epic's folder; each task logs its subfolder with `td log -i <task-id> "captures: ..."`).
- Non-RT stand-in: `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`. Reference settings for all captures and benches: `--upscaler dlss --render-scale 0.67 --visual-defaults`.
- Python test runs use `python -I`. Probe env variables are read once (`vk_env_once.h` style), documented in `docs/RHI_DESIGN.md` under an "experimental, phase 3 probe" note.

## Review Focus

- Tessellation optional: a device without `tessellationShader` (simulated by `OPENW3D_NO_TESSELLATION=1`) must create, render the full visual set without validation errors, mark Smooth silhouettes as failed (`failed_enhancement`) and never bind a tessellation pipeline. Test: `TessellationSupportTests` (Task 3) plus the capture-set run in Task 3, step 5.
- Displacement probe and cracks: displaced rock must not open cracks at triangle edges, UV seams or where rock meets soil blended over it (`Rock_Draw` soil edge). The displacement must be a function of world position (the rock relief is sampled by world place, `vk_rocks.cpp`), not of UVs. Check: close-up captures of `geo_islands` / `geo_field` rock views in Task 4, step 4.
- Displacement probe and RT: shadows and AO on displaced rock with RT on (spec, decision 3). Check: Task 4, step 5.
- Subdivision probe and collision: a mesh with any collision flag in its W3D header (`W3D_MESH_FLAG_COLLISION_TYPE_*`) is left untouched; skinned meshes and meshes with hierarchy bindings keep their bone and pivot data. Tests: `test_collision_mesh_left_untouched`, `test_hard_edges_kept` (Task 5).
- Subdivision probe and the game folder: generated loose `.w3d` files are staged into the game folder only for the capture run and removed afterwards, also on error (as `stage_views_file` does), so the player's install is never left changed. Test: `test_staged_meshes_removed_after_failed_run` (Task 5).
- Scatter probe and CPU: planting is spread over frames within a budget (as `vk_grass_budget.h`), at most one or two draws per frame for all scatter, and the per-frame CPU cost on Islands is measured, not estimated. Check: Task 6, step 5.
- LOD probe: raising the LOD budgets changes `CPU in draws` on Islands; the measured delta is reported against the 0.2 ms limit, not hidden behind fence wait. Check: Task 7, step 3.
- Defaults unchanged: with no probe env variable set, `capture-set` of the full set is identical to the baseline within the noise pair. Check: Task 8, step 1.

---

### Task 1: Geometry close-up entries in the visual test set

**Files:**
- Create: `tests/render/visual_set/geo_islands.views`, `geo_field.views`, `geo_snow.views`, `geo_vehicles.views`
- Modify: `tests/render/visual_set/visual_set.json` (four new entries)
- Modify: `tests/linux/test_rrtest.py` (`test_load_visual_set_checked_in_manifest`: key list)
- Modify: `docs/BENCHMARK.md` (section "Visual test set": four new table rows)

**Interfaces:**
- Produces manifest entries (keys fixed, appended after `waterfall`):
  - `geo_islands` (`C&C_Islands.mix`): 6 to 10 views: cliff rock face close (2 to 4 m), cliff silhouette against the sky, rock where soil or grass meets it, GDI and Nod building corners and wall edges close, the base of a building wall where it meets the ground (where debris would lie), a pipe or round prop if the map has one.
  - `geo_field` (`C&C_Field.mix`): rock face close, terrain bumps at grazing angle, refinery pipes and round tanks, weapons factory and AGT corners, Obelisk silhouette, a wall foot.
  - `geo_snow` (`C&C_Glacier_Flying.mix`): ice cave wall close, overhang edge silhouette, ice rock at grazing angle.
  - `geo_vehicles` (`C&C_Field.mix`, `env` `OPENW3D_CAPTURE_MODELS` with four or five vehicle models, e.g. GDI Humvee, Medium Tank, Mammoth Tank, Nod Buggy, APC, and `OPENW3D_CAPTURE_MODELS_AT` on open ground): close views of wheels, turrets, barrels and hull curves, one view of the row from 15 to 20 m. Model names come from `OPENW3D_CAPTURE_MODELS` with an unknown name (the harness lists the known ones in `capture.txt`) or from the existing `OPENW3D_CAPTURE_OBJECTS` runs. If models placed with `OPENW3D_CAPTURE_MODELS` do not work together with a views file, use `OPENW3D_CAPTURE_VEHICLE` per entry view or fix the harness in `Code/Commando/rendercapture.cpp` so they do, and say so in the entry `note`.

- [ ] **Step 1: Update the failing test.** In `test_load_visual_set_checked_in_manifest` change the expected keys to `["islands", "field", "snow", "interior", "effects", "firing", "rain", "waterfall", "geo_islands", "geo_field", "geo_snow", "geo_vehicles"]`.

- [ ] **Step 2: Run it to verify it fails**

Run: `python -I tests/linux/test_rrtest.py VisualSetTests.test_load_visual_set_checked_in_manifest -v`
Expected: FAIL (key list differs).

- [ ] **Step 3: Find coordinates.** Plain captures and `OPENW3D_CAPTURE_FIND=e` on each map; reuse eyes from the existing views files where they fit (`islands.views` has `islands_cliff_rock`). Write the four views files (`name eye_x eye_y eye_z target_x target_y target_z`, `#` comments saying what each view shows) and the manifest entries with a `note` each.

- [ ] **Step 4: Run the tests to verify they pass**

Run: `python -I tests/linux/test_rrtest.py -v`
Expected: all PASS.

- [ ] **Step 5: Capture the new entries and look at every view**

Run: `python -I tools/linux/rrtest.py build && python -I tools/linux/rrtest.py deploy && python -I tools/linux/rrtest.py capture-set td-f9ded7_geocheck --only geo_islands --only geo_field --only geo_snow --only geo_vehicles -- --upscaler dlss --render-scale 0.67 --visual-defaults`
Expected: exit 0, `set.json` all OK. Every view shows what its name says, filled with the subject (rock fills most of a rock close-up, a corner is in the middle of a corner view, vehicles are whole and lit). Fix coordinates until true.

- [ ] **Step 6: Document and commit.** Four rows in the test-set table of `docs/BENCHMARK.md`.

```bash
git add tests/render/visual_set tests/linux/test_rrtest.py docs/BENCHMARK.md
git commit -m "Visual set: geometry close-ups of rock, building edges and vehicles"
```

### Task 2: Geometry baseline: captures, frame cost and triangle counts

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_draw_perf.h` / `vk_profile.cpp` (triangles per frame in the perf log, if not already there)
- Modify: `tools/linux/rrtest.py` (`triangles/frame` in the bench summary next to `draws/frame`, near line 258 and 424)
- Modify: `tests/linux/test_rrtest.py` (summary parsing test for the new field)
- Modify: `docs/BENCHMARK.md` (new section "Geometry baseline (<date>)")
- Outside git: `~/renegade-captures/td-f9ded7/baseline/{rt,nort,noise}/`

**Interfaces:**
- Produces: sets `geo_base_rt`, `geo_base_rt_noise`, `geo_base_nort` (all twelve entries, so later probes can show that non-geometry views stay unchanged), and four benches `geo_base_<islands|field>_<rt|nort>` with `draws/frame`, `triangles/frame`, `CPU in draws ms`, fence wait and world raster time. Every later task compares against these.

- [ ] **Step 1: Triangles per frame.** If the perf log has no triangle count, add one: sum of index counts / 3 of world-pass draws per frame (tessellated draws counted by their input triangles, plus a separate count of tessellated draws), written with the existing draw counters. Write a failing test in `test_rrtest.py` for the summary field (`triangles_per_frame` from a sample log line), run it (FAIL), implement in `rrtest.py`, run it (PASS). Native unit test for the counter helper if it is a pure function (`tests/ww3d2/DrawPerfTests.cpp`).

- [ ] **Step 2: Capture the three sets**

Run: `python -I tools/linux/rrtest.py capture-set geo_base_rt -- --upscaler dlss --render-scale 0.67 --visual-defaults`, the same as `geo_base_rt_noise`, and `geo_base_nort` with the non-RT flags added.
Expected: exit 0 each; `diff-set geo_base_rt geo_base_rt_noise` shows only noise.

- [ ] **Step 3: Bench**: Islands with `--views tests/render/visual_set/islands.views` (camera at `islands_beach_n`) and Field at the spawn, 60 s each, reference settings, RT on and off: `python -I tools/linux/rrtest.py bench geo_base_<islands|field>_<rt|nort> --map "<map>" [--views ...] -- --upscaler dlss --render-scale 0.67 --visual-defaults [non-RT flags]`.
Expected: exit 0, no focus loss, four `summary.json`.

- [ ] **Step 4: Copy and log** the sets, the noise diff and the bench summaries to `~/renegade-captures/td-f9ded7/baseline/`; `td log -i <task-id> "captures: ~/renegade-captures/td-f9ded7/baseline/"`.

- [ ] **Step 5: Write the baseline section** in `docs/BENCHMARK.md`: date, git hash, settings, the four bench rows, noise maxima, and the lines "Geometry budget: GPU pass times of these rows plus at most 2 ms; CPU on Islands: `CPU in draws` of row Islands/RT plus at most 0.2 ms."

- [ ] **Step 6: Commit**

```bash
git add Code/ww3d2/rhi/vulkan tools/linux/rrtest.py tests docs/BENCHMARK.md
git commit -m "Benchmark: geometry baseline with triangles per frame"
```

### Task 3: GPU tessellation optional at device creation

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_tessellation.h` (pure helper)
- Modify: `Code/ww3d2/rhi/vulkan/vk_device.cpp` (line ~472, `features.features.tessellationShader = VK_TRUE`)
- Modify: the Smooth silhouettes pipeline selection (`ffp_pn.tesc` / `ffp_pn.tese` users in `vk_draw.cpp` / `vk_options.cpp`)
- Create: `tests/ww3d2/TessellationSupportTests.cpp`; Modify: `tests/CMakeLists.txt` (`w3d_add_test`, like `GrassBudgetTests`)
- Modify: `docs/RHI_DESIGN.md` (Smooth silhouettes section: hardware note)

**Interfaces:**
- Produces: `bool Tessellation_Usable(bool device_supports, bool env_disabled)` in `vk_tessellation.h`; `Device` keeps the result (`TessellationOn`). When false: `tessellationShader` is not requested, `failed_enhancement[SMOOTH_SILHOUETTES]` is set, no PN pipeline is built or bound, and later tessellation probes (Task 4) fall back to their untessellated draw. `OPENW3D_NO_TESSELLATION=1` simulates a device without it.

- [ ] **Step 1: Write the failing tests**: `TessellationSupportTests`: supported and not disabled => true; unsupported => false; supported but `env_disabled` => false.
- [ ] **Step 2: Run them to verify they fail**: `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release -R Tessellation --output-on-failure`; expected: build error / FAIL.
- [ ] **Step 3: Implement** the helper, query `VkPhysicalDeviceFeatures::tessellationShader`, request it only when usable, mark the enhancement failed otherwise, and guard every PN pipeline path. The menu shows Smooth silhouettes as unavailable the way other failed enhancements are shown.
- [ ] **Step 4: Run the tests to verify they pass** (same command); expected: PASS.
- [ ] **Step 5: Real run without tessellation**: `capture-set td-f9ded7_notess --env OPENW3D_NO_TESSELLATION=1 -- --upscaler dlss --render-scale 0.67 --visual-defaults --smooth-silhouettes on` with `OPENW3D_VALIDATION=1` (or the project's validation switch, see `docs/BENCHMARK.md`); expected: exit 0, no validation errors, `diff-set geo_base_rt td-f9ded7_notess` shows only the missing PN rounding on vehicles and soldiers (Smooth silhouettes is off by default, so with it off the sets match). Copy to `~/renegade-captures/td-f9ded7/notess/` and log.
- [ ] **Step 6: Commit**

```bash
git add Code/ww3d2/rhi/vulkan tests docs/RHI_DESIGN.md
git commit -m "Vulkan: GPU tessellation optional, Smooth silhouettes unavailable without it"
```

### Task 4: Probe 1: tessellation with displacement for rock, terrain and walls

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/shaders/ffp_disp.tesc`, `ffp_disp.tese` (or variants of the PN shaders with a `DISPLACE` define)
- Modify: `Code/ww3d2/rhi/vulkan/vk_rocks.cpp`, `vk_rockmap.cpp` (expose the relief heights to the evaluation shader), `vk_draw.cpp` (pipeline choice for displaced draws), `vk_options.cpp` (probe env read)
- Modify: `docs/RHI_DESIGN.md` (new section "Geometry probe: displaced rock (experimental, 2026-12-..)")
- Modify: `docs/BENCHMARK.md` (probe cost rows)
- Outside git: `~/renegade-captures/td-f9ded7/displace/`

**Interfaces:**
- Consumes: the rock relief (`Make_Rock_Relief`, two 16-bit heights per texel, sampled by world place in `rock.glsl`), `Rock_Draw` / `Rock_Kind` (which draws are rock, and soil blended over rock), `Tessellation_Usable` (Task 3), the baseline (Task 2).
- Produces: `OPENW3D_GEO_DISPLACE=<0|1|2>` (0 default: off; 1 rock only; 2 rock plus terrain and walls, if step 6 gets that far), `OPENW3D_GEO_DISPLACE_CM` (displacement height in cm, default chosen in step 3), `OPENW3D_GEO_DISPLACE_PX` (target pixels per tessellated edge segment). Prelit rock draws are tessellated by on-screen edge length (as `ffp_pn.tesc`, with a distance cut-off so far rock stays untessellated) and displaced along the welded normal by the same relief height the parallax uses, so shape and shading agree. The parallax step in `rock.glsl` shrinks where real displacement takes over, to avoid doubled relief. Without tessellation the draw is the current one.

- [ ] **Step 1: Write the failing test** for any pure helper (edge factor from on-screen length and distance cut-off, displacement fade-out with distance) in a new `tests/ww3d2/DisplaceTests.cpp` (registered in `tests/CMakeLists.txt`); run it (FAIL).
- [ ] **Step 2: Implement** the helper, run the test (PASS).
- [ ] **Step 3: Implement the rock probe** (mode 1). Crack check first: position-only welding (`Device::Get_Welded_Normals`) and world-place sampling mean both sides of an edge displace alike; displacement fades to 0 at the soil edge of `Rock_Draw`.
- [ ] **Step 4: Captures, rock**: `capture-set td-f9ded7_disp1 --only geo_islands --only geo_field --only geo_snow --only islands --only field --only snow --env OPENW3D_GEO_DISPLACE=1 -- <reference settings>`, the same with the non-RT flags; `diff-set` against `geo_base_rt` / `geo_base_nort` with the noise pair. Look at the side-by-sides: is the relief clearly visible on rock close-ups and silhouettes? Cracks, swimming (relief moving with the camera), popping where tessellation starts? Try 2 to 3 heights (`OPENW3D_GEO_DISPLACE_CM`) and keep the best for the audit.
- [ ] **Step 5: RT check**: with RT shadows and AO on, look at displaced rock for light leaking, detached shadows and acne (spec, decision 3). Document each error with a crop and the likely fix.
- [ ] **Step 6: Terrain and walls** (mode 2): try the same on terrain (height from the detail tiles or the ground texture luminance) and on concrete walls. Record where it fails: hard edges and box corners (displacement pulls corners apart unless it fades at creases), UV seams, low-tessellated large quads. Captures of the failures are findings too.
- [ ] **Step 7: Bench**: Islands and Field, mode 1 (and 2 if usable), reference settings, RT on: GPU pass times (world raster), `triangles/frame`, `CPU in draws`. Write rows into `docs/BENCHMARK.md` and a dated `docs/RHI_DESIGN.md` section (what was built, env variables, what works, what fails, cost).
- [ ] **Step 8: Copy captures to `~/renegade-captures/td-f9ded7/displace/`, log the path, commit**

```bash
git add Code/ww3d2/rhi/vulkan tests docs/RHI_DESIGN.md docs/BENCHMARK.md
git commit -m "Geometry probe: tessellated rock displaced by its relief (off by default)"
```

### Task 5: Probe 2: offline subdivision of round meshes on the player's PC

**Files:**
- Create: `tools/geometry/subdiv_probe.py`
- Create: `tests/linux/test_subdiv_probe.py`; Modify: `tests/CMakeLists.txt` (`subdiv_probe_tests`, like `build_detail_tests`: numpy, skipped where missing)
- Modify: `tools/linux/rrtest.py` (`capture` / `capture-set` option `--stage-dir DIR`: copy loose files into `<game_dir>/Data` for the run and remove them in a `finally`)
- Modify: `tests/linux/test_rrtest.py`
- Modify: `docs/BENCHMARK.md` (probe results), `docs/RHI_DESIGN.md` (short note pointing at the script)
- Outside git: generated meshes in `build/subdiv_probe/`, captures in `~/renegade-captures/td-f9ded7/subdiv/`

**Interfaces:**
- Consumes: W3D chunk reading and writing as in `setup/hd/hd_monitor.py` (`chunks`, `chunk`), the player's `.mix` / `.dat` files (read at run time; nothing written into the repo), `--stage-dir` for captures.
- Produces: `python -I tools/geometry/subdiv_probe.py --game "<game dir>" --out <dir> [--only name,name] [--levels 1|2] [--crease-deg 35]`: extracts the chosen `.w3d` files, subdivides render meshes (Loop subdivision with sharp creases at edges whose dihedral angle exceeds `--crease-deg`, UV seams kept as boundaries, per-vertex arrays such as vertex colours, materials and UV stages interpolated, per-triangle shader and material ids carried to the child triangles, normals recomputed smooth inside crease regions), and writes loose `.w3d` files plus `report.json` (`{"meshes": {name: {"tris_in": int, "tris_out": int, "skipped": str|null}}, "seconds": float, "bytes": int}`).
  - Skipped, with the reason in `report.json`: meshes with any collision flag in the W3D mesh header (collision stays unchanged), meshes whose triangle count would exceed a cap, and in this probe skinned meshes (their vertex influences would need interpolation: noted as a follow-up, not done).
- `rrtest capture|capture-set ... --stage-dir DIR`: files in `DIR` are copied into `<game_dir>/Data` before the run and removed afterwards, also on error; a file that already exists there is refused (`ToolError`), so the player's own loose files are never overwritten.

- [ ] **Step 1: Write the failing tests** (synthetic meshes built in the test, no game data):
  - `test_round_mesh_subdivided`: an octahedron with smooth normals and no collision flag gets 4x the triangles per level, vertices of the result lie closer to a sphere than the input.
  - `test_hard_edges_kept`: a cube (all dihedrals 90 degrees) with `--crease-deg 35` keeps its corner positions and flat faces (all new vertices lie on the original faces).
  - `test_collision_mesh_left_untouched`: a mesh with `W3D_MESH_FLAG_COLLISION_TYPE_PHYSICAL` is written byte-identical (or not written) and reported as skipped.
  - `test_uv_seam_kept`: two UV islands along one edge keep separate UVs after subdivision (no stretched texture across the seam).
  - `test_roundtrip_chunks`: an unchanged mesh read and written again is byte-identical.
  - In `test_rrtest.py`: `test_staged_meshes_removed_after_failed_run` and `test_stage_dir_refuses_existing_file`.
- [ ] **Step 2: Run them to verify they fail**: `python -I tests/linux/test_subdiv_probe.py -v`, `python -I tests/linux/test_rrtest.py -v`; expected: FAIL / ERROR.
- [ ] **Step 3: Implement** the script and `--stage-dir`; run the tests (PASS).
- [ ] **Step 4: Run on real meshes**: the vehicles of `geo_vehicles` (rigid parts only), a few round rocks and pipes (names found with `OPENW3D_CAPTURE_FIND` or by listing the mix files), and two hard-edged buildings on purpose. Record time, triangle counts and bytes; extrapolate time and disk for all vehicles, rocks and props of the shipped maps (the estimate is checked against the 1 GB / few minutes limit).
- [ ] **Step 5: Captures**: `capture-set td-f9ded7_subdiv --only geo_vehicles --only geo_field --stage-dir build/subdiv_probe -- <reference settings>` (and with Smooth silhouettes on, to compare the two ways of rounding), `diff-set` against `geo_base_rt`. Look for: visible rounding at close range, texture swimming or stretching, creases that collapsed, buildings where it fails (bevelled boxes, melted corners), LOD switches that now pop more. Check in a short play run (`rrtest bench` with the staged files) that the vehicles still drive and collide as before (no collision mesh replaced: `report.json` lists every skipped collision mesh).
- [ ] **Step 6: Bench**: Field with the staged meshes on the `geo_vehicles` setup: `triangles/frame`, GPU world raster time, `CPU in draws` (expected unchanged: same draw count).
- [ ] **Step 7: Document** results in `docs/BENCHMARK.md`, copy captures to `~/renegade-captures/td-f9ded7/subdiv/`, log the path, commit

```bash
git add tools/geometry tools/linux/rrtest.py tests docs
git commit -m "Geometry probe: offline subdivision of round meshes with collision meshes kept"
```

### Task 6: Probe 3: procedural scatter geometry at building edges and on rocky ground

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_scatter.cpp`, `vk_scatter.h`, `shaders/scatter.vert` (or a variant of the grass shaders), `Code/ww3d2/rhi/vulkan/vk_scatter_place.h` (pure placement helpers)
- Modify: `Code/ww3d2/rhi/vulkan/vk_grass.cpp` (share the surface discovery and planting budget where it fits; do not change grass output)
- Create: `tests/ww3d2/ScatterPlaceTests.cpp`; Modify: `tests/CMakeLists.txt`
- Modify: `docs/RHI_DESIGN.md` (section "Geometry probe: scatter (experimental, ...)"), `docs/BENCHMARK.md`
- Outside git: `~/renegade-captures/td-f9ded7/scatter/`

**Interfaces:**
- Consumes: the grass system's way of finding ground surfaces from world-camera draws and planting them within a CPU budget per frame (`vk_grass.cpp`, `vk_grass_budget.h`, `Grass_Plant`), its instancing and its tuft buffers (write-once memory, `docs/BENCHMARK.md` "Write-once GPU data placement"), ground kind (`RhiTraceGround`: sand, dirt, mud, grass, snow), `Rock_Kind`.
- Produces: `OPENW3D_GEO_SCATTER=<0|1>` (default 0) and `OPENW3D_GEO_SCATTER_DENSITY` (per m²). Kinds: small rocks and pebbles on rock and dirt ground, rubble and debris in a band at the foot of building walls (ground triangles within about 1.5 m of a steep static surface, found during planting from the same draws), optional low bushes where grass grows. Meshes are generated procedurally in code (seeded low-poly rocks, a few variants), coloured from the ground texture under them, one instanced draw per kind (at most two or three draws per frame), distance fade like the grass. Not in collision, not in the RT scene in this probe (note what that does to RT shadows: small objects without RT shadows may float; capture it).

- [ ] **Step 1: Write the failing tests** in `ScatterPlaceTests`: placement is deterministic for one seed; no instance lands on a triangle steeper than the limit; the wall-foot band test selects a ground point 1 m from a vertical triangle and rejects one 3 m away; density per m² is met within 10 % on a flat test quad.
- [ ] **Step 2: Run them to verify they fail** (`w3d_tests`, `ctest -R ScatterPlace`).
- [ ] **Step 3: Implement** placement helpers (PASS), then the probe pass with the planting budget.
- [ ] **Step 4: Captures**: `capture-set td-f9ded7_scatter --only geo_islands --only geo_field --only islands --only field --only snow --env OPENW3D_GEO_SCATTER=1 -- <reference settings>`, also non-RT; `diff-set` against the baseline. Look at: wall feet, rocky slopes, readability (clutter must not hide soldiers or mines, spec target "readability survives"), floating objects, RT shadow mismatch.
- [ ] **Step 5: Bench**: Islands (`islands_beach_n`) and Field spawn, plus the densest place found: GPU pass time, instances drawn, planting CPU per frame (first frames) and `CPU in draws` steady state against the 0.2 ms limit.
- [ ] **Step 6: Document, copy captures to `~/renegade-captures/td-f9ded7/scatter/`, log, commit**

```bash
git add Code/ww3d2/rhi/vulkan tests docs
git commit -m "Geometry probe: procedural scatter at wall feet and on rocky ground (off by default)"
```

### Task 7: Probe 4: longer LOD distances and their CPU cost

**Files:**
- Modify: `docs/BENCHMARK.md` (section "LOD budgets and distance"), `docs/RHI_DESIGN.md` (short note if code changes)
- Possibly modify: `Code/ww3d2/rhi/vulkan/vk_options.cpp` or the LOD setup (`Static_LOD_Budget` / `Dynamic_LOD_Budget` in `Code/Commando/consolefunction.cpp`, `MAX_LOD_HIGH` in `Code/Commando/dlgconfigperformancetab.cpp`, distance LOD in `Code/ww3d2/distlod.h`) only to add an env override for the probe, if none exists
- Outside git: `~/renegade-captures/td-f9ded7/lod/`

**Interfaces:**
- Consumes: the engine's LOD budgets (static and dynamic polygon budgets, high setting 10000) and distance LODs, the baseline benches (Task 2).
- Produces: measured `CPU in draws`, `draws/frame`, `triangles/frame` and GPU world raster on Islands and Field at the current budget, 2x, 4x and unlimited, plus captures of the far views (`islands_distance_haze`, Field sky and distance, the `geo_vehicles` row seen from 40 to 80 m) showing what changes. If budgets are not what limits detail at range (e.g. hard distance switches in HLODs), say so and measure that switch instead.

- [ ] **Step 1: Find how LOD is chosen today** (budgets, HLOD switch distances, what `Static_LOD_Budget 100` in the console means) and how to change it for a run (console command via an env variable, INI, or a small env override added in code). Write down the current values.
- [ ] **Step 2: Captures** at each setting: `capture-set td-f9ded7_lod<N> --only islands --only field --only geo_vehicles ...`, `diff-set` against `geo_base_rt`. Is the gain visible by eye at the test views (popping distance, silhouettes of far buildings and vehicles)?
- [ ] **Step 3: Bench** each setting on Islands and Field (60 s, reference settings, RT on). Report the `CPU in draws` delta against the 0.2 ms limit; if it exceeds it, estimate what GPU-side culling or instancing would have to take over and note it as a proposal with its own cost.
- [ ] **Step 4: Document, copy captures to `~/renegade-captures/td-f9ded7/lod/`, log, commit**

```bash
git add docs Code
git commit -m "Geometry probe: LOD budgets and distances, visible gain and CPU cost"
```

### Task 8: Geometry audit and prioritized proposal list

**Files:**
- Create: `docs/geometry-audit.md`
- Outside git: `~/renegade-captures/td-f9ded7/audit/` (side-by-side crops used as evidence)

**Interfaces:**
- Consumes: Tasks 1 to 7 (captures, bench rows, `docs/RHI_DESIGN.md` probe sections), the format of `docs/visual-audit.md`.
- Produces: `docs/geometry-audit.md`, which the phase 3 improvement planner presents to the user and turns into one issue per approved item. Its format is the contract:
  - `## Evidence`: capture folders and set names used.
  - `## Findings`: per candidate in spec order (1 tessellation with displacement, 2 offline subdivision, 3 scatter, 4 LOD), each naming the views that show it (`<key>/<view>.tga` of the probe set and of `geo_base_rt`, and `geo_base_nort` where it differs), what was visible, what failed (with captures), RT errors (spec, decision 3), measured GPU and CPU cost.
  - `## Hardware and fallback`: what Task 3 changed, which proposals need tessellation, what GPUs without it show.
  - `## Proposed improvements`: a numbered table ordered by visual gain per ms. Columns: `ID` (`GEO-01` ...), title, candidate (1 to 4), expected visual gain (high/medium/low with one sentence, judged by eye), maps and views affected, RT path / non-RT path behaviour, measured or estimated GPU ms (with the source: bench row or reason), CPU ms on Islands, needs tessellation (yes/no, fallback), proposed `RhiEnhancement` toggle and default, data generated on the player's PC (time, disk), collision impact (must be none), readability risk.
  - A closing line with the sum of GPU costs against 2 ms and of CPU costs on Islands against 0.2 ms; items outside the budget are marked.

- [ ] **Step 1: Defaults check**: `capture-set td-f9ded7_final -- <reference settings>` (no probe env set) and `diff-set geo_base_rt td-f9ded7_final --noise geo_base_rt geo_base_rt_noise`; expected: within noise on every view except what Task 3 legitimately changed (nothing at default settings).
- [ ] **Step 2: Write `## Findings` and `## Hardware and fallback`** from Tasks 3 to 7. Every finding cites at least one view; every cost cites a bench row.
- [ ] **Step 3: Write `## Proposed improvements`**. Each item must be implementable as one issue and verifiable with `capture-set` plus `diff-set` against `geo_base_rt` and `geo_base_nort` and a bench. Probes that showed no visible gain or broke collision or readability are listed under Findings only, with the reason.
- [ ] **Step 4: Self-check**: all four candidates covered; all columns filled; both budget sums there; every proposal says what GPUs without tessellation show.
- [ ] **Step 5: Commit**

```bash
git add docs/geometry-audit.md
git commit -m "Geometry audit: probe findings and the prioritized proposal list"
```

## After Phase 3 audit

The planning issue "Visual upgrade phase 3: plan the approved geometry improvements" depends on Task 8. Its planner reads `docs/geometry-audit.md`, sets `needs-human` with the proposed list for the user's approval (spec, decision 6), and after approval writes the plan with one issue per approved item, each with before/after captures via `capture-set` / `diff-set` against `geo_base_rt` and `geo_base_nort`, a bench against the 2 ms GPU and 0.2 ms CPU budgets, an `RhiEnhancement` toggle replacing the probe's env variable, a `docs/BENCHMARK.md` row and a dated `docs/RHI_DESIGN.md` section. Probe code that no approved item uses is removed there.
