# Live graphics options: apply without restarting the game

Issue: td-9188ec. Status: decisions settled by the user (2026-12-26, td log of td-9188ec), ready for planning.

## Goal

Today most graphics settings (Options > Configuration > Enhancements, the Visual upgrade tab, the RT features, upscaler, render scale) take effect only after a restart, and the options screen shows a restart note. Apply them live when the options are confirmed, so the player can compare looks without restarting. Options that really cannot change live keep the restart note, shown only for those.

## Decisions

### 1. When a change applies

On OK/Apply of the options screen, not per checkbox. Allowed in the main menu and mid-match. In multiplayer the change is client-side only (nothing is sent to or enforced by the server).

### 2. Hitch

Up to about 2 s per apply is acceptable. While it runs, a short "please wait" indicator is shown.

### 3. Scope

Must become live: every `RhiEnhancement` (Enhancements and Visual upgrade tabs, including the volumetric fog quality), the RT features (shadows, AO, reflections, GI, relight), upscaler type and mode, render scale, HDR/bloom.

May stay restart-only for now: resolution, window mode, vsync and display HDR (a swapchain rebuild is a separate topic). Other options already live stay live.

The planner decides the exact live/restart split from an inventory of the code; no separate approval phase. An option kept restart-only needs a stated technical reason.

### 4. Forced values

When a command-line flag or an environment variable forces a value, its checkbox (or combo box) is greyed out with a short hint that it is set by the command line / environment. Overrides keep precedence over the INI and the dialog, as today. INI saving stays unchanged.

### 5. Failure

If a live re-init fails (for example DLSS init, or out of memory while rebuilding ray tracing resources), the feature stays off and a short message tells the player. No silent revert to the old value.

### 6. Every feature stays switchable

Every `RhiEnhancement` keeps its own toggle; defaults in code unchanged.

## Verification

- For each live option: toggle it in game without restart, capture before and after the toggle, and compare the after frame with a fresh start using the same setting via `tests/render/rendiff.py`, with a tolerance (TAA history differs right after a toggle). Every feature must visibly turn on and off.
- No Vulkan validation errors during toggles; no leaks (memory, descriptors, images) over repeated toggles.
- Each apply stays within about 2 s on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %).
- Dated section in `docs/RHI_DESIGN.md` for the renderer changes.
