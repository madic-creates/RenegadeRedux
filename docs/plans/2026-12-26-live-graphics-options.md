# Live Graphics Options Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Graphics options (every `RhiEnhancement`, the volumetric fog quality, the five RT options, upscaler type and mode, render scale, HDR/bloom, plus HD textures and lit decals) apply when the options screen closes, without restarting the game, in the main menu and mid-match; only the options that really cannot change live keep the restart note.

**Architecture:** Today every renderer option is read once in `Device::Create_Draw_Resources` (`Code/ww3d2/rhi/vulkan/vk_draw.cpp:458-618`) and its feature `Create_*` / `Destroy_*` pairs; no option needs a new `VkDevice`, and every image sized by the render resolution already re-creates itself through its `Ensure` check. The plan adds a portable option model (`rhi_live_options.h`: snapshot of all option values and a pure function that maps "what changed" to "which resource groups to rebuild"), a new `RhiDevice::ApplyOptions` that waits for the GPU and re-runs only the affected `Destroy_*` / `Create_*` pairs, and a game-side `LiveOptions` queue that the option tabs fill on close and the main loop executes at its existing safe point (next to `DlgConfigVideoTabClass::Apply_Pending_Resolution`, `Code/Commando/mainloop.cpp:164`), with a one-frame "please wait" text. Overrides from the command line or the environment are tracked so their controls are greyed out. A test hook `OPENW3D_TEST_OPTION` and a new `rrtest.py live-check` subcommand toggle an option mid-run and compare the result with a fresh start.

**Tech Stack:** C++20, Vulkan 1.3 (ray queries where present), wwui dialogs, ctest (portable header tests), Python 3 (`tools/linux/rrtest.py`, `unittest` in `tools/linux/test_rrtest.py`), `tests/render/rendiff.py`, Proton.

**Spec:** `docs/specs/live-graphics-options.md`. Option inventory this plan is built on: td log of td-9188ec (2026-12-26) and the file:line references in the tasks below.

## Global Constraints

- Apply on closing the options screen (it has only a Back button; the tabs write their values in `On_Destroy`, `Code/Commando/dlgconfigvideotab.cpp:715-803` and `:847-857`), not per checkbox. Works in the main menu and mid-match; in multiplayer client-side only, nothing goes over the network.
- Hitch per apply: at most about 2 s on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %), with a "please wait" text shown while it runs.
- Live: every `RhiEnhancement`, `VolumetricFogQuality`, RT shadows / AO / AO strength / reflections / GI / relight, upscaler type and mode (DLAA included), render scale, HDR/bloom, `HDTextures`, `LitDecals`.
- Restart-only, with reason (the split this plan decides, spec decision 3 and 6): resolution, window mode, vsync and display HDR (swapchain topic, out of scope); Reflex and raw mouse (unchanged); switching to DLSS when Streamline was not loaded at start (`OPENW3D_STREAMLINE=0` or no Streamline DLL: its interposer must see `vkCreateInstance`, `vk_device.cpp:172`).
- A value forced by a command-line flag or an environment variable: its control is greyed out and shows the forced value, a hint says it is set by the command line or environment, and closing the screen neither writes it to the INI nor changes it. Overrides keep precedence as today. INI keys and saving otherwise unchanged.
- A live re-init that fails: that feature is switched off (`Rhi_Set_Enhancement(which, false)` or upscaler `TAAU`) and a short message names it. No silent revert to the old value. The INI keeps what the player chose.
- Every `RhiEnhancement` keeps its own toggle and its code default.
- Verification bar: live-toggled frame vs fresh-start frame within the noise of two fresh starts plus a tolerance (Task 3 `live_verdict`), every wired feature visibly changes the frame when toggled, zero Vulkan validation errors (`OPENW3D_VK_VALIDATION=1`, `vulkan.log`), no growth of GPU memory or image count over 20 toggles.
- Visual issues (label `visual`): captures and reports in `~/renegade-captures/<issue-id>/` and the path logged with `td log -i <issue-id> "captures: ~/renegade-captures/<issue-id>/"` (`.claude/orchestrator.md`). Captures (TGA) never go into git.
- Each renderer change gets a dated section in `docs/RHI_DESIGN.md` (`## <Title> (2026-12-<DD>)`).
- After each verified step, commit a WIP state and write a `td log`.
- Python runs use `python -I`.

## How a live task is verified (referenced as "the live check")

From Task 3 on, with `<id>` the task's td issue, `<key>` an INI key (`cUserOptions` name, e.g. `Hdr`, `RayTracedGI`, `Upscaler`) and `REF="--upscaler dlss --render-scale 0.67 --visual-defaults"`:

1. Build and deploy: `python -I tools/linux/rrtest.py build && python -I tools/linux/rrtest.py deploy`.
2. For each option the task names, both directions: `python -I tools/linux/rrtest.py live-check <key> <on-value> --from <off-value> --out ~/renegade-captures/<id>/<key>_on -- $REF` and the reverse (`<off-value> --from <on-value>`), on `C&C_Islands.mix` views `tests/render/visual_set/islands.views` (default of `live-check`).
3. Expected: exit 0, `verdict.json` says `match: true` and `visible: true` (or `visible: false` only for options the task says change nothing on that map), `validation_errors: 0`, `apply_ms <= 2000`.
4. Leak run, once per task over its options: `python -I tools/linux/rrtest.py live-check <key> <v> --from <w> --repeat 20 --out ~/renegade-captures/<id>/<key>_leak -- $REF`; expected `leak: false` in `verdict.json`.
5. Non-RT run for RT-related options (`--env OPENW3D_RT=0`): exit 0, no crash, `visible: false` accepted.
6. `td log -i <id> "captures: ~/renegade-captures/<id>/"` and a dated `docs/RHI_DESIGN.md` section.

