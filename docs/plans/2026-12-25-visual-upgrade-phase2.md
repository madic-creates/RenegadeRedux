# Visual Upgrade, Phase 2: Approved Improvements Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the 20 improvements of `docs/visual-audit.md` ("Proposed improvements", VU-01 to VU-20) that the user approved on 2026-12-25, each as its own switchable, measured and documented change, so the game moves toward the modern Call of Duty look within 3 ms per frame.

**Architecture:** Every improvement is either a tuned default of an existing feature or a new pass in the Vulkan renderer (`Code/ww3d2/rhi/vulkan/`), switched by an `RhiEnhancement` value or an existing RT option. Task 1 makes the enhancement options table-driven (one table: enum value, INI key, command-line flag, code default, whether it needs ray queries) and adds `--visual-defaults`, so later tasks add a toggle by adding one table row and so captures can show the code defaults regardless of the player's INI. The pure math of each change (curves, caps, sizes, scale factors) lives in a small portable header under `Code/ww3d2/rhi/vulkan/` with a plain C++ ctest, the pattern of `vk_volumetric_quality.h` / `tests/ww3d2/VolumetricQualityTests.cpp`; the look is verified with `rrtest capture-set` / `diff-set` and judged by eye by the user.

**Tech Stack:** C++20, GLSL compute and fragment shaders (compiled to SPIR-V headers by the build), Vulkan 1.3 with ray queries where present, ctest, `tools/linux/rrtest.py` under Proton, `tests/render/rendiff.py`.

**Spec:** `docs/specs/visual-upgrade.md`. Input list and evidence: `docs/visual-audit.md`. Phase 1 plan (test set, baseline): `docs/plans/2026-12-25-visual-upgrade-audit.md`.

## Global Constraints

- Visual target: modern Call of Duty (Modern Warfare 2019 and later): grounded, realistic, filmic military look. Gameplay readability of the original must survive (units, targets and HUD stay easy to see).
- Approval (td log, 2026-12-25): VU-01 to VU-20 approved. VU-04 (volumetric fog) and VU-20 (vignette and film grain) are built as options, **default OFF**. Every other item default ON as proposed. Order: spec order (lighting/atmosphere, materials, effects, post), except VU-18 (filmic tone mapping and grading) is first, so all later before/after captures are judged in the final look.
- Open questions of the audit, settled as proposed: Field renders as night, so "open terrain, day" is covered by Islands (sunset) only; effects are planned without the firing view (muzzle, tracer, decal judging waits for that separate issue).
- Performance budget: all visual upgrades together at most about 3 ms per frame on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %), counted against row Islands/RT of `docs/BENCHMARK.md` "Visual upgrade baseline (2026-12-25)" and the Field rows the same way. Default-off items (VU-04, VU-20) and non-RT-only items (VU-07, VU-08, VU-12, VU-17) do not count toward it on the reference machine. User decision 2026-12-26 (VU-10): the running limit is raised to 3.5 ms.
- Each effect switchable on its own (`RhiEnhancement`, Options > Enhancements, or the existing RT options), with a sensible default in code; its cost measured and documented in `docs/BENCHMARK.md`.
- Nothing may break on GPUs without ray tracing: the non-RT path must still look clearly better than before or at least unchanged. Non-RT is tested with `--env OPENW3D_RT=0` (a real device without ray queries, "Ray tracing: off (OPENW3D_RT=0)" in `vulkan.log`).
- No game data in the repo. Detail comes from the renderer and from data generated on the player's PC (like `setup/hd/`). Captures (TGA) never go into git.
- Visual issues (label `visual`) store before/after captures and `rendiff.py` reports in `~/renegade-captures/<issue-id>/{before,after,nort,rendiff}/` and log that path: `td log -i <issue-id> "captures: ~/renegade-captures/<issue-id>/"` (`.claude/orchestrator.md`).
- Each renderer change gets a dated section in `docs/RHI_DESIGN.md` (`## <Title> (<YYYY-MM-DD>)`) and a row in the `docs/BENCHMARK.md` table "Visual upgrade budget" (created by Task 1).
- After each verified step, commit a WIP state and write a `td log` (`.claude/orchestrator.md`).
- Python runs use `python -I`.

## How every visual task is verified (referenced as "the standard verification")

Every task from Task 2 on ends with these steps, with `<id>` its td issue id, `<vu>` its item (e.g. `vu18`), `<flag>` its command-line switch and `REF="--upscaler dlss --render-scale 0.67 --visual-defaults"`:

1. Build and deploy: `python -I tools/linux/rrtest.py build && python -I tools/linux/rrtest.py deploy`.
2. Before (the item off, everything else at code defaults): `python -I tools/linux/rrtest.py capture-set <vu>_before -- $REF <flag> off`.
3. After: `python -I tools/linux/rrtest.py capture-set <vu>_after -- $REF`. For effects items add `--only effects` to both and judge by eye (effects frames are not repeatable, `docs/BENCHMARK.md`).
4. Non-RT (only items that change the non-RT path, named in the task): `capture-set <vu>_nort_before --env OPENW3D_RT=0 -- $REF <flag> off` and `capture-set <vu>_nort_after --env OPENW3D_RT=0 -- $REF`.
5. Diffs: `diff-set <vu>_before <vu>_after --noise vu_base_rt vu_base_rt_noise`, `diff-set vu_base_rt <vu>_after`, `diff-set vu_base_nort <vu>_after` (and the non-RT pair). Expected: changes over noise only in the views the task names; no view black, NaN-speckled or unchanged where the task expects a change.
6. Bench, 60 s each, Islands at `beach_n` (`--map "C&C_Islands.mix" --views tests/render/visual_set/islands.views`) and Field at the spawn point (`--map "C&C_Field.mix"`), with and without the item: `bench <vu>_<islands|field>_<on|off> --map ... -- $REF [<flag> off]`. Cost = frame time on minus off, plus the item's own profile row from `summary.json`.
7. Copy the sets, diff reports and bench summaries to `~/renegade-captures/<id>/` and `td log` the path.
8. Docs: one row in `docs/BENCHMARK.md` "Visual upgrade budget" (item, cost Islands / Field in ms, running total, date, build hash) and the dated `docs/RHI_DESIGN.md` section (what it does, toggle and default, RT / non-RT behaviour, constants and why). If the running total goes over 3 ms, stop and log a blocker instead of committing.

## Review Focus

