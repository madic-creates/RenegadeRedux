# Visual upgrade: modern look for the whole game

Issue: td-9d15fe. Status: decisions settled by the user (2026-12-25), ready for planning.

## Goal

The game's age shows clearly, for example on C&C_Islands: many effects that players expect from modern games are missing and the lighting looks flat. Raise the visual quality of the whole game. C&C_Islands is the reference map for spotting problems and judging results; nothing is tuned only for it.

## Decisions

### 1. Visual target: modern Call of Duty look

The target is the look of modern Call of Duty titles (Modern Warfare 2019 and later): a grounded, realistic, filmic military look. That means in particular:

- Lighting: physically plausible sun and sky, strong indirect light and ambient occlusion so objects sit in the scene, soft contact shadows, bright highlights against deep but not crushed shadows, convincing interiors lit by bounce light.
- Atmosphere: aerial perspective and haze over distance, volumetric light shafts, dust and smoke that catch light.
- Materials: physically based response (roughness, metalness, wetness), detailed surfaces up close (normal/detail maps), believable water, sand, rock, metal and concrete.
- Effects: dense, lit, volumetric-looking explosions, smoke, impacts, debris, sparks and muzzle flashes; tracers and decals that read well.
- Post: filmic tone mapping and color grading, controlled bloom, subtle lens effects; depth of field and motion blur only as options.

Constraints of the project still apply: the original game data stays as it is (no game data in the repo), so detail comes from the renderer and from data generated on the player's PC (like `setup/hd/`). The gameplay readability of the original must survive (units, targets and HUD stay easy to see).

### 2. Test maps

Every change is checked on this fixed set: C&C_Islands (reference), C&C_Field (open terrain, day), one night or snow map if the game has one (e.g. Hourglass or Glacier), and one interior (inside a base building). The planner confirms the exact map files that exist in the install.

### 3. Performance budget

All visual upgrades together may cost at most about 3 ms per frame on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %). Each effect is switchable on its own (`RhiEnhancement`, Options > Enhancements) with a sensible default in code, and its cost is measured and documented in docs/BENCHMARK.md. Nothing may break on GPUs without ray tracing: the non-RT path must still look clearly better than before or at least unchanged.

### 4. Who judges

The agent captures the current state (render capture harness, targeted views per test map) and writes a list of what looks dated, compared with the visual target. The user approves the prioritized list before follow-up issues are created; the planner sets `needs-human` with the list for that approval. After approval, each improvement is its own issue, and implementers attach before/after captures so the user can judge by eye.

### 5. Order

1. Lighting and atmosphere (biggest effect, visible on every map).
2. Materials (water, terrain, rock, metal, concrete).
3. Effects (explosions, smoke, impacts, debris).
4. Post (tone mapping, grading, bloom, lens).

## Verification

- Before/after captures with `renegade.exe --capture-map` on all test maps plus `tests/render/rendiff.py` reports; targeted by-eye screenshots for the user.
- Benchmarks with `tools/linux/rrtest.py` at the reference settings and with RT features off.
- Dated section in docs/RHI_DESIGN.md for each renderer change.
