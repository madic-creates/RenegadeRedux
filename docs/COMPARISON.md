# Before and after: the visual upgrade

Screenshots of the same camera views, rendered by the previous build ("Before") and by the current one ("After"). The first part shows highlights; [All views](#all-views) lists every view of the test set. To compare them with a slider, open [comparison.html](comparison.html) in a browser. Both use the same `openw3d.ini` and resolution (3440x1440); only the executable differs, so every difference comes from the renderer and its new defaults.

- Before: the build installed on 2026-12-24.
- After: `main` at `25a5cdc3` (2026-12-28), with the HD textures and smoothed meshes (level 1) of that version's generator.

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

## All views

Every view of the visual test set, in the order of the set.

### Night base (C&C_Field)

GDI Advanced Guard Tower: before / after

![GDI Advanced Guard Tower, before](images/comparison/field_agt_tower_before.jpg)

![GDI Advanced Guard Tower, after](images/comparison/field_agt_tower_after.jpg)

View across the map into the distance: before / after

![View across the map into the distance, before](images/comparison/field_distance_haze_before.jpg)

![View across the map into the distance, after](images/comparison/field_distance_haze_after.jpg)

GDI refinery: before / after

![GDI refinery, before](images/comparison/field_gdi_ref_sun_before.jpg)

![GDI refinery, after](images/comparison/field_gdi_ref_sun_after.jpg)

Ground close up: before / after

![Ground close up, before](images/comparison/field_ground_closeup_before.jpg)

![Ground close up, after](images/comparison/field_ground_closeup_after.jpg)

Nod base corner in shadow: before / after

![Nod base corner in shadow, before](images/comparison/field_nod_shadow_corner_before.jpg)

![Nod base corner in shadow, after](images/comparison/field_nod_shadow_corner_after.jpg)

Nod base with Obelisk: before / after

![Nod base with Obelisk, before](images/comparison/field_obelisk_before.jpg)

![Nod base with Obelisk, after](images/comparison/field_obelisk_after.jpg)

Base wall: before / after

![Base wall, before](images/comparison/field_shadow_wall_before.jpg)

![Base wall, after](images/comparison/field_shadow_wall_after.jpg)

Night sky: before / after

![Night sky, before](images/comparison/field_sky_before.jpg)

![Night sky, after](images/comparison/field_sky_after.jpg)

Weapons factory from outside: before / after

![Weapons factory from outside, before](images/comparison/field_wf_exterior_before.jpg)

![Weapons factory from outside, after](images/comparison/field_wf_exterior_after.jpg)

### Interiors (C&C_Field)

Barracks, door to the outside: before / after

![Barracks, door to the outside, before](images/comparison/int_barracks_door_in_before.jpg)

![Barracks, door to the outside, after](images/comparison/int_barracks_door_in_after.jpg)

Barracks door from outside: before / after

![Barracks door from outside, before](images/comparison/int_barracks_door_out_before.jpg)

![Barracks door from outside, after](images/comparison/int_barracks_door_out_after.jpg)

Barracks, east side: before / after

![Barracks, east side, before](images/comparison/int_barracks_e_before.jpg)

![Barracks, east side, after](images/comparison/int_barracks_e_after.jpg)

Barracks, far end: before / after

![Barracks, far end, before](images/comparison/int_barracks_far_before.jpg)

![Barracks, far end, after](images/comparison/int_barracks_far_after.jpg)

Barracks, north side: before / after

![Barracks, north side, before](images/comparison/int_barracks_n_before.jpg)

![Barracks, north side, after](images/comparison/int_barracks_n_after.jpg)

Nod refinery control room: before / after

![Nod refinery control room, before](images/comparison/int_nodref_mct_before.jpg)

![Nod refinery control room, after](images/comparison/int_nodref_mct_after.jpg)

Refinery corridor: before / after

![Refinery corridor, before](images/comparison/int_ref_corridor_before.jpg)

![Refinery corridor, after](images/comparison/int_ref_corridor_after.jpg)

Refinery control room: before / after

![Refinery control room, before](images/comparison/int_ref_mct_before.jpg)

![Refinery control room, after](images/comparison/int_ref_mct_after.jpg)

Weapons factory control room: before / after

![Weapons factory control room, before](images/comparison/int_wf_mct_before.jpg)

![Weapons factory control room, after](images/comparison/int_wf_mct_after.jpg)

### Sunset island (C&C_Islands)

North beach: before / after

![North beach, before](images/comparison/islands_beach_n_before.jpg)

![North beach, after](images/comparison/islands_beach_n_after.jpg)

Cliff rock: before / after

![Cliff rock, before](images/comparison/islands_cliff_rock_before.jpg)

![Cliff rock, after](images/comparison/islands_cliff_rock_after.jpg)

View into the distance: before / after

![View into the distance, before](images/comparison/islands_distance_haze_before.jpg)

![View into the distance, after](images/comparison/islands_distance_haze_after.jpg)

Foliage: before / after

![Foliage, before](images/comparison/islands_foliage_before.jpg)

![Foliage, after](images/comparison/islands_foliage_after.jpg)

GDI refinery: before / after

![GDI refinery, before](images/comparison/islands_gdi_ref_before.jpg)

![GDI refinery, after](images/comparison/islands_gdi_ref_after.jpg)

Nod refinery: before / after

![Nod refinery, before](images/comparison/islands_nod_ref_before.jpg)

![Nod refinery, after](images/comparison/islands_nod_ref_after.jpg)

GDI base wall: before / after

![GDI base wall, before](images/comparison/islands_shadow_wall_before.jpg)

![GDI base wall, after](images/comparison/islands_shadow_wall_after.jpg)

Shore and water: before / after

![Shore and water, before](images/comparison/islands_shore_water_before.jpg)

![Shore and water, after](images/comparison/islands_shore_water_after.jpg)

Sky and sun: before / after

![Sky and sun, before](images/comparison/islands_sky_sun_before.jpg)

![Sky and sun, after](images/comparison/islands_sky_sun_after.jpg)

Weapons factory from outside: before / after

![Weapons factory from outside, before](images/comparison/islands_wf_exterior_before.jpg)

![Weapons factory from outside, after](images/comparison/islands_wf_exterior_after.jpg)

### Rain (C&C_Islands)

Cliff rock in the rain: before / after

![Cliff rock in the rain, before](images/comparison/rain_cliff_rock_before.jpg)

![Cliff rock in the rain, after](images/comparison/rain_cliff_rock_after.jpg)

Foliage in the rain: before / after

![Foliage in the rain, before](images/comparison/rain_foliage_before.jpg)

![Foliage in the rain, after](images/comparison/rain_foliage_after.jpg)

GDI refinery in the rain: before / after

![GDI refinery in the rain, before](images/comparison/rain_gdi_ref_before.jpg)

![GDI refinery in the rain, after](images/comparison/rain_gdi_ref_after.jpg)

Wet ground close up: before / after

![Wet ground close up, before](images/comparison/rain_ground_closeup_before.jpg)

![Wet ground close up, after](images/comparison/rain_ground_closeup_after.jpg)

Base wall in the rain: before / after

![Base wall in the rain, before](images/comparison/rain_shadow_wall_before.jpg)

![Base wall in the rain, after](images/comparison/rain_shadow_wall_after.jpg)

Beach and water in the rain: before / after

![Beach and water in the rain, before](images/comparison/rain_shore_water_before.jpg)

![Beach and water in the rain, after](images/comparison/rain_shore_water_after.jpg)

Weapons factory in the rain: before / after

![Weapons factory in the rain, before](images/comparison/rain_wf_exterior_before.jpg)

![Weapons factory in the rain, after](images/comparison/rain_wf_exterior_after.jpg)

### Snow (C&C_Glacier_Flying)

GDI Advanced Guard Tower: before / after

![GDI Advanced Guard Tower, before](images/comparison/snow_agt_before.jpg)

![GDI Advanced Guard Tower, after](images/comparison/snow_agt_after.jpg)

View into the distance: before / after

![View into the distance, before](images/comparison/snow_distance_before.jpg)

![View into the distance, after](images/comparison/snow_distance_after.jpg)

GDI refinery: before / after

![GDI refinery, before](images/comparison/snow_gdi_ref_before.jpg)

![GDI refinery, after](images/comparison/snow_gdi_ref_after.jpg)

Snow close up: before / after

![Snow close up, before](images/comparison/snow_ground_closeup_before.jpg)

![Snow close up, after](images/comparison/snow_ground_closeup_after.jpg)

Guard tower: before / after

![Guard tower, before](images/comparison/snow_guard_tower_before.jpg)

![Guard tower, after](images/comparison/snow_guard_tower_after.jpg)

Nod refinery wall: before / after

![Nod refinery wall, before](images/comparison/snow_nod_ref_before.jpg)

![Nod refinery wall, after](images/comparison/snow_nod_ref_after.jpg)

Obelisk: before / after

![Obelisk, before](images/comparison/snow_obelisk_before.jpg)

![Obelisk, after](images/comparison/snow_obelisk_after.jpg)

Ice cave overhang: before / after

![Ice cave overhang, before](images/comparison/snow_overhang_light_before.jpg)

![Ice cave overhang, after](images/comparison/snow_overhang_light_after.jpg)

Weapons factory from outside: before / after

![Weapons factory from outside, before](images/comparison/snow_wf_exterior_before.jpg)

![Weapons factory from outside, after](images/comparison/snow_wf_exterior_after.jpg)

### Waterfall (C&C_Field)

Foot of the waterfall: before / after

![Foot of the waterfall, before](images/comparison/fall_base_before.jpg)

![Foot of the waterfall, after](images/comparison/fall_base_after.jpg)

Middle of the waterfall: before / after

![Middle of the waterfall, before](images/comparison/fall_mid_before.jpg)

![Middle of the waterfall, after](images/comparison/fall_mid_after.jpg)

Waterfall from the other side: before / after

![Waterfall from the other side, before](images/comparison/fall_other_before.jpg)

![Waterfall from the other side, after](images/comparison/fall_other_after.jpg)

Waterfall from the side: before / after

![Waterfall from the side, before](images/comparison/fall_side_before.jpg)

![Waterfall from the side, after](images/comparison/fall_side_after.jpg)

Waterfall from the side, low: before / after

![Waterfall from the side, low, before](images/comparison/fall_side_lo_before.jpg)

![Waterfall from the side, low, after](images/comparison/fall_side_lo_after.jpg)

Top of the waterfall: before / after

![Top of the waterfall, before](images/comparison/fall_top_before.jpg)

![Top of the waterfall, after](images/comparison/fall_top_after.jpg)

### Explosion, frame by frame (C&C_Field)

Frame 1: before / after

![Frame 1, before](images/comparison/effects_seq_000_before.jpg)

![Frame 1, after](images/comparison/effects_seq_000_after.jpg)

Frame 2: before / after

![Frame 2, before](images/comparison/effects_seq_001_before.jpg)

![Frame 2, after](images/comparison/effects_seq_001_after.jpg)

Frame 3: before / after

![Frame 3, before](images/comparison/effects_seq_002_before.jpg)

![Frame 3, after](images/comparison/effects_seq_002_after.jpg)

Frame 4: before / after

![Frame 4, before](images/comparison/effects_seq_003_before.jpg)

![Frame 4, after](images/comparison/effects_seq_003_after.jpg)

Frame 5: before / after

![Frame 5, before](images/comparison/effects_seq_004_before.jpg)

![Frame 5, after](images/comparison/effects_seq_004_after.jpg)

Frame 6: before / after

![Frame 6, before](images/comparison/effects_explosion_before.jpg)

![Frame 6, after](images/comparison/effects_explosion_after.jpg)

Frame 7: before / after

![Frame 7, before](images/comparison/effects_seq_006_before.jpg)

![Frame 7, after](images/comparison/effects_seq_006_after.jpg)

Frame 8: before / after

![Frame 8, before](images/comparison/effects_seq_007_before.jpg)

![Frame 8, after](images/comparison/effects_seq_007_after.jpg)

### Firing, frame by frame (C&C_Islands)

Frame 1: before / after

![Frame 1, before](images/comparison/firing_seq_000_before.jpg)

![Frame 1, after](images/comparison/firing_seq_000_after.jpg)

Frame 2: before / after

![Frame 2, before](images/comparison/firing_seq_001_before.jpg)

![Frame 2, after](images/comparison/firing_seq_001_after.jpg)

Frame 3: before / after

![Frame 3, before](images/comparison/firing_seq_002_before.jpg)

![Frame 3, after](images/comparison/firing_seq_002_after.jpg)

Frame 4: before / after

![Frame 4, before](images/comparison/firing_seq_003_before.jpg)

![Frame 4, after](images/comparison/firing_seq_003_after.jpg)

Frame 5: before / after

![Frame 5, before](images/comparison/firing_seq_004_before.jpg)

![Frame 5, after](images/comparison/firing_seq_004_after.jpg)

Frame 6: before / after

![Frame 6, before](images/comparison/firing_seq_005_before.jpg)

![Frame 6, after](images/comparison/firing_seq_005_after.jpg)

Frame 7: before / after

![Frame 7, before](images/comparison/firing_seq_006_before.jpg)

![Frame 7, after](images/comparison/firing_seq_006_after.jpg)

Frame 8: before / after

![Frame 8, before](images/comparison/firing_seq_007_before.jpg)

![Frame 8, after](images/comparison/firing_seq_007_after.jpg)

## How these were made

With the Linux test tool (see [LINUX_CROSS_BUILD.md](LINUX_CROSS_BUILD.md)): one deterministic capture per entry of the visual test set for each executable, then the image pairs.

```
python -I tools/linux/rrtest.py capture-set showcase_orig --exe renegade.exe
python -I tools/linux/rrtest.py capture-set showcase_fixed
python -I tools/linux/comparison_sbs.py build/rrtest/showcase_orig build/rrtest/showcase_fixed docs/images/comparison field/field_obelisk effects/seq_005=effects_explosion effects/seq_000=effects_seq_000 firing/seq_000=firing_seq_000 ...
```
