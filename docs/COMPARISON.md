# Before and after: the visual upgrade

Screenshots of the same camera views, rendered by the previous build ("Before") and by the current one ("After"). To compare them with a slider, open [comparison.html](comparison.html) in a browser. Both use the same `openw3d.ini` and resolution (3440x1440); only the executable differs, so every difference comes from the renderer and its new defaults.

- Before: the build installed on 2026-12-24.
- After: `main` at `afb550e9` (2026-12-28), with the HD textures and smoothed meshes (level 1) of that version's generator.

## Night base lighting (C&C_Field)

Street lamps now light the ground around them and glow softly in the night air; bright screens and lamps bloom without washing out the scene.

Before:

![Field: GDI refinery at night, before](images/comparison/field_gdi_ref_sun_before.jpg)

After:

![Field: GDI refinery at night, after](images/comparison/field_gdi_ref_sun_after.jpg)

The Obelisk's lights, the airstrip's red glow and the lamps stand out against the night sky.

Before:

![Field: Nod base with Obelisk, before](images/comparison/field_obelisk_before.jpg)

After:

![Field: Nod base with Obelisk, after](images/comparison/field_obelisk_after.jpg)

## Explosions

Explosion cores stay bright and hot without clipping into a white blob, debris flies out of the blast and the fireball lights the ground and buildings around it.

Before:

![Explosion on C&C_Field, before](images/comparison/effects_explosion_before.jpg)

After:

![Explosion on C&C_Field, after](images/comparison/effects_explosion_after.jpg)

## Waterfall

Lit water with more depth and contrast; the falling water catches the light.

Before:

![Waterfall, before](images/comparison/fall_side_before.jpg)

After:

![Waterfall, after](images/comparison/fall_side_after.jpg)

## Snow and ice cave (C&C_Glacier)

Light falling through the cave opening scatters in the air, so the opening reads as a light source.

Before:

![Glacier: ice cave overhang, before](images/comparison/snow_overhang_light_before.jpg)

After:

![Glacier: ice cave overhang, after](images/comparison/snow_overhang_light_after.jpg)

Building surfaces get finer detail and the distance fades into haze.

Before:

![Glacier: Nod refinery wall, before](images/comparison/snow_nod_ref_before.jpg)

After:

![Glacier: Nod refinery wall, after](images/comparison/snow_nod_ref_after.jpg)

## Sunset island (C&C_Islands)

Soft, layered sunset clouds with darker undersides drift across the sky; buildings throw long sunset shadows across the grass.

Before:

![Islands: Nod refinery, before](images/comparison/islands_nod_ref_before.jpg)

After:

![Islands: Nod refinery, after](images/comparison/islands_nod_ref_after.jpg)

Before:

![Islands: GDI base wall, before](images/comparison/islands_shadow_wall_before.jpg)

After:

![Islands: GDI base wall, after](images/comparison/islands_shadow_wall_after.jpg)

Sand with fine grain, lit water with reflections of the sky.

Before:

![Islands: beach and water, before](images/comparison/rain_shore_water_before.jpg)

After:

![Islands: beach and water, after](images/comparison/rain_shore_water_after.jpg)

## Interiors

Light from lamps, screens and doorways falls into the rooms; corners and wall bases darken, so rooms get depth instead of one flat colour.

Before:

![Refinery corridor, before](images/comparison/int_ref_mct_before.jpg)

After:

![Refinery corridor, after](images/comparison/int_ref_mct_after.jpg)

Before:

![Barracks, door to the outside, before](images/comparison/int_barracks_door_in_before.jpg)

After:

![Barracks, door to the outside, after](images/comparison/int_barracks_door_in_after.jpg)

Before:

![Weapons factory control room, before](images/comparison/int_wf_mct_before.jpg)

After:

![Weapons factory control room, after](images/comparison/int_wf_mct_after.jpg)

## How these were made

With the Linux test tool (see [LINUX_CROSS_BUILD.md](LINUX_CROSS_BUILD.md)): one deterministic capture per entry of the visual test set for each executable, then the image pairs.

```
python -I tools/linux/rrtest.py capture-set showcase_orig --exe renegade.exe
python -I tools/linux/rrtest.py capture-set showcase_fixed
python -I tools/linux/comparison_sbs.py build/rrtest/showcase_orig build/rrtest/showcase_fixed docs/images/comparison field/field_obelisk ...
```
