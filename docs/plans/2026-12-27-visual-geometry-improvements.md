# Visual Upgrade, Phase 3: Approved Geometry Improvements Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Turn the three geometry proposals the user approved on 2026-12-27 (GEO-01 ground clutter, GEO-02 smooth vehicles, GEO-03 rock displacement, `docs/geometry-audit.md`) from env-variable probes into shipped, switchable `RhiEnhancement` options, each verified with before/after captures and a bench against the phase 3 budgets, and remove the probe code no approved item uses.

**Architecture:** Each item replaces its probe's environment variables with one row in `RhiEnhancementTable` (`Code/ww3d2/rhi/rhi_enhancements.h`) plus, where approved, one numeric setting wired like the existing quality and strength settings (volumetric fog quality combo, sharpen strength slider). GEO-01 finishes the scatter probe (`vk_scatter.cpp`, `vk_scatter_place.h`, `shaders/scatter.vert`); GEO-02 moves `tools/geometry/subdiv_probe.py` into the HD generator (`setup/hd/`) as an opt-in installer task and adds an `HDMeshes` lookup next to `HDTextures` that the asset manager uses when loading `.w3d` files; GEO-03 finishes the displacement probe (`vk_displace.h`, `ffp_disp.tesc/.tese`). Tasks run in order because all three add enum values, rows and dialog controls to the same files.

**Tech Stack:** C++ / Vulkan backend (`Code/ww3d2/rhi/vulkan/`, GLSL), Commando options and dialogs (`Code/Commando/`), Python 3 HD generator (`setup/hd/`, numpy, `unittest`), Inno Setup (`setup/installer/OpenW3D.iss`), the capture harness (`tools/linux/rrtest.py`, `tests/render/rendiff.py`).

**Spec:** `docs/specs/visual-geometry.md` (builds on `docs/specs/visual-upgrade.md`, `docs/specs/live-graphics-options.md`); evidence and costs in `docs/geometry-audit.md`; user approval in the td log of the planning issue (2026-12-27).

## Global Constraints

- Budgets (spec, decisions 1 and 2): all geometry detail together at most 2 ms GPU per frame on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %), separate from the 3 ms of phases 1 and 2; at most 0.2 ms added CPU per frame on Islands. Judge GPU cost by pass times and Field rows (Islands is CPU-bound).
- No game data in the repo or the setup. Generated meshes live only in the player's game folder (`Data/HD/meshes/`); captures in `~/renegade-captures/<issue-id>/` (`.claude/orchestrator.md`).
- Collision and hit boxes unchanged (multiplayer compatibility): scatter is not in physics; subdivided meshes keep every collision mesh byte for byte (`--split-collision`); displacement leaves shadow maps, BLAS and collision untouched.
- RT (decision 3): RT passes may trace undisplaced or unsubdivided geometry if no visible errors result (light leaking, floating or detached shadows, acne). Errors get captures and a proposed fix in the task's RHI_DESIGN section.
- Hardware floor (decision 4): without GPU tessellation the game keeps today's look without errors; `RockDisplacement` then reports "Could not turn on" like Smooth silhouettes.
- Generated meshes (decision 5): opt-in, at most a few minutes and about 1 GB; `setup/hd/` rules apply (bump `setup/hd/hd_version.txt` when the output changes).
- Every item is its own toggle with a code default (spec goal; `docs/specs/live-graphics-options.md` decision 6). Approved defaults: `GroundClutter` on, density high; `SmoothVehicles` on (does nothing until the meshes are generated), generation opt-in with level 1 by default and level 2 selectable; `RockDisplacement` on, effective only with Bump maps and tessellation, height 35 to 100 cm, default 70 cm.
- Approved constraints: ground clutter chunks at most about 25 cm across (mine readability); blended (alpha-sorted) meshes are not subdivided until td-9198a2 is fixed.
- Left out by the user and not to be built: displacement on terrain and walls, subdivision of map terrain, longer LOD distances, full Loop subdivision.
- Visible by eye (user decision 2026-12-25): the before/after side-by-sides must show each effect clearly; protect readability with the toggle and the setting, not by damping the effect.
- Live options (`docs/specs/live-graphics-options.md`): every value applies on OK/Apply unless a stated technical reason keeps it restart-only; forced values (flag or env) grey out their control with the hint.
- Reference settings `REF="--upscaler dlss --render-scale 0.67 --visual-defaults"`; non-RT adds `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`. Python tests run with `python -I`.
- Commit a WIP state and `td log` after each verified step (`.claude/orchestrator.md`).

