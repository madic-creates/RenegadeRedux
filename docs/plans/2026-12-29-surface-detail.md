# Surface Detail Generated on the Player's PC Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Give walls, floors and ground modern detail at 1 to 3 m: generated height and normal maps from a better estimate than the run-time luminance bump, roughness per material class, parallax occlusion mapping (`ParallaxMapping`) and wear and grime (`SurfaceWear`), each switchable, RT and non-RT, judged by before/after close-ups.

**Architecture:** The HD generator (`setup/hd/`) gets a height module (`hd_height.py`) that writes `Data/HD/normals/<stem>_nrm.png` (RGB tangent-space normal, A height) and `normals.txt` (relief depth per texture) next to the material maps, made CPU-only like them (`remake_materials` path, so an existing HD install updates without the upscaler). The game looks them up next to the materials (`hdtexture.h`) and `Texture::Get_Normal_Map` uses the generated map instead of its luminance estimate when one exists; the RT relight pass reads the same map. A shared `parallax.glsl` marches the height in `ffp.frag` for close pixels and in `rt_relight.comp` for the same pixels, so colour and RT bump agree. Wear and grime are a run-time shading term in `ffp.frag` on static prelit level draws, driven by the bevel's rounded normals (`SmoothBuildings`) and the generated height's cavities. Edge bevels themselves are already built (`SmoothBuildings`, spec Scope 1): Task 1 only shows them in the baseline.

**Tech Stack:** C++ / Vulkan backend (`Code/ww3d2/rhi/vulkan/`, GLSL), `Code/ww3d2/hdtexture.*`, Commando options and dialogs (`Code/Commando/`), Python 3 HD generator (`setup/hd/`, numpy, PIL, `unittest` in `tests/linux/`), the capture harness (`tools/linux/rrtest.py`, `tests/render/rendiff.py`).

**Spec:** `docs/specs/surface-detail.md` (builds on `docs/specs/visual-upgrade.md` and `docs/specs/visual-geometry.md`).

## Global Constraints

- No game data in the repo or the setup. Generated maps live only in the player's game folder (`Data/HD/normals/`); captures in `~/renegade-captures/<issue-id>/` (`.claude/orchestrator.md`). `python -I setup/installer/tools/payload_check.py` stays clean.
- Budget ignored (user decision 2026-12-29), cost always reported: GPU pass time and frame time RT and non-RT, CPU in draws, in `docs/BENCHMARK.md` section "Surface detail" (Task 1 creates it).
- Visible by eye (user decision 2026-12-25): the side-by-sides must show each part clearly at 1 to 3 m; readability is protected by the toggle and the strength setting, not by damping. Check against `docs/specs/visual-upgrade.md` readability (soldiers and targets in front of a treated wall stay easy to see).
- Every part is its own `RhiEnhancement` row with INI key, `--flag` and `OPENW3D_*` env (env wins, `rhi.cpp`), default in code. Default on where the close-ups show a gain without seams or swimming; otherwise off, with the reason in the task's RHI_DESIGN section and a td log line.
- RT passes trace the flat geometry; the RT relight bump must agree with the raster parallax (spec, settled 5). Collision untouched (nothing here changes meshes).
- `setup/hd/` rules: bump `setup/hd/hd_version.txt` with every output change (`build.py` checks the checksum); keep `MATERIALS_SAME_FROM` logic so a current texture set only remakes the maps (CPU, seconds to minutes). Other branches may bump the version too: take the next free number at merge time.
- Material map visibility (earlier captures): materials off/on changed only 0.2 to 2 % of pixels on Hourglass. Check the share of changed pixels in the close-ups before promising a visible map change; if a part stays below that, say so in the td log rather than raising strengths blindly.
- Capture runs ignore the player's INI for these options (`--visual-defaults` and INI count as off in capture runs for the Smooth* family; flags must be explicit). Every capture names its flags.
- Reference settings `REF="--upscaler dlss --render-scale 0.67 --visual-defaults --bump-maps on --smooth-buildings on"`; non-RT adds `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`. Bump maps are off at code defaults, and the relight bump and the rock relief need them, so the surface sets always pass `--bump-maps on`; each task also captures one pair without `--bump-maps on` where its part does not depend on it (Tasks 4 and 5).
- Python tests run with `python -I`; C++ tests through the test gate (`cmake --build build --config Release --target w3d_tests && ctest --test-dir build -C Release --output-on-failure`).
- Commit a WIP state and `td log` after each verified step (`.claude/orchestrator.md`).

## How every task is verified (referenced as "the standard verification")

With `<id>` the task's td issue id, `<part>` its short name (`maps`, `rough`, `pom`, `wear`), `<before-flags>` / `<after-flags>` named in the task:

1. Build and deploy: `python -I tools/linux/rrtest.py build && python -I tools/linux/rrtest.py deploy`. Generated data for the after state: run the changed generator on a hardlinked copy of the player's `Data/HD` (never on the installed set) and point the game at it with `OPENW3D_HD_TEXTURES_DIR`; record run time and size of the new folders.
2. Before and after on the same exe: `capture-set <id>_<part>_before -- $REF <before-flags>` and `capture-set <id>_<part>_after -- $REF <after-flags>`, RT and non-RT (`_nort_` in the name), `--only surface_close surface_close_field surface_close_snow surface_dolly geo_islands geo_field interior` plus the entries the task names (the four `surface_*` entries are the close-up set: one map per manifest entry, see Task 1).
3. Diffs: `diff-set <before> <after> --noise td-5e2339_sd_base_rt td-5e2339_sd_base_rt_noise` (Task 1's noise pair) for RT and `diff-set` of the non-RT pair. Changes over the noise only where the task expects them; every `surface_close` view looked at one by one, side-by-sides cropped to the treated surface.
4. Bench, 60 s each, on and off: Islands at `beach_n` (`--map "C&C_Islands.mix" --views tests/render/visual_set/islands.views`), Field spawn (`--map "C&C_Field.mix"`) and the worst case the task names, RT and non-RT. Cost = world raster (or the task's pass) GPU time on minus off, frame time, CPU in draws.
5. Copy sets, diff reports, side-by-sides and bench summaries to `~/renegade-captures/<id>/` (`before/`, `after/`, `rendiff/`, `sbs/`, `bench/`) and `td log -i <id> "captures: ~/renegade-captures/<id>/"`.
6. Docs: one row in `docs/BENCHMARK.md` "Surface detail" (part, toggle and default, GPU ms worst / Islands / Field RT and non-RT, CPU ms, setup time and disk where the part writes data, date, build hash) and a dated `docs/RHI_DESIGN.md` section (what it does, toggle, setting and default, RT / non-RT, fallback without generated data, constants and why).

## Review Focus

- Old HD installs: a set without `normals/` (or an older version) draws exactly as today with every new option on; a version-22 install gets the normal maps through the CPU-only remake without rerunning the upscaler. Tests: `test_remake_adds_normals`, `test_missing_normals_fallback` (Task 2); bit-identical check in Task 3, step 6.
- Parallax and the RT relight: no second, unshifted relief on parallax pixels with RT relight on (`OPENW3D_RT_RELIGHT_DEBUG` views, Task 4 step 7); parallax off restores today's image bit for bit.
- Swimming: parallax faded out at grazing angles and with distance; motion check with a dolly view along a wall (Task 4 step 8), not only stills.
- Wear on non-bevelled meshes: the edge mask must not paint round towers, silos and smooth-shaded props all over (debug paint view, Task 5 step 3).
- Art direction: painted 2002 shapes (panel lines, painted bricks) gain depth in the direction the paint suggests, not inverted (dark lines become grooves). Test: `test_dark_line_is_groove` (Task 2).

---

### Task 1: Baseline and surface close-up views

**Files:**
- Create: `tests/render/visual_set/surface_close.views`
- Modify: `tests/render/visual_set/visual_set.json` (entry `surface_close`)
- Modify: `docs/BENCHMARK.md` (sections "Surface detail baseline (<date>)" and "Surface detail")

**Interfaces:**
- Produces for Tasks 2 to 6: entry `surface_close` (12 to 20 views at 1 to 3 m: Islands GDI and Nod walls and corners (bevelled edges), a weapons factory or refinery panel wall, the Field Hand of Nod and barracks walls, a concrete floor and a road or path, sand and dirt ground, the Glacier snow ground and a snow-map building wall, two interior walls and an interior floor, one Islands rock face for comparison with the rock relief; plus `sd_dolly_wall`, a camera moving 2 m along a wall at 1.5 m distance, as a sequence view (`SEQUENCE_VIEW=1`)). Built (2026-12-29) as four manifest entries, because an entry has one map: `surface_close` (Islands, 7 views), `surface_close_field` (Field, 10), `surface_close_snow` (Glacier_Flying, 2) and `surface_dolly` (`sd_dolly_wall` on the Field barracks wall, `seq_000..seq_019`); "`surface_close`" in the tasks below means all four.
- Produces: capture sets (stored as `td-5e2339_<name>` under `build/rrtest/`) `sd_base_rt`, `sd_base_rt_noise`, `sd_base_nort` (`$REF`, entries `surface_close geo_islands geo_field interior`), `sd_bevel_off_rt` (`$REF --smooth-buildings off`, `--only surface_close`), and the HD set timing: a full `make_hd.py --game` run on a scratch copy (time, size of `Data/HD` per folder).

- [x] **Step 1: Views.** Find the places with `OPENW3D_CAPTURE_FIND=` and the object grid (overview views lie outside the maps). Write `surface_close.views` in the format of `geo_islands.views` with a comment line per view (what it shows, distance). Add the entry to `visual_set.json`.
- [x] **Step 2: Check the views.** `capture sd_views -- $REF --views tests/render/visual_set/surface_close.views` per map; each view fills most of the frame with the named surface at 1 to 3 m, no player model in the way. Fix and repeat.
- [x] **Step 3: Baseline sets** as listed above, then `diff-set sd_base_rt sd_base_rt_noise` (noise only) and `diff-set sd_bevel_off_rt sd_base_rt --only surface_close`: the bevels show at the building corners (the scout's captures had them off; spec Scope 1).
- [x] **Step 4: Setup baseline.** Time and disk of a full generator run on a scratch copy of the game folder (`python -I setup/hd/make_hd.py --game <copy> --meshes 1`), and of `--repair` on it; note the GPU upscaler share separately.
- [x] **Step 5: Benches** `sd_base_<islands|field>_<rt|nort>` (60 s).
- [x] **Step 6: Docs and captures.** "Surface detail baseline (<date>)" (hash, settings, noise maxima, setup time and disk) and the empty "Surface detail" table (`| Part | Toggle (default) | GPU ms worst / Islands / Field (RT, non-RT) | CPU ms | Setup time / disk | Date | Build |`) in `docs/BENCHMARK.md`; sets and side-by-sides of the bevel pair to `~/renegade-captures/<id>/baseline/`, logged in td.
- [x] **Step 7: Commit**

```bash
git add tests/render/visual_set docs/BENCHMARK.md
git commit -m "Surface detail: close-up views at 1 to 3 m (walls, floors, ground, bevelled corners) and their baseline"
```

### Task 2: Generated height and normal maps in the HD generator

**Files:**
- Create: `setup/hd/hd_height.py`, `tests/linux/test_hd_height.py`
- Modify: `setup/hd/make_hd.py` (write the maps with the material maps, `remake_materials`, `is_complete`, `materials_current`, uninstall list if folders are listed there), `setup/hd/hd_version.txt`, `setup/installer/OpenW3D.iss` (uninstall `Data\HD\normals` if the material folder is listed there), `tests/linux/test_make_hd.py`

**Interfaces:**
- Produces: `hd_height.DEPTH_CM` (relief depth per `hd_materials` category; 0 = flat, no parallax). Starting values, tuned in Tasks 3 and 4 against the close-ups: rock 3.0, dirt 1.2, sand 0.6, snow 0.8, ice 0.3, concrete 0.8, floor 0.5, polished 0.15, roof 1.2, wood 0.6, metal 0.4, rust 0.6, trim 0.2, plastic 0.2, fabric 0.4, grass 0.0 (grass draws are handled by the grass system), painted 0.0, character 0.0, skin 0.0, glass 0.0, screen 0.0, effect 0.0, water 0.0, unknown 0.4.
- Produces: `hd_height.height_field(rgb: np.ndarray, category: str) -> np.ndarray` (float32, 0..1, 1 = highest): luminance divided by its large blur (removes painted shading and albedo gradients: the albedo/height separation the issue asks for), a weighted band-pass at three scales (about 1, 4 and 16 px at the 512 px analysis size of `hd_materials.ANALYSIS_SIZE`), plus thin dark lines (a morphological black-hat of a few px) as grooves for the masonry, concrete, floor, metal and rust categories; wrap-around filtering (the textures tile).
- Produces: `hd_height.normal_map(h: np.ndarray, depth_texels: float) -> np.ndarray` (float32 HxWx3, unit, +z out, x along +u, y along +v as the run-time map in `vk_resources.cpp` "Generated normal map": stored 0..1).
- Produces: `hd_height.analyse(im, stem, category) -> (rgba uint8 HxWx4, stats)`, stats `{depth_cm, relief}` (relief = standard deviation of the height); `make_hd.normal(im, stem, nrm_dir, stat_dir, category)` beside `make_hd.material`.
- Produces: files `Data/HD/normals/<stem>_nrm.png` (RGBA8, RGB normal 0..1, A height, at most `NRM_SIZE` = 512 px, power of two like the source) and `Data/HD/normals/normals.txt`, one tab-separated line per texture `stem<TAB>depth_cm<TAB>relief`, written atomically like `materials.txt`. Only textures with `depth_cm > 0` get a PNG.
- Version: `hd_version.txt` to the next free number; `MATERIALS_SAME_FROM` to it, so a current texture set remakes maps and normals CPU-only.
- Built (2026-12-29), version 23: the albedo/height separation is the log luminance minus its 17 px median (a median keeps colour areas and their borders exactly, so a border is no cliff and an area no plateau; dividing by a large blur left a ramp beside every border), then the band-pass of the rest at 1, 4 and 16 px and the 5 px black-hat for `GROOVE_CATEGORIES`; height `0.5 + 0.5 tanh(2 x)`, no normalisation by range. Normals use `TILE_M` = 2 m per texture repeat for the slope. `analyse` returns `None` as the map for flat categories; normals.txt lists only textures with a map. Remake on the player's set: 57 s (materials and normals), 762 normal maps, 317 MB. Known limit: light painted mortar (`l01-brick`) comes out raised; luminance alone cannot tell it from highlights (tuning in Tasks 3 and 4). Contact sheets: `~/renegade-captures/td-1b2916/maps/`.

- [x] **Step 1: Write the failing tests** in `tests/linux/test_hd_height.py`: `test_flat_is_flat` (a constant picture gives height 0.5 everywhere and normals (0.5, 0.5, 1)); `test_dark_line_is_groove` (a grey concrete picture with a 2 px dark line: height on the line below its neighbours, normals point away from the line on both sides); `test_albedo_step_not_a_cliff` (a picture half dark, half bright with no texture: the height step at the seam is less than 0.1, painted colour areas are not plateaus); `test_tiles_seamlessly` (height and normals of a tiling noise picture match across the wrap within 1/255); `test_depth_zero_categories` (painted, character, glass, screen, effect, water give no PNG and depth 0); `test_normal_matches_runtime_convention` (a ramp rising along +u gives a normal with x < 0.5, as `vk_resources.cpp` does for the same ramp; the test states the run-time formula it mirrors). In `tests/linux/test_make_hd.py`: `test_normals_written_atomically`, `test_remake_adds_normals` (a set of the previous version with current textures gets `normals/` from the remake, the upscaler is never called), `test_is_complete_needs_normals`, `test_missing_normals_fallback` (the materials index is unchanged when the normal step fails for one texture; that texture just has no line).
- [x] **Step 2: Run them to verify they fail:** `python -I -m unittest tests/linux/test_hd_height.py tests/linux/test_make_hd.py`; expected: ImportError / FAIL.
- [x] **Step 3: Implement** `hd_height.py` and the `make_hd.py` hooks (same source image and category as `material()`; normals for textures listed under `materials` in `hd_recipe.json`). Keep it CPU only.
- [x] **Step 4: Run the tests to verify they pass**, then the whole Python suite `python -I -m unittest discover tests/linux`; expected: PASS.
- [x] **Step 5: Real run.** Remake on a hardlinked scratch copy of the player's HD set; record time and size of `normals/`. Look at 10 maps by eye (an Islands wall, a Field wall, concrete floor, road, sand, dirt, snow, an interior panel, a brick or block wall, a painted metal panel): grooves where the paint draws lines, no plateaus of painted colour areas. Contact sheet to `~/renegade-captures/<id>/maps/`.
- [x] **Step 6: Commit**

```bash
git add setup/hd tests/linux setup/installer/OpenW3D.iss
git commit -m "HD generator: height and normal maps per texture (normals/<stem>_nrm.png, relief depth per material class), made with the material maps"
```

### Task 3: The game uses the generated normal maps (`GeneratedNormalMaps`)

**Files:**
- Create: `Code/ww3d2/hdnormal_line.h` (pure parser of a `normals.txt` line), `tests/ww3d2/HdNormalLineTests.cpp`
- Modify: `Code/ww3d2/hdtexture.h`, `Code/ww3d2/hdtexture.cpp` (`Find_Normal_Map`, `Parallax_Depth`)
- Modify: `Code/ww3d2/rhi/vulkan/vk_resources.cpp` (`Texture::Get_Normal_Map`), `vk_device.h`, `vk_raytrace.cpp` (`RtMaterial`), `shaders/rt_common.glsl`, `shaders/rt_relight.comp` (`bumped_normal`)
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h` (enum value and row), `Code/ww3d2/rhi/vulkan/vk_options.cpp`, `Code/ww3d2/rhi/rhi_live_options.h`
- Modify: `Code/Commando/useroptions.cpp`, `useroptions.h`, `liveoptions.cpp`, `dlgconfigvideotab.cpp`, `renegadedialog.cpp`, `renegadedialog.h` (Visual upgrade tab checkbox "Generated normal maps", greyed "Not generated (setup option)" without `normals.txt`, like Smooth buildings)
- Test: `tests/ww3d2/EnhancementTableTests.cpp`, `tests/ww3d2/LiveOptionsTests.cpp`

**Interfaces:**
- Consumes: `normals.txt` and `<stem>_nrm.png` of Task 2.
- Produces: `bool HDTextures::Find_Normal_Map(const char* texture_name, std::string* path, float* depth_cm)` beside `Find_Material_Map` (independent of the HD switch, like the materials); `bool Parse_Hd_Normal_Line(const char* line, std::string* stem, float* depth_cm, float* relief)` in `hdnormal_line.h`.
- Produces: `RhiEnhancement::GENERATED_NORMAL_MAPS` appended before `COUNT`, row `{ GENERATED_NORMAL_MAPS, "GeneratedNormalMaps", "--generated-normal-maps", "OPENW3D_GENERATED_NORMAL_MAPS", true, false, false }`: on by default; effective where generated normals are used (Bump maps, Task 4's parallax shading). Live: switching renames the normal maps (drop the cached `NormalGpu`, as the bump strength change does).
- Produces: `Texture::Get_Normal_Map` loads `<stem>_nrm.png` (decoded with `vk_png.h`, mips box-filtered as today, height kept in alpha) when the option is on and a map exists; otherwise today's luminance map. The luminance disk cache key must include which source was used.
- Produces: `RtMaterial.normal_texture` (index into `rt_textures`, -1 none) and `RtMaterial.parallax_depth` (metres; 0 none); `rt_relight.comp` `bumped_normal` samples that map at the pixel's UV instead of the four luminance taps when `normal_texture >= 0`.

- Built (2026-12-29): as above; the live switch drops the cached maps on the device (`Drop_Normal_Maps`, `REBUILD_FLAGS` only), so no texture reload. The checkbox shares its note with Rock displacement (row 112, "Needs Bump maps." / "Not generated (setup)": one column has no room for "(setup option)"). Fallback bit-identical; visible on walls and concrete (7 to 28 % of pixels over 8/255), not on Glacier snow (flat maps). `DEPTH_CM` not tuned here (Task 4). Captures `~/renegade-captures/td-19e708/`, RHI_DESIGN "Generated normal maps".

- [x] **Step 1: Write the failing tests:** `HdNormalLineTests` (valid line, missing relief column, junk, depth 0); `EnhancementTableTests` row as above; `LiveOptionsTests` switching `GENERATED_NORMAL_MAPS` needs no pipeline rebuild (texture rename only).
- [x] **Step 2: Run them to verify they fail** (test gate with `-R "HdNormalLine|EnhancementTable|LiveOptions"`); expected: compile error / FAIL.
- [x] **Step 3: Implement** the lookup, the load path, the RT material fields and the relight sampling, the option row, INI, flag, env, checkbox.
- [x] **Step 4: Run the tests to verify they pass**, then the whole gate.
- [x] **Step 5: Live check.** Toggle on/off on Apply on Islands with Bump maps on, RT and non-RT, validation on (`--env OPENW3D_VK_VALIDATION=1`): the relief changes without restart, 0 validation errors, forced by `--generated-normal-maps off` the checkbox is greyed.
- [x] **Step 6: Fallback check.** Game folder HD set without `normals/` (scratch copy, `OPENW3D_HD_TEXTURES_DIR`): `diff-set` against `sd_base_rt` is within the noise in every view.
- [x] **Step 7: Standard verification** with `<part>` = `maps`, `<before-flags>` = `--generated-normal-maps off`, `<after-flags>` = none. Expected by eye: lit and RT-relit walls and floors show grooves along painted lines and grain on concrete instead of the soft luminance bump; tune `DEPTH_CM` in `hd_height.py` until the change is clear in the close-ups (a tuning change bumps the HD version again only if it lands after Task 2 merged). Report the share of pixels over 8/255 per close-up (constraint "Material map visibility").
- [x] **Step 8: Commit**

```bash
git add Code/ww3d2 Code/Commando tests/ww3d2 setup/hd docs/BENCHMARK.md docs/RHI_DESIGN.md
git commit -m "Generated normal maps: bump maps and the RT surface detail use the setup's per-texture normal maps where present, on by default"
```

### Task 4: Parallax occlusion mapping (`ParallaxMapping`)

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/shaders/parallax.glsl`, `Code/ww3d2/rhi/vulkan/vk_parallax.h` (constants and the pure CPU helpers the tests use), `tests/ww3d2/ParallaxTests.cpp`
- Modify: `shaders/ffp.frag`, `shaders/ffp_common.glsl` (per-draw depth), `shaders/rt_relight.comp`, `vk_draw.cpp` (`Prepare_Textures`: bind the normal/height map for prelit draws too when parallax applies), `vk_device.h`, `vk_raytrace.cpp`, the shader build list (CMake) for the new include
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h`, `vk_options.cpp`, `rhi_live_options.h`, `Code/Commando/useroptions.cpp`, `useroptions.h`, `liveoptions.cpp`, `dlgconfigvideotab.cpp`, `renegadedialog.cpp`, `renegadedialog.h`
- Test: `tests/ww3d2/EnhancementTableTests.cpp`, `tests/ww3d2/LiveOptionsTests.cpp`

**Interfaces:**
- Consumes: the height in the alpha of the generated normal map and `Parallax_Depth` of Task 3; `RtMaterial.normal_texture` / `parallax_depth`.
- Produces: `RhiEnhancement::PARALLAX_MAPPING`, row `{ PARALLAX_MAPPING, "ParallaxMapping", "--parallax-mapping", "OPENW3D_PARALLAX_MAPPING", <default decided in step 9>, false, false }`; independent of Bump maps; does nothing without generated maps (greyed "Not generated (setup option)" like Task 3). Setting `ParallaxDepth` (INI int percent, 50 to 200, default 100), env `OPENW3D_PARALLAX_DEPTH`, getter/setter `Rhi_Get_Parallax_Depth()` / `Rhi_Set_Parallax_Depth(int)`, applied live (a push value, no rebuild); dialog: checkbox plus the depth as a slider like the sharpen strength.
- Produces in `vk_parallax.h`: `PARALLAX_FADE_START` 4 m, `PARALLAX_FADE_END` 12 m, `PARALLAX_MIN_STEPS` 8, `PARALLAX_MAX_STEPS` 32, `PARALLAX_GRAZING_FADE` (fade between view-to-surface cosines 0.15 and 0.35), `PARALLAX_SHADOW` 0.35 (largest darkening by the height's self-shadow toward the sun), `float Parallax_Fade(float distance_m, float cos_view)`, `int Parallax_Steps(float cos_view)`; `parallax.glsl` implements the same formulas (the tests pin the CPU copies, the shader comment names them).
- Produces in `parallax.glsl`: `vec2 Parallax_Uv(sampler2D height_map, vec2 uv, vec3 view_ts, float depth_uv, float fade)` (steep parallax with linear refinement between the last two steps) and `float Parallax_Shadow(sampler2D height_map, vec2 uv, vec3 sun_ts, float depth_uv)`. Depth in UV units comes from the depth in metres and the cotangent frame scale of `Bump_Factor` (world metres per UV), so a picture stretched over a large wall gets the same centimetres as a small one.
- Which pixels: opaque draws, stage 0 texture with a generated map of depth > 0, lit or prelit, not rock (`rock.glsl` has its own parallax), not where terrain mapping blends the side projection (`terrain.steep` > 0), not grass or cracked tiberium, not alpha tested. Only stage 0's UV moves (lightmaps and detail tiles stay); the depth buffer is unchanged (silhouettes stay flat).
- Shading: with Bump maps off or on a prelit raster draw, the parallax pixel also takes the generated normal's ratio toward the sun (sun direction and the ambient of the material code) and the self-shadow, so the relief reads without RT; with the RT relight running, `rt_relight.comp` marches the same `Parallax_Uv` for the pixel (camera position, the pixel's world point and the triangle's UV frame) and bumps at the shifted UV, so raster colour and RT bump agree.

- Built (2026-12-29): as above, with these differences. The march's depth is the setup's depth x `PARALLAX_RELIEF_GAIN` 15 (`vk_parallax.h`, `OPENW3D_PARALLAX_GAIN`) x `ParallaxDepth`: the setup's 0.4 to 0.8 cm moved the picture by about a texel (invisible); the depths stayed, the relief's shape was tuned in HD version 27 (RHI_DESIGN "Relief tuning"). The triangle lies at height 0.5 of the relief (a flat map moves nothing). `Parallax_Uv(uv, span, steps)` takes the UV span over the whole depth instead of a view vector (raster: UV gradients in metres from the cotangent frame; RT: the ray's UV rate from `dp_du` / `dp_dv`); the includer defines `PARALLAX_HEIGHT(uv)`. Live flip = `REBUILD_FLAGS` (pipelines keyed by `FFP_PARALLAX`, made on first use; no separate pipeline rebuild group exists). Effective with Generated normal maps on (their height). Dialog: right column of the Smooth rows (their notes narrowed to the middle column). The raster shades the relief (sun ratio, self-shadow) only where neither `Bump_Factor` nor the RT surface detail does. Lightmapped draws (picture in stage 1) get none (td-8a089c); the shipped pipeline manifest lacks the new pipelines (td-5c8700). Benches and `readability_day` deferred to the regression batch. Captures `~/renegade-captures/td-4186ef/`, RHI_DESIGN "Parallax mapping".

- [x] **Step 1: Write the failing tests:** `ParallaxTests` "fade" (1 at 0 to 4 m head-on, 0 at 12 m, 0 at cosine 0.15, monotonic), "steps" (8 head-on, 32 at grazing, never above), "UV shift" (a CPU reference march over a step height field: a ray at 45 degrees onto a 1 cm step shifts by the expected UV within one step size); `EnhancementTableTests` row; `LiveOptionsTests` `PARALLAX_MAPPING` rebuilds pipelines (new specialization constant), `ParallaxDepth` does not.
- [x] **Step 2: Run them to verify they fail**; expected: compile error / FAIL.
- [x] **Step 3: Implement** `vk_parallax.h`, `parallax.glsl`, the `ffp.frag` path behind a new specialization constant `PARALLAX` (next free constant id and pipeline key bit, so pipelines without it stay as they are), the binding for prelit draws, the per-draw depth.
- [x] **Step 4: Implement the RT side**: `rt_relight.comp` march (full and `DETAIL_ONLY` variants), RT material fields filled from Task 3's lookup.
- [x] **Step 5: Implement** the option row, setting, INI, flag, env, dialog controls.
- [x] **Step 6: Run the tests to verify they pass**, then the whole gate.
- [x] **Step 7: RT agreement check.** Islands and interior close-ups with RT relight on, parallax on: crop the treated wall at 1.5 m; no doubled or unshifted relief (compare with `--rt-relight off`, and with `OPENW3D_RT_RELIGHT_DEBUG` to see the bump the relight applies). Parallax off: `diff-set` against `sd_base_rt` within the noise.
- [x] **Step 8: Motion check.** `sd_dolly_wall` as a sequence with parallax on and off; look at the frames for swimming at the grazing end and popping at the fade distance. Record what is seen in the td log.
- [x] **Step 9: Standard verification** with `<part>` = `pom`, `<before-flags>` = `--parallax-mapping off`, `<after-flags>` = `--parallax-mapping on`, plus one RT pair without `--bump-maps on` and one with `--env OPENW3D_PARALLAX_DEPTH=200`. Worst-case bench place: an interior corridor view of `interior.views` (walls and floor filling the screen). Default: on if the close-ups show the relief clearly without swimming in step 8 and without unreadable soldiers in front of treated walls (`readability_day`, `interior`), otherwise off with the reason in RHI_DESIGN and the td log.
- [x] **Step 10: Commit**

```bash
git add Code/ww3d2 Code/Commando tests/ww3d2 docs/BENCHMARK.md docs/RHI_DESIGN.md
git commit -m "Parallax occlusion mapping on walls, floors and ground from the generated height maps, faded with distance and at grazing angles; RT surface detail marches the same"
```

### Task 5: Wear and grime on static world surfaces (`SurfaceWear`)

**Files:**
- Create: `Code/ww3d2/rhi/vulkan/shaders/wear.glsl`, `Code/ww3d2/rhi/vulkan/vk_wear.h`, `tests/ww3d2/WearTests.cpp`
- Modify: `shaders/ffp.frag`, `shaders/ffp_common.glsl`, `vk_draw.cpp` (the per-draw "static prelit level draw" flag, the criterion the grass system uses in `Grass_Record_Draw`), `vk_device.h`
- Modify: `Code/ww3d2/rhi/rhi_enhancements.h`, `vk_options.cpp`, `rhi_live_options.h`, `Code/Commando/useroptions.cpp`, `useroptions.h`, `liveoptions.cpp`, `dlgconfigvideotab.cpp`, `renegadedialog.cpp`, `renegadedialog.h`
- Test: `tests/ww3d2/EnhancementTableTests.cpp`, `tests/ww3d2/LiveOptionsTests.cpp`

**Interfaces:**
- Consumes: the generated height of Task 2 (cavities), the material map AO and roughness (`vk_materials.h`), the bevel's rounded strip normals of `SmoothBuildings`.
- Produces: `RhiEnhancement::SURFACE_WEAR`, row `{ SURFACE_WEAR, "SurfaceWear", "--surface-wear", "OPENW3D_SURFACE_WEAR", <default decided in step 7>, false, false }`; setting `SurfaceWearStrength` (INI int percent, 0 to 200, default 100), env `OPENW3D_SURFACE_WEAR_STRENGTH`, live (push value).
- Produces in `vk_wear.h` and `wear.glsl` (same formulas): `float Wear_Edge_Mask(float normal_deviation_deg)` (0 below `WEAR_EDGE_START_DEG`, 1 above `WEAR_EDGE_FULL_DEG`; starting values 18 and 35 degrees, so the 12 to 16 facets of round towers stay clean while bevel strips, whose vertex normals turn up to half the edge angle away from the flat face, catch it), `float Wear_Grime(float height, float ao)` (cavity weight from the height below its local mean and the map's AO), `WEAR_EDGE_LIGHTEN`, `WEAR_GRIME_DARKEN`, `WEAR_GRIME_ROUGHEN` and a world-space noise scale for chips (`WEAR_CHIP_SCALE`, about 10 cm).
- Shading (per pixel, static prelit level draws only, not vehicles, characters, rock or grass): normal deviation = angle between the interpolated vertex normal and the geometric normal from screen derivatives; edge wear lightens and roughens the albedo along it, broken up by the chip noise (bare metal on metal categories: metalness up in the material lobe); grime darkens and roughens cavities. Both on RT and non-RT (the RT relight multiplies the raster colour). Without generated maps only the edge term runs; without `SmoothBuildings` meshes the edge term finds little (documented, not a failure).

- [ ] **Step 1: Check the inputs.** On a debug build, paint `Wear_Edge_Mask` red and `Wear_Grime` green (env `OPENW3D_WEAR_DEBUG=1`, kept in the code as a debug view): Islands and Field buildings with `--smooth-buildings on` and `off`, the round Obelisk and silos, the interior. Confirm prelit building draws carry vertex normals (`FVF & D3DFVF_NORMAL`). If they do not, or the mask cannot tell bevel strips from smooth round meshes with any threshold, log a blocker with the debug captures and stop (no change of the bevel output in this task).
- [ ] **Step 2: Write the failing tests:** `WearTests` "edge mask" (0 at 12 degrees, 1 at 40, monotonic), "grime" (0 on a flat height at AO 1, grows with depth below the mean and with lower AO, bounded by 1); `EnhancementTableTests` row; `LiveOptionsTests` `SURFACE_WEAR` rebuilds pipelines (specialization constant), the strength does not.
- [ ] **Step 3: Run them to verify they fail**; expected: compile error / FAIL.
- [ ] **Step 4: Implement** `vk_wear.h`, `wear.glsl`, the `ffp.frag` path behind specialization constant `WEAR` (next free id and key bit), the per-draw flag, the option row, setting, INI, flag, env and dialog controls (checkbox and strength slider).
- [ ] **Step 5: Run the tests to verify they pass**, then the whole gate.
- [ ] **Step 6: Live check** as in Task 3 step 5 for the toggle and the strength.
- [ ] **Step 7: Standard verification** with `<part>` = `wear`, `<before-flags>` = `--surface-wear off`, `<after-flags>` = `--surface-wear on`, plus one pair without `--bump-maps on` and one at `--env OPENW3D_SURFACE_WEAR_STRENGTH=200`. Expected by eye: worn, lighter bevelled corners on the base buildings and campaign houses, dark grime in grooves and panel seams; vehicles unchanged (`geo_vehicles` within the noise). Default: on if the close-ups show it clearly without painting round shapes all over and without hurting the readability views; otherwise off with the reason.
- [ ] **Step 8: Commit**

```bash
git add Code/ww3d2 Code/Commando tests/ww3d2 docs/BENCHMARK.md docs/RHI_DESIGN.md
git commit -m "Surface wear: worn bevelled edges and grime in cavities on static world surfaces, from the bevel normals and the generated height"
```

- Built (2026-12-29), grime only (user decision 2026-12-29): the edge wear was dropped at step 1, because the 2002 building shells are smooth-shaded (no threshold on deviation or turn rate separates the bevels from walls and towers; the prelit vertex normals came first, td-0d4f45). `Wear_Grime(depth_below_mean, ao, ao_mean)`: the height and the material map's AO each against its local mean (the absolute AO darkened whole walls). Live flip = `REBUILD_FLAGS`. Default on (3 to 9 % of the close-up pixels over 8/255, grooves and seams clearly darker). Benches deferred to the regression batch; manifest pipelines td-5c532e. Captures `~/renegade-captures/td-4585cb/`, RHI_DESIGN "Surface wear: grime in cavities".

### Task 6: Roughness per material class

**Files:**
- Modify: `setup/hd/hd_materials.py` (`RULES`, `analyse`), `setup/hd/hd_version.txt`, `tests/linux/test_hd_materials.py`
- Modify: `Code/ww3d2/rhi/vulkan/vk_detail.h` only if a ground word list changes (the test keeps them in step, `tests/linux/test_hd_materials.py`)

**Interfaces:**
- Consumes: `hd_height.height_field` of Task 2 (cavities rougher, worn high points smoother).
- Produces: roughness ranges that separate the seven classes the issue names: concrete (0.75 to 0.95), painted metal (0.40 to 0.70), bare metal (0.25 to 0.55), rubber (0.80 to 0.95), glass (unchanged, `GLASS_ROUGHNESS`), sand (0.85 to 1.0), rock (0.70 to 0.95), as the starting values; within a texture the roughness follows the height (`ROUGH_CAVITY_GAIN`: grooves up to +0.1, crests down to -0.05) on top of today's busy-detail term. A category the issue names that no rule yields today (for example painted metal on buildings, which falls under `metal` or `unknown`) gets a rule or overrides by name, found from the categories `materials.json` reports for the textures of the `surface_close` views.
- Version: `hd_version.txt` to the next free number, `MATERIALS_SAME_FROM` to it.

- [x] **Step 1: Survey.** List the textures in the `surface_close` views (the capture log names the drawn textures) with their current category and average roughness from `materials.json`; write the table to `~/renegade-captures/<id>/survey.md`. Note which of the seven classes are missing or mixed up.
- [x] **Step 2: Write the failing tests** in `tests/linux/test_hd_materials.py`: one stem per class lands in its class and its average roughness inside the class range; `test_cavity_rougher` (a concrete picture with a groove: roughness in the groove above the crest); existing tests unchanged.
- [x] **Step 3: Run them to verify they fail:** `python -I -m unittest tests/linux/test_hd_materials.py`; expected: FAIL.
- [x] **Step 4: Implement** the ranges, the rules or overrides and the height term; bump the version.
- [x] **Step 5: Run the tests to verify they pass**, then `python -I -m unittest discover tests/linux`.
- [x] **Step 6: Standard verification** (benches deferred to the regression batch: no game code changed) with `<part>` = `rough`: before = the HD set of Task 2, after = the remade set (same exe, two `OPENW3D_HD_TEXTURES_DIR` copies), flags `$REF --materials on`. Expected: concrete stays matte, painted panels show a soft sheen, bare metal a sharper highlight, sand and rock matte with sheen only on worn crests. Report the changed-pixel share per close-up; if under 2 %, say so in the td log and the RHI_DESIGN section (constraint "Material map visibility").
- [x] **Step 7: Commit**

```bash
git add setup/hd tests/linux docs/BENCHMARK.md docs/RHI_DESIGN.md
git commit -m "HD material maps: roughness ranges per material class (concrete, painted and bare metal, rubber, sand, rock) and rougher cavities from the generated height"
```

Built (td-fdc127): classes as above with `paintmetal` and `rubber` as new categories, relief depths kept (paintmetal 0.4 cm), the height term; also fixed the RGBA downscale that made 880 of 1333 maps all zero (most of the visible change). Captures in `~/renegade-captures/td-fdc127/`, numbers in `docs/RHI_DESIGN.md` "Roughness per material class".

### Task 7: All parts together, setup cost and audit update

**Files:**
- Modify: `docs/geometry-audit.md` (section "Surface detail (2026-12-29 plan)": what each part adds, with the close-up evidence and costs), `docs/BENCHMARK.md` ("Surface detail" totals), `docs/RHI_DESIGN.md` (one short overview section pointing at the part sections)

- [x] **Step 1: Defaults.** Build of main with Tasks 1 to 6 merged: `capture-set sd_final_rt -- --upscaler dlss --render-scale 0.67 --visual-defaults --bump-maps on --smooth-buildings on` and non-RT, all entries; `diff-set sd_base_rt sd_final_rt --noise sd_base_rt sd_base_rt_noise`. Every change over the noise belongs to a part that is on by default; side-by-sides of `surface_close` with all parts on against the baseline.
- [x] **Step 2: Setup cost.** Full generator run on a scratch copy (as Task 1 step 4) and the CPU-only remake of a previous-version set: time and disk of `normals/` and the whole HD set before and after.
- [x] **Step 3: Payload check:** `python -I setup/installer/tools/payload_check.py` clean.
- [ ] **Step 4: Bench** all parts on against all off, Islands, Field and the interior worst case, RT and non-RT.
- [x] **Step 5: Docs.** Totals row in "Surface detail", the geometry-audit section, the RHI_DESIGN overview. Captures to `~/renegade-captures/<id>/final/`, logged in td.
- [x] **Step 6: Commit**

```bash
git add docs/geometry-audit.md docs/BENCHMARK.md docs/RHI_DESIGN.md
git commit -m "Surface detail: all parts together at their defaults, setup time and disk, geometry audit updated"
```

Built (td-ff0922, 2026-12-30): sets `td-ff0922_sd_final_rt` / `_nort` and `td-ff0922_sd_partsoff_rt` (the three run-time parts off) against Task 1's baseline, the four `surface_*` entries plus `geo_islands`, `geo_field`, `interior` (orchestrator run rules: only the affected entries); every change over the noise belongs to a part on by default or to a known data fix (material maps of versions 25 and 26, the Glacier AGT bevel fix). Setup: full run 792 s under load (543 s), CPU-only remake 48 s, `Data/HD` 1.4 GB (1.1 GB). Payload check run over the packaged `setup/hd` tree (the full setup build needs the Windows toolchain): 0 matches. Step 4 (bench all on vs all off) deferred to the regression batch. Captures `~/renegade-captures/td-ff0922/final/`.

## Order

Task 1 first (baseline). Task 2 then Task 3 (data, then its use). Task 4 needs Task 3. Task 5 needs Task 2 and touches `ffp.frag` and the option files like Task 4, so it runs after Task 4. Task 6 needs Task 2 and changes only the generator; it runs after Task 3 so the HD version bumps stay in order. Task 7 last.