## Review Focus

- An RT option or an RT-only enhancement (`needs_ray_query`) switched on on a device without ray queries (`OPENW3D_RT=0`): apply does nothing for it, no RT resources are created, nothing crashes, no failure message (it is "effective off", as at start). Test: `Live_Rebuild_Set` with `has_ray_query=false` (Task 1) and the non-RT live check of Task 4.
- Opening the options mid-match in multiplayer (the game does not pause) and closing them: the apply runs between frames on the main thread, the network keeps going, and a ~2 s hitch does not drop the connection. Test: Task 7, step "multiplayer".
- Closing the options without changing anything: no wait, no "please wait" text, no rebuild. Test: `Live_Rebuild_Set(a, a) == 0` (Task 1) and `apply skipped` line in `vulkan.log` (Task 3).
- Toggling HDR while FILMIC is on, and FILMIC while HDR is off: HDR off must give exactly the LDR look of a fresh start, FILMIC must take effect when HDR comes back on (today `Create_Hdr_Resources` returns before setting `FilmicOn` when HDR is off, `vk_hdr.cpp:75-85`). Test: live check `Hdr 1 --from 0` with `Filmic` on, and `Filmic` toggled with HDR off then HDR on (Task 4).
- A command-line override plus a dialog change to the same option (e.g. `--motion-blur on`, player unticks it): the forced value stays, the INI is not written (today `dlgconfigvideotab.cpp:753-754` overrides the flag). Test: `Forced_Options` cases (Task 2).

---

### Task 1: Portable option model and rebuild set

Not visual; no captures.

