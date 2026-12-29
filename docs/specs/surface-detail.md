# Surface detail generated on the player's PC

Issue: td-6d710b (visual scout, label `plan`). Status: ready for planning. Builds on docs/specs/visual-upgrade.md (visual target, test maps, switchability, judging) and docs/specs/visual-geometry.md (generated data on the player's PC, collision, RT consistency, hardware floor). This spec adds nothing new as a product decision: it collects what the issue and the user settled and says which part of the issue is already built.

## Goal

Buildings, floors, ground and props read with modern detail at 1 to 3 m: surfaces with real depth (parallax) instead of flat paint, normal and roughness maps that make concrete, metal, sand and rock respond differently, and wear and grime where surfaces meet. Pillar "detail at every distance" of the visual target (modern Call of Duty, docs/specs/visual-upgrade.md decision 1).

## Settled

1. **Everything from the player's own files.** Maps are generated on the player's PC by `setup/hd/` (like the material maps) or at run time; no game data in the repo or the setup (docs/specs/visual-upgrade.md decision 1, docs/specs/visual-geometry.md). Output changes in `setup/hd/` bump `setup/hd/hd_version.txt`; the payload check stays clean.
2. **Budget ignored** (user decision 2026-12-29, in the issue): no cost limit, but every part reports its GPU and CPU cost, RT and non-RT, in docs/BENCHMARK.md.
3. **Visible by eye** (user decision 2026-12-25): each part must show clearly in before/after close-ups at 1 to 3 m; readability is protected by the toggle and a strength setting, not by damping the effect.
4. **Switchable, defaults in code.** One option per part (`RhiEnhancement` row, INI key, `--flag`, `OPENW3D_*` env), as the other enhancements. Default on where the close-ups show a gain without seams or swimming; otherwise off with the reason in the docs.
5. **RT and non-RT.** All parts are raster and look the same on both paths. RT passes may keep tracing the flat geometry (docs/specs/visual-geometry.md decision 3); the RT surface detail (relight bump) must agree with the raster image, not show a second, unshifted relief.
6. **Collision and hit boxes unchanged** (docs/specs/visual-geometry.md).
7. **Test set:** the fixed test maps (docs/specs/visual-upgrade.md decision 2) plus geometry close-ups (docs/specs/visual-geometry.md decision 6), and close-ups at 1 to 3 m of building walls, floors, edges and rock. Setup time and disk size before and after a full `make_hd.py` run.

## Scope

The issue lists four parts. Their state on 2026-12-29:

1. **Edge bevels on building meshes: built.** `SmoothBuildings` (td-da644b, td-d165b9, td-271071, td-96e909, td-c6511d; docs/RHI_DESIGN.md "Smooth buildings", 2026-12-28) bevels the convex hard edges of the multiplayer shells, the `mg*`/`mn*` structure files and the campaign maps' buildings at setup time, keeps UVs and collision, on by default. The scout's captures (`~/renegade-captures/td-0cb273/`) were taken by `capture-set`, where the INI value and `--visual-defaults` count as off, so they show unbevelled buildings. No new work beyond showing it in the close-up baseline; part 4 builds on its rounded normals.
2. **Parallax occlusion mapping** on walls, floors and ground from generated height maps, for close pixels with a distance fade.
3. **Better generated maps:** per-texture height and normal maps from a better height estimate than the run-time luminance bump; roughness per material class (concrete, painted metal, bare metal, rubber, glass, sand, rock).
4. **Wear and grime** from curvature and cavities, on static world surfaces (vehicles are td-cb72e4).

Out of scope: displacement of terrain and walls (left out by the user in phase 3, docs/plans/2026-12-27-visual-geometry-improvements.md), rock (has its own relief, parallax and displacement, `rock.glsl`, `RockDisplacement`), vehicles and characters.

## Risks named by the issue

Seams on bevelled meshes, parallax swimming at grazing angles, the 2002 art direction (painted shapes the new maps contradict), setup time and disk.