## How every task is verified (referenced as "the standard verification")

With `<id>` the task's td issue id, `<geo>` its item (`geo01`, `geo02`, `geo03`), `<flag>` its switch and `<before-flags>` / `<after-flags>` named in the task:

1. Build and deploy: `python -I tools/linux/rrtest.py build && python -I tools/linux/rrtest.py deploy`.
2. Before and after on the same build: `capture-set <geo>_before -- $REF <before-flags>` and `capture-set <geo>_after -- $REF <after-flags>`, both RT and non-RT (`<geo>_nort_before`, `<geo>_nort_after`), `--only` the entries the task names.
3. Diffs: `diff-set <geo>_before <geo>_after --noise geo_main_rt geo_main_rt_noise`, `diff-set geo_main_rt <geo>_after`, `diff-set geo_main_nort <geo>_nort_after` (the baseline of Task 1, step 1). Changes over noise only in the views the task names; side-by-sides show the effect clearly by eye; geometry close-ups (rock faces, building edges and corners, vehicles) looked at one by one.
4. Bench, 60 s each, Islands at `beach_n` (`--map "C&C_Islands.mix" --views tests/render/visual_set/islands.views`), Field spawn (`--map "C&C_Field.mix"`) and the task's worst-case place, on and off: `bench <geo>_<place>_<on|off> ...`. Cost = GPU pass time on minus off (and frame time on Field); CPU = `CPU in draws` plus the item's own CPU row on Islands, on minus off.
5. Copy sets, diff reports, side-by-sides and bench summaries to `~/renegade-captures/<id>/` (`before/`, `after/`, `rendiff/`, `bench/`) and `td log -i <id> "captures: ~/renegade-captures/<id>/"`.
6. Docs: one row in `docs/BENCHMARK.md` "Geometry budget" (item, toggle and default, GPU ms worst case and at Islands / Field, CPU ms on Islands, running totals against 2 ms / 0.2 ms, date, build hash) and a dated `docs/RHI_DESIGN.md` section (what it does, toggle, setting and default, RT / non-RT behaviour, fallback, constants and why); the probe's RHI_DESIGN section gets a one-line "superseded by" pointer. If a running total goes over a budget, log a blocker instead of committing.

## Review Focus

- Clutter versus readability: no chunk is larger than 25 cm across at any seed or density, also on the snow ground class. Test: `ScatterPlaceTests` "size cap" (Task 1, step 1).
- Clutter on a map without grass or with Grass off: no clutter, no error, the toggle stays usable; Grass back on brings it back without a restart. Check: Task 1, step 6.
- Smooth vehicles and the player's install: generation never overwrites a file it did not write, an interrupted run leaves no half-written `.w3d` that the game would load, and a version 4 HD install is updated without rerunning the texture upscaler. Tests: `test_meshes_written_atomically`, `test_existing_foreign_file_kept`, `test_v4_install_meshes_only` (Task 2, step 1).
- Smooth vehicles and collision: every collision mesh of a generated file is byte-identical to the original and hidden; a file whose meshes are all skipped is not written. Test: `test_collision_meshes_byte_identical` (Task 2, step 1) and the play run in Task 2, step 7.
- Rock displacement when its preconditions change live: Bump maps switched off, or a device without tessellation, draws rock as today with no stale displaced pipeline bound; the height setting applies on Apply without a pipeline rebuild. Tests: `DisplaceTests` "effective" cases (Task 3, step 1); live check Task 3, step 6.