**Files:**
- Create: `Code/ww3d2/rhi/rhi_live_options.h` (portable, no Vulkan)
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h` (add `env` column; `restart` false for every row)
- Test: `tests/ww3d2/LiveOptionsTests.cpp` (new, registered as `ww3d2_live_options_tests` like `ww3d2_enhancement_table_tests`, `tests/CMakeLists.txt:96-99`), `tests/ww3d2/EnhancementTableTests.cpp:60-69`

**Interfaces:**
- Produces:
  - `RhiEnhancementInfo` gets `const char *env;` (after `flag`): the environment variable the device reads for that row, nullptr if none. Values: `BUMP_MAPS "OPENW3D_BUMP"`, `SMOOTH_SILHOUETTES "OPENW3D_PN"`, `SOFT_PARTICLES "OPENW3D_SOFT_PARTICLES"`, `VOLUMETRIC_FOG "OPENW3D_VOLUMETRIC"`, `DYNAMIC_LIGHTS "OPENW3D_DYNAMIC_LIGHTS"`, `HDR "OPENW3D_HDR"`, `EMISSIVE_LIGHTS "OPENW3D_EMISSIVE_LIGHTS"`, `WATER "OPENW3D_WATER"`, `MOTION_BLUR "OPENW3D_MOTION_BLUR"`, `DEPTH_OF_FIELD "OPENW3D_DOF"`, `VOLUMETRIC_SMOKE "OPENW3D_SMOKE"`, `GRASS "OPENW3D_GRASS"`, `FILMIC "OPENW3D_FILMIC"`, `CLOUDS "OPENW3D_CLOUDS"`, the six rows not wired yet nullptr. Check each against its `getenv` site (e.g. `vk_hdr.cpp:72`, `vk_raytrace.cpp:518-559`, `vk_draw.cpp:507-585`, `vk_grass.cpp:233-237`, `vk_weather.cpp:164-185`, `vk_post.cpp:64-70`) and use the name the code reads.
  - `restart` column: false for every row (all become live in this plan). Its comment: "true: read only when the device is created".
  - In `rhi_live_options.h`:
    ```cpp
    struct RhiOptionState {
        bool enhancement[int(RhiEnhancement::COUNT)];
        int fog_quality;                 // 1..3
        bool rt_shadows, rt_ao, rt_reflections, rt_gi, rt_relight;
        int rt_ao_strength;              // 0..100
        int upscaler;                    // int(RhiUpscaler)
        float render_scale;              // effective, 1 with DLAA
        bool dlaa;
    };
    enum RhiRebuild : uint32_t {
        REBUILD_FLAGS = 1u << 0,             // cached flags and strengths, RtEnabled and friends
        REBUILD_HISTORY = 1u << 1,           // temporal histories, scene targets re-evaluated
        REBUILD_PARTICLE_LIGHTING = 1u << 2,
        REBUILD_TRACES_ROCKS = 1u << 3,
        REBUILD_RELIGHT_PIPELINES = 1u << 4,
        REBUILD_VOLUMETRIC = 1u << 5,
        REBUILD_DYNLIGHT = 1u << 6,
        REBUILD_SMOKE_FIRE = 1u << 7,
        REBUILD_WATER_WEATHER = 1u << 8,
        REBUILD_CLOUDS = 1u << 9,
        REBUILD_HDR = 1u << 10,
        REBUILD_GRASS_TREES = 1u << 11,
        REBUILD_TEXTURES = 1u << 12,         // WW3D::_Invalidate_Textures (game side)
        REBUILD_FSR = 1u << 13,
    };
    uint32_t Live_Rebuild_Set(const RhiOptionState &old_state, const RhiOptionState &new_state, bool has_ray_query);
    bool Live_Upscaler_Possible(int upscaler, bool streamline_loaded);   // false only for DLSS without Streamline
    ```
  - `Live_Rebuild_Set` mapping (any non-zero result also contains `REBUILD_FLAGS`): `BUMP_MAPS` -> TRACES_ROCKS | RELIGHT_PIPELINES; `SMOOTH_SILHOUETTES`, `FILMIC` -> FLAGS; `SOFT_PARTICLES` -> PARTICLE_LIGHTING; `VOLUMETRIC_FOG`, `fog_quality` (only while fog is on) -> VOLUMETRIC; `DYNAMIC_LIGHTS`, `EMISSIVE_LIGHTS` -> DYNLIGHT; `HDR` -> HDR | SMOKE_FIRE | HISTORY; `WATER` -> WATER_WEATHER; `VOLUMETRIC_SMOKE` -> SMOKE_FIRE; `GRASS` -> GRASS_TREES | TEXTURES; `CLOUDS` -> CLOUDS | WATER_WEATHER; `MOTION_BLUR`, `DEPTH_OF_FIELD` and the six unwired rows -> nothing; any RT bool or `rt_ao_strength` -> FLAGS | HISTORY; `upscaler` -> HISTORY | RELIGHT_PIPELINES (relight samples come from the upscaler, `vk_raytrace.cpp:471`) plus FSR when the new one is FSR; `render_scale`, `dlaa` -> HISTORY. With `has_ray_query == false`, changes to `needs_ray_query` rows and to RT options give nothing.

- [ ] **Step 1: Write the failing tests** in `tests/ww3d2/LiveOptionsTests.cpp` (plain `main()` and `CHECK` macro as in `EnhancementTableTests.cpp:1-20`), with a helper `RhiOptionState Defaults()` built from the table's `default_on`, fog quality 2, RT all on, strength 100, upscaler DLSS, scale 0.67:
  - `Live_Rebuild_Set(a, a, true) == 0`;
  - HDR flip: result has `REBUILD_HDR`, `REBUILD_SMOKE_FIRE`, `REBUILD_HISTORY`, `REBUILD_FLAGS`, and not `REBUILD_GRASS_TREES`;
  - `MOTION_BLUR` flip == 0; `LENS` flip == 0;
  - fog quality 2 -> 3 with fog off == 0, with fog on == `REBUILD_FLAGS | REBUILD_VOLUMETRIC`;
  - `rt_gi` flip with `has_ray_query=false` == 0, with true == `REBUILD_FLAGS | REBUILD_HISTORY`;
  - `VOLUMETRIC_SMOKE` flip with `has_ray_query=false` == 0;
  - upscaler DLSS -> FSR contains `REBUILD_FSR | REBUILD_HISTORY | REBUILD_RELIGHT_PIPELINES`; FSR -> TAAU does not contain `REBUILD_FSR`;
  - render scale 0.67 -> 1.0 == `REBUILD_FLAGS | REBUILD_HISTORY`;
  - `Live_Upscaler_Possible(int(RhiUpscaler::DLSS), false) == false`, `(DLSS, true) == true`, `(FSR, false) == true`.
  In `EnhancementTableTests.cpp` replace the `restart` assertion with "every row `restart == false`" and add: `env` of `HDR` is `"OPENW3D_HDR"`, of `LENS` is nullptr, and non-null `env` values are unique.

- [ ] **Step 2: Run them to verify they fail**

Run: `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release -R "live_options|enhancement_table" --output-on-failure`
Expected: build error, `rhi_live_options.h` not found.

- [ ] **Step 3: Implement** the header and the table changes as specified above (`Live_Rebuild_Set` as `inline`, a loop over the table plus one `if` per non-table field).

- [ ] **Step 4: Run the whole test gate**

Run: `cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release --output-on-failure`
Expected: all pass. Also build the game (`python -I tools/linux/rrtest.py build`): every user of `RhiEnhancementInfo` still compiles (aggregate init order changed).

- [ ] **Step 5: Commit** `git commit -m "Live options: portable option snapshot and rebuild set, env column in the enhancement table"`

---

### Task 2: Forced options: track overrides, grey out their controls

Not visual (UI only); a screenshot of the greyed tab is enough, no rendiff.

**Files:**
- Modify: `Code/ww3d2/rhi/rhi_live_options.h` (forced set)
- Modify: `Code/Commando/useroptions.cpp:190-313` and `:413-424`, `Code/Commando/useroptions.h`
- Modify: `Code/Commando/dlgconfigvideotab.cpp:636-803` (Enhancements tab), `:820-857` (Visual upgrade tab), `Code/Commando/renegadedialog.cpp` (hint text control), `Code/Commando/renegadedialog.h` (new `IDC_FORCED_NOTE`)
- Test: `tests/ww3d2/LiveOptionsTests.cpp`

**Interfaces:**
- Consumes: `RhiEnhancementInfo::env` (Task 1).
- Produces:
  - In `rhi_live_options.h`: `class RhiForcedOptions { public: void Mark(const char *ini_key); bool Has(const char *ini_key) const; private: /* fixed array of up to 64 keys */ };` and `bool Env_Forces(const char *env_name, const char *(*get_env)(const char *));` (true when `env_name` is non-null and `get_env` returns non-null and non-empty).
  - `static bool cUserOptions::Is_Forced(const char *ini_key);`: true when `Parse_Command_Line` saw a flag for that key, or its environment variable is set. Env names outside the enhancement table: `RayTracedShadows "OPENW3D_RT_SHADOWS"`, `RayTracedAO "OPENW3D_RT_AO"`, `RayTracedAOStrength "OPENW3D_RT_AO_STRENGTH"`, `RayTracedReflections "OPENW3D_RT_REFLECTIONS"`, `RayTracedGI "OPENW3D_RT_GI"`, `RayTracedRelight "OPENW3D_RT_RELIGHT"`, `VolumetricFogQuality "OPENW3D_VOLUMETRIC_QUALITY"`, `Upscaler "OPENW3D_UPSCALER"`, `RenderScalePercent "OPENW3D_RENDER_SCALE"`, `HDTexturesOption "OPENW3D_HD_TEXTURES"`. CLI flags marked: every enhancement flag, `--rt-*`, `--render-scale`, `--upscaler` (marks `Upscaler` and `RenderScalePercent` when it is `dlaa`), `--lit-decals`, `--hd-textures`. `--visual-defaults` marks nothing (it only replaces INI values).
  - Dialog: a forced control is disabled (`Enable(false)`) and shows the effective value (`Rhi_Get_*`, not the INI value); `On_Destroy` skips it (no INI write, no `Rhi_Set_*`). This also covers `MotionBlur` / `DepthOfField` (`dlgconfigvideotab.cpp:750-754`).
  - Hint: a static `IDC_FORCED_NOTE` "Greyed out: set by the command line or an environment variable." on both tabs, shown only when at least one control on that tab is forced, placed in the row the restart note uses (`renegadedialog.cpp:1679`, `:1702`); the restart note moves one row down or shares the row (Task 7 rewrites it).

- [ ] **Step 1: Write the failing tests** (`LiveOptionsTests.cpp`): `RhiForcedOptions f; f.Mark("Hdr"); CHECK(f.Has("Hdr")); CHECK(!f.Has("Grass"));` marking the same key twice keeps one entry; `Env_Forces("OPENW3D_HDR", fake)` true when `fake` returns `"0"`, false when it returns nullptr or `""`; `Env_Forces(nullptr, fake) == false`.
- [ ] **Step 2: Run to verify they fail** (same command as Task 1 step 2, `-R live_options`). Expected: compile error, `RhiForcedOptions` undefined.
- [ ] **Step 3: Implement** `RhiForcedOptions`, `Env_Forces`, `cUserOptions::Is_Forced` and the marking in `Parse_Command_Line`.
- [ ] **Step 4: Run the test gate.** Expected: all pass.
- [ ] **Step 5: Implement the dialog part** (greying, effective value, skip on close, hint).
- [ ] **Step 6: Verify in game**: `python -I tools/linux/rrtest.py capture --env OPENW3D_OPTIONS_TAB=enhancements -- --motion-blur on --hdr off` with `--env OPENW3D_RT_GI=0` (check the exact `OPENW3D_OPTIONS_TAB` values in `dlgtechoptions.cpp:79-81`): the screenshot shows Motion blur, HDR and RT GI greyed with the forced values and the hint. Then set `MotionBlur=0` in the INI, start with `--motion-blur on`, open and close the options: the INI still says `MotionBlur=0` and motion blur stays on.
- [ ] **Step 7: Commit** `git commit -m "Options: controls forced by command line or environment are greyed out and not saved"`

---

### Task 3: Apply path: device entry point, flag-only options, test hook and live-check

Visual (label `visual`): first options that change live.

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/vk_options.cpp` (`Device::Apply_Options` and group dispatch), `Code/Commando/liveoptions.h`, `Code/Commando/liveoptions.cpp`
- Modify: `Code/ww3d2/rhi/rhi.h:214-364` (`RhiDevice`), `Code/ww3d2/rhi/rhi.cpp` (`Rhi_Current_Option_State`), `Code/ww3d2/rhi/vulkan/vk_device.h`, `vk_draw.cpp:458-618` (snapshot at the end of `Create_Draw_Resources`), `vk_raytrace.cpp:423-471` and `:564` (split out the flag reads), `vk_hdr.cpp:71-85`, `vk_draw.cpp:507-510`, `Code/ww3d2/dx8wrapper.h/.cpp` (pass-through), `Code/Commando/mainloop.cpp:164`, `Code/Commando/rendercapture.cpp:1193-1240` (hook), `Code/Combat/combat.cpp:559-577` (extract the wait text), CMake source lists for the new files
- Modify: `tools/linux/rrtest.py` (new `live-check` subcommand next to `cmd_capture`, `:1325`; parser near `:1584`)
- Test: `tools/linux/test_rrtest.py`

