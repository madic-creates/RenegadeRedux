# Visual upgrade phase 3: geometry detail

Issue: td-f9ded7. Status: decisions settled by the user (2026-12-27), ready for planning. Builds on docs/specs/visual-upgrade.md (visual target, test maps, switchability, judging); this spec only adds what is specific to geometry.

## Goal

Add geometric detail where the original meshes look low-poly: rock, terrain, walls, round shapes on vehicles and props, and small clutter at building edges. Start with a feasibility audit with captures and cost estimates, then a prioritized proposal list for user approval, like phase 1.

Fixed constraints from the issue: no game data in the repo or setup; anything derived from original meshes is generated at run time or on the player's PC (like `setup/hd/make_hd.py`). Collision and hit boxes stay unchanged (multiplayer compatibility). Every effect is switchable on its own (`RhiEnhancement`) with a sensible default in code.

Audit candidates: (1) extend the existing PN silhouettes / GPU tessellation with displacement from generated height maps for rock, terrain and walls; (2) offline mesh subdivision on the player's PC for round shapes (vehicles, rocks, pipes), and where it fails on hard-edged buildings; (3) procedural scatter geometry like the grass (rubble, small rocks, bushes, debris at building edges); (4) longer LOD distances and their CPU cost.

## Decisions

### 1. Budget: own 2 ms

Geometry detail gets its own GPU budget of at most 2 ms per frame on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %), separate from the 3 ms of phases 1 and 2. Measured and documented in docs/BENCHMARK.md like the other upgrades.

### 2. CPU limit on Islands

Islands is CPU-bound (about 2 ms in draw calls). Geometry work may add at most 0.2 ms of CPU time per frame on Islands; everything beyond that must run on the GPU (tessellation, instancing, GPU culling), not as more draw calls. This applies to longer LOD distances too.

### 3. RT consistency

RT shadows, AO and GI may trace the undisplaced geometry, as long as no visible errors result (for example light leaking, floating or detached shadows, self-shadowing acne on displaced surfaces). Putting displacement into the BLAS is not required. If visible errors appear, the implementer documents them with captures and proposes a fix (bias, limited displacement height, or BLAS displacement for specific cases).

### 4. Hardware floor

GPU tessellation is not a requirement. GPUs without it keep today's look. Features that only work with tessellation (or mesh shaders) may still be implemented, as long as they are switchable and the fallback is the current look, without errors.

### 5. Generated meshes on the player's PC

Offline mesh subdivision on the player's PC (in the style of `setup/hd/`) is allowed as opt-in, with at most a few minutes of generation time and at most about 1 GB of disk space. Changes there follow the `setup/hd/` rules (bump `hd/hd_version.txt` when the output changes).

### 6. Test set and judging

Same fixed test maps and approval flow as phase 1 (docs/specs/visual-upgrade.md sections 2 and 4): the audit ends with a prioritized list for the user (`needs-human`), each approved improvement is its own issue with before/after captures. In addition, each audit and issue includes geometry close-ups: rock faces, building edges and corners, and vehicles.