- A GPU without ray queries with RT options defaulting to on (VU-01, VU-02, VU-06, VU-09): no RT scene is built, nothing crashes, and the raster fallbacks (VU-07, VU-08, VU-12, VU-17) take over. Test: `Enhancement_Effective(...)` cases in `tests/ww3d2/EnhancementTableTests.cpp` (Task 1) plus each fallback task's non-RT capture.
- HDR switched off while FILMIC, LENS or bloom tuning is on: the LDR path must stay exactly as before, not crash. Test: `Filmic_Active(false, true) == false` (Task 2).
- Volumetric fog on together with aerial haze: haze must not be applied twice. Test: `Aerial_Haze_Active(true, true) == false` (Task 7).
- Readability in shade: darkened corners, sun shadows, dark grades and smoke must not hide a soldier. Tests: AO strength cap, shadow floor, grade black floor and smoke life cap in Tasks 2, 3, 4, 17 (`*_Floor` / `*_Cap` asserts with the values below).
- Render size changes (DLSS 67 %, native, odd sizes, window resize): half-resolution SSAO and shadow map resources are sized from the render size and recreated on resize. Tests: `Ssao_Size` and `Cascade_Splits` cases (Tasks 9, 10).

---

### Task 1: Table-driven enhancement options and `--visual-defaults`

Not a visual change; no captures. Prepares every later toggle.