**Interfaces:**
- Consumes: `RhiOptionState`, `Live_Rebuild_Set`, `RhiRebuild` (Task 1).
- Produces:
  - `RhiOptionState Rhi_Current_Option_State(void);` in `rhi.h`/`rhi.cpp`, filled from the `Rhi_Get_*` getters (so env overrides of render scale and upscaler, which the getters apply, are included).
  - `struct RhiApplyResult { uint32_t rebuilt; uint32_t failed; bool failed_enhancement[int(RhiEnhancement::COUNT)]; bool failed_upscaler; float ms; };` and `virtual void ApplyOptions(RhiApplyResult &result) { result = {}; }` on `RhiDevice`; `DX8Wrapper::Apply_Options(RhiApplyResult &)` forwards to it.
  - Vulkan `void Device::Apply_Options(RhiApplyResult &result)` in `vk_options.cpp`: take the current state, compute `Live_Rebuild_Set(AppliedOptions, current, RayTracingSupported)`; if 0, log `options: apply skipped` and return. Otherwise `End_Rendering`, `Flush_And_Wait`, `vkDeviceWaitIdle`; for each group in bit order run its rebuild function (Tasks 4-6 add them; a group without one yet is ignored and logged `options: group 0x... not live yet`); then `Read_Option_Flags()` (new: the cached flag and strength reads now in `Create_Rt_Resources:423-471`, `Create_Hdr_Resources:71-85` and `vk_draw.cpp:507-510,577-585`, each followed by its env override as today, plus the `RtEnabled` / `Rt_Scene_Wanted` formula of `vk_raytrace.cpp:564`), called from both the create path and here; for HISTORY set `HistoryValid = false`, invalidate RT reservoirs / temporal lighting validity, and mark the scene targets for re-creation so `SceneStorage` is re-evaluated (`vk_scene.cpp:128`); `Begin_Frame` again if the uploads need an open frame (`vk_device.cpp:581-582`). Set `AppliedOptions = current`, fill `result`, and log `options: applied groups 0x<rebuilt> failed 0x<failed> in <ms> ms, gpu bytes <n>, images <m>` (VMA total bytes from `vmaCalculateStatistics`, live image count from the device's image tracking or a counter added for this).
  - Failure contract for group rebuilds (Tasks 4-6): each returns `bool`; on false the group's feature is switched off with `Rhi_Set_Enhancement(which, false)` (or upscaler `TAAU`), its resources destroyed, `failed |= group`, `failed_enhancement[which] = true`, and the flags re-read.
  - Game side `namespace LiveOptions { void Request_Apply(void); void Apply_Pending(void); const RhiApplyResult &Last_Result(void); }`. `Apply_Pending` is called in `mainloop.cpp` right after `Apply_Pending_Resolution`: if requested, draw the wait text once ("Applying graphics settings..."; the drawing code extracted from `CombatManager::Unload_Level`, `combat.cpp:559-577`, into `void Draw_Wait_Message(const WideStringClass &text)` in `Combat/combat.h/.cpp` and used by both), call `DX8Wrapper::Apply_Options`, then `WW3D::_Invalidate_Textures()` if `rebuilt & REBUILD_TEXTURES`. The wait text is drawn only when the rebuild set is non-empty (check with `Live_Rebuild_Set` before drawing).
  - Test hook `OPENW3D_TEST_OPTION="<frame> <IniKey>=<value>[,<IniKey>=<value>...]"`, in the `OPENW3D_CAPTURE_SEQUENCE` block of `rendercapture.cpp` (pattern of `OPENW3D_CAPTURE_OPEN_MENU`): at `StateFrames == frame` set each `cUserOptions` value and its `Rhi_Set_*` (the same calls the dialog makes), then `LiveOptions::Request_Apply()`, and add `option <key>=<value> at <frame>` to the manifest. `OPENW3D_TEST_OPTION_REPEAT="<count> <every>"`: after the first change, flip back and forth `<count>` times every `<every>` frames (leak runs).
  - `rrtest.py live-check <key> <value> --from <old> [--map M --views V] [--repeat N] [--out DIR] -- <game args>`: three runs with `OPENW3D_VK_VALIDATION=1` and `OPENW3D_CAPTURE_SEQUENCE="100 2 300"` on the given view: (a) toggle run, INI value `<old>`, `OPENW3D_TEST_OPTION="150 <key>=<value>"` -> `before.tga` (frame 100) and `after.tga` (frame 400); (b) and (c) fresh runs with `<key>=<value>` -> `fresh.tga`, `fresh2.tga` (frame 400). Runs `rendiff.py` for before/after, after/fresh and fresh/fresh2, counts `Validation Error` lines in `vulkan.log` of run (a), parses the `options: applied ... in <ms> ms` line, and writes `verdict.json`. With `--repeat N` only run (a) with `OPENW3D_TEST_OPTION_REPEAT="N 60"` and compare the first and last `gpu bytes` / `images` values of the log.
  - Pure function in `rrtest.py`: `live_verdict(before_after: dict, after_fresh: dict, noise: dict) -> dict` with the `rendiff.py --json` result dicts (`mean`, `changed_pct`): `match = after_fresh.mean <= noise.mean + 1.0 and after_fresh.changed_pct <= noise.changed_pct + 2.0`; `visible = before_after.mean > noise.mean + 0.5 or before_after.changed_pct > noise.changed_pct + 1.0`. And `leak_verdict(first: dict, last: dict) -> bool` (`gpu_bytes` grows more than 1 % or `images` grows at all = leak).

- [ ] **Step 1: Write the failing Python tests** in `tools/linux/test_rrtest.py`: `test_live_verdict_match_within_noise` (noise mean 2.0 / 3 %, after_fresh 2.8 / 4.5 % -> match true), `test_live_verdict_mismatch` (after_fresh 3.5 -> match false), `test_live_verdict_visible` (before_after 2.6 vs noise 2.0 -> visible true; 2.3 / 3.5 % -> false), `test_leak_verdict` (bytes +0.5 % same images -> false; +2 % -> true; images +1 -> true), `test_live_check_env` (the env dict for run (a) contains `OPENW3D_TEST_OPTION="150 Hdr=1"`, `OPENW3D_CAPTURE_SEQUENCE="100 2 300"`, `OPENW3D_VK_VALIDATION="1"`).
- [ ] **Step 2: Run to verify they fail**: `python -I tools/linux/test_rrtest.py`. Expected: `AttributeError` for `live_verdict`.
- [ ] **Step 3: Implement** `live_verdict`, `leak_verdict` and `cmd_live_check`.
- [ ] **Step 4: Run** `python -I tools/linux/test_rrtest.py` and the test gate. Expected: pass.
- [ ] **Step 5: Implement the C++ part** (`RhiDevice::ApplyOptions`, `Device::Apply_Options` with FLAGS and HISTORY, `Read_Option_Flags`, `Rhi_Current_Option_State`, `LiveOptions`, wait text, hook). Note `FilmicOn` must be read even when HDR is off (today it is not, `vk_hdr.cpp:75-85`), so a later HDR-on apply sees it.
- [ ] **Step 6: The live check** for `SmoothSilhouettes`, `Filmic`, `RayTracedShadows`, `RayTracedAO`, `RayTracedReflections`, `RayTracedGI`, `RayTracedRelight`, `RenderScalePercent` (`100 --from 67`), `Upscaler` TAAU <-> NONE (`1 --from 0`, with `--upscaler` removed from `REF` for this one), and an unchanged-option run (`live-check Hdr 1 --from 1`): `options: apply skipped` in the log, no wait text frame. `SmoothSilhouettes` may be `visible: false` on Islands views; state which views it shows on, or add a close-up view.
- [ ] **Step 7: Commit** `git commit -m "Live options: device apply path, flag-only options live, OPENW3D_TEST_OPTION and rrtest live-check"`

---

### Task 4: Live rebuild of HDR, fire and smoke, volumetric fog, dynamic and emissive lights, water, weather and clouds

Visual.

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_options.cpp`, `vk_hdr.cpp`, `vk_fire.cpp:78-93`, `vk_smoke.cpp`, `vk_volumetric.cpp:48-114`, `vk_dynlight.cpp`, `vk_water.cpp`, `vk_weather.cpp:164-278`, `vk_raytrace.cpp:518-559` and `Destroy_Rt_Resources` (`:571-648`), `vk_device.h`

**Interfaces:**
- Consumes: `Device::Apply_Options` group dispatch and failure contract (Task 3).
- Produces: rebuild functions `bool Device::Rebuild_Hdr()`, `Rebuild_Smoke_Fire()`, `Rebuild_Volumetric()`, `Rebuild_Dynlight()`, `Rebuild_Water_Weather()`, `Rebuild_Clouds()`, each "destroy the group's objects (device is idle), re-read its options, create them again" using the existing `Create_*` / `Destroy_*` pairs, wired to `REBUILD_HDR`, `REBUILD_SMOKE_FIRE`, `REBUILD_VOLUMETRIC`, `REBUILD_DYNLIGHT`, `REBUILD_WATER_WEATHER`, `REBUILD_CLOUDS`. If a `Destroy_*` today lives only inside `Destroy_Rt_Resources`, split it out instead of duplicating. Order inside one apply: CLOUDS before WATER_WEATHER (weather is gated by clouds, `vk_weather.cpp:194`), HDR before SMOKE_FIRE (smoke reads `FireOn`, `vk_smoke.cpp:67`). Lazily created images of these groups (`RtFogHalf`, `BloomDown/Up`, `HdrOutput`, `CloudNoise`) are destroyed with `Destroy_Image_Deferred` so the next frame re-creates them.

- [ ] **Step 1: Implement** the six rebuild functions and wire them.
- [ ] **Step 2: Test gate** (`cmake --build ... w3d_tests` and `ctest`). Expected: pass (no portable logic added; the mapping is Task 1's).
- [ ] **Step 3: The live check** for `Hdr` (both directions, with `Filmic` on; then `Filmic 1 --from 0` with `Hdr=0` followed by `Hdr 1`: Filmic look present), `VolumetricFog`, `VolumetricFogQuality` (`3 --from 1` with fog on), `DynamicLights`, `EmissiveLights`, `Water`, `VolumetricSmoke` (`--map "C&C_Islands.mix" --views tests/render/visual_set/effects.views`; effects frames are not repeatable, so `match` is judged by eye there and `visible` must be true), `Clouds`. Non-RT run (`--env OPENW3D_RT=0`) for `VolumetricFog`, `DynamicLights`, `VolumetricSmoke`: no crash, `visible: false`.
- [ ] **Step 4: Failure path**: temporarily make `Rebuild_Volumetric` return false under `OPENW3D_TEST_FAIL_GROUP=volumetric` (keep this env switch, it is the test hook for Task 7): after the apply, `Rhi_Get_Enhancement(VOLUMETRIC_FOG) == false`, `failed_enhancement[VOLUMETRIC_FOG]` set, fog not drawn, no validation error.
- [ ] **Step 5: Leak run** for `Hdr` and `VolumetricFog`. Docs: `docs/RHI_DESIGN.md` "Live graphics options (2026-12-..)" section started here (apply path, groups, order, failure contract).
- [ ] **Step 6: Commit** `git commit -m "Live options: HDR, fire/smoke, volumetric fog, lights, water, weather and clouds rebuild live"`

---

### Task 5: Live rebuild of bump maps, soft particles, grass and trees

Visual.

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_options.cpp`, `vk_traces.cpp:180-223`, `vk_rocks.cpp:90-290`, `vk_raytrace.cpp:474-507` (relight pipelines with the `RtRelightBump` specialization constant), `vk_draw.cpp:577-595` and `:1838-1888` (`Create_Particle_Lighting`), `vk_grass.cpp:233-352`, `vk_trees.cpp:194`, `vk_raytrace.cpp:1547` (`Texture::BumpScale`)

**Interfaces:**
- Consumes: Task 3 dispatch and failure contract.
- Produces: `bool Device::Rebuild_Traces_Rocks()`, `Rebuild_Relight_Pipelines()`, `Rebuild_Particle_Lighting()`, `Rebuild_Grass_Trees()`, wired to their `REBUILD_*` bits. Grass/trees: destroy and re-create the grass, tiberium and tree resources and clear the per-draw scatter state the same way `Device::LevelChanged` does (`vk_grass.cpp:340-348`), so tufts are scattered again from the next draws. `BumpScale` stays stale on loaded textures until they reload; `REBUILD_TEXTURES` (Task 1 mapping) makes the game call `WW3D::_Invalidate_Textures()` (Task 3), which fixes it. Existing bullet holes and decals keep their kind (only new marks follow `Traces::Active`); say so in `RHI_DESIGN.md`.

- [ ] **Step 1: Implement** the four rebuild functions and wire them.
- [ ] **Step 2: Test gate.** Expected: pass.
- [ ] **Step 3: The live check** for `BumpMaps`, `SoftParticles` (effects views, `match` by eye), `Grass` (both directions; also the apply time with grass on is inside 2 s, it includes texture reload).
- [ ] **Step 4: Leak run** for `Grass` and `BumpMaps`; `RHI_DESIGN.md` section extended.
- [ ] **Step 5: Commit** `git commit -m "Live options: bump maps, soft particles, grass and trees rebuild live"`

---

### Task 6: Live upscaler switch (FSR, DLSS, DLAA), HD textures and lit decals

Visual. DLSS and FSR are Windows-only DLLs; tests run under Proton.

**Files:**
- Modify: `Code/ww3d2/rhi/vulkan/vk_options.cpp`, `vk_device.cpp:172,521-523` (Streamline load, `Fsr_Initialize`), `vk_dlss.cpp:195-290`, `vk_fsr.cpp:89-171`, `vk_upscale.cpp:462-497`, `Code/ww3d2/rhi/rhi.cpp:47-58,124-131`, `Code/Commando/liveoptions.cpp`, `Code/ww3d2/hdtexture.cpp:88-198` (or its actual path), `Code/ww3d2/decalmsh.cpp:96`

**Interfaces:**
- Consumes: Task 3 dispatch; `Live_Upscaler_Possible` (Task 1).
- Produces:
  - Streamline is loaded at start whenever its DLL is present (Windows), not only when DLSS or Reflex is requested, so DLSS can be chosen later; `OPENW3D_STREAMLINE=0` keeps today's behaviour (load only when requested). `bool Rhi_Streamline_Loaded(void);` in `rhi.h`. Log the choice in `vulkan.log`. Measure that loading it without using DLSS costs no frame time (bench `Islands` with `--upscaler taau` before/after, 60 s) and record it in `docs/BENCHMARK.md`; if it costs more than 0.1 ms, keep the old behaviour and make DLSS restart-only when not loaded at start (log a `--decision`).
  - `bool Device::Rebuild_Fsr()` for `REBUILD_FSR`: `Fsr_Initialize` if not done yet; failure -> upscaler `TAAU`, `failed_upscaler`.
  - Switching to DLSS when `Dlss_Available` is false (no Streamline, or DLSS unsupported): upscaler falls back to TAAU as it does at start, `failed_upscaler = true` only when Streamline is loaded but DLSS init fails; when Streamline is not loaded, `LiveOptions` records the DLSS choice as restart-only (`OptionNotes` path, Task 7).
  - History reset on render-scale change: `HistoryValid = false` (today only on output-size change, `vk_upscale.cpp:466-470`), covered by `REBUILD_HISTORY`.
  - DLAA: the dialog's 100 % with DLSS calls `Rhi_Set_Dlaa(true)` (and false otherwise) before the apply.
  - HD textures: on change `HDTextures::Set_Enabled(bool)` (explicit, not `Set_Default_Enabled`) then `LiveOptions` requests `REBUILD_TEXTURES` directly (it is not part of `RhiOptionState`); `LitDecals`: `DecalMeshClass::Set_Lit_Decals` (or the setter used at `useroptions.cpp:223`) at once; only new decals follow, as today at start.

- [ ] **Step 1: Implement** as specified.
- [ ] **Step 2: Test gate.** Expected: pass.
- [ ] **Step 3: The live check** for `Upscaler` DLSS <-> FSR, DLSS <-> TAAU, TAAU <-> NONE (keep `--render-scale 0.67`, drop `--upscaler` from `REF`), DLAA (`RenderScalePercent 100 --from 67` with DLSS), `HDTexturesOption` (`1 --from 0`, on a view with a close texture; also record the apply time, expected the largest of all, must stay within 2 s; if not, log a blocker with the number). `LitDecals`: by eye on the firing views (`tests/render/visual_set/` firing views from commit fa8a22b1), new marks only.
- [ ] **Step 4: Run** with `OPENW3D_STREAMLINE=0`: switching to DLSS leaves TAAU running and the log says why; no crash.
- [ ] **Step 5: Leak run** for `Upscaler` DLSS <-> FSR and `HDTexturesOption`; docs (`RHI_DESIGN.md`, `BENCHMARK.md` Streamline row).
- [ ] **Step 6: Commit** `git commit -m "Live options: upscaler, DLAA, HD textures and lit decals switch live"`

---

### Task 7: Options screen: apply on close, please-wait, failure message, restart note only where needed

Visual (UI). Screenshots of the tabs and the messages into `~/renegade-captures/<id>/`.

**Files:**
- Modify: `Code/Commando/dlgconfigvideotab.cpp:715-803`, `:847-857`, `Code/Commando/optionnotes.cpp:114-154`, `Code/Commando/optionnotes.h`, `Code/Commando/liveoptions.cpp`, `Code/Commando/renegadedialog.cpp` (labels with `*` such as `:1665` "Grass *", the restart notes `:1586`, `:1679`, `:1702`), `Code/Commando/useroptions.cpp` (apply the visual-upgrade options through `Rhi_Set_Enhancement` too)

**Interfaces:**
- Consumes: `LiveOptions::Request_Apply`, `Last_Result`, `RhiApplyResult` (Task 3), `cUserOptions::Is_Forced` (Task 2), `Rhi_Streamline_Loaded` (Task 6).
- Produces:
  - Both tabs' `On_Destroy`: for every live option, write the INI value (`cRegistryInt::Set`, same keys) and call its `Rhi_Set_*` / game setter, then `LiveOptions::Request_Apply()` once. `OptionNotes::Set_Restart_Option` stays only for Reflex, raw mouse and the DLSS-without-Streamline case (`Live_Upscaler_Possible` false), so the "Restart needed" box appears only for those.
  - Labels: the `*` marker removed from every live option; kept on Reflex and raw mouse. The restart note text stays "* Takes effect after restarting the game." and is shown only on tabs that still have a `*` option (the Visual upgrade tab loses it). The upscaler combo shows `NVIDIA DLSS *` when `Rhi_Streamline_Loaded()` is false.
  - Failure message: `OptionNotes::Think` also shows, once after an apply with `failed != 0`, a `DlgMsgBox` "Could not turn on: <names>. It stays off." with the option display names (the dialog labels) of each `failed_enhancement` entry and "upscaler (using TAAU)" for `failed_upscaler`.
  - Mid-match: the apply happens at the main-loop safe point while the in-game options are closed, single and multiplayer alike; nothing is sent to the server.

- [ ] **Step 1: Implement** as specified.
- [ ] **Step 2: Test gate.** Expected: pass.
- [ ] **Step 3: By-hand check in the main menu** (driven through `OPENW3D_OPTIONS_TAB` and `OPENW3D_CAPTURE_MENU_KEY` or a manual run): change HDR and Grass, press Back: one "Applying graphics settings..." frame, no restart box, the new look in the next frames, INI updated. Change Reflex: restart box appears.
- [ ] **Step 4: Mid-match**: in a skirmish/single-player level open the options from the pause menu, toggle `Volumetric smoke` and `RT GI`, close: applied, no restart box.
- [x] **Step 5: Multiplayer**: local LAN game with two clients (or a client against the dedicated server under Proton if that is how the repo tests MP; see `docs/BENCHMARK.md` / `nettest.cpp`): toggle HDR on one client mid-match; the other client and the server see nothing, the connection survives the hitch, the toggled client renders the new setting.
- [ ] **Step 6: Failure message**: `OPENW3D_TEST_FAIL_GROUP=volumetric` (Task 4), turn on volumetric fog, close: message "Could not turn on: Volumetric fog. It stays off.", fog off, INI says on.
- [ ] **Step 7: Commit** `git commit -m "Options: graphics settings apply on closing the options, restart note only where needed"`

---

### Task 8: Full sweep and docs

Visual (verification only, no new features).

**Files:**
- Modify: `docs/RHI_DESIGN.md` (finish the "Live graphics options" section: the live/restart table of this plan with reasons), `docs/BENCHMARK.md` (new section "Live option apply times (2026-12-..)": one row per option, apply ms on the reference machine, both directions)

- [ ] **Step 1: The live check** for every live option of the Global Constraints in both directions, on Islands, plus the leak run for all of them in one `--repeat 20` run per option group; and the non-RT run for every RT-related option. Expected: every `verdict.json` passes as in "the live check"; collect apply times.
- [ ] **Step 2: Fresh-start regression**: `python -I tools/linux/rrtest.py capture-set live_final -- $REF` and `diff-set vu_base_rt live_final` (or the latest baseline set named in `docs/BENCHMARK.md`): no change over noise, so the start path still renders as before.
- [ ] **Step 3: Docs** as listed; `td log -i <id> "captures: ~/renegade-captures/<id>/"`.
- [ ] **Step 4: Commit** `git commit -m "Live graphics options: full sweep, apply times and design notes"`
