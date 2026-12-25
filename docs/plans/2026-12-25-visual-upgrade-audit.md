# Visual Upgrade, Phase 1: Test Set, Baseline and Audit Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build the fixed visual test set (maps, targeted views, one-command capture and diff of all of them), record the baseline look and cost, and write the prioritized list of what looks dated against the modern Call of Duty target, so the user can approve it before any improvement issue is created.

**Architecture:** The capture harness (`Code/Commando/rendercapture.cpp`, `--capture-map`, `--capture-views`) and `tools/linux/rrtest.py` already do single-map captures, diffs and benches. Phase 1 adds a checked-in test-set manifest with one views file per test map, teaches `rrtest.py` to capture and diff the whole set in one call, uses it for a baseline, and ends in an audit document. No renderer code changes in this phase. The improvements themselves are phase 2: they are planned only after the user approves the audit list (spec, decision 4).

**Tech Stack:** Python 3 (`rrtest.py`, `unittest`, run by ctest as `rrtest_tests`), the game's capture harness under Proton, Markdown docs.

**Spec:** `docs/specs/visual-upgrade.md`

## Global Constraints

- Visual target: modern Call of Duty (Modern Warfare 2019 and later): grounded, realistic, filmic military look. Gameplay readability of the original must survive (units, targets and HUD stay easy to see).
- Test maps, confirmed in the install (`<game_dir>/Data`): `C&C_Islands.mix` (reference), `C&C_Field.mix` (open terrain, day), `C&C_Glacier_Flying.mix` (snow; if its captures show no snow, use `C&C_Under.mix` and say so in the manifest comment), and one interior: inside a base building on `C&C_Field.mix`. `C&C_City.mix` (night) is a candidate extra but not part of the fixed set.
- Performance budget: all visual upgrades together at most about 3 ms per frame on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %).
- Each later effect is switchable on its own (`RhiEnhancement`, Options > Enhancements) with a sensible default in code; its cost goes into `docs/BENCHMARK.md`.
- Nothing may break on GPUs without ray tracing: the non-RT path must still look clearly better than before or at least unchanged. Phase 1 uses all RT features off (`--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`) as the stand-in for a non-RT GPU.
- No game data in the repo. Captures (TGA) are game imagery: they live in `~/renegade-captures/td-9d15fe/` and `build/rrtest/`, never in git.
- Visual issues store captures and rendiff reports in `~/renegade-captures/<issue-id>/` (subfolders per step) and log that path with `td log` (`.claude/orchestrator.md`).
- Python test runs use `python -I`.

## Review Focus

- A views file path with spaces or an `&` (the install folder is `OpenW3D Renegade`, map names contain `&`): `capture --views` must still hand the game a path it can open. Test: `test_views_file_staged_in_game_dir` (Task 1).
- `capture-set` when one map fails (missing map, crash, timeout): the remaining maps still run, the summary lists the failed one and the exit code is non-zero. Test: `test_capture_set_continues_after_failed_entry` (Task 1).
- `diff-set` between two sets where one side lacks a map or a view: reported as missing, not a crash, exit code non-zero. Test: `test_diff_set_reports_missing_entry` (Task 1).
- A stale staged views file from an aborted run is never read by the next run: staging overwrites it and removes it after the run, also on error. Test: `test_views_file_removed_after_failed_run` (Task 1).
- Run-to-run noise (swaying foliage and grass, up to 83/255 on single pixels, `docs/BENCHMARK.md`): the baseline must include a noise pair so later before/after diffs are judged against it. Covered by Task 2, step 2.

---

### Task 1: Visual test set and set-wide capture and diff in rrtest

**Files:**
- Create: `tests/render/visual_set/visual_set.json`
- Create: `tests/render/visual_set/islands.views`, `field.views`, `snow.views`, `interior.views`, `effects.views`
- Modify: `tools/linux/rrtest.py` (`cmd_capture`, new `cmd_capture_set`, `cmd_diff_set`, parser setup near line 1365)
- Modify: `docs/BENCHMARK.md` (section "With the self-test tool": document `--views`, `capture-set`, `diff-set`)
- Test: `tests/linux/test_rrtest.py` (new class `VisualSetTests`)