**Files:**
- Create: `Code/ww3d2/rhi/rhi_enhancements.h` (portable, no Vulkan)
- Modify: `Code/ww3d2/rhi/rhi.h:422` (enum `RhiEnhancement`)
- Modify: `Code/Commando/useroptions.cpp:96-165` and `:258-275`, `Code/Commando/useroptions.h`
- Modify: `Code/Commando/renegadedialog.cpp:1645-1685`, `Code/Commando/renegadedialog.h`, `Code/Commando/dlgconfigvideotab.cpp:640-725`
- Modify: `docs/BENCHMARK.md` (new section "Visual upgrade budget"), `docs/RHI_DESIGN.md`
- Test: `tests/ww3d2/EnhancementTableTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces:
  - Enum, appended in this order (values only; each later task wires its own behaviour): `RhiEnhancement { ..., GRASS, FILMIC, CLOUDS, AERIAL_HAZE, SHADOW_MAPS, SCREEN_SPACE_AO, MATERIALS, DETAIL_TEXTURES, LENS, COUNT }`.
  - `struct RhiEnhancementInfo { RhiEnhancement which; const char *ini_key; const char *flag; bool default_on; bool needs_ray_query; bool restart; };` and `const RhiEnhancementInfo &Rhi_Enhancement_Info(RhiEnhancement which);`, `const RhiEnhancementInfo *Rhi_Enhancement_By_Flag(const char *flag);` (nullptr if unknown), in `rhi_enhancements.h`. Rows for all existing values keep today's INI keys, flags and defaults (`useroptions.cpp:96-120`); `needs_ray_query` true for `VOLUMETRIC_FOG`, `DYNAMIC_LIGHTS`, `EMISSIVE_LIGHTS`, `VOLUMETRIC_SMOKE`, false for the rest; `restart` false only for `MOTION_BLUR` and `DEPTH_OF_FIELD` (they apply at once today). New rows: `FILMIC "Filmic" "--filmic" on`, `CLOUDS "Clouds" "--clouds" on`, `AERIAL_HAZE "AerialHaze" "--aerial-haze" on`, `SHADOW_MAPS "ShadowMaps" "--shadow-maps" on`, `SCREEN_SPACE_AO "ScreenSpaceAO" "--ssao" on`, `MATERIALS "Materials" "--materials" on`, `DETAIL_TEXTURES "DetailTextures" "--detail-textures" on`, `LENS "Lens" "--lens" off`.
  - `bool Enhancement_Effective(bool option_on, bool needs_ray_query, bool has_ray_query);` in the same header: false when the item needs ray queries the device lacks.
  - Registry options for the new rows in `cUserOptions`, read in one loop over the table; the long `--bump-maps ... ? :` chain in `Parse_Command_Line` replaced by `Rhi_Enhancement_By_Flag`.
  - `--visual-defaults`: ignore the INI values of every table row and of the five RT options and `Debris`; use the code defaults. Later command-line flags still override. Used by every capture of this plan.
  - Dialog: the Enhancements tab gets a fourth group "Visual upgrade" with eight checkboxes at fixed slots (IDs `IDC_FILMIC_CHECK` ... `IDC_LENS_CHECK`, next free numbers after `IDC_GRASS_CHECK 1733` in `renegadedialog.h`); grow the dialog height (`0, 0, 265, 223`) as needed and move the restart note below. A checkbox is created hidden (`WS_VISIBLE` off) until the task that implements its effect turns it on, so the menu never shows an option that does nothing. (Done differently: the Enhancements page cannot grow, the options screen would clip it; the eight checkboxes live on their own tab "Visual upgrade", `IDD_CONFIG_VISUAL_UPGRADE`, added once a box is visible. See RHI_DESIGN.md "Enhancement options table".)
  - `docs/BENCHMARK.md` "Visual upgrade budget": header text (budget 3 ms against "Visual upgrade baseline (2026-12-25)", what counts) and the empty table `| Item | Toggle (default) | Islands ms | Field ms | Running total Islands / Field | Date | Build |`.

- [ ] **Step 1: Write the failing test** `tests/ww3d2/EnhancementTableTests.cpp` (register as `ww3d2_enhancement_table_tests` in `tests/CMakeLists.txt` with include dir `${code_dir}/ww3d2/rhi`):
  - every value `0..COUNT-1` has exactly one row, with non-empty unique `ini_key` and `flag`;
  - existing rows keep today's keys and defaults: `GRASS "Grass" "--grass" on`, `VOLUMETRIC_SMOKE "VolumetricSmoke" on`, `HDR "HDR" "--hdr" off`, `WATER "Water" "--water" off`;
  - new rows as listed above, `LENS` default off;
  - `Rhi_Enhancement_By_Flag("--ssao")->which == SCREEN_SPACE_AO`, `Rhi_Enhancement_By_Flag("--nope") == nullptr`;
  - `Enhancement_Effective(true, true, false) == false`, `Enhancement_Effective(true, true, true) == true`, `Enhancement_Effective(true, false, false) == true`, `Enhancement_Effective(false, false, true) == false`.

- [ ] **Step 2: Run it to verify it fails**

Run: `cmake --build build --config Release --target w3d_tests`
Expected: compile error, `rhi_enhancements.h` not found.

- [ ] **Step 3: Implement** the header, the enum values, the table-driven option loading and flag parsing, `--visual-defaults`, and the hidden dialog slots. The RT options and `Debris` are not in the table (they have their own setters); `--visual-defaults` handles them explicitly.

- [ ] **Step 4: Run the tests to verify they pass**

Run: `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release --output-on-failure`
Expected: all PASS.

- [ ] **Step 5: Check the game still starts with the same look.** `rrtest build && rrtest deploy && rrtest capture-set t01_check --only islands -- --upscaler dlss --render-scale 0.67`, then `diff-set vu_base_rt t01_check --noise vu_base_rt vu_base_rt_noise`. Expected: noise only (nothing changes without `--visual-defaults`). Open the Enhancements tab once with `rrtest` screenshot or by eye: layout intact, no new visible checkbox.

- [ ] **Step 6: Docs and commit.** RHI_DESIGN section "Enhancement options table (<date>)"; BENCHMARK section "Visual upgrade budget".

```bash
git add Code/ww3d2/rhi/rhi_enhancements.h Code/ww3d2/rhi/rhi.h Code/Commando tests/ww3d2/EnhancementTableTests.cpp tests/CMakeLists.txt docs/BENCHMARK.md docs/RHI_DESIGN.md
git commit -m "Enhancements: one options table, --visual-defaults, slots for the visual upgrade toggles"
```

### Task 2: VU-18 Filmic tone mapping and per-level colour grading

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_filmic.h`
- Modify: `Code/ww3d2/rhi/vulkan/shaders/hdr_tonemap.comp`, `Code/ww3d2/rhi/vulkan/vk_hdr.cpp:55-100` and the tone map dispatch (`HdrConstants`), `Code/ww3d2/rhi/vulkan/vk_device.h` (filmic members)
- Modify: `Code/Commando/renegadedialog.cpp` (show `IDC_FILMIC_CHECK`)
- Test: `tests/ww3d2/FilmicTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `RhiEnhancement::FILMIC`, `--filmic`, `--visual-defaults` (Task 1).
- Produces (later tasks capture in this look; Tasks 20 and 21 extend the same pass and push constants):
  - `struct Grade { float exposure, contrast, saturation, white_balance[3], black_floor; };`, `Grade Level_Grade(const char *map_name);` (case-insensitive match on the map file name, default grade for unknown maps), `float Filmic_Curve(float x);`, `bool Filmic_Active(bool hdr_on, bool filmic_on);` in `vk_filmic.h`.
  - `HdrConstants` grows by `float grade[4]` (contrast, saturation, black floor, curve on/off) and `float balance[4]` (white balance rgb, spare); the shader applies exposure, the filmic curve over the whole range instead of `shoulder()`, then saturation, contrast around mid-grey 0.18 and white balance. With FILMIC off it is today's shader output bit for bit.
  - Env overrides for tuning: `OPENW3D_FILMIC=0/1`, `OPENW3D_GRADE_SATURATION`, `OPENW3D_GRADE_CONTRAST`.
- Values: the curve is an ACES-style fitted filmic curve normalised so `Filmic_Curve(0) == 0`, monotonic, `Filmic_Curve(0.18)` between 0.16 and 0.20 (mid-grey keeps its brightness, so the 2002 content is not darkened), asymptote 1. Grades: default (saturation 0.85, contrast 1.10, neutral balance, black floor 0.02); `C&C_Islands` warmer (balance 1.04/1.0/0.94); `C&C_Field` and other night maps cooler and lifted toward deep-not-crushed (saturation 0.8, black floor 0.03); `C&C_Glacier_Flying` neutral-cool. The audit's finding 19 is the brief: tame the lime grass and orange sky, give Field real blacks without crushing them.

- [ ] **Step 1: Write the failing test** `tests/ww3d2/FilmicTests.cpp` (`ww3d2_filmic_tests`): `Filmic_Curve(0) == 0`; monotonic over 0..16 in 0.01 steps; `0.16 <= Filmic_Curve(0.18) <= 0.20`; `Filmic_Curve(16) < 1` and `> 0.97`; `Filmic_Active(false, true) == false`, `Filmic_Active(true, false) == false`, `Filmic_Active(true, true) == true`; `Level_Grade("c&c_islands.mix")` differs from `Level_Grade("unknown.mix")`; every grade has `black_floor >= 0.02` and `saturation >= 0.75` (readability floor).
- [ ] **Step 2: Run it to verify it fails** (`cmake --build build --config Release --target w3d_tests`: `vk_filmic.h` missing).
- [ ] **Step 3: Implement** the header, the shader change and the wiring; the map name comes from the level the renderer is told about at load (find the existing hook the sky/weather code uses for per-level data, `Combat/skyweather.cpp`, and pass the name through an `Rhi_Set_Level_Name(const char *)` setter if none exists). Show `IDC_FILMIC_CHECK`.
- [ ] **Step 4: Run the tests to verify they pass** (`w3d_tests` + `ctest`).
- [ ] **Step 5: Standard verification** with `<vu>=vu18`, `<flag>=--filmic`, all five entries, plus the non-RT pair (HDR works without RT). Extra by-eye check: units on `field/field_shadow_wall` and `interior/int_barracks_e` at least as visible as in `vu_base_rt`.
- [ ] **Step 6: Docs and commit** ("Filmic tone mapping and colour grading (<date>)"; BENCHMARK budget row).

```bash
git commit -m "Filmic tone mapping and per-level colour grading, on by default"
```

### Task 3: VU-01 RT ambient occlusion on by default, strength tuned for interiors

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_rt_defaults.h`
- Modify: `Code/Commando/useroptions.cpp` (`RayTracedAO` default 1), `Code/ww3d2/rhi/vulkan/vk_raytrace.cpp:424-447` (AO strength and radius)
- Test: `tests/ww3d2/RtDefaultsTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `Enhancement_Effective` (Task 1), `--visual-defaults`.
- Produces: `vk_rt_defaults.h` with `constexpr float RT_AO_STRENGTH`, `RT_AO_RADIUS`, `RT_AO_FLOOR` and `float Ao_Apply(float occlusion, float strength);` (result never below `RT_AO_FLOOR`). Tasks 4 and 8 add their constants to the same header and test file.
- Values: start from today's 0.6 strength; tune by eye on `interior/int_barracks_e`, `int_barracks_n`, `int_ref_corridor`, `islands/islands_shadow_wall`, `snow/snow_overhang_light`. `RT_AO_FLOOR` = 0.35: a fully occluded pixel keeps 35 % of its light (a soldier in a doorway stays visible).

- [ ] **Step 1: Write the failing test** `RtDefaultsTests.cpp` (`ww3d2_rt_defaults_tests`): `Ao_Apply(1.0f, RT_AO_STRENGTH) >= RT_AO_FLOOR` for occlusion 1 (fully blocked) at every strength 0..1; `Ao_Apply(0.0f, s) == 1.0f`; `RT_AO_FLOOR >= 0.35f`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement**: `RayTracedAO` default 1 (the RT options only act with ray queries, `RtEnabled` stays false without them); the AO apply in the lighting/composite shader respects the floor (pass it as a push constant or specialization constant beside the strength).
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu01`, `<flag>=--rt-ao`, plus one non-RT capture `--only interior --env OPENW3D_RT=0`: identical to `vu_base_nort` within noise (no crash, no RT scene in `vulkan.log`).
- [ ] **Step 6: Docs and commit** ("RT ambient occlusion by default (<date>)").