---

### Task 1: GEO-01 Ground clutter at wall and cliff feet (`GroundClutter`)

Depends on td-555503 (clutter colour from lit ground) and td-d01a8c (snow/ice ground class): both change the scatter code this task finishes.

**Files:**
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h` (enum value and row), `Code/ww3d2/rhi/rhi_live_options.h` (rebuild set), `Code/ww3d2/rhi/vulkan/vk_options.cpp`
- Modify: `Code/ww3d2/rhi/vulkan/vk_scatter.cpp`, `vk_scatter_place.h`, `shaders/scatter.vert`, `Code/ww3d2/rhi/vulkan/vk_device.h:1143`
- Modify: `Code/Commando/useroptions.cpp`, `useroptions.h`, `liveoptions.cpp`, `dlgconfigvideotab.cpp`, `renegadedialog.cpp`, `renegadedialog.h` (Visual upgrade tab, `IDD_CONFIG_VISUAL_UPGRADE`)
- Test: `tests/ww3d2/ScatterPlaceTests.cpp`, `tests/ww3d2/EnhancementTableTests.cpp`, `tests/ww3d2/LiveOptionsTests.cpp`
- Modify: `docs/BENCHMARK.md` (new section "Geometry baseline on main (<date>)" and "Geometry budget"), `docs/RHI_DESIGN.md`

**Interfaces:**
- Produces: `RhiEnhancement::GROUND_CLUTTER` appended after `SHARPEN`, row `{ GROUND_CLUTTER, "GroundClutter", "--ground-clutter", "OPENW3D_GROUND_CLUTTER", true, false, false }`; effective only with `GRASS` on (planting rides on the grass system's recorded draws).
- Produces: setting `GroundClutterDensity` (INI int, 1 low, 2 high, default 2 = the probe's densities, the ones the audit judged visible; low = half of each), env `OPENW3D_GROUND_CLUTTER_DENSITY`, getter/setter `Rhi_Get_Ground_Clutter_Density()` / `Rhi_Set_Ground_Clutter_Density(int)`; `--visual-defaults` resets it to 2. Dialog: one combo "Ground clutter: Off / Low / High" (`IDC_GROUND_CLUTTER_COMBO`, next free ID in `renegadedialog.h`) that writes both keys, like the volumetric fog quality combo (`dlgconfigvideotab.cpp:783`, `:975`; `liveoptions.cpp:165`).
- Produces: `constexpr float SCATTER_MAX_EXTENT = 0.25f;` and `float Scatter_Instance_Extent(uint32_t seed, int kind)` in `vk_scatter_place.h` (largest extent across in metres of one instance, the shader uses the same formula); `constexpr int SCATTER_RUBBLE_SHAPES = 3;` (jittered box, wedge, chipped box with one corner cut), the shape picked from the seed in `scatter.vert`.
- Removes: `OPENW3D_GEO_SCATTER`, `OPENW3D_GEO_SCATTER_DENSITY`, `OPENW3D_GEO_SCATTER_PLANT_MS` (the 1 ms planting budget stays a constant); `OPENW3D_GEO_SCATTER_LOG` becomes `OPENW3D_GROUND_CLUTTER_LOG`.
- Produces for Tasks 2 to 4: capture sets `geo_main_rt`, `geo_main_rt_noise`, `geo_main_nort` (all twelve entries, `$REF`, current main before this task's change) and `geo_main_bump_rt`, `geo_main_bump_nort` (`$REF --bump-maps on`); the `docs/BENCHMARK.md` "Geometry budget" table.

- [ ] **Step 1: Baseline on main.** Before changing code, on a build of this branch's base: capture the five `geo_main_*` sets (audit finding 16: `e132cfdb` changed blended surfaces after `geo_base_*`), `diff-set geo_main_rt geo_main_rt_noise` (noise only). Copy to `~/renegade-captures/<id>/baseline/`, write "Geometry baseline on main (<date>)" (hash, settings, noise maxima) and the empty "Geometry budget" table (`| Item | Toggle (default) | GPU ms worst / Islands / Field | CPU ms Islands | Total GPU / CPU | Date | Build |`) in `docs/BENCHMARK.md`.
- [ ] **Step 2: Write the failing tests.** `EnhancementTableTests`: the `GROUND_CLUTTER` row as above. `ScatterPlaceTests`: "size cap": `Scatter_Instance_Extent(seed, kind) <= SCATTER_MAX_EXTENT` for seeds 0..99999 and both kinds; "shapes": seeds 0..999 give each of the `SCATTER_RUBBLE_SHAPES` shapes at least 20 % of the time; "density": low plants half of high within 10 % on the flat test quad. `LiveOptionsTests`: flipping `GROUND_CLUTTER` needs no pipeline rebuild (re-plant only).
- [ ] **Step 3: Run them to verify they fail:** `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release -R "ScatterPlace|EnhancementTable|LiveOptions" --output-on-failure`; expected: compile error / FAIL.
- [ ] **Step 4: Implement** the row, the density setting, the combo, the extent cap (rescale probe sizes so the largest chunk is 25 cm; small rocks keep their probe range where already below it), the three rubble shapes, and re-planting when the toggle or density changes on Apply (clear instances, keep the 1 ms planting budget). Remove the probe env variables listed above.
- [ ] **Step 5: Run the tests to verify they pass** (same command, then the whole gate); expected: PASS.
- [ ] **Step 6: Live check.** In game: Off, Low, High, Off on Apply, and Grass off then on with clutter on: clutter follows without restart, no validation errors (`--env OPENW3D_VK_VALIDATION=1`), forced by `--ground-clutter off` the combo is greyed.
- [ ] **Step 7: Standard verification** with `<before-flags>` = `--ground-clutter off`, `<after-flags>` = none, `--only geo_islands geo_field geo_snow islands field snow`. Expected by eye: rubble at the wall feet of `geo_field/geo_fld_rock_lamp`, `field/field_shadow_wall`, `geo_islands/geo_isl_gdi_wall_foot`, `geo_isl_nod_wall_foot`, `geo_isl_gdi_corner`, with the colour of the ground around it (no dark mulch, not too bright at night) and visibly varied shapes; snow views show clutter on snow/ice ground. Also capture once with `--env OPENW3D_GROUND_CLUTTER_DENSITY=1` for the low side-by-side. Worst-case bench place: `geo_islands.views` camera at `geo_isl_gdi_wall_foot`; report the largest planting time of one frame (must stay within its 1 ms budget) next to the steady CPU.
- [ ] **Step 8: Commit**

```bash
git add Code/ww3d2/rhi Code/Commando tests/ww3d2 docs/BENCHMARK.md docs/RHI_DESIGN.md
git commit -m "Ground clutter: rubble and small rocks at wall feet as an option, on by default, size capped at 25 cm"
```

### Task 2: GEO-02 Round vehicle parts by offline subdivision (`SmoothVehicles`)

**Files:**
- Move: `tools/geometry/subdiv_probe.py` -> `setup/hd/hd_meshes.py` (`git mv`); `tests/linux/test_subdiv_probe.py` -> `tests/linux/test_hd_meshes.py`; `tests/CMakeLists.txt:271-272` (`hd_meshes_tests`)
- Modify: `setup/hd/make_hd.py`, `setup/hd/hd_version.txt`, `setup/installer/build.py:54-60` (digest file list), `setup/installer/OpenW3D.iss`, `setup/installer/messages.iss`
- Create: `Code/ww3d2/hdmesh.h`, `Code/ww3d2/hdmesh.cpp` (and the ww3d2 CMake source list)
- Modify: `Code/ww3d2/assetmgr.cpp:517-530` (`WW3DAssetManager::Load_3D_Assets(const char *)`)
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h`, `Code/Commando/useroptions.cpp`, `liveoptions.cpp`, `dlgconfigvideotab.cpp`, `renegadedialog.cpp`, `renegadedialog.h`
- Test: `tests/ww3d2/HDMeshTests.cpp` (new, `w3d_add_test`), `tests/ww3d2/EnhancementTableTests.cpp`
- Modify: `docs/BENCHMARK.md`, `docs/RHI_DESIGN.md`, `setup/README.md` (what the option generates, time and disk)

