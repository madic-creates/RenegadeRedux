# Relit world

Status: implemented and on by default (2026-12-30), for GPUs with and without ray queries. The default rule below passes in PrelitMode 0 and 2 (the menu's default) on both paths; RT in PrelitMode 2 needed the lightmap fill first (`docs/RHI_DESIGN.md`, "Relit world: the default"). Plan: `docs/plans/2026-12-29-relit-world.md`.

## Goal

World surfaces are lit by the renderer's own sun, sky, bounce and local lights instead of Westwood's baked lightmaps and vertex colours. Interiors lose the flat green wash and the painted dark bands (`int_ref_mct`, `int_hon_mct`), outdoor shade gets its depth from the real sun, and every light source in a room (screens, strip lights, doorways) visibly shapes the space. Pillar "light that grounds things" of `docs/specs/visual-upgrade.md`.

## User decisions (from the issue)

- The 3 ms budget does not apply to this (2026-12-29). Cost is measured and reported, not capped.
- The effect must be clearly visible by eye in the before/after side-by-sides (2026-12-25). Readability is protected by the toggle and the per-level blend, not by damping the effect.
- Toggle: `RhiEnhancement` "Relit world", INI `RelitWorld`, `--relit-world on|off`, `OPENW3D_RELIT_WORLD`, plus a per-level blend override.
- Default rule: on for RT GPUs once the interiors and readability views pass (units in shade at least as visible as today, no interior darker than 80 % of today's mean unless intended). Non-RT on only once probes exist and pass the same checks. Without probes the non-RT path keeps the bake as today.

## What exists today (and why it is not enough)

- `rt_relight.comp` / `rt_relight_apply.comp` (RT level relighting, on by default since VU-06) already trace sun, the cell's level lights and one bounce for prelit draws and rescale each pixel by new / baked light. Three limits keep the bake's look:
  1. **Luminance only.** The apply keeps the bake's colour ("the bake's colours are part of the art"), so the green wash stays by design.
  2. **Per-screen exposure to the bake.** `vk_rt_exposure.h` scales the new light so each screen keeps the bake's log-average brightness. Every room is forced back to its baked brightness; only the distribution inside the screen changes.
  3. **Vertex colours only.** A draw is relit only when stage 0 is texture x diffuse (`record.Relight`, `vk_raytrace.cpp`), with the vertex colour as the bake. Lightmapped prelit draws (`PRELIT_LIGHTMAP_MULTI_TEXTURE`, `PRELIT_LIGHTMAP_MULTI_PASS`; the mode comes from the player's INI `PrelitMode`, 0 = vertex, 2 = multi-texture, engine default multi-pass) keep their lightmap stage, and a band painted there survives.
- RT GI, AO, sun and local light shadows, glowing-surface lights and ceiling fixtures exist and are reused.
- Non-RT: prelit draws are texture x bake in `ffp.frag`; sun shadow maps darken a guessed share of the bake (`Shadow_Prelit_Strength`, day and night shares). Nothing adds sky, bounce or local light.

## Decisions

### 1. Albedo recovery: at run time, per pixel, by dividing out the bake

- albedo = scene colour / bake, where the bake is what the engine multiplied in: the interpolated vertex colour (vertex mode, as today) or the sampled lightmap texel (lightmap modes, new). The RT material records which one, with the lightmap's texture and UV set.
- The division uses the full colour, not luminance. The bake's chroma is removed; a clamp keeps it stable: each channel's ratio is limited to 0..`RELIT_RATIO_MAX` (8), and the bake is floored at `RELIT_BAKE_FLOOR` (0.04 per channel) so near-black bakes do not explode into noise. A per-channel chroma clamp limits the recovered albedo's saturation change to at most `RELIT_CHROMA_MAX` (2x) the texture's own saturation, so a strongly tinted bake does not turn the albedo into its complementary colour.
- Not chosen: a setup-time albedo-normalised lightmap (the HD-pass variant). It would need a W3D rewrite path for every level mesh and a second copy of the level data, and the run-time division already works in the relight. It stays an option if the run-time result shows mip or filtering artefacts at lightmap seams.
- Bands painted into the diffuse texture itself (not the bake) cannot be removed by this. The first plan task finds the source of each named band; a texture-painted band is reported to the user, not hidden.

### 2. Light sources (RT path)

- **Sun / moon:** one ray to the disc (as today), in the engine's light units (`rt_sun_color`, the units dynamic objects are lit with), so world and units match.
- **Sky:** the bounce rays' misses take the level's sky / global ambient colour (as today); in Relit world it is the only ambient term on relit pixels (no constant ambient on top).
- **Level lights:** the W3D level light list (`rt_lights`, light grid), one picked light with a shadow ray (as today); in Relit world the light they send a pixel is at most `RELIT_LEVEL_BAKE` x its bake, so a room whose lamps far outshine its bake (C&C_Field weapons factory) does not wash out.
- **Glowing surfaces and ceiling fixtures:** `rt_dynlight.comp` lights, also in the relight's light pick (they already are for dynamic objects). Their gain is raised in Relit world where a room otherwise has too little light (`RELIT_EMISSIVE_GAIN`, set by measurement in the plan's interior task); a pixel's summed glowing-surface light rolls off towards `RELIT_EMISSIVE_CAP` so rooms full of fixtures do not wash out, never below today's light, and on relit pixels towards `RELIT_GLOW_BAKE` x the pixel's bake, so a room the level lights already light is not lit twice. A static screen within 2 m of a level light takes that light's colour (its brightness stays), and a surface whose later pass multiplies it down is no light.
- **Lightmap fill (RT, lightmap modes):** a lightmapped pixel is never darker than its lightmap, up to `RELIT_LIGHTMAP_FILL` (`RELIT_LIGHTMAP_FILL_NIGHT` at night), and gets a smaller share of the glowing surfaces' bound: lightmaps paint pools and shade the relight does not make again.
- **Bounce:** one bounce (as today); a hit off screen takes texture x bake (prelit) or texture x (ambient + sun) (dynamic), on screen the frame's colour. More bounce rays per pixel where noise demands it; the cost is reported.

### 3. Exposure: absolute, per level

- In Relit world the per-screen normalisation to the bake (limit 2 above) is off. The new light is used in absolute engine units times a per-level gain (`Relit_World_Gain(level)`, default 1, set by measurement where a level comes out too dark or too bright overall).
- Brightness differences between rooms are the point; eye adaptation (`docs/specs/eye-adaptation.md`) does the camera's job of opening up a dark room. Its range stays as it is unless the interior check fails.
- With Relit world off, everything stays as today (luminance-only apply, per-screen exposure).

### 4. Non-RT path: irradiance probes baked on the player's PC

- **What:** a sparse grid of L1 spherical-harmonic irradiance probes per level (RGB, 4 coefficients each), 2 m spacing, only in grid cells within 4 m of static geometry, capped at 262 144 probes. Probes carry sky, level lights (with visibility) and one bounce; the sun's direct light is not in them (it comes from the shadow maps per pixel). Probes inside geometry (more than 30 % of their rays hit back faces) are invalid and skipped by the lookup.
- **Bake:** on the CPU, in a background job at the first load of a level, using the physics scene's static-geometry ray cast (available on every machine). A bounce hit takes the hit mesh's texture x bake average. The result is cached in the game folder (`Data/Cache/relit/<level>_<hash>.probes`, hash of the level file and the bake version); nothing is shipped, no game data in the repo. Until the bake is done the level shows the bake as today.
- **Shade** (`ffp.frag`, prelit draws, Relit world on and probes present): colour = albedo x (sun colour x N.L x shadow-map visibility + probe irradiance at the pixel's position and normal) x level gain, albedo recovered as in decision 1. Probe lookup is trilinear over the 8 surrounding valid probes, weighted by validity and by the normal (probes behind the surface down-weighted), to limit light leaking through walls. The shadow maps then shade only the sun term, so the day and night prelit share hacks (`SHADOW_DAY_PRELIT_SHARE`, `SHADOW_NIGHT_PRELIT_SHARE`) do not apply in Relit world.
- RT GPUs do not use the probes; they trace.

### 5. Per-level blend

- `Relit_World_Blend(level)`: 0 = the bake as today, 1 = full relight; mix of the two final colours. Defaults live in code in a small table (`vk_relit_world.h`); every level not listed is 1. Levels whose art depends on the bake (cutscene sets, M-missions found in the checks) get their entry after the captures show it, with the reason in a comment.
- Override: `OPENW3D_RELIT_WORLD_BLEND` (0..1, all levels) for testing. No INI or menu control for the blend; the menu has the on/off checkbox.

### 6. Switches and live apply

- Row `RELIT_WORLD` in `RhiEnhancementTable`: INI `RelitWorld`, `--relit-world`, `OPENW3D_RELIT_WORLD`, checkbox "Relit world" on the Visual upgrade tab. Applies live (the relight pipelines are rebuilt with the new specialization; `rhi_live_options.h`).
- Needs: RT relighting (`RayTracedRelight`) on an RT GPU; on non-RT, or with RT relighting off, the sun shadow maps and a finished probe bake for the level. Otherwise it reports "Could not turn on" like other dependent rows, and the world keeps the bake.
- Diagnostics: `OPENW3D_RELIT_LOG=1` logs per draw (once per mesh) the prelit mode, the bake source and whether it is relit; `OPENW3D_RELIT_DEBUG=1..3` shows albedo, new light, and the bake for relit pixels (both paths).

## Final constants

In `vk_relit_world.h` unless named otherwise; each has its measurement in a comment and in `docs/RHI_DESIGN.md`.

- Albedo recovery: `RELIT_RATIO_MAX` 8, `RELIT_BAKE_FLOOR` 0.04, `RELIT_CHROMA_MAX` 2; roll-off from `RELIT_KNEE` 0.8.
- RT: `RELIT_EMISSIVE_GAIN` 4, `RELIT_EMISSIVE_CAP` 0.25, `RELIT_GLOW_BAKE` 0.3 (at least `RELIT_GLOW_BAKE_MIN` 0.25), `RELIT_LEVEL_BAKE` 0.5, `RELIT_CAST_SHADE` 0.8, `RELIT_BOUNCE_RANGE` 300 m, `RELIT_NIGHT_AVERTED` 0.2.
- Levels: gain 1 everywhere, blend 1 everywhere but `M13.mix` (0.5).
- Without a path that can light the world the bake stays: no RT relighting and no sun shadow maps, or the probe bake not finished yet.

## Checks (how "pass" is decided)

Both `PrelitMode` 0 and 2 have to pass.


- Whole visual set (`tests/render/visual_set/visual_set.json`), RT and non-RT, before/after side-by-sides in `~/renegade-captures/<issue-id>/`.
- Region numbers per view (`tests/render/relit_regions.json` plus a small script): the `int_ref_mct` and `int_hon_mct` band regions against the wall beside them (gone = within 15 % of the neighbouring wall, unless the band's source is the texture); interior wall and floor contrast around light sources; outdoor shade / sun ratios on Islands (`islands_nod_ref`, `islands_wf_exterior`, `islands_gdi_ref`).
- Interior floor: every interior view's frame mean at least 80 % of today's (same build, Relit world off), unless the view is listed as intentionally darker with the reason.
- Readability: `readability_day`, `readability_night`, `readability_night_far`, `readability_smoke`: the unit regions' contrast against their surroundings at least today's.
- Cost: `rrtest bench` at reference settings, RT and non-RT, plus the probe bake time per level, in `docs/BENCHMARK.md`.