```bash
git commit -m "RT ambient occlusion on by default with an occlusion floor"
```

### Task 4: VU-02 RT sun shadows on by default, prelit strength raised

**Files:**
- Modify: `Code/Commando/useroptions.cpp` (`RayTracedShadows` default 1), `Code/ww3d2/rhi/vulkan/vk_device.h:990` (`RtShadowStrength` 0.5), `Code/ww3d2/rhi/vulkan/vk_rt_defaults.h`
- Test: `tests/ww3d2/RtDefaultsTests.cpp`

**Interfaces:**
- Consumes: `vk_rt_defaults.h` (Task 3).
- Produces: `constexpr float RT_SHADOW_STRENGTH` (replaces the 0.5 literal), `RT_SHADOW_FLOOR`, `float Shadow_Apply(float lit_fraction, float strength);` (never below the floor).
- Values: strength raised from 0.5 toward 0.7, chosen by eye on `islands/islands_nod_ref`, `islands_wf_exterior`, `islands_foliage` (grass takes the shadows), `field/field_shadow_wall`; `RT_SHADOW_FLOOR` = 0.3 (deep shade keeps 30 % of the colour: enemies stay visible).

- [ ] **Step 1: Write the failing tests**: `Shadow_Apply(0.0f, RT_SHADOW_STRENGTH) >= RT_SHADOW_FLOOR`; `Shadow_Apply(1.0f, s) == 1.0f`; `RT_SHADOW_STRENGTH > 0.5f`; `RT_SHADOW_FLOOR >= 0.3f`.
- [ ] **Step 2: Run them to verify they fail.**
- [ ] **Step 3: Implement** the default and the floor in the shadow apply.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu02`, `<flag>=--rt-shadows`; non-RT check as in Task 3 on `--only islands`.
- [ ] **Step 6: Docs and commit** ("RT sun shadows by default (<date>)").

```bash
git commit -m "RT sun shadows on by default, stronger on prelit geometry, with a shade floor"
```

### Task 5: VU-03 Clouds lit by the sun, own toggle

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_weather.cpp:160-200` (`CloudsOn` from `CLOUDS`, not from `VolumetricOn`), `Code/ww3d2/rhi/vulkan/shaders/sky_clouds.glsl`, `clouds.glsl`, `rt_weather.comp`
- Create: `Code/ww3d2/rhi/vulkan/vk_clouds.h`
- Modify: `Code/Commando/renegadedialog.cpp` (show `IDC_CLOUDS_CHECK`)
- Test: `tests/ww3d2/CloudsTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `RhiEnhancement::CLOUDS` (Task 1).
- Produces: `bool Clouds_On(bool clouds_option, bool has_ray_query);` (clouds drawn with or without RT; cloud shadows on the ground only with RT, because `rt_weather.comp` needs the RT scene), `void Cloud_Light(const float sun_color[3], float sun_elevation, float out_lit[3], float out_shade[3]);` (lit side takes the sun colour, shade side the sky colour; at sunset the lit side turns orange).
- Values: the audit's finding 5 is the brief: no dark grey-blue blotches on an orange sky, no hard noisy edges; a finer noise octave and softer coverage edge. On night maps (Field) the clouds stay dim and sparse (no bright busy pattern): `Cloud_Light` with sun elevation below 0 returns a lit colour no brighter than the sky colour.

- [ ] **Step 1: Write the failing test** `CloudsTests.cpp`: `Clouds_On(true, false) == true`, `Clouds_On(false, true) == false`; `Cloud_Light` with an orange sun (1.0, 0.55, 0.25) at elevation 0.05 gives a lit colour with `r > b`; with elevation -0.1 the lit colour's luminance <= the shade colour's luminance * 1.1.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement**: decouple clouds from fog (`OPENW3D_CLOUDS` keeps overriding), feed sun colour and elevation to `sky_clouds.glsl`, add the octave and edge softening; without ray queries the cloud noise image is still made and the sky shader runs, the ground shadow pass does not.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu03`, `<flag>=--clouds`, plus the non-RT pair (clouds now appear without RT). By eye: `islands/islands_sky_sun`, `islands_gdi_ref`, `field/field_sky`.
- [ ] **Step 6: Docs and commit** ("Clouds lit by the sun, own option (<date>)").

```bash
git commit -m "Clouds: lit by the sun colour, finer detail, own option, also without ray tracing"
```

### Task 6: VU-04 Volumetric fog quality 1 and haze share tuned (option, default off)

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_volumetric.cpp`, `shaders/rt_volumetric.comp`, `Code/ww3d2/rhi/vulkan/vk_volumetric_quality.h`
- Test: `tests/ww3d2/VolumetricQualityTests.cpp`

**Interfaces:**
- Consumes: Task 5 (fog no longer brings the clouds).
- Produces: `float Fog_Density_Near(float distance_m);` in `vk_volumetric_quality.h`: density scale near the player, 0 at 0 m rising to 1 at 40 m (fog never veils a unit next to the player).
- Defaults stay: `VolumetricFog` off, `VolumetricFogQuality` 2 in the INI; only the look at quality 1 to 3 changes (light shafts in the snow cave and lamp halos at Field, finding 6; haze share tuned so it matches Task 7's aerial haze when both are compared).

- [ ] **Step 1: Write the failing test** in `VolumetricQualityTests.cpp`: `Fog_Density_Near(0) == 0`, `Fog_Density_Near(40) == 1`, monotonic in between; existing quality asserts unchanged.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the near-player density ramp and the haze share.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification**, inverted because the default is off: before `-- $REF --volumetric-fog on` on the parent commit's build, after the same on this build; bench on vs off at quality 1. Not counted in the budget (default off); still record the cost row, marked "option, default off". By eye: `snow/snow_overhang_light`, `snow_agt`, `field/field_obelisk`.
- [ ] **Step 6: Docs and commit** ("Volumetric fog: near-player ramp and haze share (<date>)").

```bash
git commit -m "Volumetric fog: no fog right at the player, haze share tuned (option, off by default)"
```

### Task 7: VU-05 Aerial perspective (analytic distance and height haze)

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_haze.h`, `Code/ww3d2/rhi/vulkan/vk_haze.cpp`, `Code/ww3d2/rhi/vulkan/shaders/aerial_haze.comp`
- Modify: `Code/ww3d2/rhi/vulkan/vk_device.h`, the frame graph where post passes run before tone mapping (`vk_post.cpp` / `vk_hdr.cpp`), the shader list in `Code/ww3d2/CMakeLists.txt` (or wherever `hdr_tonemap.comp` is listed), `Code/Commando/renegadedialog.cpp` (show `IDC_AERIAL_HAZE_CHECK`)
- Test: `tests/ww3d2/HazeTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `RhiEnhancement::AERIAL_HAZE`; the depth buffer and the sun direction and colour the weather and fog code already use.
- Produces: `bool Aerial_Haze_Active(bool haze_option, bool fog_running);` (false while volumetric fog runs: it already has haze), `float Haze_Amount(float distance_m, float height_m, float density);` (`1 - exp(-density * distance * height_falloff)`), `constexpr float HAZE_MAX_AT_100M = 0.25f`.
- Behaviour: one full-screen compute pass at render resolution on the HDR image, after world lighting and before tone mapping; colour from sky horizon colour plus forward scattering toward the sun (warmer toward a low sun). Same pass with and without RT. Sky pixels (depth at far plane) untouched.

- [ ] **Step 1: Write the failing test** `HazeTests.cpp`: `Aerial_Haze_Active(true, true) == false`, `Aerial_Haze_Active(true, false) == true`; `Haze_Amount(0, h, d) == 0`; monotonic in distance; at the default density `Haze_Amount(100, 0, d) <= HAZE_MAX_AT_100M` (units at 100 m stay visible); `Haze_Amount(2000, 0, d) > 0.5`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the pass and its wiring (skipped when HDR is off; the LDR path then has no haze, documented).
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu05`, `<flag>=--aerial-haze`, plus the non-RT pair. By eye: `islands/islands_distance_haze`, `islands_beach_n`, `field/field_distance_haze`, `snow/snow_distance`.
- [ ] **Step 6: Docs and commit** ("Aerial perspective (<date>)").