**Interfaces:**
- Produces:
  - Manifest `tests/render/visual_set/visual_set.json`: `{"entries": [{"key": str, "map": str, "views": str, "env": {str: str}, "note": str}]}`. `views` is relative to the manifest folder; `env` is optional extra environment for that entry. Keys, fixed: `islands`, `field`, `snow`, `interior`, `effects`.
  - Views files in the harness format `name eye_x eye_y eye_z target_x target_y target_z`, `#` comments. Each entry has 6 to 10 views; names say what they show (`islands_beach_n`, `islands_shore_water`, `islands_cliff_rock`, `islands_distance_haze`, `islands_base_exterior`, `islands_foliage`, ...). Views are chosen so the five audit categories are covered on every map: sun and shadow, ambient/indirect (a shadowed corner), sky and distance, water or snow or terrain material up close, metal/concrete of a building. `effects` uses `C&C_Field.mix` with `env` `OPENW3D_CAPTURE_BLASTS` (the fight list from `docs/BENCHMARK.md`, "A heavier fight"), `OPENW3D_CAPTURE_SEQUENCE`, `OPENW3D_CAPTURE_EFFECTS_AT` at the view target, so explosions, smoke and fire are in frame. Coordinates come from generated views (`capture.txt` of a plain `rrtest capture`) and `OPENW3D_CAPTURE_FIND` for buildings; `islands.views` reuses `beach_n 20 -185 25 20 -60 -2` from `docs/BENCHMARK.md`.
  - `load_visual_set(path: Path) -> list[dict]`: reads and validates the manifest (unknown key, missing views file, empty views file => `ToolError`).
  - `stage_views_file(cfg: Config, views: Path, run_name: str) -> str`: copies `views` to `cfg.game_dir / f"rrtest_views_{run_name}.txt"` and returns that bare file name (the game's working directory is `game_dir`, so a relative name avoids spaces, `&` and Wine path mapping). The caller removes it in a `finally`.
  - `rrtest capture <name> --views FILE [-- game args]` and `rrtest bench <name> --views FILE [...]`: like before, with `--capture-views <staged name>` added (for bench the camera stays at the file's first view).
  - `rrtest capture-set <name> [--only KEY ...] [--set FILE] [--exe EXE] [-- game args]`: one capture per manifest entry into `<results>/<name>/<key>/` (map from the entry, views staged, entry `env` merged under `--env`). Writes `<results>/<name>/set.json`: `{"entries": {key: {"ok": bool, "views": int, "exit_code": int}}, "game_args": [...]}`. Exit 0 only if every entry is OK.
  - `rrtest diff-set <a> <b> [--noise <c> <d>] [--out DIR]`: `cmd_diff` logic per key present in either set into `<out>/<key>/`, plus `<out>/summary.md` with one table row per view (key, view, mean, changed %, PSNR, max diff, over noise). A key or view missing on one side is a row marked `missing`, exit code 1.

- [ ] **Step 1: Write the failing tests** in `VisualSetTests` (use a temp game dir and a fake `run_game`, as `GameProcessTests` and `RunExeTests` do):
  - `test_load_visual_set_checked_in_manifest`: loads the real `tests/render/visual_set/visual_set.json`; keys equal `["islands", "field", "snow", "interior", "effects"]`; every views file parses to 6..10 views.
  - `test_load_visual_set_rejects_missing_views_file`: manifest pointing at a missing file raises `ToolError`.
  - `test_views_file_staged_in_game_dir`: game dir named `OpenW3D Renegade`, views from a folder named `a&b c`; returned name is `rrtest_views_x.txt`, has no space or `&`, file content equals the source.
  - `test_views_file_removed_after_failed_run`: fake `run_game` raises `ToolError`; the staged file is gone afterwards; a pre-existing stale staged file is overwritten before the run.
  - `test_capture_set_continues_after_failed_entry`: fake run makes `field` fail (no `capture.txt`); `islands` and `snow` still run, `set.json` marks `field` not OK, return code 1.
  - `test_capture_set_only`: `--only islands` runs exactly one capture.
  - `test_bench_views_adds_capture_views`: `bench --views F` passes `--capture-views rrtest_views_<name>.txt` to the game.
  - `test_diff_set_reports_missing_entry`: set A has `islands` and `field`, set B only `islands`; `summary.md` has a `missing` row for `field`, return code 1.

- [ ] **Step 2: Run them to verify they fail**

Run: `python -I tests/linux/test_rrtest.py VisualSetTests -v`
Expected: FAIL / ERROR (`load_visual_set` not defined, missing manifest).

- [ ] **Step 3: Implement** `load_visual_set`, `stage_views_file`, `capture --views`, `cmd_capture_set`, `cmd_diff_set` in `tools/linux/rrtest.py`; keep `cmd_capture` as the single place that starts a capture (capture-set calls it or a shared helper), and hold the game lock per entry so other agents can interleave.

- [ ] **Step 4: Write the manifest and views files.** Find coordinates with plain captures and `OPENW3D_CAPTURE_FIND` on each map; confirm `C&C_Glacier_Flying.mix` shows snow (else switch `snow` to `C&C_Under.mix`); pick the interior inside a GDI or Nod base building on Field (doorway looking in plus two views inside).

- [ ] **Step 5: Run the tests to verify they pass**

Run: `python -I tests/linux/test_rrtest.py -v` and `ctest --test-dir build -C Release -R rrtest_tests --output-on-failure`
Expected: all PASS.

- [ ] **Step 6: Run the real set once and look at every view**

Run: `python -I tools/linux/rrtest.py build && python -I tools/linux/rrtest.py deploy && python -I tools/linux/rrtest.py capture-set td-9d15fe_setcheck`
Expected: exit 0, `set.json` all OK. Open every TGA: each view shows what its name says (no view inside a wall, no sky-only view, interior is really inside). Fix coordinates until true.

- [ ] **Step 7: Document and commit.** Add `--views`, `capture-set`, `diff-set` and the test-set table (key, map, what it covers) to `docs/BENCHMARK.md`.

```bash
git add tools/linux/rrtest.py tests/linux/test_rrtest.py tests/render/visual_set docs/BENCHMARK.md
git commit -m "rrtest: fixed visual test set with capture-set and diff-set"
```

### Task 2: Baseline captures and cost of the current look

**Files:**
- Modify: `docs/BENCHMARK.md` (new section "Visual upgrade baseline (<date>)")
- Outside git: `~/renegade-captures/td-9d15fe/baseline/{rt,nort,noise}/`

**Interfaces:**
- Consumes: `rrtest capture-set`, `rrtest diff-set` from Task 1.
- Produces: baseline sets every later visual issue diffs against, named `vu_base_rt`, `vu_base_rt_noise`, `vu_base_nort` under `build/rrtest/` and copied to `~/renegade-captures/td-9d15fe/baseline/`; frame-time baseline table in `docs/BENCHMARK.md` that the 3 ms budget is counted from.

- [ ] **Step 1: Capture the reference settings set**

Run: `python -I tools/linux/rrtest.py capture-set vu_base_rt -- --upscaler dlss --render-scale 0.67`
Expected: exit 0, all five entries OK.

- [ ] **Step 2: Capture the noise pair and the non-RT set**

Run: `python -I tools/linux/rrtest.py capture-set vu_base_rt_noise -- --upscaler dlss --render-scale 0.67`, then `python -I tools/linux/rrtest.py capture-set vu_base_nort -- --upscaler dlss --render-scale 0.67 --rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`
Expected: exit 0 each; `diff-set vu_base_rt vu_base_rt_noise` shows only noise-level differences (compare with the run-to-run numbers in `docs/BENCHMARK.md`; if a view differs far more, its scene is not deterministic: replace that view in Task 1's files and recapture).

- [ ] **Step 3: Bench the current look**

Run on `C&C_Islands.mix` (with `--views tests/render/visual_set/islands.views`, camera at `beach_n` as in the earlier Islands benches) and `C&C_Field.mix` (spawn point, as in the existing baseline), 60 s each, reference settings and RT off: `python -I tools/linux/rrtest.py bench vu_base_<islands|field>_<rt|nort> --map "<map>" [--views ...] -- --upscaler dlss --render-scale 0.67 [--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off]`.
Expected: exit 0, no focus loss, four `summary.json`.

- [ ] **Step 4: Copy and log the captures**

Copy the three sets and the diff report to `~/renegade-captures/td-9d15fe/baseline/`; `td log -i <task-id> "captures: ~/renegade-captures/td-9d15fe/baseline/"`.

- [ ] **Step 5: Write the baseline section** in `docs/BENCHMARK.md`: date, build (git hash), settings, the four bench rows (frame, p99, fence wait, RT passes), the noise-pair maxima, and the line "Budget for all visual upgrades: frame time of row Islands/RT plus at most 3 ms."

- [ ] **Step 6: Commit**

```bash
git add docs/BENCHMARK.md
git commit -m "Benchmark: visual upgrade baseline (captures and frame time of the current look)"
```

### Task 3: Audit of the dated look and prioritized improvement list

**Files:**
- Create: `docs/visual-audit.md`
- Outside git: `~/renegade-captures/td-9d15fe/audit/` (crops or side-by-side contact sheets used as evidence, optional)

**Interfaces:**
- Consumes: baseline sets from Task 2 (`vu_base_rt`, `vu_base_nort`), `docs/RHI_DESIGN.md` (existing features), `RhiEnhancement` in `Code/ww3d2/rhi/rhi.h:422` (`BUMP_MAPS, SMOOTH_SILHOUETTES, SOFT_PARTICLES, VOLUMETRIC_FOG, DYNAMIC_LIGHTS, HDR, EMISSIVE_LIGHTS, WATER, MOTION_BLUR, DEPTH_OF_FIELD, VOLUMETRIC_SMOKE, GRASS`), RT features (`--rt-shadows|ao|reflections|gi|relight`), sky and weather, fire and explosions, post (`vk_post.cpp`, `vk_hdr.cpp`).
- Produces: `docs/visual-audit.md`, which the phase 2 planner presents to the user for approval and turns into one issue per approved item. Its list format is the contract:
  - `## Findings`: per category in spec order (lighting and atmosphere, materials, effects, post), each finding names the views that show it (`<key>/<view>.tga` of `vu_base_rt`, and `vu_base_nort` where it differs), what looks dated, and what the CoD target would show instead.
  - `## Existing features`: one row per existing feature: what it does, default, how it looks in the baseline, verdict `good | weak | badly tuned | broken | off by default`.
  - `## Proposed improvements`: a numbered table, ordered by the spec's order and inside each group by visual gain per ms. Columns: `ID` (`VU-01`...), title, kind (`tune existing` / `new effect`), category, expected visual gain (high/medium/low with one sentence), maps affected (of the test set), RT path / non-RT path behavior, estimated cost in ms at reference settings (with the reason for the estimate), proposed `RhiEnhancement` toggle and default, data generated on the player's PC (if any, like `setup/hd/`), readability risk.
  - A last line with the sum of estimated costs against the 3 ms budget; if over, mark which items fall outside it.

- [ ] **Step 1: Inventory existing features.** For each feature above, read its `docs/RHI_DESIGN.md` section and look at its effect in the baseline views (toggle it off in a one-entry `capture-set --only` run where its effect is not obvious). Write `## Existing features`.

- [ ] **Step 2: Write `## Findings`** by going through every view of `vu_base_rt` and `vu_base_nort` against the spec's target list (lighting, atmosphere, materials, effects, post). Every finding cites at least one view; no finding is based on Islands alone unless it says the issue only exists there.

- [ ] **Step 3: Write `## Proposed improvements`** from the findings and the "weak / badly tuned / broken" verdicts. Tuning an existing feature comes before a new effect that covers the same gap. Each item must be implementable as one issue and verifiable with `capture-set` plus `diff-set` against the baseline.

- [ ] **Step 4: Self-check the document**: every spec target bullet (lighting, atmosphere, materials, effects, post) is either covered by a finding or explicitly marked "already fine" with a view; every proposal has all columns filled; the cost sum is there.

- [ ] **Step 5: Commit**

```bash
git add docs/visual-audit.md
git commit -m "Visual audit: what looks dated against the target, and the prioritized improvement list"
```

## After Phase 1

The planning issue "Visual upgrade phase 2: plan the approved improvements" depends on Task 3. Its planner reads `docs/visual-audit.md`, sets `needs-human` with the proposed list for the user's approval (spec, decision 4), and after approval writes the phase 2 plan with one issue per approved item, each with before/after captures via `capture-set` / `diff-set` against `vu_base_rt` and `vu_base_nort`, a bench, an `RhiEnhancement` toggle, a `docs/BENCHMARK.md` row and a dated `docs/RHI_DESIGN.md` section.
