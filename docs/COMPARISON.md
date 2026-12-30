# Before and after: the visual upgrade

Screenshots of the same camera views with the original look ("Before") and with everything Renegade Redux adds ("After"). The first part shows highlights; [All views](#all-views) lists every view. To compare them with a slider, open [comparison.html](comparison.html) in a browser.

- Before: the original look: every enhancement, ray tracing, the HD textures and the upscaler switched off.
- After: `main` at `0d45386b` (2026-12-30) with every enhancement on, ray tracing, TAAU at full resolution and the HD textures of version 27.

Both are rendered by the same executable at 3440x1440 with fixed settings, none from a player's `openw3d.ini`; only the enhancement switches differ. Indoor views use the level's lightmaps (the menu's default). Outdoor views use its vertex lighting on both sides, because grass does not grow with lightmaps yet: with the default setting the "After" pictures outdoors have no grass blades at the moment.

## Night base lighting (C&C_Field)

Street lamps light the ground and the cliff around them and glow softly in the night air; the refinery's pipes and buttresses throw shadows.

Before:

![GDI refinery, before](images/comparison/field_gdi_ref_sun_before.jpg)

After:

![GDI refinery, after](images/comparison/field_gdi_ref_sun_after.jpg)

Lit clouds and lamp halos fill the night sky behind the Obelisk.

Before:

![Nod base with Obelisk, before](images/comparison/field_obelisk_before.jpg)

After:

![Nod base with Obelisk, after](images/comparison/field_obelisk_after.jpg)

## Interiors

Nod power plant: a dark room still, but the walls, the floor slabs, the console and the terminal can be made out.

Before:

![Nod power plant from the door, before](images/comparison/int_npwr_door_before.jpg)

After:

![Nod power plant from the door, after](images/comparison/int_npwr_door_after.jpg)

Hand of Nod: the light is cooler and tints the grey walls blue; walls, floor and terminal show finer surface detail.

Before:

![Hand of Nod, master control terminal, before](images/comparison/int_hon_mct_before.jpg)

After:

![Hand of Nod, master control terminal, after](images/comparison/int_hon_mct_after.jpg)

Refinery control room: the light has the colour of the room's lamps and falls off across the walls, instead of one strong green tint.

Before:

![Refinery control room, before](images/comparison/int_ref_mct_before.jpg)

After:

![Refinery control room, after](images/comparison/int_ref_mct_after.jpg)

Barracks: the screens light the wall and the floor in front of them, night light falls in through the door.

Before:

![Barracks, door to the outside, before](images/comparison/int_barracks_door_in_before.jpg)

After:

![Barracks, door to the outside, after](images/comparison/int_barracks_door_in_after.jpg)

Weapons factory: a bright doorway to the next room, the floor emblem and the wall panels have relief.

Before:

![Weapons factory control room, before](images/comparison/int_wf_mct_before.jpg)

After:

![Weapons factory control room, after](images/comparison/int_wf_mct_after.jpg)

## Aircraft lamps and headlights

A transport helicopter's landing lamp lights the shadowed cliff in front of it, its red position lamp tints the ground. Before, the lamps were only bright dots.

Before:

![Helicopter over a shadowed meadow, from below (M01), before](images/comparison/cmp_lamps_under_before.jpg)

After:

![Helicopter over a shadowed meadow, from below (M01), after](images/comparison/cmp_lamps_under_after.jpg)

Headlights light the ground in front of the vehicles and the refinery wall. Before, they lit nothing.

Before:

![Vehicle headlights from above (C&C_Field), before](images/comparison/cmp_headlights_before.jpg)

After:

![Vehicle headlights from above (C&C_Field), after](images/comparison/cmp_headlights_after.jpg)

## Rocks (M01)

The rock walls have finer cracks and relief, the far wall stands in the sun and grass lines the path.

Before:

![Path between the rock walls, before](images/comparison/cmp_rocks_sun_before.jpg)

After:

![Path between the rock walls, after](images/comparison/cmp_rocks_sun_after.jpg)

The sunlit wall is bright and the wall across the path lies in shade. Before, both had nearly the same light.

Before:

![Sunlit wall on the right, shaded wall on the left, before](images/comparison/cmp_rocks_path_before.jpg)

After:

![Sunlit wall on the right, shaded wall on the left, after](images/comparison/cmp_rocks_path_after.jpg)

The green light of the Tiberium falls on one part of the wall and the path and leaves the rest dark, instead of tinting everything.

Before:

![Tiberium light in the gorge, before](images/comparison/cmp_rocks_green_before.jpg)

After:

![Tiberium light in the gorge, after](images/comparison/cmp_rocks_green_after.jpg)

## Grass and plants

Grass blades grow up to the rock and a little way up the green foot of the wall, thinning out with the slope.

Before:

![Foot of a gorge wall (M01), before](images/comparison/cmp_grass_gorge_close_before.jpg)

After:

![Foot of a gorge wall (M01), after](images/comparison/cmp_grass_gorge_close_after.jpg)

Sunlit grass with the shadow of the refinery across it.

Before:

![Nod refinery, before](images/comparison/islands_nod_ref_before.jpg)

After:

![Nod refinery, after](images/comparison/islands_nod_ref_after.jpg)

Desert plants stand in the sun with a shadow on the ground, the soil around them has stones and relief.

Before:

![Desert tuft (C&C_Canyon), before](images/comparison/cmp_desert_tuft_before.jpg)

After:

![Desert tuft (C&C_Canyon), after](images/comparison/cmp_desert_tuft_after.jpg)

## Tiberium

Clusters of crystals grow out of cracked ground and light it green.

Before:

![Tiberium field, near, before](images/comparison/tib_gdi_near_before.jpg)

After:

![Tiberium field, near, after](images/comparison/tib_gdi_near_after.jpg)

## Explosions

The fireball keeps its shape and colour instead of clipping to white and yellow, with smoke around it and debris in the air.

Before:

![Frame 6, before](images/comparison/effects_explosion_before.jpg)

After:

![Frame 6, after](images/comparison/effects_explosion_after.jpg)

By day the dust and smoke take the sunlight and no longer end in a hard line on the ground.

Before:

![Explosion in the sun, smoke and dust, before](images/comparison/effects_sun_3_before.jpg)

After:

![Explosion in the sun, smoke and dust, after](images/comparison/effects_sun_3_after.jpg)

## Impacts

Bullet holes are small dark holes in the concrete instead of bright rings.

Before:

![Bullet holes in concrete, before](images/comparison/cmp_bullets_before.jpg)

After:

![Bullet holes in concrete, after](images/comparison/cmp_bullets_after.jpg)

A bullet that hits the river leaves a ring on the water. This frame of the original shows nothing yet.

Before:

![Bullets hitting a river at night, before](images/comparison/impacts_water_night_before.jpg)

After:

![Bullets hitting a river at night, after](images/comparison/impacts_water_night_after.jpg)

## Surface relief and HD textures

Grooves and slabs in the concrete have depth and shade in the low sun, and the texture stays sharp up close.

Before:

![GDI refinery buttress (C&C_Islands), before](images/comparison/sd_isl_gdi_corner_before.jpg)

After:

![GDI refinery buttress (C&C_Islands), after](images/comparison/sd_isl_gdi_corner_after.jpg)

The shutter is sharp at arm's length.

Before:

![Refinery shutter (C&C_Field), before](images/comparison/sd_fld_ref_wall_before.jpg)

After:

![Refinery shutter (C&C_Field), after](images/comparison/sd_fld_ref_wall_after.jpg)

The snow has fine structure and is strewn with small dark stones.

Before:

![Snow close up, before](images/comparison/snow_ground_closeup_before.jpg)

After:

![Snow close up, after](images/comparison/snow_ground_closeup_after.jpg)

## Vehicles

Round tyres, a window that reflects the sky, dirt along the lower body and a shadow on the ground.

Before:

![Humvee, before](images/comparison/geo_vday_humvee_wheels_before.jpg)

After:

![Humvee, after](images/comparison/geo_vday_humvee_wheels_after.jpg)

## Water and rain

The falling water has streaks and foam and stands out from the rock.

Before:

![Waterfall from the side, before](images/comparison/fall_side_before.jpg)

After:

![Waterfall from the side, after](images/comparison/fall_side_after.jpg)

Rain leaves puddles and dark wet sand on the beach; the sea reflects the rocks.

Before:

![Beach and water in the rain, before](images/comparison/rain_shore_water_before.jpg)

After:

![Beach and water in the rain, after](images/comparison/rain_shore_water_after.jpg)

## Snow and ice cave (C&C_Glacier_Flying)

Light falling through the cave opening scatters in the air.

Before:

![Ice cave overhang, before](images/comparison/snow_overhang_light_before.jpg)

After:

![Ice cave overhang, after](images/comparison/snow_overhang_light_after.jpg)

The pipe throws a shadow on the refinery wall.

Before:

![Nod refinery wall, before](images/comparison/snow_nod_ref_before.jpg)

After:

![Nod refinery wall, after](images/comparison/snow_nod_ref_after.jpg)

## All views

The visual test set, then the views of the newer features. In a few views (north beach, view across the map on C&C_Field) part of the ground is missing on both sides: the camera stands where a player never does, and the level is not drawn there.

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

Hand of Nod, master control terminal: before / after

![Hand of Nod, master control terminal, before](images/comparison/int_hon_mct_before.jpg)

![Hand of Nod, master control terminal, after](images/comparison/int_hon_mct_after.jpg)

Airstrip tower from the door: before / after

![Airstrip tower from the door, before](images/comparison/int_atr_door_before.jpg)

![Airstrip tower from the door, after](images/comparison/int_atr_door_after.jpg)

Airstrip tower, master control terminal: before / after

![Airstrip tower, master control terminal, before](images/comparison/int_atr_mct_before.jpg)

![Airstrip tower, master control terminal, after](images/comparison/int_atr_mct_after.jpg)

### Power plants (C&C_Hourglass)

GDI power plant, master control terminal: before / after

![GDI power plant, master control terminal, before](images/comparison/int_gpwr_mct_before.jpg)

![GDI power plant, master control terminal, after](images/comparison/int_gpwr_mct_after.jpg)

Nod power plant from the door: before / after

![Nod power plant from the door, before](images/comparison/int_npwr_door_before.jpg)

![Nod power plant from the door, after](images/comparison/int_npwr_door_after.jpg)

Nod power plant, master control terminal: before / after

![Nod power plant, master control terminal, before](images/comparison/int_npwr_mct_before.jpg)

![Nod power plant, master control terminal, after](images/comparison/int_npwr_mct_after.jpg)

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

### Explosion by day (C&C_Hourglass)

Explosion in the sun, early: before / after

![Explosion in the sun, early, before](images/comparison/effects_sun_1_before.jpg)

![Explosion in the sun, early, after](images/comparison/effects_sun_1_after.jpg)

Explosion in the sun, smoke and dust: before / after

![Explosion in the sun, smoke and dust, before](images/comparison/effects_sun_3_before.jpg)

![Explosion in the sun, smoke and dust, after](images/comparison/effects_sun_3_after.jpg)

Explosion in the sun, second blast: before / after

![Explosion in the sun, second blast, before](images/comparison/effects_sun_5_before.jpg)

![Explosion in the sun, second blast, after](images/comparison/effects_sun_5_after.jpg)

### Firing, frame by frame (C&C_Islands)

Firing, frame 1: before / after

![Firing, frame 1, before](images/comparison/firing_seq_000_before.jpg)

![Firing, frame 1, after](images/comparison/firing_seq_000_after.jpg)

Firing, frame 2: before / after

![Firing, frame 2, before](images/comparison/firing_seq_001_before.jpg)

![Firing, frame 2, after](images/comparison/firing_seq_001_after.jpg)

Firing, frame 3: before / after

![Firing, frame 3, before](images/comparison/firing_seq_002_before.jpg)

![Firing, frame 3, after](images/comparison/firing_seq_002_after.jpg)

Firing, frame 4: before / after

![Firing, frame 4, before](images/comparison/firing_seq_003_before.jpg)

![Firing, frame 4, after](images/comparison/firing_seq_003_after.jpg)

Firing, frame 5: before / after

![Firing, frame 5, before](images/comparison/firing_seq_004_before.jpg)

![Firing, frame 5, after](images/comparison/firing_seq_004_after.jpg)

Firing, frame 6: before / after

![Firing, frame 6, before](images/comparison/firing_seq_005_before.jpg)

![Firing, frame 6, after](images/comparison/firing_seq_005_after.jpg)

Firing, frame 7: before / after

![Firing, frame 7, before](images/comparison/firing_seq_006_before.jpg)

![Firing, frame 7, after](images/comparison/firing_seq_006_after.jpg)

Firing, frame 8: before / after

![Firing, frame 8, before](images/comparison/firing_seq_007_before.jpg)

![Firing, frame 8, after](images/comparison/firing_seq_007_after.jpg)

### Impacts

Bullet holes in concrete: before / after

![Bullet holes in concrete, before](images/comparison/cmp_bullets_before.jpg)

![Bullet holes in concrete, after](images/comparison/cmp_bullets_after.jpg)

Bullets hitting the sea: before / after

![Bullets hitting the sea, before](images/comparison/impacts_water_before.jpg)

![Bullets hitting the sea, after](images/comparison/impacts_water_after.jpg)

Bullets hitting a river at night: before / after

![Bullets hitting a river at night, before](images/comparison/impacts_water_night_before.jpg)

![Bullets hitting a river at night, after](images/comparison/impacts_water_night_after.jpg)

### Aircraft lamps and headlights

Helicopter over a shadowed meadow, from below (M01): before / after

![Helicopter over a shadowed meadow, from below (M01), before](images/comparison/cmp_lamps_under_before.jpg)

![Helicopter over a shadowed meadow, from below (M01), after](images/comparison/cmp_lamps_under_after.jpg)

Helicopter in front of a shadowed cliff (M01): before / after

![Helicopter in front of a shadowed cliff (M01), before](images/comparison/cmp_lamps_cliff_before.jpg)

![Helicopter in front of a shadowed cliff (M01), after](images/comparison/cmp_lamps_cliff_after.jpg)

Three aircraft over the night base, from the ground (C&C_Field): before / after

![Three aircraft over the night base, from the ground (C&C_Field), before](images/comparison/cmp_lamps_low_before.jpg)

![Three aircraft over the night base, from the ground (C&C_Field), after](images/comparison/cmp_lamps_low_after.jpg)

Three aircraft over the night base, from above (C&C_Field): before / after

![Three aircraft over the night base, from above (C&C_Field), before](images/comparison/cmp_lamps_overview_before.jpg)

![Three aircraft over the night base, from above (C&C_Field), after](images/comparison/cmp_lamps_overview_after.jpg)

Vehicle headlights from above (C&C_Field): before / after

![Vehicle headlights from above (C&C_Field), before](images/comparison/cmp_headlights_before.jpg)

![Vehicle headlights from above (C&C_Field), after](images/comparison/cmp_headlights_after.jpg)

Vehicle headlights from the front (C&C_Field): before / after

![Vehicle headlights from the front (C&C_Field), before](images/comparison/cmp_headlights_front_before.jpg)

![Vehicle headlights from the front (C&C_Field), after](images/comparison/cmp_headlights_front_after.jpg)

Vehicle headlights on the refinery (C&C_Field): before / after

![Vehicle headlights on the refinery (C&C_Field), before](images/comparison/cmp_headlights_beam_before.jpg)

![Vehicle headlights on the refinery (C&C_Field), after](images/comparison/cmp_headlights_beam_after.jpg)

### Rocks (M01)

Entrance of the gorge: before / after

![Entrance of the gorge, before](images/comparison/cmp_rocks_entrance_before.jpg)

![Entrance of the gorge, after](images/comparison/cmp_rocks_entrance_after.jpg)

Tiberium light in the gorge: before / after

![Tiberium light in the gorge, before](images/comparison/cmp_rocks_green_before.jpg)

![Tiberium light in the gorge, after](images/comparison/cmp_rocks_green_after.jpg)

Bend from the shade into the sun: before / after

![Bend from the shade into the sun, before](images/comparison/cmp_rocks_bend_before.jpg)

![Bend from the shade into the sun, after](images/comparison/cmp_rocks_bend_after.jpg)

Path between the rock walls: before / after

![Path between the rock walls, before](images/comparison/cmp_rocks_sun_before.jpg)

![Path between the rock walls, after](images/comparison/cmp_rocks_sun_after.jpg)

Sunlit wall on the right, shaded wall on the left: before / after

![Sunlit wall on the right, shaded wall on the left, before](images/comparison/cmp_rocks_path_before.jpg)

![Sunlit wall on the right, shaded wall on the left, after](images/comparison/cmp_rocks_path_after.jpg)

### Grass and plants

Foot of a gorge wall (M01): before / after

![Foot of a gorge wall (M01), before](images/comparison/cmp_grass_gorge_close_before.jpg)

![Foot of a gorge wall (M01), after](images/comparison/cmp_grass_gorge_close_after.jpg)

Path through the gorge (M01): before / after

![Path through the gorge (M01), before](images/comparison/cmp_grass_gorge_bend_before.jpg)

![Path through the gorge (M01), after](images/comparison/cmp_grass_gorge_bend_after.jpg)

Ledge under a green cliff (C&C_Field): before / after

![Ledge under a green cliff (C&C_Field), before](images/comparison/cmp_grass_ledge_before.jpg)

![Ledge under a green cliff (C&C_Field), after](images/comparison/cmp_grass_ledge_after.jpg)

Meadow in front of a rock (C&C_Islands): before / after

![Meadow in front of a rock (C&C_Islands), before](images/comparison/cmp_grass_rock_foot_before.jpg)

![Meadow in front of a rock (C&C_Islands), after](images/comparison/cmp_grass_rock_foot_after.jpg)

Top of a green rock (C&C_Islands): before / after

![Top of a green rock (C&C_Islands), before](images/comparison/cmp_grass_top_before.jpg)

![Top of a green rock (C&C_Islands), after](images/comparison/cmp_grass_top_after.jpg)

Desert tuft (C&C_Canyon): before / after

![Desert tuft (C&C_Canyon), before](images/comparison/cmp_desert_tuft_before.jpg)

![Desert tuft (C&C_Canyon), after](images/comparison/cmp_desert_tuft_after.jpg)

Cactus (C&C_Canyon): before / after

![Cactus (C&C_Canyon), before](images/comparison/cmp_desert_cactus_before.jpg)

![Cactus (C&C_Canyon), after](images/comparison/cmp_desert_cactus_after.jpg)

Canyon wall and ground (C&C_Canyon): before / after

![Canyon wall and ground (C&C_Canyon), before](images/comparison/cmp_desert_wide_before.jpg)

![Canyon wall and ground (C&C_Canyon), after](images/comparison/cmp_desert_wide_after.jpg)

### Tiberium (C&C_Islands)

Tiberium field, near: before / after

![Tiberium field, near, before](images/comparison/tib_gdi_near_before.jpg)

![Tiberium field, near, after](images/comparison/tib_gdi_near_after.jpg)

Tiberium field by the GDI base: before / after

![Tiberium field by the GDI base, before](images/comparison/tib_gdi_mid_before.jpg)

![Tiberium field by the GDI base, after](images/comparison/tib_gdi_mid_after.jpg)

Tiberium field by the Nod base: before / after

![Tiberium field by the Nod base, before](images/comparison/tib_nod_mid_before.jpg)

![Tiberium field by the Nod base, after](images/comparison/tib_nod_mid_after.jpg)

### Vehicles by day (C&C_Hourglass)

Row of vehicles: before / after

![Row of vehicles, before](images/comparison/geo_vday_row_before.jpg)

![Row of vehicles, after](images/comparison/geo_vday_row_after.jpg)

Humvee: before / after

![Humvee, before](images/comparison/geo_vday_humvee_wheels_before.jpg)

![Humvee, after](images/comparison/geo_vday_humvee_wheels_after.jpg)

Mammoth tank: before / after

![Mammoth tank, before](images/comparison/geo_vday_mammoth_before.jpg)

![Mammoth tank, after](images/comparison/geo_vday_mammoth_after.jpg)

Nod buggy: before / after

![Nod buggy, before](images/comparison/geo_vday_buggy_before.jpg)

![Nod buggy, after](images/comparison/geo_vday_buggy_after.jpg)

### Surfaces close up

GDI refinery buttress (C&C_Islands): before / after

![GDI refinery buttress (C&C_Islands), before](images/comparison/sd_isl_gdi_corner_before.jpg)

![GDI refinery buttress (C&C_Islands), after](images/comparison/sd_isl_gdi_corner_after.jpg)

Weapons factory panel (C&C_Islands): before / after

![Weapons factory panel (C&C_Islands), before](images/comparison/sd_isl_wf_panel_before.jpg)

![Weapons factory panel (C&C_Islands), after](images/comparison/sd_isl_wf_panel_after.jpg)

Beach sand (C&C_Islands): before / after

![Beach sand (C&C_Islands), before](images/comparison/sd_isl_sand_before.jpg)

![Beach sand (C&C_Islands), after](images/comparison/sd_isl_sand_after.jpg)

Barracks wall (C&C_Field): before / after

![Barracks wall (C&C_Field), before](images/comparison/sd_fld_bar_wall_before.jpg)

![Barracks wall (C&C_Field), after](images/comparison/sd_fld_bar_wall_after.jpg)

Refinery shutter (C&C_Field): before / after

![Refinery shutter (C&C_Field), before](images/comparison/sd_fld_ref_wall_before.jpg)

![Refinery shutter (C&C_Field), after](images/comparison/sd_fld_ref_wall_after.jpg)

Concrete slab and gravel (C&C_Field): before / after

![Concrete slab and gravel (C&C_Field), before](images/comparison/sd_fld_concrete_before.jpg)

![Concrete slab and gravel (C&C_Field), after](images/comparison/sd_fld_concrete_after.jpg)

Guard tower base (C&C_Glacier_Flying): before / after

![Guard tower base (C&C_Glacier_Flying), before](images/comparison/sd_snow_agt_wall_before.jpg)

![Guard tower base (C&C_Glacier_Flying), after](images/comparison/sd_snow_agt_wall_after.jpg)

## How these were made

With the Linux test tool (see [LINUX_CROSS_BUILD.md](LINUX_CROSS_BUILD.md)): the captures of both sides, the image pairs (Pillow and jpegoptim), then both pages from the shot list in `comparison_pages.py`. Change texts and shots there, not in the pages; the test gate compares them.

```
python -I tools/linux/comparison_capture.py showcase
python -I tools/linux/comparison_pages.py images showcase
python -I tools/linux/comparison_pages.py pages
```