```bash
git commit -m "Aerial perspective: distance and height haze from depth, with and without ray tracing"
```

### Task 8: VU-06 RT indirect light on by default, tuned for interiors

**Files:**
- Modify: `Code/Commando/useroptions.cpp` (`RayTracedGI` default 1), `Code/ww3d2/rhi/vulkan/vk_raytrace.cpp:455-460`, `Code/ww3d2/rhi/vulkan/vk_rt_defaults.h`
- Test: `tests/ww3d2/RtDefaultsTests.cpp`

**Interfaces:**
- Consumes: `vk_rt_defaults.h` (Tasks 3, 4).
- Produces: `constexpr float RT_GI_STRENGTH`, `RT_GI_RANGE` (replace the literals in `vk_raytrace.cpp`).
- Values: tune strength and range by eye on `interior/int_barracks_door_in`, `int_barracks_far`, `int_wf_mct`, `int_nodref_mct` (doorway light on the floor, lamps light the room) without washing out outdoor contrast on `islands/islands_nod_ref`.

- [ ] **Step 1: Write the failing test**: `RT_GI_STRENGTH > 0.0f && RT_GI_STRENGTH <= 1.0f`; `RT_GI_RANGE >= 10.0f`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the default and constants.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu06`, `<flag>=--rt-gi`; non-RT check on `--only interior` as in Task 3.
- [ ] **Step 6: Docs and commit** ("RT indirect light by default (<date>)").

```bash
git commit -m "RT indirect light on by default, tuned for interiors"
```

### Task 9: VU-07 Sun shadow maps for GPUs without RT

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_shadowmap.h`, `Code/ww3d2/rhi/vulkan/vk_shadowmap.cpp`, depth-only caster pipeline and the sampling in `shaders/ffp.frag` (behind a specialization constant, so the lean variant is untouched when off)
- Modify: `Code/ww3d2/rhi/vulkan/vk_device.h`, `vk_draw.cpp` (record casters), `Code/Commando/renegadedialog.cpp` (show `IDC_SHADOW_MAPS_CHECK`)
- Test: `tests/ww3d2/ShadowMapTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `RhiEnhancement::SHADOW_MAPS` with `needs_ray_query` false but used only when `!RayTracingSupported || !Rt_Lighting_On()` (RT shadows win); `RT_SHADOW_STRENGTH` and `RT_SHADOW_FLOOR` (Task 4) so both paths look alike.
- Produces: `void Cascade_Splits(float near_m, float far_m, int count, float lambda, float out_splits[]);` (practical split scheme), `int Shadow_Map_Size(int render_height);` (2048 at render height <= 1080, 4096 above), `constexpr int SHADOW_CASCADES = 3`, `constexpr float SHADOW_DISTANCE = 150.0f`.
- Behaviour: 3 cascades over 150 m from the sun direction, PCF soft filter, static and dynamic casters (buildings, rocks, trees, vehicles, soldiers), resources recreated on resize.

- [ ] **Step 1: Write the failing test** `ShadowMapTests.cpp`: `Cascade_Splits(0.5, 150, 3, 0.7, s)` gives strictly increasing splits ending at 150; `s[0] < 25`; `Shadow_Map_Size(960) == 2048`, `Shadow_Map_Size(1440) == 4096`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the pass, caster recording and sampling.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu07` on the **non-RT pair only** (`--env OPENW3D_RT=0`, `<flag>=--shadow-maps`), `--only islands --only field`; check RT runs are unchanged (`capture-set vu07_rt -- $REF` vs the Task 8 after-set: noise only). Bench with `OPENW3D_RT=0`; budget row marked "non-RT only, not counted". By eye: `islands/islands_nod_ref`, `islands_wf_exterior` against `vu_base_rton` (the RT look to match).
- [ ] **Step 6: Docs and commit** ("Sun shadow maps without ray tracing (<date>)").

```bash
git commit -m "Cascaded sun shadow maps for GPUs without ray tracing"
```

### Task 10: VU-08 Screen-space AO for GPUs without RT

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_ssao.h`, `vk_ssao.cpp`, `shaders/ssao.comp`, `shaders/ssao_blur.comp`
- Modify: `vk_device.h`, the frame graph (after the world, before haze and tone map), `Code/Commando/renegadedialog.cpp` (show `IDC_SCREEN_SPACE_AO_CHECK`)
- Test: `tests/ww3d2/SsaoTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `RhiEnhancement::SCREEN_SPACE_AO`, used only when RT AO is not running; `RT_AO_FLOOR` (Task 3).
- Produces: `void Ssao_Size(int render_w, int render_h, int *w, int *h);` (half, rounded up), `float Ssao_Radius_Pixels(float radius_m, float depth_m, float proj_scale);`.
- Behaviour: GTAO-style horizon search at half resolution, depth-aware blur, upsampled and applied to ambient/prelit light only (not to emissive, sprites, HUD), respecting `RT_AO_FLOOR`.