**Interfaces:**
- Consumes: the probe's normal-only Loop with lone folds and `--split-collision`, skins in the bind pose with only single-bone edges split and `--skins-only` (`tools/geometry/subdiv_probe.py` as of td-12cdaa); Task 1's `geo_main_*` sets and "Geometry budget" table.
- Produces: `hd_meshes.make(game_dir: str, out_dir: str, level: int, skins: bool = True, progress=None) -> dict` (report: per file meshes changed and skipped with reason, seconds, bytes). `skins=True` subdivides the skins of `v_*` files only (the probe's `--skins-only v_*`; the treads and suspension were checked in motion, td-3c2d18); skins of `dsp_*` files (13 meshes in 9 files: flags, windsocks, chains, Tiberium trees, not checked in motion, td-12cdaa) stay unchanged with reason `"skin"`; `skins=False` skips every skin. Only the normal-only mode (no `--full-loop`), `--split-collision` always on, alpha-blended meshes always skipped (reason `"blended"`, td-9198a2), files `v_*`, `dsp_*`, `p_*`, `w_rock*` of `always.dat` / `Always2.dat` (the 449 files of audit finding 10). Each `.w3d` is written to a temp name and renamed; files in `meshes/` that the generator did not list in `meshes/meshes.json` are never touched.
- Produces: `make_hd.py --meshes <0|1|2>` (0 default: none; also with `--repair`), output `<game>/Data/HD/meshes/<file>.w3d` plus `meshes/meshes.json` (`{"version": <hd version>, "level": n, "skins": bool, "files": [...]}`), progress lines like the textures. `hd_version.txt`: first number 4 -> 5, digest recomputed (with `hd_meshes.py` in `build.py`'s list), third number unchanged; a complete version 4 folder gets only the meshes and the new version stamp, no upscaler run.
- Produces: installer task `meshes` ("Smooth vehicle shapes", unchecked) with exclusive sub-tasks `meshes\level1` (checked) and `meshes\level2`; offered whenever the HD tools are present (no GPU needed); `NeedMB` adds 60 MB (level 1) or 150 MB (level 2); the installer passes `--meshes 1|2` to `make_hd.py`.
- Produces: `namespace HDMeshes { bool Find(const char *w3d_name, std::string *path); void Set_Enabled(bool); bool Is_Enabled(); }` in `hdmesh.h`: folder `<HDTextures directory>\meshes`, index read once from `meshes.json`, lookup by lower-case file name; disabled when the index is empty; in capture mode the default counts as off (as `HDTextures::Is_Enabled`), so baselines stay comparable. `Load_3D_Assets(const char *filename)` opens the replacement's full path when `HDMeshes::Find` succeeds, else as today; `OPENW3D_HD_MESHES_LOG=1` logs each replacement.
- Produces: `RhiEnhancement::SMOOTH_VEHICLES`, row `{ SMOOTH_VEHICLES, "SmoothVehicles", "--smooth-vehicles", "OPENW3D_SMOOTH_VEHICLES", true, false, true }`. Restart-only, stated reason: vehicle and prop prototypes are loaded once from `always.dat` and kept by `WW3DAssetManager` across maps, and placed objects hold their meshes; swapping them live would mean re-creating every render object. The options screen shows its restart note for this box only. If the implementer finds prototypes are released at map load, use "applies at the next map" instead and say so in RHI_DESIGN. `EnhancementTableTests`' "every option is live" assert gets this one exception.

- [ ] **Step 1: Write the failing tests.** In `test_hd_meshes.py` (synthetic meshes, no game data; the moved probe tests stay): `test_blended_mesh_skipped` (a mesh with an alpha-blend shader is written unchanged and reported `"blended"`), `test_collision_meshes_byte_identical` (every collision mesh of the output equals the input and has the hidden flag), `test_meshes_written_atomically` (an exception during writing leaves no `.w3d` and no partial file in `meshes/`), `test_existing_foreign_file_kept` (a file in `meshes/` not listed in `meshes.json` survives a rerun), `test_meshes_json_lists_written_files`, `test_v4_install_meshes_only` (a fake complete version 4 `Data/HD` with the upscaler missing: `make_hd.py --meshes 1` exits 0, writes meshes and version 5, touches no texture). `HDMeshTests.cpp`: `Find` is case-insensitive, strips paths, returns false when disabled or not indexed, and `Is_Enabled` is false with an empty index.
- [ ] **Step 2: Run them to verify they fail:** `python -I tests/linux/test_hd_meshes.py -v`, `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release -R "HDMesh|EnhancementTable" --output-on-failure`; expected: FAIL / compile error.
- [ ] **Step 3: Implement** the move, `make()`, `--meshes`, the version bump, `HDMeshes`, the asset manager hook, the row, the checkbox on the Visual upgrade tab (greyed with a hint "Not generated (setup option)" when the index is empty) and the installer task. Run the tests (PASS), then the whole gate.
- [ ] **Step 4: Generate** with `python -I setup/hd/make_hd.py --game "<rrtest game folder>" --meshes 1` and again with `2` (each into the game folder used by `rrtest`; outside git). Record seconds, MB and the skipped counts per reason. Limit: a few minutes and 1 GB (expected about 3 s / 51 MB and 7 s / 141 MB).
- [ ] **Step 5: Skins.** Vehicle skins are subdivided (`skins=True` default, `v_*` only; decided in td-12cdaa after td-3c2d18 removed the stretching). Bench the `geo_vehicles` setup at level 2 with `--env OPENW3D_RT_LOG=1` (skin deformation and RT skin BLAS cost) with `skins` on and off, and look at treads in motion with the generated files (vehicle captures a few frames apart, as in td-3c2d18): stretching or gaps at edges between two bones, or a cost over the budget, means `skins=False` becomes the default (reason `"skin"`); the result goes into RHI_DESIGN either way.
- [ ] **Step 6: Standard verification** with `<before-flags>` = `--smooth-vehicles off`, `<after-flags>` = `--smooth-vehicles on`, `--only geo_vehicles field islands`, once with level 1 and once with level 2 files installed. Expected by eye: round tyres in `geo_vehicles/geo_veh_humvee_wheels`, `geo_veh_buggy` (level 2 rounder), angular armour still angular (`geo_veh_medtnk_turret`), textures not smeared; other views unchanged. Check `OPENW3D_HD_MESHES_LOG` that all five `geo_vehicles` models loaded replacements. LOD popping: the `geo_vehicles` far views and `lod_vehicles_far`-like distances where HLODs switch. Worst-case bench place: the `geo_vehicles` row at close range, levels 1 and 2.
- [x] **Step 7: Play check.** (td-09a559, see RHI_DESIGN "Smooth vehicles") One short match on Field with level 2 files: drive a Humvee and a Medium Tank, shoot vehicles at wheels and turrets: hits register on the original shapes, vehicles collide as before. Write what was done and seen into RHI_DESIGN (a by-eye check; say so).
- [ ] **Step 8: Commit**

```bash
git add setup tools tests Code/ww3d2 Code/Commando docs
git commit -m "Smooth vehicles: rounded vehicle and prop meshes generated on the player's PC as a setup option"
```

### Task 3: GEO-03 Rock displaced by its relief (`RockDisplacement`)

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_displace.h`, `vk_draw.cpp:827-828`, `vk_device.h:1490`, `vk_options.cpp`, `shaders/ffp_disp.tesc`, `shaders/ffp_disp.tese` (only if the RT difference or a popping fix needs it)
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h`, `Code/ww3d2/rhi/rhi_live_options.h`, `Code/Commando/useroptions.cpp`, `useroptions.h`, `liveoptions.cpp`, `dlgconfigvideotab.cpp`, `renegadedialog.cpp`, `renegadedialog.h`
- Modify: `tests/render/visual_set/geo_islands.views` (a distance-step line of views, step 6)
- Test: `tests/ww3d2/DisplaceTests.cpp`, `EnhancementTableTests.cpp`, `LiveOptionsTests.cpp`
- Modify: `docs/BENCHMARK.md`, `docs/RHI_DESIGN.md`

**Interfaces:**
- Consumes: `Tessellation_Usable` / `TessellationOn` (`vk_tessellation.h`), the rock relief and `Rock_Draw`, the Bump maps option (`BumpStrength`), Task 1's `geo_main_bump_*` sets.
- Produces: `RhiEnhancement::ROCK_DISPLACEMENT`, row `{ ROCK_DISPLACEMENT, "RockDisplacement", "--rock-displacement", "OPENW3D_ROCK_DISPLACEMENT", true, false, false }`. Setting `RockDisplacementHeight` (INI int cm, clamped 35..100, default 70), env `OPENW3D_ROCK_DISPLACEMENT_HEIGHT`, slider on the Visual upgrade tab like the sharpen strength slider (`dlgconfigvideotab.cpp:170-175`); `--visual-defaults` resets it to 70.
- Produces: `DisplaceSettings Displace_From_Options(bool on, int height_cm)` and `constexpr bool Displace_Effective(bool on, bool bump_maps_on, bool tessellation_usable)` in `vk_displace.h`, replacing `Displace_Read`; `Mode` becomes a bool (mode 2 removed), pixels per segment a constant (6). Without tessellation: `failed_enhancement[ROCK_DISPLACEMENT]` ("Could not turn on"); with Bump maps off: inactive, not failed, the checkbox and slider greyed with the hint "Needs Bump maps".
- Removes: `OPENW3D_GEO_DISPLACE`, `OPENW3D_GEO_DISPLACE_CM`, `OPENW3D_GEO_DISPLACE_PX`.

- [ ] **Step 1: Write the failing tests.** `DisplaceTests`: `Displace_From_Options(true, 20).height` is 35 cm, `(true, 200)` 100 cm, `(true, 70)` 70 cm; `Displace_Effective(true, true, true)` true, false when any argument is false. `EnhancementTableTests`: the row. `LiveOptionsTests`: flipping `ROCK_DISPLACEMENT` rebuilds the rock pipelines (the same rebuild bits the displaced pipelines need today), a height change rebuilds nothing. Remove the env-parsing cases of the probe.
- [ ] **Step 2: Run them to verify they fail** (`w3d_tests`, `ctest -R "Displace|EnhancementTable|LiveOptions"`); expected: compile error / FAIL.
- [ ] **Step 3: Implement** the row, the height setting and slider, `Displace_From_Options` / `Displace_Effective`, the greyed states, and the height as a push constant or uniform so a change needs no rebuild. Run the tests (PASS), then the whole gate.
- [ ] **Step 4: Explain the `geo_isl_gdi_corner` RT difference** (audit finding 4: over the noise with RT, no rock in view). Capture the view with displacement on and off, RT passes one at a time (`--rt-shadows`, `--rt-ao`, `--rt-gi` off in turn); name the cause in RHI_DESIGN and fix it if it is a visible error (decision 3), otherwise document why it is harmless.
- [ ] **Step 5: Standard verification** with `<before-flags>` = `--bump-maps on --rock-displacement off`, `<after-flags>` = `--bump-maps on`, diffs against `geo_main_bump_rt` / `geo_main_bump_nort` instead of `geo_main_*`, `--only geo_islands geo_field geo_snow islands field snow`. Expected by eye: lumpy outlines in `islands/islands_sky_sun`, `geo_islands/geo_isl_rock_sky`, real bumps in `islands/islands_cliff_rock`, `geo_isl_rock_close`; crops of soil edges over rock show no cracks. Also: `capture-set geo03_default -- $REF` against `geo_main_rt` is within noise (Bump maps off by default, so the default look does not change) and `--env OPENW3D_NO_TESSELLATION=1 -- $REF --bump-maps on` against `geo03_before` is within noise with 0 validation errors. Height side-by-sides at 35, 70 and 100 cm for RHI_DESIGN. Worst-case bench place: `geo_isl_rock_close`.
- [ ] **Step 6: Motion and live check.** Add a line of 5 views to `geo_islands.views` walking towards one cliff from 40 m to 5 m (`geo_isl_rock_step_<m>`); capture them and look for popping or swimming where tessellation levels change; fix by fading displacement over the tessellation range if seen. In game: toggle, change height, switch Bump maps off and on on Apply: rock follows, no validation errors, no displaced pipeline bound while Bump maps is off.
- [ ] **Step 7: Commit**

```bash
git add Code/ww3d2/rhi Code/Commando tests docs
git commit -m "Rock displacement: tessellated rock pushed out by its relief as an option, on by default with Bump maps"
```

### Task 4: Remove unused probe code and close the geometry budget

**Files:**
- Delete: `Code/wwphys/lod_budget.h`, `tests/wwphys/LodBudgetTests.cpp` (and its `tests/CMakeLists.txt` entry)
- Modify: `Code/wwphys/pscene.cpp:1218-1219`, `:1252-1290` (`Log_LOD_Stats`), `Code/wwphys/pscene.h:947`
- Delete: `tools/geometry/` if Task 2 left anything in it
- Modify: `docs/RHI_DESIGN.md` (probe sections: one-line "removed" / "superseded" notes), `docs/BENCHMARK.md` ("Geometry budget" closing line), `docs/geometry-audit.md` (one closing line: which issue shipped each item)

**Interfaces:**
- Consumes: Tasks 1 to 3 (rows in "Geometry budget").
- Produces: no geometry probe environment variable left in `Code/` (`OPENW3D_GEO_*`, `OPENW3D_LOD_BUDGET_SCALE`, `OPENW3D_LOD_LOG`); `OPENW3D_NO_TESSELLATION` and `rrtest --stage-dir` stay (hardware simulation and a harness feature, not probe code).

- [ ] **Step 1: Remove** the LOD probe (budget scale and LOD log) and any leftover probe code; `grep -rn "OPENW3D_GEO_\|OPENW3D_LOD_" Code tests tools` returns nothing.
- [ ] **Step 2: Run the gate:** `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release --output-on-failure`; expected: all PASS.
- [ ] **Step 3: Whole-set check:** `capture-set geo_final -- $REF` and `diff-set geo_main_rt geo_final --noise geo_main_rt geo_main_rt_noise`: changes over noise only in the views where GEO-01's clutter lies (the only item that changes the default look); same for `geo_final_nort` against `geo_main_nort`. Copy to `~/renegade-captures/<id>/final/` and log.
- [ ] **Step 4: Budget line** under "Geometry budget": sum of GPU worst cases against 2 ms and CPU on Islands against 0.2 ms, all three items on (level 2 for GEO-02, 100 cm for GEO-03); one bench `geo_all_islands_on` and `geo_all_field_on` with everything on and Bump maps on, against `geo_main` benches with everything off. Over budget: log a blocker instead of committing.
- [ ] **Step 5: Commit**

```bash
git add -A Code/wwphys tests tools docs
git commit -m "Geometry: remove the probe code no shipped item uses, close the phase 3 budget"
```