- [ ] **Step 1: Write the failing test** `SsaoTests.cpp`: `Ssao_Size(2293, 960)` gives `1147 x 480`; `Ssao_Size(1, 1)` gives `1 x 1`; `Ssao_Radius_Pixels` shrinks with depth.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the passes, resize handling and apply.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** on the non-RT pair (`<flag>=--ssao`), all static entries; RT runs unchanged. Budget row "non-RT only". By eye: `interior/int_barracks_e`, `islands/islands_shadow_wall`, `snow/snow_overhang_light` against `vu_base_rton`.
- [ ] **Step 6: Docs and commit** ("Screen-space AO without ray tracing (<date>)").

```bash
git commit -m "Screen-space ambient occlusion for GPUs without ray tracing"
```

### Task 11: VU-09 RT water on by default

**Files:**
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h` (`WATER` default on), `Code/Commando/useroptions.cpp` if the registry default is separate
- Test: `tests/ww3d2/EnhancementTableTests.cpp`

**Interfaces:**
- Consumes: Task 1 table.
- Produces: `WATER` default on. Task 14 adds the raster variant under the same toggle.

- [ ] **Step 1: Change the test**: `WATER` row default on, `needs_ray_query` false (the RT path runs with ray queries; Task 14 adds the raster path, until then the option does nothing without them).
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the default.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu09`, `<flag>=--water`, `--only islands`; non-RT check: unchanged against `vu_base_nort`. By eye: `islands/islands_shore_water`, `islands_beach_n`.
- [ ] **Step 6: Docs and commit** ("RT water by default (<date>)").

```bash
git commit -m "RT water on by default where ray tracing exists"
```

### Task 12: VU-10 Generated materials in shading (roughness, metalness)

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_materials.h`
- Modify: `Code/ww3d2/rhi/vulkan/vk_raytrace.cpp:110-140` (`Rt_Materials_On` follows `MATERIALS`; `OPENW3D_RT_MATERIALS` stays an override), `vk_resources.cpp` (per-texture roughness/metalness to the draw), `shaders/ffp.frag` and `ffp_common.glsl` (specular lobe on lit and prelit surfaces), `Code/Commando/renegadedialog.cpp` (show `IDC_MATERIALS_CHECK`)
- Test: `tests/ww3d2/MaterialsTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `RhiEnhancement::MATERIALS`; `HDTextures::Find_Material(name, &roughness, &metalness, &ao)` and `Data/HD/materials/materials.txt` (made by `hdtex/build_materials.py` with the HD pack on the player's PC).
- Produces: `float Specular_Ggx(float n_dot_h, float n_dot_l, float n_dot_v, float roughness, float f0);` CPU reference of the shader lobe; `float Material_F0(float metalness, float albedo_luma);` (0.04 dielectric to albedo for metal). Missing materials file or texture without entry: no specular term (today's look).
- Behaviour: metal catches the low sun on Islands, concrete stays matte; the RT reflection class uses the same materials (as `OPENW3D_RT_MATERIALS=1` does today).
- Changed by user decision 2026-12-26: the per-texture averages were not visible by eye, so the shading reads the per-pixel `<stem>_mat.png` maps (R roughness, G metalness, B AO) as a texture (decoded by `vk_png.h`); without the maps the look stays as before.

- [ ] **Step 1: Write the failing test** `MaterialsTests.cpp`: `Specular_Ggx` peaks at `n_dot_h == 1` and falls off faster for roughness 0.2 than for 0.8; never negative; `Material_F0(0, x) == 0.04f`; `Material_F0(1, 0.7f) == 0.7f`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the wiring and the lobe (behind a specialization constant so the lean plain-draw variant, RHI_DESIGN "Lean FFP fragment shader", stays lean when off).
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu10`, `<flag>=--materials`, plus the non-RT pair. By eye: `islands/islands_gdi_ref`, `islands_wf_exterior`, `field/field_agt_tower`, `snow/snow_gdi_ref`. Check `vulkan.log` for the number of textures with a material; with the HD pack absent (`--hd-textures off`) no change against before.
- [ ] **Step 6: Docs and commit** ("Generated materials in shading (<date>)").

```bash
git commit -m "Generated materials drive a specular term on lit and prelit surfaces"
```

### Task 13: VU-11 Close-range detail textures by surface type

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_detail.h`; generator `hdtex/build_detail.py` (or the existing HD pack script's place under `setup/hd/`), with its Python test under `tests/linux/`
- Modify: `vk_resources.cpp` (load the detail tiles, map surface type to tile), `shaders/ffp.frag` (blend under 15 m; builds on the existing `Texture::Detail` repetition, `vk_device.h:145`), `Code/Commando/renegadedialog.cpp` (show `IDC_DETAIL_TEXTURES_CHECK`)
- Test: `tests/ww3d2/DetailTests.cpp`, `tests/linux/test_build_detail.py`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `RhiEnhancement::DETAIL_TEXTURES`; surface types (`SURFACE_TYPE_*`, `w3d_file.h:1035`) or the texture name heuristics already used for `Texture::Detail`.
- Produces: `float Detail_Blend(float distance_m);` (1 at 0 m, 0 at `DETAIL_FADE_END = 15.0f`, smooth), `int Detail_Tile_For(int surface_type);` (-1 for none). Tiles: gravel/dirt, rock, sand, snow, ice, concrete; generated procedurally on the player's PC into `Data/HD/detail/` (no game data in the repo, no downloaded art). Missing tiles: no blend.
- Snow and ice get the snow tile's sparkle and a slight blue in shade (finding 11) through the tile, not a separate pass.

- [ ] **Step 1: Write the failing tests**: `Detail_Blend(0) == 1`, `Detail_Blend(15) == 0`, monotonic; `Detail_Tile_For(SURFACE_TYPE_GRASS)` is a tile or -1 by the table you choose, `Detail_Tile_For(SURFACE_TYPE_SNOW...)` the snow tile; Python test: the generator writes six tileable images of the configured size whose left and right edges match (seamless).
- [ ] **Step 2: Run them to verify they fail.**
- [ ] **Step 3: Implement** the generator, the loader and the blend; hook the generator into the same setup step that builds the HD pack.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu11`, `<flag>=--detail-textures`, plus the non-RT pair. By eye: `field/field_ground_closeup`, `snow/snow_ground_closeup`, `islands/islands_cliff_rock`, `islands_shore_water` (sand).
- [ ] **Step 6: Docs and commit** ("Close-range detail textures (<date>)").

```bash
git commit -m "Close-range detail textures for ground, rock, sand, snow and ice, generated on the player's PC"
```

### Task 14: VU-12 Raster water for GPUs without RT

**Files:**
- Modify: `shaders/ffp.frag` (water branch without ray queries: Fresnel sky reflection, depth-based shore foam and colour), `vk_water.cpp` (enable the raster variant when `WATER` is on and there are no ray queries)
- Create: `Code/ww3d2/rhi/vulkan/vk_water_raster.h`
- Test: `tests/ww3d2/WaterRasterTests.cpp`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `WATER` default on (Task 11), aerial haze sky colour (Task 7) for the reflected sky.
- Produces: `float Water_Fresnel(float n_dot_v);` (Schlick, f0 0.02), `float Shore_Foam(float water_depth_m);` (1 at 0 m, 0 beyond 1.5 m).

- [ ] **Step 1: Write the failing test**: `Water_Fresnel(1) == 0.02f` (within 1e-4), `Water_Fresnel(0) == 1`; `Shore_Foam(0) == 1`, `Shore_Foam(1.5f) == 0`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the raster variant.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** on the non-RT pair only, `--only islands`; RT runs unchanged. Budget row "non-RT only". By eye: `islands/islands_shore_water` against the Task 11 RT look.
- [ ] **Step 6: Docs and commit** ("Raster water without ray tracing (<date>)").

```bash
git commit -m "Raster water shading for GPUs without ray tracing"
```

### Task 15: VU-13 Weapon lights for heavy explosions

**Files:**
- Modify: `Code/Combat/transientlights.cpp:267-292` (`Add_Explosion` radius and colour scale)
- Create: `Code/Combat/transientlights_scale.h` (portable)
- Test: `tests/Combat/TransientLightsScaleTests.cpp` (new folder; register in `tests/CMakeLists.txt` with include dir `${code_dir}/Combat`)

**Interfaces:**
- Consumes: `TransientLights::Add_Explosion(pos, name, damage_radius, model)`.
- Produces: `float Explosion_Light_Radius(float damage_radius);` (today `clamp(damage_radius * 3, 8, 30)`; heavy blasts larger, upper cap raised to 45 m), `float Explosion_Light_Gain(float damage_radius);` (1 for small, up to a capped 2.5 for heavy), `float Explosion_Light_Life(float damage_radius);` (today's `0.35 + min(r, 10) * 0.04`). The ion cannon's 170 m stays.

- [ ] **Step 1: Write the failing test**: `Explosion_Light_Radius(1) == 8`; `Explosion_Light_Radius(5) == 15` (unchanged small/medium); `Explosion_Light_Radius(15) > 30` and `<= 45`; `Explosion_Light_Gain(1) == 1`; `Explosion_Light_Gain(100) <= 2.5f`; monotonic.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the scale functions and use them in `Add_Explosion`.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu13`, `--only effects`; VU-13 has no switch of its own (it tunes `DynamicLights`), so before = the parent commit's build with the same arguments. By eye: `effects/seq_003`, `seq_006` (gravel and building lit by the blast).
- [ ] **Step 6: Docs and commit** ("Stronger lights for heavy explosions (<date>)").

```bash
git commit -m "Weapon lights: heavy explosions light a larger area, capped"
```

### Task 16: VU-14 Fire core and HDR white blend

**Files:**
- Modify: `shaders/fire.glsl` (`fire_color` core brightness), `vk_hdr.cpp` (white blend `params.w`), `Code/ww3d2/rhi/vulkan/vk_filmic.h`
- Test: `tests/ww3d2/FilmicTests.cpp`

**Interfaces:**
- Consumes: the filmic pass (Task 2).
- Produces: `constexpr float FIRE_CORE_MAX`, `constexpr float HDR_WHITE_BLEND` in `vk_filmic.h`; `float White_Blend(float max_channel, float blend);` CPU reference of the shader's excess-to-white mix.

- [ ] **Step 1: Write the failing test**: a fire core colour at `FIRE_CORE_MAX` (e.g. 1.0, 0.6, 0.25 scaled) through `Filmic_Curve` and `White_Blend` keeps `r - b > 0.15` (structure and colour in the core, no white disc).
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the constants in the shader and HDR pass.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu14`, `--only effects`, before = parent commit's build. By eye: `effects/seq_000`, `seq_001`, `seq_004`, `seq_005`. Non-RT: one `--only effects --env OPENW3D_RT=0` run, sprites not whiter than before.
- [ ] **Step 6: Docs and commit** ("Fire core and white blend (<date>)").

```bash
git commit -m "Fire core keeps structure: lower core brightness and white blend"
```

### Task 17: VU-15 Debris on by default, also from heavy explosions

**Files:**
- Modify: `Code/Commando/useroptions.cpp` (`Debris` default 1), `Code/Combat/debrismgr.cpp` (`On_Explosion`: small count from heavy non-vehicle explosions), `Code/Combat/debrismgr.h` (comment "Off by default" updated)
- Create: `Code/Combat/debris_rules.h`
- Test: `tests/Combat/DebrisRulesTests.cpp`

**Interfaces:**
- Consumes: `DebrisManager::On_Explosion(id, pos, damage_radius)`, `Spawn(...)`.
- Produces: `int Debris_Count(bool vehicle_death, float damage_radius);` (vehicle deaths as today; non-vehicle 0 below damage radius 4 m, 2 to 4 chunks above), `constexpr int DEBRIS_MAX_LIVE`.

- [ ] **Step 1: Write the failing test**: `Debris_Count(false, 2) == 0`; `2 <= Debris_Count(false, 8) <= 4`; vehicle count unchanged from today's value; `DEBRIS_MAX_LIVE` > 0.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** and respect the live cap (oldest sinks first).
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu15`, `<flag>=--debris`, `--only effects`; bench a fight (`docs/BENCHMARK.md` "A heavier fight") on and off: cost within noise.
- [ ] **Step 6: Docs and commit** ("Debris by default (<date>)", in RHI_DESIGN only if the renderer changed, else in the gameplay-side notes the debris feature already has).

```bash
git commit -m "Explosion debris on by default, a few chunks from heavy explosions too"
```

### Task 18: VU-16 Lingering smoke column after heavy explosions

**Files:**
- Modify: `Code/Combat/blasteffects.cpp` (spawn the column), the smoke source it feeds (`vk_smoke.cpp` through the existing particle path)
- Create: `Code/Combat/smoke_column.h`
- Test: `tests/Combat/SmokeColumnTests.cpp`

**Interfaces:**
- Consumes: the volumetric smoke path (`VOLUMETRIC_SMOKE`, RT) and the sprite smoke path without RT.
- Produces: `struct SmokeColumn { float life_s, rise_mps, radius_m, darkness; };`, `bool Smoke_Column_For(float damage_radius, SmokeColumn *out);` (false below damage radius 4 m), `constexpr int SMOKE_COLUMNS_MAX = 3`, `constexpr float SMOKE_COLUMN_LIFE_MAX = 12.0f`.
- Readability: short life, rises away from the ground, thinner at the base after 2 s.

- [ ] **Step 1: Write the failing test**: `Smoke_Column_For(2, &c) == false`; `Smoke_Column_For(8, &c) == true` with `c.life_s <= SMOKE_COLUMN_LIFE_MAX` and `c.rise_mps > 0`; `SMOKE_COLUMNS_MAX == 3`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the spawn with the column cap (a new one replaces the oldest).
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** with `<vu>=vu16`, `--only effects`, before = parent build; one non-RT effects run (sprites). By eye: `effects/seq_007` and later frames. Bench the heavy fight: within 0.2 ms.
- [ ] **Step 6: Docs and commit** ("Smoke column after heavy explosions (<date>)").

```bash
git commit -m "Lingering smoke column after heavy explosions"
```

### Task 19: VU-17 Lit, soft smoke and fire sprites without RT

**Files:**
- Modify: `shaders/ffp.frag` / `ffp_particle.vert` (particle lighting from sun and ambient without the RT scene), `vk_device.cpp` or the soft particle setup (enable the raster lighting when `SOFT_PARTICLES` is on and there are no ray queries)
- Test: `tests/ww3d2/EnhancementTableTests.cpp` (or a small `ParticleLightTests.cpp` for the lighting helper)

**Interfaces:**
- Consumes: `SOFT_PARTICLES`; sun direction and colour.
- Produces: `float Particle_Sun_Term(float n_dot_l_approx, float density);` (back-lit rim brighter than the body, never above 1.5).

- [ ] **Step 1: Write the failing test** for `Particle_Sun_Term`: in 0..1.5; larger for thin than for dense particles at the same angle.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the raster particle lighting.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification** on the non-RT pair only, `--only effects`; RT unchanged. Budget row "non-RT only".
- [ ] **Step 6: Docs and commit** ("Lit particles without ray tracing (<date>)").

```bash
git commit -m "Lit, soft smoke and fire sprites for GPUs without ray tracing"
```

### Task 20: VU-19 Bloom tuning

**Files:**
- Modify: `vk_hdr.cpp` (`HdrBloomStrength`, `HdrBloomThreshold` defaults), `Code/ww3d2/rhi/vulkan/vk_filmic.h`
- Test: `tests/ww3d2/FilmicTests.cpp`

**Interfaces:**
- Consumes: Tasks 2 and 16.
- Produces: `constexpr float BLOOM_STRENGTH`, `BLOOM_THRESHOLD` in `vk_filmic.h` used as the defaults (env overrides stay).
- Values: lamps and screens get a visible glow (`field/field_sky`, `interior/int_nodref_mct`), explosion cores do not bloom into a disc (`effects/seq_001`).

- [ ] **Step 1: Write the failing test**: `BLOOM_THRESHOLD >= 1.0f` (unlit 2002 content below 1 never blooms); `BLOOM_STRENGTH` within 0.05..0.5.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement** the constants.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification**, before = parent build, all entries, plus the non-RT pair.
- [ ] **Step 6: Docs and commit** ("Bloom tuning (<date>)").

```bash
git commit -m "Bloom: lamps and screens glow, explosion cores stay controlled"
```

### Task 21: VU-20 Subtle lens: vignette and film grain (option, default off)

**Files:**
- Modify: `shaders/hdr_tonemap.comp` (vignette and grain after grading, before the clamp), `vk_hdr.cpp` (push constants), `Code/ww3d2/rhi/vulkan/vk_filmic.h`, `Code/Commando/renegadedialog.cpp` (show `IDC_LENS_CHECK`)
- Test: `tests/ww3d2/FilmicTests.cpp`

**Interfaces:**
- Consumes: `RhiEnhancement::LENS` (default off, Task 1); the tone map pass (Task 2). The HUD is drawn after this pass, so grain never covers it.
- Produces: `float Vignette(float r_norm);` (1 at the centre, `>= 0.85` at the corners), `constexpr float GRAIN_AMPLITUDE` (`<= 0.015`). (Done differently: not in `hdr_tonemap.comp` but in its own pass `lens.comp` / `vk_lens.cpp` after the upscaler and the sharpening, because a temporal upscaler averages away grain that changes every frame. See RHI_DESIGN.md "Vignette and film grain".)

- [ ] **Step 1: Write the failing test**: `Vignette(0) == 1`; `Vignette(1) >= 0.85f`; monotonic; `GRAIN_AMPLITUDE <= 0.015f`.
- [ ] **Step 2: Run it to verify it fails.**
- [ ] **Step 3: Implement**; grain is animated per frame from a hash of pixel and frame index.
- [ ] **Step 4: Run the tests to verify they pass.**
- [ ] **Step 5: Standard verification**, inverted (default off): before `-- $REF`, after `-- $REF --lens on`; budget row "option, default off". Grain makes every pixel differ: judge the diff by eye and by mean error, not by changed %.
- [ ] **Step 6: Docs and commit** ("Vignette and film grain (<date>)").

```bash
git commit -m "Lens option: subtle vignette and film grain, off by default"
```

### Task 22: Whole-set verification and budget check

Not a feature; the closing check the user judges by eye.

**Files:**
- Modify: `docs/BENCHMARK.md` (section "Visual upgrade result (<date>)"), `docs/visual-audit.md` (one line per finding: fixed by VU-xx, partly, or open)

**Interfaces:**
- Consumes: every earlier task.

- [ ] **Step 1: Capture the final look**: `capture-set vu_final -- $REF` and `capture-set vu_final_nort --env OPENW3D_RT=0 -- $REF`; `diff-set vu_base_rt vu_final`, `diff-set vu_base_nort vu_final_nort`. Expected: exit 0; every view changed where the audit named a finding.
- [ ] **Step 2: Bench** Islands and Field, `vu_final_<map>` with `$REF` and `vu_final_<map>_nort` with `OPENW3D_RT=0`, 60 s each. Expected: Islands and Field frame time at most the baseline rows plus 3 ms; non-RT not slower than baseline plus the non-RT-only items' recorded costs.
- [ ] **Step 3: Write** "Visual upgrade result": the four bench rows against the baseline, the sum of the budget table against the measured total, and side-by-side PNG pairs (baseline vs final) for the user in `~/renegade-captures/<id>/final/` (one per finding view). Update `docs/visual-audit.md` with the per-finding status.
- [ ] **Step 4: Copy and log** the captures (`td log -i <id> "captures: ~/renegade-captures/<id>/"`).
- [ ] **Step 5: Commit**

```bash
git add docs/BENCHMARK.md docs/visual-audit.md
git commit -m "Benchmark: visual upgrade result against the baseline and the 3 ms budget"
```
