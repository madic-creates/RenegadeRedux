# Measuring frame time

How to measure the renderer's cost reproducibly with the capture harness (`Code/Commando/rendercapture.cpp`). For image comparison, capture the same map twice (`renegade.exe --capture-map <map.mix> --capture-out <dir>`: 8 fixed views as TGAs) and compare them with `python -I tests/render/rendiff.py <baseline_dir> <candidate_dir> --out <report_dir>`, which reports mean error, changed pixels and PSNR per view.

## With the self-test tool

On Linux, `tools/linux/rrtest.py` runs everything below (setup and settings: [LINUX_CROSS_BUILD.md](LINUX_CROSS_BUILD.md#self-test-tool-toolslinuxrrtestpy)). Game arguments go after `--`:

```
R="python -I tools/linux/rrtest.py"
$R build && $R deploy
$R bench td-1234_a -- --upscaler none --render-scale 1 --rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off
$R bench td-1234_b --env OPENW3D_RT_LIGHT_RAYS=4 -- --upscaler none --render-scale 1 --rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off
$R compare td-1234_a td-1234_b
$R capture td-1234_cap_old --exe renegade_xwin.exe    # an exe deployed from another checkout
$R capture td-1234_cap_new
$R diff td-1234_cap_old td-1234_cap_new
$R bench td-1234_rel --exe renegade.exe -- --upscaler dlss --render-scale 0.67   # the installed release, started the same way
```

- `bench <name>` is the run below (`--seconds`, default 60, `--map`, default `C&C_Field.mix`) with the three environment variables set; `--env K=V` adds more. It prints and stores in `summary.json`: average, p50 and p99 frame time over the play.log frames with focus = 1 and combat = 1 minus the first 60 (`--skip`), the `perf:` frame and fence wait and the `RT profile` per-pass averages over the last two thirds of the run, the frame ring and staging peak and flush count over all in-game `perf:` lines, and the render resolution. If play.log shows a focus loss it runs once more; a second loss gives exit code 3.
- Player out of the map (2026-12-28): a mission map loaded as a practice map (`--map M05.mix`) has no multiplayer spawner, so the game put the player at the origin; on M05 and M07 nothing is under it there and it fell under the level during the settle frames. The generated `spawn_*` views then looked up at the underside of the terrain (`td-83e542_probe_M05/M07`, `td-ccdffb_scan_M05/M07`: eye z -21 and -19, below the level floor) and a `--capture-play` run followed a falling player. Views from a views file were not affected: the camera there does not follow the player. Since then the harness checks the ground under the player when the level is loaded (`capture.txt`: `star spawn x y z ground yes|no`) and moves a player without ground to the mission's start spawner (`star moved to the primary spawner ...`; M05 and M07 start at the mission start). A player that still ends up below the level's lowest point (more than 2 m, `capturestar.h`) in the settle or play frames fails the run: `error star out of the map at <state> frame <n>` and `result FAILED` in `capture.txt`, so `capture` and `capture-set` report FAILED; `bench` prints a warning, stores the line as `star_out_of_map` in `summary.json` and exits with code 4. A test hook that moves the player off the terrain (e.g. `OPENW3D_CAPTURE_MODELS_AT` outside the level) shows up the same way. All other maps of the earlier captures stood on ground at the spawn (eye z of every `spawn_n` above the level floor).
- `compare <a> <b>` prints both summaries side by side with deltas (passes that are zero in both runs are left out).
- `capture <name>` takes the 8 views; `diff <a> <b>` runs `rendiff.py` and adds the largest channel difference per view (rendiff's report also has it now, `--json` writes it machine-readable). `diff <a> <b> --noise <c> <d>` also diffs two captures of the same build and marks views of a vs b that exceed that run-to-run noise (exit code 1 then).
- `capture <name> --views FILE` and `bench <name> --views FILE` use a views file (`name eye_x eye_y eye_z target_x target_y target_z`, `#` comments) instead of the generated views; for bench the camera stays at its first view. The tool copies the file into the game folder as `rrtest_views_<name>.txt` and hands the game that bare name (the game folder is its working directory, so paths with spaces or `&` never reach the game) and removes it after the run, also after an error.
- `capture-set <name>` captures every entry of the fixed visual test set (`tests/render/visual_set/visual_set.json`, table below) into `<results>/<name>/<key>/`, with the entry's map, views file and environment (`--env` wins over it); game arguments after `--` apply to every entry. `--only KEY ...` picks entries, `--set FILE` another manifest. The game lock is held per entry, so other agents can start their runs in between; a second capture may run at the same time ([game slots](LINUX_CROSS_BUILD.md#game-slots-two-captures-at-once)), a bench never does. A failed entry (no `result OK`, fewer images than expected, timeout) does not stop the others; `<results>/<name>/set.json` has `ok`, `views` and `exit_code` per entry, and the exit code is 1 if any entry failed.
- `diff-set <a> <b> [--noise <c> <d>] [--out DIR]` diffs two `capture-set` runs per key into `<out>/<key>/` (default `<results>/diffset_<a>_vs_<b>`) and writes `<out>/summary.md` with one row per view: key, view, mean error, pixels above 8/255, PSNR, max diff, and with `--noise` whether the view is over the noise of c vs d. A key or view that only one side has is a `missing` row. Exit code 1 for a missing row or a view over the noise.
- Run-to-run noise of two captures of the same build (2026-12-25, cross build, own settings): at most 0.006 % of the pixels above 8/255, mean error at most 0.002, but single pixels up to 83/255 on swaying foliage and grass, so judge a max diff only against the noise reference.
- `--wrapper CMD` (bench and capture) puts a command before `proton run ...` like a Steam launch-option wrapper, e.g. `--wrapper "'$HOME/.local/share/goverlay/bgmod/bgmod' env AppId=<shortcut id>"` for the GOverlay profile; it is stored in `summary.json`.
- `--exe renegade.exe` starts the installed release (it is only read, never written) for a baseline started the same way as the test build.
- DLSS and Reflex need the Streamline headers at build time (`$R fetch-sdk` once per machine, then `$R build`); without them `--upscaler dlss` falls back like on a machine without DLSS. FSR likewise needs the FidelityFX headers (also from `$R fetch-sdk`), and its DLLs in the game folder, which `$R deploy` adds. Short check 2026-12-25 (20 s, own settings, `--upscaler fsr --render-scale 0.67`, 2305x965 -> 3440x1440): 3.94 ms average frame; not comparable with the DLSS numbers below (other day, other run length).
- A complete run exits with code 0. A non-zero game exit code is noted and the results are read anyway. Earlier builds ended with exit code 3: Streamline was shut down after the Vulkan device was destroyed, which crashed in the driver and sometimes left the process hanging (fixed in the device destructor, `vk_device.cpp`). The same fault came back on runs whose device was still referenced at exit (`Vulkan: 1 device(s) still alive at shutdown` in the log, e.g. M08 with a views file): the device destructor never ran, so Streamline's DLL freed its samplers during process exit after the driver was gone (exit code 3, sometimes a black window until the 600 s timeout). `Context::Destroy` now shuts Streamline down on that path too, while the device still exists. That path also lists every texture and standalone surface still alive (`Vulkan: leaked device holds ...` with name, size and references), which names the holder. Fixed holders (2026-12-28): the retextured debris pieces, the smoke column prototype, the beam profile texture and the physics textures (stealth effect), which were freed only after the renderer or never; then (td-27e0f7) the blast spheres, which never released their texture (`pu0605.tga`), and the message window text, whose sentence dropped every renderer past its 16 preallocated ones (`DynamicVectorClass::Add` does not grow out of a caller's buffer; the extra text was never drawn either). Since then the effects set, M02, M08 and M11 end with the device destroyed. To find a new holder that is not a named cache, count the Add_Ref/Release_Ref call sites of the leaked textures (return address minus module base, symbolized with `llvm-symbolizer --obj=renegade.exe --relative-address`).

### Visual test set

The fixed set of views for judging the look (`docs/specs/visual-upgrade.md`). `$R capture-set td-1234_before -- <settings>`, change, `$R capture-set td-1234_after -- <settings>`, then `$R diff-set td-1234_before td-1234_after --noise td-1234_before td-1234_before2` (a second run of the old build as noise reference). Coordinates were found with plain captures and `OPENW3D_CAPTURE_FIND=e` (object positions as ground references) and checked by eye on every view (2026-12-25, captures in `~/renegade-captures/td-5ea16a/`). A full set takes about a minute here (10 to 20 s per entry); `diff-set` of two full sets about 80 s (pure Python).

| key | map | views | covers |
|---|---|---|---|
| `islands` | `C&C_Islands.mix` | 10 | reference map: sunset sky and sun, sea and shore, rock, palms and grass, haze over the distance, GDI and Nod buildings, a shadowed wall; `islands_beach_n` is the camera of the Islands benches below |
| `field` | `C&C_Field.mix` | 9 | open terrain, ground close-up, refinery, weapons factory, AGT, Obelisk, a shadowed corner, sky and distance. The map renders as dusk/night (`daylight 0.98`), not as day |
| `snow` | `C&C_Glacier_Flying.mix` | 9 | ice and snow ground up close, ice cave walls, overhangs and light shafts, GDI and Nod buildings; no open sky. Kept over `C&C_Under.mix`, whose outside shows no snow |
| `interior` | `C&C_Field.mix` | 9 | inside base buildings: barracks doorway from outside and from inside, barracks hall, refinery and its MCT, weapons factory, Nod refinery |
| `effects` | `C&C_Field.mix` | 8 | the heavy fight below (one blast every 5 frames from frame 30 at `OPENW3D_CAPTURE_EFFECTS_AT="45 -27"`): explosions, fire, smoke and dynamic lights, `seq_000` to `seq_007` every 8 frames (`OPENW3D_CAPTURE_SEQUENCE="35 8 8"`) from the one camera of `effects.views` |
| `firing` | `C&C_Islands.mix` | 8 | the player fires the chaingun in first person at the GDI base wall (`OPENW3D_CAPTURE_FIRE="40 90 Weapon_Chaingun_Player 3"`: trigger held from frame 40 to 90, the aim sweeping 3 m sideways for a row of bullet holes): muzzle flashes, tracers, impacts, bullet holes; `seq_000` to `seq_007` every 8 frames from frame 50 (`OPENW3D_CAPTURE_SEQUENCE="50 8 8"`), the last two after the burst (holes and smoke without the flash), from the camera of `firing.views` |
| `rain` | `C&C_Islands.mix` | 7 | Islands in rain (`OPENW3D_CAPTURE_RAIN=2`): wet ground and puddles, darker walls. Wet ground needs the Water option (off by code default when the entry was made, on since VU-09), so the entry sets `OPENW3D_WATER=1` (water looks RT in this entry even when the args turn it off). Some views repeat `islands.views` for dry/wet side by sides |
| `waterfall` | `C&C_Field.mix` | 6 | the waterfall on Field (sheet at about -38 -33): streaks and foam, ragged sides, the soft fade where the rocks at its foot cut through the sheet, and the mist there (`Fall_Sheet`, `Fall_Mist`; both fade by the scene depth from `Behind()`). Added 2026-12-26 after the right-handed `Behind()` fix: with the old left-handed formula the mist lay at full strength over the rocks and the sheet ended in a hard edge there, now both fade into the rock (`~/renegade-captures/td-33aa4a/`) |
| `geo_islands` | `C&C_Islands.mix` | 9 | geometry close-ups (`docs/specs/visual-geometry.md`): rock faces from 2 to 4 m, a sea rock ridge against the sky, a rock standing in the grass, GDI refinery corner and wall foot, Nod refinery corner and wall foot, the weapons factory's round rails |
| `geo_field` | `C&C_Field.mix` | 8 | geometry close-ups at night: rocky hill face, grassy rock face beside the refinery under a lamp (the darkest views of the set: night), gravel bumps at a grazing angle, refinery pipe and wall foot, silo, weapons factory and AGT corners, the Obelisk silhouette |
| `geo_snow` | `C&C_Glacier_Flying.mix` | 7 | geometry close-ups in the ice cave: cave wall from 2 m, an ice pillar's foot, the overhang edge against the roof holes, the cave roof, ice ground and an ice slope at grazing angles, ice spires |
| `geo_vehicles` | `C&C_Field.mix` | 7 | bare vehicle models (`OPENW3D_CAPTURE_MODELS`: medium tank, mammoth tank, humvee, Nod buggy, APC) in a row at x 48, y -72 to -30, in the refinery lamps' light: wheels, turret, barrel, hull curves and tracks close, and the row from 16 m. Placement needed the harness fixes of 2026-12-27 (`docs/RHI_DESIGN.md`, capture test hook); geometry entries checked by eye on every view, captures in `~/renegade-captures/td-f9ded7/geocheck/` |
| `geo_vehicles_day` | `C&C_Hourglass.mix` | 7 | the `geo_vehicles` row in daylight (`daylight 1.44`): the same five models on the open dirt of the GDI base west of its centre building (`OPENW3D_CAPTURE_MODELS_AT="-3 -115 180"`, spacing 9: x -15, y -133 to -97), the same close views 3.5 m lower; the row view looks east from the hangar side. For material, reflection and sheen changes the night map Field hides (2026-12-28, `~/renegade-captures/td-caa55f/`) |
| `surface_close` | `C&C_Islands.mix` | 7 | surface close-ups at 1 to 3 m (`docs/specs/surface-detail.md`): GDI refinery buttress with bevelled edges and its panelled wall, Nod refinery corner, weapons factory hazard panel, inside the Hand of Nod (floor and walls), beach sand, a rock face. Found with plain candidate captures from the `OPENW3D_CAPTURE_FIND` MCT positions, checked by eye (2026-12-29, `~/renegade-captures/td-5e2339/`) |
| `surface_close_field` | `C&C_Field.mix` | 10 | the same at night: barracks corrugated wall and bevelled corner, refinery wall, Hand of Nod sloped front and side walls, concrete apron, gravel, inside the barracks (floor, wall) and the refinery (wall) |
| `surface_close_snow` | `C&C_Glacier_Flying.mix` | 2 | snow and ice ground, the AGT's concrete wall |
| `surface_dolly` | `C&C_Field.mix` | 20 | `sd_dolly_wall`: the camera moves 2 m along the barracks' corrugated wall at about 1.5 m (`OPENW3D_CAPTURE_DOLLY="-0.05 0 0"`, `OPENW3D_CAPTURE_SEQUENCE="40 20 2"`, held view), for parallax swimming; HUD and weapon off |

`OPENW3D_CAPTURE_FIRE="first last [weapon [sweep]]"` (`rendercapture.cpp`, with `OPENW3D_CAPTURE_SEQUENCE` and a views file): the player stands on the ground under the first view's eye in first person, the camera fixed at that view, and holds the primary trigger from frame `first` to `last`; `weapon` is a weapon definition name (`-` keeps the player's own; an unknown name lists all of them in `capture.txt`), `sweep` moves the aim sideways across that many metres during the burst. The aim is 0.3 m in front of what the view's line hits, and the clip never runs dry. Doors open when the player stands within a few metres of them, so keep the eye away from doors. The firing frames repeat: grass, water and rain animate with the game time (`Rt_Wave_Time`, `vk_wave_time.h`), which the harness pins to its capture clock. Two runs of one build (2026-12-26) are bit-identical before the burst (`seq_000`, `seq_001`) and differ by a mean error of at most 0.06 during and after it (faint grain across the frame, max diff about 60 at single pixels), down from 1.0 to 1.5 in the grass while the sway ran on a wall clock.

The first-person weapon and the HUD are in every view (the harness keeps them with a views file), so they are part of every before/after diff too.

A set captured without option flags uses the game folder's `openw3d.ini`, which the player (options menu) can change between two runs. Compare sets from different days only with the options pinned on the command line, or check the option lines at the top of both `vulkan.log` files first. Case of 2026-12-28 (`~/renegade-captures/td-fbbed7/`): the Field lamps "lost" their halo in the night air and barely lit the ground between the showcase sets of 2026-12-26 (main 11cf532d) and 2026-12-28 (main 873e142d). No code change caused it. Four things add up: `VolumetricFog=0` in the INI since 2026-12-27 (set outside rrtest between 10:36 and 12:12; no `RT: volumetric fog pipeline` line and `fog 0.0` in the RT targets line of `vulkan.log`; `Lens=1` adds a vignette), the deeper night grade (2d950438) and glow gain 3 (a9e4cfb0), both intended, the red power-off lights that are off again (9f3bfee6: 148 instead of 224 Field lights), and the relighting exposure after a camera cut (ac051103). Before ac051103 each view of a set was lit with the exposure eased in from the previous camera (from 1.0 for the first view), which brightened the night ground of `field_gdi_ref_sun` and `field_obelisk` by about 30 % (mean of the lower frame 72 and 76 against 55 and 51, with fog on, lens off, glow gain 6 and grade contrast 1.0 pinned). With the camera held on the view for 335 frames (`OPENW3D_CAPTURE_SEQUENCE_VIEW=1`) the builds before and after ac051103 settle to the same brightness (59 to 61 against 59 to 63, 49 to 51 against 50), so play looks as it did. Sets captured before ac051103 (2026-12-26 22:56) are no brightness reference for night views.

Checked 2026-12-25 with the tool from a worktree, native 3440x1440, RT features off: `lights` 2.13 ms adaptive vs 4.04 ms with `OPENW3D_RT_LIGHT_RAYS=4`, frame 6.46 vs 8.37 ms. The pass matches the table further down. The whole frames are faster than there (8.3 / 10.0 ms), not yet explained (other settings of that run are the likely cause); compare frame times only within runs of the same day and settings.

## Run

```
renegade.exe --max-fps 0 --reflex off --capture-map "C&C_Field.mix" --capture-out bench_x --capture-play 60
```

with the environment

```
OPENW3D_PERF_LOG=1 OPENW3D_RT_PROFILE=2 OPENW3D_VSYNC=0
```

- `--capture-play 60` loads the map, settles, then runs 60 s in real time at the spawn point and exits. User input is ignored on purpose. With `--capture-views <file>` the camera stays at the file's first view instead (`name eye_x eye_y eye_z target_x target_y target_z`), for a bench away from the spawn.
- `OPENW3D_CAPTURE_PLAYER_AT="x y facing_degrees [z]"` puts the player there once the level is loaded (`capture.txt`: `star moved to ... (OPENW3D_CAPTURE_PLAYER_AT)`), on the topmost terrain under x y, or at height z inside a building; the facing goes to the camera heading, which the player turns with. Together with `OPENW3D_PLAY_INPUT` (scripted keys, e.g. `"4 forward 1; 12 left 1; 22 left 0"`) it walks the soldier into a chosen spot; with either of the two set, `capture.txt` gets the player's position once a second of the play (`star play <s> <x> <y> <z> facing <deg>`). Keep the camera on the spot with `--capture-views`; `turnleft`/`turnright` do nothing then, use the strafe keys.
- **Do not touch the game during the run**: a focus loss sends it to the menu, and those frames (2-3 ms) spoil the average. `play.log` shows it (columns: wall time, game time, frame time, focus, combat active).
- `--max-fps 0` and `OPENW3D_VSYNC=0` remove the limiters, so the frame interval is the real cost.
- `--reflex off`: Reflex sleeps the CPU before each frame, which hides the GPU wait from the perf log. Reflex itself costs no frame time under Proton; the 20 % seen in the baseline below came from a low-latency Vulkan layer of the launch wrapper (see "Launch path and Reflex under Proton").
- Under Steam launch options, quote the map name: the options go through a shell and `&` would cut the line.
- Each start overwrites `_vulkan.log`: rename it after every run.

Variations used so far: RT features with `--rt-shadows|--rt-ao|--rt-reflections|--rt-gi|--rt-relight on|off`, native resolution with `--upscaler none --render-scale 1`.

## Reading the results

- `bench_x/play.log`: per-frame wall time. Use only frames with focus = 1 and combat = 1, skip the first ~60.
- `_vulkan.log`, `perf:` lines (every 300 frames): average frame interval and where the CPU waited. A large `fence` wait means the CPU waits for the GPU (GPU-bound); frame minus fence wait is roughly the CPU's own time. The tail gives the highest use of the per-frame ring (vertices, indices, draw constants) and of the staging buffer (uploads) in those 300 frames, and how often a full one forced a mid-frame `Flush_And_Wait` (submit, then wait for the GPU). Then per frame: `draws` that copy into the ring, MB `copied` (vertices, indices, draw constants, motion, welded normals), `cpu` ms spent in `DrawIndexedPrimitive` and the part of it in the `copy`, then `tris`, the triangles of the world-pass draws among them (a PN-tessellated draw counts its input triangles; grass, trees and other instanced passes are not in it), and `pn`, the draws that used the PN tessellation pipeline (smooth silhouettes); `bench` reports them as `triangles/frame` and `tessellated draws/frame`. Last, with smooth silhouettes, the welded-normal rebuilds per frame (`welds`), the vertices they welded (`verts`) and their CPU ms (`weld`, part of `cpu`). The first line also covers everything since the start (menu, level load).
- `_vulkan.log`, `Memory budget:` line (once at startup): whether the device has `VK_EXT_memory_budget`. With it the heap budgets and usage in the `Memory:` lines come from the driver; without it they are VMA's estimates from its own allocations.
- `_vulkan.log`, `Memory:` lines (once at startup): memory type, heap and heap budget of each frame ring and staging buffer, and whether that is device-local host-visible memory (ReBAR/BAR) or host memory. `OPENW3D_RING_MEMORY=host` forces the rings into host memory, a proxy for a PC without Resizable BAR.
- `_vulkan.log`, `Memory: grass|trees|BLAS input ...` lines (600 frames into each level, at each level change and at exit): where the write-once data (grass tufts, tree meshes, static BLAS input) landed, plus the BAR heap budget; `OPENW3D_STATIC_MEMORY=host` forces it into host memory (see "Write-once GPU data placement").
- `_vulkan.log`, `RT profile (ms):` lines (every 60 frames): GPU time of each ray traced pass at the render resolution in brackets (`vk_profile.cpp`), then after the total the `world raster` (all world draws, from the start of the world phase to the ray traced passes; not part of the total).

## Baseline (2026-12-24, release 0.2.0)

RTX 5060 Ti, 3440x1440, Proton, C&C_Field spawn point, no fighting.

| Run | Frame | fps | p99 | Fence wait | RT passes |
|---|---:|---:|---:|---:|---:|
| Own settings, DLSS 67 %, Reflex on | 10.1 ms | 99 | 10.5 ms | hidden | 2.8 ms |
| Same, Reflex off | 8.0 ms | 125 | 8.7 ms | 5.2 ms | 3.2 ms |
| All RT features on, DLSS 67 %, Reflex on | 11.9 ms | 84 | 13.0 ms | hidden | 5.4 ms |
| Native, no upscaler, RT features off | 10.2 ms | 98 | 11.1 ms | 7.3 ms | 6.0 ms |

All four rows were started from Steam through the bgmod wrapper; its vkPost effects (+1.7 ms measured) and, in the Reflex on rows, its low-latency layer (+3.1 ms measured on the first row) are in the numbers. Only the first two rows were measured again directly through Proton: 6.0 / 6.0 ms ("Launch path and Reflex under Proton").

Findings:
- GPU-bound in every run; the CPU needs about 2.8 ms per frame.
- The `lights` pass (dynamic and emissive lights, `rt_dynlight.comp`) is the largest single pass even with no fighting: 1.8-2.0 ms at 2293x960, 4.06 ms native, about 40 % of the native GPU frame. Its cost is the four shadow rays per glowing surface (up to 24 surfaces).
- `relight rays` still runs with relighting off: that is the surface detail (bump maps on prelit geometry), which shares the pass; the shader returns before any ray at strength 0. Since 2026-12-25 that case is one in-place pass (see below).

## Cross build with DLSS vs release (2026-12-25)

Cross build with Streamline 2.14.16 headers (`rrtest.py fetch-sdk`), own `openw3d.ini`, `--upscaler dlss --render-scale 0.67`, Reflex off (bench default), started directly through Proton by `rrtest.py bench` (no Steam, no bgmod/MangoHud). The release is `renegade.exe` 0.2.0 of the install, started the same way (`--exe renegade.exe`). Both log `DLSS: mode 3, 2293x960 -> 3440x1440`; the cross build with `--reflex on` logs `Reflex: mode 1 (on)`.

| Run | Frame | fps | p99 | RT passes | `lights` |
|---|---:|---:|---:|---:|---:|
| Release 0.2.0 | 5.94 ms | 168 | 6.30 ms | 2.77 ms | 1.79 ms |
| Cross build, main 2026-12-25 | 5.13 ms | 195 | 5.30 ms | 1.98 ms | 0.99 ms |
| Same, `OPENW3D_RT_LIGHT_RAYS=4` | 5.95 ms | 168 | 6.30 ms | 2.79 ms | 1.79 ms |

- With the four shadow rays of the release the cross build is within noise of it (+0.01 ms); the 0.8 ms it is faster by default is entirely the adaptive shadow rays below, merged after 0.2.0. Every other pass is equal. So clang-cl + xwin costs nothing against the MSVC release, and DLSS numbers of the cross build stand for the release.
- Direct through Proton the release takes 5.9 ms at these settings, against the 8.0 ms of the baseline table above (started from Steam with bgmod). That gap is the launch path, not the renderer (td issue "Measure launch path").
- `rrtest.py` summaries of the release show a wrong `perf frame` and fence wait (2.20 / 1.28 ms): release 0.2.0 also writes `perf:` lines in the menu (0.9 ms frames, uncapped), and those fill most of the averaged last two thirds. Its in-game lines read frame 5.86 ms, fence wait 3.2 ms. Compare release runs by the play.log frame times.

## Adaptive shadow rays for glowing surfaces (2026-12-24)

`rt_dynlight.comp` now traces two diagonal rays per glowing surface first and the other two only where they disagree (penumbra); `OPENW3D_RT_LIGHT_RAYS=4` restores four rays always. Same hardware and spot, native 3440x1440, no upscaler, RT features off, Linux cross build (docs/LINUX_CROSS_BUILD.md), Reflex not active (no DLSS):

| Run | Frame | fps | p99 | Fence wait | `lights` |
|---|---:|---:|---:|---:|---:|
| Release 0.2.0 (MSVC) | 10.2 ms | 98 | 11.1 ms | 7.3 ms | 4.06 ms |
| Cross build, `OPENW3D_RT_LIGHT_RAYS=4` | 10.0 ms | 100 | 10.8 ms | 7.5 ms | 4.00 ms |
| Cross build, adaptive (default) | 8.3 ms | 120 | 9.0 ms | 5.9 ms | 2.26 ms |

The cross build matches the MSVC release with four rays, so the gain is the change itself: the pass costs 44 % less, the frame about 20 % less at this resolution.

Image check: `rendiff.py` of C&C_Field captures (8 views, same settings) against `OPENW3D_RT_LIGHT_RAYS=4`: about 1.4 % of the pixels change, by at most 5 of 255; mean error at most 0.012, which two runs of the same build also show (animated objects).

## Surface detail without relighting (2026-12-25)

Relighting off, bump maps on (`--rt-relight off`, `OPENW3D_RT_RELIGHT_BUMP=8`): one in-place `rt_relight.comp` pass instead of rays pass + apply pass (docs/RHI_DESIGN.md). Same hardware and spot, cross build with the tool, other settings the player's own. Old = the commit before, new = this change; "relight" is the apply pass (it lands in that profile mark).

| Run | Frame | p99 | RT total | `relight rays` | `relight` |
|---|---:|---:|---:|---:|---:|
| Native 3440x1440, old | 6.30 / 6.31 ms | 6.9 / 6.8 ms | 4.10 / 4.12 ms | 0.38 / 0.39 ms | 0.10 ms |
| Native, new, `OPENW3D_RT_RELIGHT_DETAIL_ONLY=0` | 6.29 ms | 6.8 ms | 4.10 ms | 0.38 ms | 0.10 ms |
| Native, new | 6.17 / 6.19 ms | 6.6 / 6.6 ms | 4.00 / 4.01 ms | 0.39 / 0.39 ms | 0 |
| TAAU 67 % (2305x965), old | 3.73 ms | 4.0 ms | 2.03 ms | 0.22 ms | 0.08 ms |
| TAAU 67 %, new | 3.63 ms | 3.8 ms | 1.93 ms | 0.20 ms | 0 |

Two runs each where two numbers are given. Gain: about 0.1 ms of GPU time at both resolutions (the apply pass and the image writes), 0.12 ms per frame native. Image check: `rrtest.py diff` of captures old vs new with two captures of the old build as noise reference: every view within noise, mean error at most 0.011, single pixels by 1/255 on the static spawn views.

## Feature cost sweep (2026-12-25)

What each enhancement costs at the C&C_Field spawn point, measured by switching one feature off at a time. Cross build of main 2026-12-25 (commit 0b4e3e6, with Streamline), `rrtest.py bench --seconds 45`, own `openw3d.ini`, Reflex off, two settings:

- **User settings**: `--upscaler dlss --render-scale 0.67` (2293x960 -> 3440x1440). The INI has bump maps, smooth silhouettes, soft particles, volumetric smoke, HD textures, dynamic and emissive lights, grass (with trees and rock relief), HDR, lit decals, max LOD detail, draw distance 150 and debris on; water, volumetric fog, motion blur, depth of field and all ray traced features (shadows, AO, reflections, GI, relight) off.
- **Native**: the same INI with `--upscaler none --render-scale 1` (3440x1440).

Each sweep starts and ends with a reference run (`ref1`, `ref2`) as a drift check, then one run per feature with the switch in the table. The command line overrides the INI (`cUserOptions::Parse_Command_Line` applies the INI first). Trees, rock relief, HD textures and fire have no command line switch and use their environment override. A second sweep on C&C_Islands (more open terrain, other light sources) checks the larger results. Run names `td-2a2002_<user|native|islands|useron>_<feature>` under `build/rrtest/`.

The `lights` pass (emissive lights, adaptive shadow rays) settles in one of two states per run, depending on what glows at the spawn when the run starts: 2.11 or 2.25 ms native (0.95 or 0.99 ms with DLSS), with `relight rays` moving along (0.39 or 0.44 ms). That is the whole native ref drift (6.19 vs 6.39 ms) and it does not depend on the feature under test. So each run is compared with the reference run in the same `lights` state ("delta"). Emissive-off runs have no `lights` pass and are compared with the mean of both references. Two runs of the same build in the same state differ by up to ±0.05 ms, so deltas below 0.1 ms are noise.

| Feature off | Switch | User: frame | User: delta | Native: frame | Native: delta | Pass that changes |
|---|---|---:|---:|---:|---:|---|
| Reference `ref1` / `ref2` | | 5.11 / 5.15 ms | | 6.19 / 6.39 ms | | |
| Emissive lights | `--emissive-lights off` | 4.27 ms | **0.85 ms (16.6 %)** | 4.25 ms | **2.04 ms (32.4 %)** | `lights` 0.95 -> 0, 2.11 -> 0 native |
| Bump maps | `--bump-maps off` | 4.79 ms | **0.36 ms (7.0 %)** | 5.63 ms | **0.76 ms (11.8 %)** | `relight rays` 0.22 -> 0 (0.44 native), rest raster |
| HDR + bloom | `--hdr off` | 4.98 ms | 0.17 ms (3.2 %) | 6.07 ms | 0.32 ms (5.1 %) | raster/post |
| Smooth silhouettes (PN) | `--smooth-silhouettes off` | 5.05 ms | 0.09 ms | 6.07 ms | 0.12 ms | raster |
| Soft particles | `--soft-particles off` | 5.11 ms | 0.04 ms | 6.07 ms | 0.13 ms | raster |
| Grass (and trees, which need it) | `--grass off` | 5.10 ms | 0.04 ms | 6.30 ms | 0.09 ms | grass timer 0.07 ms (0.06 native) |
| Trees | `OPENW3D_TREES=0` | 5.13 ms | 0.02 ms | 6.39 ms | 0.00 ms | none drawn at the spawn |
| Rock relief | `OPENW3D_ROCKS=0` | 5.15 ms | -0.01 ms | 6.40 ms | -0.01 ms | |
| Volumetric smoke | `--volumetric-smoke off` | 5.17 ms | -0.02 ms | 6.38 ms | 0.01 ms | `smoke+fire` is 0 at the spawn |
| Fire volumes | `OPENW3D_FIRE=0` | 5.12 ms | 0.03 ms | 6.36 ms | 0.03 ms | no fire at the spawn |
| HD textures | `OPENW3D_HD_TEXTURES=0` | 5.14 ms | 0.00 ms | 6.19 ms | 0.00 ms | |
| Dynamic lights | `--dynamic-lights off` | 5.16 ms | -0.02 ms | 6.37 ms | 0.02 ms | no fighting, no dynamic lights |
| Lit decals | `--lit-decals off` | 5.12 ms | 0.02 ms | 6.23 ms | -0.04 ms | |
| Max LOD detail | `--max-lod off` | 5.12 ms | 0.02 ms | 6.38 ms | 0.01 ms | |
| Draw distance 150 -> 100 % | `--draw-distance 100` | 5.19 ms | -0.04 ms | 6.39 ms | 0.00 ms | |
| Debris | `--debris off` | 5.17 ms | -0.03 ms | 6.20 ms | -0.01 ms | |

Off in the user's INI, so measured the other way round (user settings plus the feature switched on, refs 5.16 / 5.17 ms):

| Feature on | Switch | Frame | Cost | Pass that changes |
|---|---|---:|---:|---|
| Volumetric fog (quality 3) with clouds | `--volumetric-fog on` | 7.31 ms | **2.15 ms (41.6 %)** | `fog` 1.62 ms, `weather` 0.11 ms, rest raster |
| Depth of field (removed 2026-12-29, RHI_DESIGN "Depth of field removed") | `--depth-of-field on` | 5.32 ms | 0.16 ms | post |
| Motion blur | `--motion-blur on` | 5.29 ms | 0.12 ms | post |
| Water (and wet surfaces, waterfalls) | `--water on` | 5.16 ms | 0.01 ms | no water at the spawn |

C&C_Islands spawn, user settings (refs 5.59 / 5.56 ms, the `lights` pass stable at 1.65 ms): emissive lights 1.57 ms, bump maps 0.41 ms, HDR 0.14 ms, grass 0.03 ms (timer 0.02 ms, 1406 tufts drawn), trees, rock relief and volumetric smoke within noise. The ranking matches Field.

Findings:
- Emissive lights are by far the most expensive feature that is on by default: 0.85 ms with DLSS, 2.0 ms native, 1.6 ms on Islands. That is the `lights` pass only (follow-up td issue "Lights pass: one shadow ray per glowing surface when a temporal upscaler is active", which now carries these numbers).
- Bump maps cost 0.36 ms with DLSS (0.76 ms native): about 0.2 ms is the surface detail in `relight rays` (the RT pass runs only for it while relighting is off), the rest raster (follow-up td issue for bump maps). Measured on the commit before "Surface detail without relighting" above, which takes about 0.1 ms off this cost.
- HDR + bloom is the third largest at 0.17 ms with DLSS, 0.32 ms native, under the 0.3 ms follow-up threshold at user settings.
- Volumetric fog is off for this player but costs 2.15 ms when switched on, the largest of all (follow-up td issue).
- Everything else is below 0.15 ms at both settings and mostly within noise: draw distance, max LOD and HD textures cost nothing measurable on this GPU at this spot.
- Limits of the spot: neither spawn (Field, Islands) draws any tree (the `OPENW3D_TREES_LOG` line never appears), and at neither is there fire, smoke, water or a fight (dynamic lights). Grass is light here (15 506 tufts, 0.07 ms). So trees, smoke/fire, water and dynamic lights are not measured by this sweep, only shown to cost nothing when absent (follow-up td issue for a scene that has them).
- No feature lacks an off switch: the ones without a command line option (trees, rock relief, HD textures, fire) have environment overrides.

## One shadow ray per glowing surface with a temporal upscaler (2026-12-25)

`rt_dynlight.comp` traces one ray per glowing surface per pixel and frame while a temporal upscaler is active (docs/RHI_DESIGN.md); `OPENW3D_RT_LIGHT_RAYS=2` forces the adaptive rays for comparison. Same hardware and spot, cross build with DLSS (Streamline headers) via `rrtest.py bench`, player's own settings, render scale 0.67, Reflex off.

| Run | Frame | p99 | RT total | `lights` |
|---|---:|---:|---:|---:|
| TAAU 67 % (2305x965), adaptive | 3.63 ms | 3.8 ms | 1.94 ms | 1.00 ms |
| TAAU 67 %, one ray (default) | 3.17 / 3.15 ms | 4.6 / 3.5 ms | 1.44 ms | 0.50 ms |
| DLSS 67 % (2293x960), adaptive | 5.08 ms | 5.3 ms | 1.93 ms | 0.99 ms |
| DLSS 67 %, one ray (default) | 4.60 ms | 5.2 ms | 1.43 ms | 0.50 ms |

- The lights pass halves (-0.50 ms) at both; every other pass is equal. Frame -0.46 / -0.48 ms (13 % / 9.5 %).
- The 4.6 ms p99 of the first TAAU run is a single burst of slow frames 45-47 s into the run; the repeat run has 3.5 ms.
- Image check (`rrtest.py diff --noise`, two adaptive captures as noise reference, `--capture-preroll 30`): converged, at most 0.001 % of the pixels above 8/255; static spawn views 1-4/255 off under TAAU, up to 20/255 under DLSS around glowing panels and ceiling lights. Moving camera (`OPENW3D_CAPTURE_DOLLY="0.1 0.05 0"`): up to 46/255 under DLSS, mean error at most 0.018, at most 0.004 % above 8/255. No upscaler: default and `OPENW3D_RT_LIGHT_RAYS=2` are the same mode; the static spawn views are pixel-identical, the rest is the known foliage noise.

## RT scene with default settings (2026-12-25)

What the RT scene costs on a fresh install, where volumetric smoke is the only ray traced feature (and so switches the scene on), and the change that builds it only on frames that trace (docs/RHI_DESIGN.md "RT scene only on frames that trace"). Cross build with the tool, C&C_Field spawn, `rrtest.py bench` (60 s, Reflex off), `--upscaler none --render-scale 1`. Default settings without touching the player's INI: a temp INI in the game folder with only the window size, language and sound device (`--ini td-f5ed7f_def1080.ini`, `td-f5ed7f_def1440.ini`), so every option takes its default from code (smoke, grass, HD textures on; RT features, lights, bump maps, HDR, soft particles, water, fog off). 1920x1080 is a window, 3440x1440 borderless. "Smoke off" is `OPENW3D_SMOKE=0` (RT scene off). Old = the commit before; the new build with `OPENW3D_RT_IDLE_SKIP=0` gives the same numbers (1.86 ms, scene 0.22 ms at 3440x1440). Run names `td-f5ed7f_<old|new|ctl>_<def|nosmoke|smoke>...` under `build/rrtest/`.

| Run | Frame | p99 | `perf` frame | Fence wait | "scene" GPU |
|---|---:|---:|---:|---:|---:|
| 1920x1080, defaults, old | 1.63 ms | 2.0 ms | 1.54 ms | 0.00 ms | 0.21 ms |
| 1920x1080, defaults, new | 1.54 ms | 1.9 ms | 1.46 ms | 0.00 ms | 0 (not built) |
| 1920x1080, smoke off (old / new) | 1.51 / 1.50 ms | 1.8 ms | 1.42 / 1.41 ms | 0.00 ms | |
| 3440x1440, defaults, old | 1.86 ms | 2.2 ms | 1.81 ms | 0.06 ms | 0.22 ms |
| 3440x1440, defaults, new | 1.72 ms | 2.1 ms | 1.65 ms | 0.01 ms | 0 (not built) |
| 3440x1440, smoke off (old / new) | 1.67 / 1.67 ms | 2.1 ms | 1.62 ms | 0.02 ms | |
| 3440x1440, smoke in view, old path | 2.61 ms | 4.2 ms | 2.60 ms | 0.60 ms | 0.22 ms (`smoke+fire` 0.90) |
| 3440x1440, smoke in view, new | 2.61 ms | 4.2 ms | 2.60 ms | 0.60 ms | 0.22 ms (`smoke+fire` 0.90) |

- With default settings this machine is CPU-bound (fence wait about 0), so the frame time is the CPU's. The RT scene cost 0.12 ms per frame at 1080 and 0.19 ms at 3440x1440 on the CPU (recording, skinned-mesh copies, material table, TLAS instances), plus 0.21-0.22 ms of GPU time that hid behind the CPU here. The new build is within 0.05 ms of smoke off at the spawn; the rest is the per-draw recording that stays (it keeps the static scene current so the first smoky frame has no backlog). On a slower CPU the saving should be larger; on a small GPU the 0.2 ms of builds weigh more.
- Smoke in view: `OPENW3D_CAPTURE_EFFECTS=Explosion_Barrel_Toxic OPENW3D_CAPTURE_EMITTER=e_dsp_smokebig` (a lasting wreck plume at the spawn), 45 s. Every frame traces, so both builds do the same work. A first pair differed by 0.08 ms (new 2.69 ms, `smoke+fire` 0.99 vs 0.90 ms: the random particles); repeated in the other order, both 2.61 ms.
- First smoky frame: the same explosion one frame before the logged play starts (`OPENW3D_CAPTURE_EFFECTS_FRAMES=1`, `--skip 0`). The first traced frame takes 2.8 ms and the next 2.3 ms against 2.0 ms around it; that is the frame slots' TLAS, instance and scratch buffers being created on first use (before, at level load). Not a backlog: static BLASes are built while idle. Later smoke onsets cost what a frame of the old path did.
- In the new build the `RT profile` lines average traced frames only (the "scene" mark is not written on idle frames), so `rrtest.py` summaries show RT totals of smoky frames.
- Image check: `rrtest.py diff` of captures new vs old path with two old captures as noise reference flagged four views by a few pixels (at most 0.006 % above 8/255), but two captures of the new build differ from each other just as much (0.006 %, max 157/255 on foliage), so all of it is run-to-run noise. Smoke captures (random particles) look the same.

## Bump maps: trimmed surface detail pass (2026-12-25)

Re-measured on main 389af65 (after "Surface detail without relighting"), cross build with DLSS via `rrtest.py bench --seconds 45`, own INI, Reflex off, C&C_Field spawn. Run names `td-d4f14f_*` under `build/rrtest/`.

What the "Bump maps" option costs before this change, split by its environment overrides (user = DLSS 67 %, 2293x960):

| Run | User: frame | Native: frame | `relight rays` user / native |
|---|---:|---:|---:|
| Reference (two user runs) | 4.64 / 4.65 ms | 6.24 ms | 0.20 / 0.40 ms |
| `--bump-maps off` | 4.28 ms (-0.37) | 5.63 ms (-0.61) | 0 |
| `OPENW3D_RT_RELIGHT_BUMP=0` (RT surface detail only) | 4.45 ms (-0.20) | 5.83 ms (-0.41) | 0 |
| `OPENW3D_GROUND_DETAIL=0` | 4.58 ms (-0.06) | | 0.19 |

So the RT surface detail pass is 0.20 ms (0.40 native) of it, the raster part about 0.17 ms (0.20 native): ground detail 0.06 ms, the generated normal maps in `ffp.frag` about 0.06 ms (`OPENW3D_BUMP=0` with RT detail, ground detail and traces forced on), traces 0.02 ms (within noise, nothing is trampled at the spawn).

Breakdown of the 0.40 ms native detail pass with temporary shader variants (not committed): finding the receiver (depth, surface, material) 0.07 ms, the cell's lights 0.07 ms, the bumped normal (four texture taps) 0.09 ms, reading and writing the world image 0.06 ms, the rest (triangle, normals, vertex colours, matrix inverses) about 0.11 ms. Most of the screen is bumped terrain, so leaving early helps little.

After (rt_relight.comp DETAIL_ONLY leaves before the triangle fetch, fetches the corners once, reads vertex colours only for rock; docs/RHI_DESIGN.md):

| Run | Frame | p99 | `relight rays` |
|---|---:|---:|---:|
| DLSS 67 %, before | 4.64 / 4.65 ms | 4.8 ms | 0.20 ms |
| DLSS 67 %, after | 4.63 / 4.60 ms | 4.7 ms | 0.18 ms |
| Native, before | 6.24 ms | 7.4 ms | 0.40 ms |
| Native, after | 6.17 / 6.06 ms | 6.5 ms | 0.34 / 0.35 ms |

- The pass gains 0.02 ms (user) and 0.05-0.06 ms (native, 14 %); the frame differences are within the `lights` drift described in the sweep (the second native run is in the cheaper `lights` state, 2.11 vs 2.25 ms).
- Tried and dropped: not writing pixels whose factor is within 1/512 of 1. No measurable gain, and it shifted the static spawn views by 1/255 natively, which DLSS spread to up to 26/255.
- Image check (`rrtest.py diff --noise`, two captures of the old build as reference): static spawn views pixel-identical to the old build both native and with DLSS; the remaining differences are on a swaying tree and grass in the overview views (mean error at most 0.008, at most 0.021 % of the pixels above 8/255), the known foliage noise.
- The larger levers (precomputed normal maps for the RT pass, or detail in the raster draw of prelit geometry) change the image and are a follow-up td issue.

## Full memory barriers (2026-12-25)

Do the full memory barriers (`Device::Barrier_All`, all stages to all stages, after most compute and copy passes) cost measurable GPU time? Measured with a temporary build (not committed) on main d54ab23: `OPENW3D_VK_BARRIER_TEST=1` turned every `Barrier_All` into nothing (only the frame begin and submit barriers stayed), `=2` narrowed them to the shader, attachment and transfer stages, roughly what targeted barriers would give. Skipping them is wrong (races), but it is the ceiling: targeted barriers cannot be cheaper than none. The build also counted the calls: 35-37 per frame at both settings. Cross build with DLSS, `rrtest.py bench --seconds 45`, own INI, Reflex off, C&C_Field spawn. Run names `td-16aaac_*` under `build/rrtest/`.

| Run | Frame | p50 | p99 | Fence wait | RT total | `lights` |
|---|---:|---:|---:|---:|---:|---:|
| DLSS 67 %, full barriers (two runs) | 4.62 / 4.60 ms | 4.60 ms | 4.70 ms | 1.53 / 1.51 ms | 1.45 / 1.41 ms | 0.54 / 0.50 ms |
| DLSS 67 %, no barriers (two runs) | 4.75 / 4.68 ms | 4.50 ms | 5.90 / 5.40 ms | 1.53 / 1.51 ms | 1.53 / 1.52 ms | 0.59 / 0.62 ms |
| DLSS 67 %, narrowed | 4.58 ms | 4.60 ms | 4.70 ms | 1.45 ms | 1.41 ms | 0.49 ms |
| Native, full barriers | 6.17 ms | 6.10 ms | 6.50 ms | 3.42 ms | 3.95 ms | 2.25 ms |
| Native, no barriers | 6.05 ms | 6.00 ms | 6.40 ms | 3.25 ms | 3.91 ms | 2.22 ms |
| Native, narrowed | 6.06 ms | 6.00 ms | 6.60 ms | 3.24 ms | 3.83 ms | 2.13 ms |

- Ceiling at user settings: the median frame is 0.1 ms faster without any barrier, the average 0.1 ms slower (bursts of slow frames, p99 5.4-5.9 ms, in both runs; the passes race then). Natively it is 0.12 ms with the `lights` pass in the same state (2.22 vs 2.25 ms, see the sweep). Both are under the 0.2 ms that would justify converting the pass chain to targeted (synchronization2) barriers.
- Narrowed stage masks are within noise of full barriers: 0.02-0.04 ms with DLSS; natively 0.11 ms, of which 0.12 ms is the cheaper `lights` state of that run.
- Why so little: most of the barriers order passes that really depend on each other (each RT pass reads what the previous one wrote into the world image), so the GPU has to drain there anyway; the extra cache flush of a full barrier apparently costs next to nothing on this GPU. Decision: keep `Barrier_All`. Worth repeating on a GPU where the RT chain is longer (all RT features on) or that handles barriers differently (AMD, Intel) before touching it.

## World-phase boundary copies (2026-12-25)

What do the copies at the world-phase boundaries cost (back buffer and depth buffer into SceneColor/SceneDepth on entering, SceneDepth back into the depth buffer on leaving, `vk_scene.cpp`), and what does replacing them with clears / a deferred copy gain? Cross build with DLSS, `rrtest.py bench --seconds 45`, own INI, Reflex off, C&C_Field spawn. Run names `td-38509b_*` under `build/rrtest/`.

GPU timestamps of a temporary build (not committed; bottom-of-pipe timestamps after a full barrier around each step), averaged over 300 frames at DLSS 67 % (2293x960 -> 3440x1440):

| Step | Copies (old) | Clears instead (ceiling) |
|---|---:|---:|
| Entering: colour + depth copy | 0.092 ms | 0.011 ms |
| Entering: object motion + reactive clears | 0.004 ms | 0.004 ms |
| Leaving: depth copy back | 0.108 ms | 0 |

Frame time, old path = `OPENW3D_VK_BOUNDARY_CLEARS=0` on the same build (identical to main's code path):

| Run | Frame | p50 | p99 | Fence wait |
|---|---:|---:|---:|---:|
| DLSS 67 %, copies (two runs) | 4.62 / 4.63 ms | 4.60 ms | 4.70 ms | 1.54 / 1.55 ms |
| DLSS 67 %, boundary clears (two runs) | 4.42 / 4.39 ms | 4.40 ms | 4.50 ms | 1.37 / 1.34 ms |
| Native, copies | 6.18 ms | 6.10 ms | 7.20 ms | 3.38 ms |
| Native, boundary clears | 5.88 ms | 5.80 ms | 6.90 ms | 3.11 ms |

- Gain 0.20-0.23 ms at user settings (all of the measured copy cost), 0.30 ms natively (full-size copies there). The temporary build also counted the paths: entering cleared colour and depth on every frame (300 of 300), and the deferred depth copy back ran on no frame, natively and with DLSS. A first version that counted every draw with `ZENABLE` as a depth use ran the copy back every frame (HUD 2D draws: `ZFUNC ALWAYS`, no writes) and gained only 0.1 ms; `Draw_Uses_Depth` excludes those.
- Image check (`rrtest.py diff --noise`): new vs old within run-to-run noise in all 8 views when compared against a noise pair of the new build (max 52/255 on foliage, at most 0.012 % of the pixels above 8/255). Against a noise pair of the old build, four views were marginally above (up to 0.049 % vs 0.030 %) on the swaying grass and wire seen through the spawn building's door; with the other pairing they are inside, so it is the known foliage noise.
- Recheck 2026-12-26 (committed build, `td-2983d7_bench_c0`/`_c1`, 45 s, DLSS 67 %): 6.46 -> 6.28 ms, p50 6.40 -> 6.30, p99 6.60 -> 6.50, fence wait 3.11 -> 2.95 ms. Pause menu over the game, loading screen, death camera and the campaign intro cutscene are bit-identical old vs new; validation layer clean on the boundary commands (details and method in `docs/RHI_DESIGN.md`, "World-phase boundaries: by-eye and validation checks").

## Launch path and Reflex under Proton (2026-12-25)

Why the Steam-started baseline (8.0 ms, Reflex on 10.1 ms) was so much slower than direct Proton runs (5.9 ms). C&C_Field spawn, own INI, `--upscaler dlss --render-scale 0.67` (2293x960 -> 3440x1440), `rrtest.py bench --seconds 45`, run names `td-6a0625_*` under `build/rrtest/`. "Release" is the installed `renegade.exe` 0.2.0 (`--exe renegade.exe`), "cross" the cross build of main d54ab23 with Streamline.

The player's Steam launch option is GOverlay's `bgmod` wrapper with the per-game profile `~/.local/share/goverlay/gameconfig/Renegade Redux/`. Its log (`~/.local/share/goverlay/logs/Renegade Redux/bgmod.log`) shows what it turns on: MangoHud, vkPost (effects `PD80_01B_RT_Correct_Color`, `Clarity`, `cas`), the low-latency layer `VK_LAYER_KORTHOS_low_latency` with `LOW_LATENCY_LAYER=1 LOW_LATENCY_LAYER_REFLEX=1`, the wrappers `game-performance`, `kde-inhibit`, `dlss-swapper`, `gamemoderun`, `nvibrant` before/after, and the environment `OPENW3D_RT_LIGHT_RAYS=4` among others. Each layer was measured alone through its own enable variable, then the whole profile with `rrtest.py bench --wrapper "'<bgmod>' env AppId=<shortcut id>"` (the `AppId=` argument makes bgmod pick the per-game profile as under Steam). Steam itself (overlay, reaper) was not reproduced; the player's Steam settings were not touched.

| Run (release, Reflex off) | Frame | fps | p99 |
|---|---:|---:|---:|
| Direct Proton (two runs) | 5.98 / 5.96 ms | 167 | 6.30 ms |
| `MANGOHUD=1` + the profile's MangoHud.conf | 5.99 ms | 167 | 6.30 ms |
| `ENABLE_VKPOST=1` + the profile's vkPost.conf | 7.68 ms | 130 | 8.00 ms |
| `LOW_LATENCY_LAYER=1 LOW_LATENCY_LAYER_REFLEX=1` | 5.95 ms | 168 | 6.30 ms |
| Steam Linux Runtime 4 entry point as wrapper | 5.96 ms | 168 | 6.30 ms |
| Whole bgmod profile | 7.71 ms | 130 | 8.00 ms |

- vkPost is the whole launch-path cost: +1.7 ms per frame (-22 % fps). Its three effects run at the output resolution (3440x1440) after the game. MangoHud, the low-latency layer on its own, the runtime container and the other wrappers cost nothing measurable. The GPU time of the game's own passes is the same in every run.
- The profile's `OPENW3D_RT_LIGHT_RAYS=4` does nothing to the release (four rays are its only mode) but costs about 0.8 ms in builds since the adaptive shadow rays (table further up).
- What is left between the bgmod profile (7.7 ms) and the Steam baseline (8.0 ms) is about 0.3 ms: Steam's overlay and the day-to-day spread, not measured further.

| Run | Frame | fps | p99 | Fence wait |
|---|---:|---:|---:|---:|
| Release, `--reflex on` | 5.96 ms | 168 | 6.30 ms | (1) |
| Release, `--reflex boost` | 5.98 ms | 167 | 6.30 ms | (1) |
| Release, `--reflex on` + low-latency layer | 9.14 ms | 109 | 10.1 ms | (1) |
| Cross, Reflex off | 4.60 ms | 217 | 4.70 ms | 1.52 ms |
| Cross, `--reflex on` | 4.63 ms | 216 | 4.80 ms | 1.49 ms |
| Cross, `--reflex boost` | 4.60 ms | 218 | 4.80 ms | 1.49 ms |
| Cross, `--reflex on` + low-latency layer | 7.74 ms | 129 | 8.60 ms | 0.00 ms |
| Cross native 3440x1440 (no upscaler), Reflex off | 6.19 ms | 162 | 7.50 ms | 3.40 ms |
| Cross native, `--reflex on` | 6.17 ms | 162 | 6.60 ms | 1.45 ms |

(1) The release's `perf:` lines are dominated by the menu (see "Cross build with DLSS vs release"), so no fence wait for it.

- Reflex itself costs nothing under Proton: on and boost are within noise of off, in the release and in the cross build. Every Reflex run logs `Reflex: supported (0), PCL supported (0)` and `Reflex: mode 1 (on)` / `mode 2`, without the "low latency not available" note, and Streamline loads `NvLowLatencyVk.dll` without errors. At native resolution the sleep is visible: the fence wait drops from 3.40 to 1.45 ms at the same frame time (the CPU waits in `slReflexSleep` instead of on the fence) and p99 gets better. At DLSS 67 % the fence wait stays at 1.5 ms; the latency gain itself was not measured (no PCL/latency tool under Linux).
- The Reflex cost of the baseline table (10.1 vs 8.0 ms) is the low-latency layer of the bgmod profile working together with the game's Reflex: +3.1 to +3.2 ms per frame (-35 to -40 % fps) at the same GPU pass times, with the fence wait at zero, so the GPU idles each frame. With the layer but Reflex off, or Reflex but no layer, nothing is lost. Most likely `LOW_LATENCY_LAYER_REFLEX=1` makes the layer answer the Reflex calls (`VK_NV_low_latency2`) itself and pace the frames with its own sleep in place of the driver's (not verified inside the layer).
- Code check of `vk_reflex.cpp`: one frame token and `slReflexSleep` right before input is read (`mainloop.cpp`), simulation markers around the game logic, render submit start at the end of the simulation, render submit end after the frame's single `vkQueueSubmit` (`Device::Submit_Frame`, at Present), present markers around `vkQueuePresentKHR`; `slReflexSetOptions` with `frameLimitUs = 0` and `useMarkersToOptimize = false`. That follows the Streamline Reflex/PCL guides, and driver Reflex shows no cost, so no code-side problem was found. The renderer records the whole frame and submits it once at Present, so a pacer that releases the CPU only just in time (as the layer seems to) leaves the GPU idle while the CPU records; submitting parts of the frame earlier would soften that, but it is not needed for driver Reflex.

Recommendation:
- Remove `LOW_LATENCY_LAYER=1` and `LOW_LATENCY_LAYER_REFLEX=1` from the bgmod profile on NVIDIA and use the in-game Reflex option (on or boost): same latency mechanism from the driver, no frame time cost. If the layer stays, set Reflex off in the game.
- Turn vkPost off in the profile (or accept 1.7 ms per frame for its look); MangoHud can stay.
- Remove `OPENW3D_RT_LIGHT_RAYS=4` (and the other `OPENW3D_*` benchmark variables) from the profile for play.
- For benchmarks keep starting through `rrtest.py bench` (direct Proton); with `--wrapper` the player's launch path can be reproduced when needed.

## Streamline loaded without DLSS (2026-12-26)

Live graphics options load Streamline at start whenever its DLL is there, so DLSS can be chosen later without a restart (`docs/RHI_DESIGN.md`, "Live graphics options: upscaler, DLAA, HD textures and lit decals"). Its interposer then sits under every Vulkan call even when DLSS is not used. C&C_Islands, `--upscaler taau --render-scale 0.67 --visual-defaults`, `rrtest.py bench` 60 s, two runs each, run names `td-b7478d_sl0_*` / `td-b7478d_sl1_*` under `build/rrtest/`.

| Run | Frame | fps | p99 | Fence wait |
|---|---:|---:|---:|---:|
| `OPENW3D_STREAMLINE=0` (not loaded, as before) | 4.36 / 4.35 ms | 229 | 4.7 / 4.5 ms | 3.00 / 3.01 ms |
| Streamline loaded (new default) | 4.38 / 4.37 ms | 228 | 4.6 / 5.5 ms | 3.03 / 2.94 ms |

- +0.02 ms per frame on average (4.359 -> 4.378 ms), against a run-to-run spread of 0.01 ms: below the 0.1 ms the plan allows, so Streamline stays loaded by default. `OPENW3D_STREAMLINE=0` keeps the old rule (loaded only when DLSS or Reflex is asked for at start; DLSS then needs a restart).

## Live option apply times (2026-12-26)

Time of `Device::Apply_Options` per option (the `options: applied ... in <ms> ms` line of `vulkan.log`: GPU wait, group rebuilds, flag reads), from the Task 8 sweep of `docs/plans/2026-12-26-live-graphics-options.md` (`docs/RHI_DESIGN.md`, "Live graphics options: full sweep and the live/restart split"). RTX 5060 Ti, 3440x1440, `--upscaler dlss --render-scale 0.67 --visual-defaults` (upscaler rows without `--upscaler`, render scale row without `--render-scale`), C&C_Islands `islands_beach_n` unless named, validation layer on (`OPENW3D_VK_VALIDATION=1`), one run each. The on column is from main `86cb354b` (`~/renegade-captures/td-aa87fd/sweep/`); the off column is one later sweep of every option on one build, main `575288b2` (`~/renegade-captures/td-882b4a/sweep/`, same setup, all 32 checks pass with no validation error and no failed group). Lit decals has no off run (the sweep driver checks it in the on direction only). "skipped": the option is read every frame or set on the game side, the device has nothing to rebuild (`options: apply skipped`).

| Option | On, or to the right-hand value (ms) | Off, or back (ms) |
|---|---:|---:|
| Aerial haze | 1.5 | 2.4 |
| Screen-space AO (RT AO off) | 0.8 | 0.6 |
| Shadow maps (RT sun shadows off) | 0.3 | 0.4 |
| Materials | 0.2 | 0.2 |
| Detail textures | 0.2 | 0.2 |
| Sharpening | skipped | skipped |
| Motion blur | skipped | skipped |
| Depth of field (removed 2026-12-29) | skipped | skipped |
| RT AO strength 100 <-> 30 | 0.2 | 0.2 |
| Smooth silhouettes | 0.2 | 0.3 |
| Filmic | 0.2 | 0.2 |
| RT shadows | 0.5 | 0.3 |
| RT AO | 0.6 | 0.7 |
| RT reflections | 0.3 | 0.1 |
| RT GI | 0.2 | 0.2 |
| RT relight | 0.2 | 0.2 |
| HDR | 3.1 | 0.7 |
| Volumetric fog | 0.8 | 0.2 |
| Volumetric fog quality 1 <-> 3 | 0.7 | 0.7 (163.7 on the first run: cold pipeline cache of a new exe) |
| Dynamic lights (effects view) | 0.8 | 0.2 |
| Emissive lights (`int_ref_mct`) | 0.6 | 0.6 |
| Water | 1.5 | 0.6 |
| Volumetric smoke (effects view) | 1.3 | 1.5 |
| Clouds | 0.9 | 1.1 |
| Bump maps | 2.0 | 0.8 |
| Soft particles (effects view) | 1.4 | 0.2 |
| Grass | 0.8 | 1.7 |
| Render scale 67 <-> 100 % (DLAA) | 0.1 | 0.2 |
| Upscaler none <-> TAAU | 0.6 | 0.8 |
| Upscaler TAAU <-> DLSS | 0.7 | 1.8 |
| Upscaler DLSS <-> FSR | 2.4 | 4.2 |
| HD textures (`islands_cliff_rock`) | 0.2 | 0.3 |
| Lit decals | skipped | - |

- Largest: DLSS from FSR 4.2 ms, FSR from DLSS 2.4 ms, HDR on 3.1 ms, bump maps on 2.0 ms. A pipeline rebuild on a cold pipeline cache (first fog quality change after a new exe) took 163.7 ms once. All far below the plan's 2 s per apply; the "please wait" frame costs more than the apply itself.
- Not in these numbers: work the apply only starts. HD textures, grass and materials reload or re-name textures on their next use (`REBUILD_TEXTURES`), grass plants its tufts again within its per-frame budget, and the shadow map grows at the next `Shadow_End_World`, so part of their cost lands in the frames after the apply. Not measured as a frame-time spike here.
- Leak runs (20 flips, `--repeat 20`): GPU memory and live image count do not grow for any group (`docs/RHI_DESIGN.md`).

## Eye adaptation (2026-12-29)

Histogram + adapt passes and the gain in the tone map (`docs/RHI_DESIGN.md`, "Eye adaptation"). Same build both ways (`OPENW3D_EYE_ADAPTATION=0` vs default on), cross build, `--visual-defaults --smooth-vehicles on` (DLSS 67 % of 3440x1440, render 2293x960), `rrtest.py bench --seconds 30`, C&C_Field spawn, runs alternating off/on. Run names `td-f268d1_<spawn|nort>_<off|on>_r<n>` under `build/rrtest/`.

| run | avg ms | p99 ms |
|---|---:|---:|
| RT, off (two runs) | 6.129 / 6.200 | 6.5 / 7.9 |
| RT, on (two runs) | 6.157 / 6.154 | 6.5 / 6.5 |
| `OPENW3D_RT=0`, off | 5.037 | 5.2 |
| `OPENW3D_RT=0`, on | 5.079 | 5.5 |

- RT: 6.165 vs 6.156 ms average of the runs, i.e. within the run-to-run scatter (0.07 ms between the two off runs). Non-RT: +0.04 ms in one pair, also within that scatter. The work is one 574x240 sample grid (a quarter of the render size in each direction) and one 64-thread group; the issue's estimate was 0.03 to 0.06 ms.

## Per-map colour looks (2026-12-29)

The level look stage in the tone map (`docs/RHI_DESIGN.md`, "Per-map colour looks"). Same build both ways (`OPENW3D_LEVEL_GRADES=0` vs default on), cross build, `--visual-defaults --smooth-vehicles on` (DLSS 67 % of 3440x1440), `rrtest.py bench --seconds 30`, C&C_Field spawn (night look), runs alternating off/on. Run names `bench_<0|1>_r<n>` under `~/renegade-captures/td-ba4afb/`.

| run | avg ms | p99 ms |
|---|---:|---:|
| RT, off (two runs) | 6.222 / 6.192 | 6.6 / 6.5 |
| RT, on (two runs) | 6.210 / 6.250 | 6.5 / 6.8 |

- 6.207 vs 6.230 ms average of the runs (+0.02 ms), inside the run-to-run scatter (0.03 ms between the two off runs). The stage is a few dozen ALU instructions per pixel in the existing tone map dispatch, no extra pass, image or texture read; the issue's estimate for a LUT tap was 0.05 ms. Non-RT runs the same pass.

## Weapon lights without RT (2026-12-29)

Muzzle flashes and explosions through the headlights' screen-space pass without ray tracing (`docs/RHI_DESIGN.md`, "Weapon lights without RT"). Cross build, `OPENW3D_RT=0`, `--visual-defaults --smooth-vehicles on` (DLSS 67 % of 3440x1440, render 2293x960), `rrtest.py bench --seconds 30`. Fight = the heavy fight of the `effects` set (`--views tests/render/visual_set/effects.views`, `OPENW3D_CAPTURE_BLASTS` of that entry, one blast every 5 steps, `OPENW3D_CAPTURE_EFFECTS_AT="45 -27"`); spawn = the default views of C&C_Field. Base = main `c0e868be` (`renegade_td-1b941d_base.exe`), new = this change. Run names `td-1b941d_<fight|spawn>_<base|new|p2|noshadow>_r<n>` under `build/rrtest/`.

| run | fight avg ms | fight p99 ms | spawn avg ms |
|---|---:|---:|---:|
| base (three runs) | 7.005 / 6.970 / 6.995 | 7.6 / 7.5 / 8.8 | 5.057 / 5.083 |
| new, 4 points march a shadow | 7.391 / 7.376 | 9.5 / 8.5 | 5.063 / 5.108 |
| new, `OPENW3D_HEADLIGHT_SHADOWS=0` | 7.007 | 7.6 | |
| new, 2 points march a shadow (shipped) | 7.338 / 7.224 | 10.6 / 7.9 | |

- The added light itself costs nothing measurable; the cost is the shadow march (12 taps per pixel and marching light, over the large screen area a blast's 8 to 45 m range covers). With 4 marching points the fight cost +0.40 ms, over the issue's 0.3 ms rule; with 2 (`HEADLIGHT_POINT_SHADOWS`) +0.29 ms (6.99 -> 7.28 ms average of the runs). The p99 of single runs scatters by 2 to 3 ms in both builds.
- Spawn (no flash, no blast): 5.07 vs 5.09 ms, i.e. nothing; the pass returns when no light reaches the screen.
- With RT the RT dynamic light pass keeps the flashes and blasts; the screen-space pass does not see them (no cost change there).

## Surface detail baseline (2026-12-29)

Starting point of the surface detail plan (`docs/specs/surface-detail.md`, `docs/plans/2026-12-29-surface-detail.md`, Task 1). Cross build of main `4238a748` (`renegade_td-5e2339.exe`; the branch adds only views and docs), the rrtest game folder's HD set (version 22, smooth meshes level 1). Reference settings `REF="--upscaler dlss --render-scale 0.67 --visual-defaults --bump-maps on --smooth-buildings on"` (DLSS 67 % of 3440x1440, render 2293x960); non-RT adds `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`. Runs under `build/rrtest/`, copies (PNG) and side-by-sides in `~/renegade-captures/td-5e2339/`.

- **Sets** (`--only surface_close surface_close_field surface_close_snow surface_dolly geo_islands geo_field interior`): `td-5e2339_sd_base_rt`, `td-5e2339_sd_base_rt_noise` (second run, same exe), `td-5e2339_sd_base_nort`; `td-5e2339_sd_bevel_off_rt` (`$REF --smooth-buildings off`, the four `surface_*` entries).
- **Noise** (`sd_base_rt` vs `sd_base_rt_noise`): all 39 `surface_*` images bit-identical (the 19 close-ups and the 20 dolly frames); of the `geo_*` and `interior` views 23 of 26 bit-identical, the rest at most mean error 0.013, 0.003 % of pixels over 8/255, max diff 66 at single pixels (`int_barracks_door_in`, `int_barracks_door_out`, `geo_fld_obelisk`). So any change over 0 in a `surface_*` view of the same exe is the change under test.
- **Bevels** (`sd_bevel_off_rt` vs `sd_base_rt`): the bevels show at the corners as a lit, rounded edge (Islands GDI refinery buttress, Nod refinery corner, Hand of Nod front edge, barracks corner); silhouettes move inward by the bevel width. Mean error per close-up: Islands buildings 2.0 to 10.8 (the sunset light catches the rounded edges and normals), Islands sand 6.8 (the sea rock behind it and the pebbles on the sand change with the option too), the Islands rock face 0.17, Field (night) 0.2 to 3.4, dolly frames 0.9 to 1.4. Two findings, filed as td-1b5463: the Glacier AGT's whole flat face is much brighter with bevels on (`sd_snow_agt_wall`, mean error 51.8, 97 % of pixels over 8/255), and a light sliver shows at the foot of the Islands GDI refinery buttress (`sd_isl_gdi_corner`). Report `~/renegade-captures/td-5e2339/rendiff/bevel_off_vs_on_rt/`, side-by-sides `.../baseline/sbs_bevel/`.
- **Benches** (60 s, `rrtest.py bench`; Islands with `--views tests/render/visual_set/islands.views`, i.e. at `islands_beach_n`; Field at the spawn). Runs `td-5e2339_sd_base_<islands|field>_<rt|nort>`:

| place | path | frame avg ms | p99 ms | world raster GPU ms | RT total ms | CPU in draws ms | draws / triangles per frame |
|---|---|---:|---:|---:|---:|---:|---|
| Islands `beach_n` | RT | 5.11 | 6.20 | 0.60 | 4.23 | 0.336 | 192 / 6379 |
| Islands `beach_n` | non-RT | 4.99 | 13.20 | 0.99 | 3.55 | 0.425 | 194 / 6402 |
| Field spawn | RT | 7.41 | 7.70 | 1.14 | 5.95 | 0.356 | 207 / 7402 |
| Field spawn | non-RT | 7.30 | 9.60 | 2.45 | 4.50 | 0.349 | 207 / 7390 |

- **Setup** (full `make_hd.py --game <scratch copy> --meshes 1 --force` from an empty `Data/HD`, Linux runner `run_make_hd.py` with the ncnn upscaler and texconv under Wine, 12 worker processes): 543 s on a Ryzen 7 9800X3D with an RTX 5060 Ti: smooth meshes 29 s (CPU, 887 files, 171 MB), extraction and material categories 9 s, the upscale phase 462 s (Real-ESRGAN on the GPU, texconv BC encoding and the CPU material maps in parallel; 1239 HD textures, 1333 material maps), HUD pictures 30 s (136, upscaled and compressed). The GPU upscaler phases are about 90 % of the run (492 s). Disk of `Data/HD`: 1.1 GB, of it 1239 `.dds` 830 MB, `meshes/` 166 MB, `hud/` 42 MB, `materials/` 15 MB, `detail/` 0.6 MB (version 22). `--repair` on the fresh set: 0 s (nothing to repair). Times from the run log stamped per line; a first attempt failed in texconv under Wine (`wine client error`, transient) and is not counted. Later parts that write `normals/` report their CPU-only remake time and size against these numbers.

## Surface detail (2026-12-29)

One row per part of the surface detail plan, against the baseline above (same settings and places). GPU ms is the part's own cost (world raster or its pass, on minus off); worst = the worst place the task names.

| Part | Toggle (default) | GPU ms worst / Islands / Field (RT, non-RT) | CPU ms | Setup time / disk | Date | Build |
|---|---|---|---|---|---|---|
| Generated normal maps (Task 3) | GeneratedNormalMaps (on) | 0 within the scatter: Field with Bump maps on RT 7.93 vs 7.94 ms frame (world raster 1.17 vs 1.18, relight rays 0.21 both), non-RT 6.02 vs 6.03; with Bump maps off (the default) no cost, see the bullet below (Field RT 7.45/7.43 vs 7.45/7.45, Islands 5.11 vs 5.12) | 0 (frame minus fence 1.15 vs 1.20 ms) | 57 s CPU remake (with the material maps) / 317 MB `normals/` (td-1b2916); 134 s incremental update of the game folder from version 22 to 24 (meshes 85 s, material maps 49 s; textures kept) | 2026-12-29 | main 1b782c5f (Regression batch 1 below) |
| Parallax mapping (Task 4) | ParallaxMapping (on), ParallaxDepth 100 % | Hourglass power plant interior (`int_gpwr_mct`) RT +0.27 (world raster 0.72 -> 1.00), non-RT +0.30 / Islands `beach_n` +0.03, +0.02 / Field RT +0.11 (world raster 1.10 -> 1.23), non-RT +0.18 | 0 (CPU in draws within the scatter) | none (reads Task 2's maps) | 2026-12-29 | main 0910a2eb (Regression batch 2 below) |
| Surface wear, grime only (Task 5) | SurfaceWear (on), SurfaceWearStrength 100 % | Hourglass power plant interior RT +0.06 (world raster 1.01 -> 1.07), non-RT +0.04..0.11 / Islands `beach_n` within the scatter / Field RT +0.04 (world raster 1.24 -> 1.26), non-RT +0.01; with the lift on shaded walls (Regression batch 4) RT Field +0.02, power plant +0.10, non-RT +0.05 / +0.02 | 0 (CPU in draws within the scatter) | none (reads Task 2's height and the material maps) | 2026-12-30 | main 6a98d5fc (Regression batch 3 below), 3d2f2370 (batch 4) |
| Roughness per material class (Task 6) | Materials (data of the HD material maps, no new option) | 0: no shader or draw change, the same maps are read | 0 | 43-47 s CPU remake of materials and normals (57 s at Task 2: the height field is made once for both now) / no new disk (materials 14 MB) | 2026-12-29 | td/td-fdc127 |
| **All parts at their defaults (Task 7)** | GeneratedNormalMaps, ParallaxMapping, SurfaceWear on; Materials with the HD version 26 maps | all on vs all off: worst (Hourglass power plant interior) RT +0.28 / +0.39 (world raster 0.85 -> 1.25 / 0.74 -> 1.07), non-RT +0.13 / Islands `beach_n` +0.02, +0.06 / Field RT +0.13 (world raster 1.37 -> 1.49), non-RT +0.18 | 0 (CPU in draws within the scatter) | full generator run 792 s under load (baseline 543 s), of it the upscale phase with the CPU material and normal maps 728 s (462 s); CPU-only remake of a version 25 set 48 s / `Data/HD` 1.4 GB (1.1 GB): `normals/` +320 MB (763 files), `materials/` 77 MB (15 MB at version 22, the fixed maps compress less) | 2026-12-30 | setup: main 428ea285; frame times: main 3d2f2370 (Regression batch 4 below) |

- **Generated normal maps at the player defaults (Bump maps off), 2026-12-29:** no cost. With Bump maps off (`Generated normal maps: strength 0.00` in `vulkan.log`) the renderer never loads or looks up a generated map (`Prepare_Textures`: the raster bump and the RT relight's maps are both gated on `BumpStrength > 0`; parallax mapping, merged later, reads them whatever Bump maps). The regression batch (td-b11650) read +0.5-0.8 ms CPU and steady spikes into GeneratedNormalMaps on vs off; those runs were its 3rd to 6th in a row (`cur`, `relit`, 19:03-19:06) while the `gnmoff` runs of the same exe came last, so the spikes followed the time (other agents' builds), not the option. Re-run on the same exe (`renegade_td-b11650.exe`, main 1b782c5f, before parallax), Field spawn RT, `--upscaler dlss --render-scale 0.67 --visual-defaults --smooth-vehicles on`, `OPENW3D_HD_TEXTURES=1`, 30 s, interleaved on / off / on / off (`build/rrtest/td-434fbd_field_rt_*`): frame 7.44 / 7.43 / 7.43 / 7.45 ms, p99 7.7 in all four, CPU in draws 0.332 / 0.346 / 0.337 / 0.339 ms, frames over 9 ms 1 / 4 / 5 / 3 of about 3970. The cost with Bump maps on stays with the row above.
- **All parts together, setup (Task 7, 2026-12-30):** full `make_hd.py --game <real copy without Data/HD> --meshes 1 --force` with the HD version 26 generator, the same Linux runner and 12 workers as the baseline: 792 s, smooth meshes 28 s (887 files, 169 MB), extraction and categories 11 s, the upscale phase 728 s (1239 HD textures, 1333 material maps and 763 normal maps in parallel), HUD 35 s; `--repair --meshes 1` on the fresh set 28 s (it remakes the meshes; the baseline's `--repair` ran without `--meshes`, 0 s). The machine was loaded during the run (load average 11 to 19: other agents' builds and benches plus this issue's diff-sets), so the 249 s over the baseline are an upper bound; the CPU-only part by itself is the remake, 48 s for the material and normal maps of a version 25 set, run with no other job of this issue (1333 of 1333 made). The upscaler work is unchanged (same textures and models). Disk: `Data/HD` 1.4 GB against 1.1 GB: 1239 `.dds` 830 MB (unchanged), `normals/` 320 MB (new, Task 2), `materials/` 77 MB (15 MB at version 22: the maps over 256 px are no longer all zero since version 25), `meshes/` 163 MB, `hud/` 42 MB, `detail/` 0.6 MB. Logs `~/renegade-captures/td-ff0922/final/setup/`.

## Regression batch 1 (2026-12-29)

The first regression batch (orchestrator rule of 2026-12-29: issues skip benches, full sets and readability tables, a batch runs them for every ten merged issues). Covers td-e29814 (depth of field removed), td-a614e7 (lightmapped prelit draws as relight receivers), td-f2f56d (CPU probe bake at level load), td-1b2916 (generated normal maps in the HD generator), td-ef0c2a (Relit world night moonlight tint), td-1b5463 (Glacier AGT bevel shading, HD version 24), td-11b544 (Relit world interior light), td-4110f3 (non-RT shading from probes), td-19e708 (GeneratedNormalMaps in the game), td-c15b84 (vehicle dirt follow-ups). Baseline = main `d16ca3b4` (`renegade_b11650_base.exe`), current = main `1b782c5f` (`renegade_td-b11650.exe`). Settings for every run: `--upscaler dlss --render-scale 0.67 --visual-defaults --smooth-vehicles on` (DLSS 67 % of 3440x1440, render 2293x960) and `OPENW3D_HD_TEXTURES=1` with the game folder's HD set brought to version 24 first (both exes read the same files); non-RT = `OPENW3D_RT=0`. Benches `rrtest.py bench --seconds 30`, Islands at `islands_beach_n` (`--views tests/render/visual_set/islands.views`), Field at the spawn. Runs `td-b11650_b_*` (benches) and `td-b11650_s_*` (sets) under `build/rrtest/`; summaries, reports, side-by-sides and readability numbers in `~/renegade-captures/td-b11650/`.

| place | path | baseline | current | Relit world on | GeneratedNormalMaps off | baseline, Relit world on |
|---|---|---:|---:|---:|---:|---:|
| Field spawn | RT | 7.39 (p99 7.9) | 7.45 / 7.43 (7.7) | 7.78 (8.1) | 7.45 / 7.45 (7.7) | 7.40 (8.0) |
| Field spawn | non-RT | 5.94 (6.3) | 5.93 (6.3) | 6.16 (6.5) | 5.94 (6.4) | |
| Islands `beach_n` | RT | 5.06 (5.5) | 5.11 (5.3) | 5.18 (7.2, a run in the loaded period) | 5.12 (5.4) | |
| Islands `beach_n` | non-RT | 4.17 (4.3) | 4.18 (4.5) | 4.40 (4.6) | 4.19 (4.4) | |

Frame average ms (p99 ms in brackets); two numbers are two runs.

- **Current vs baseline, defaults (Relit world off):** +0.05 ms on both RT places, 0 on non-RT, i.e. inside the scatter. No pass moved by 0.05 ms or more; triangles and draws per frame unchanged (Field 11213 vs 11223 triangles, 226 draws).
- **Relit world on:** RT +0.34 ms on Field (7.44 -> 7.78), almost all of it the glowing-surface pass (`lights` 0.06 -> 0.38 ms: Relit world runs it with adaptive shadow rays also when `EmissiveLights` is off, td-11b544); the baseline build's Relit world cost nothing on Field (7.40). Islands RT +0.07. Non-RT +0.22 ms on both places: the probe shading in `ffp.frag` (td-4110f3). The CPU probe bake at level load (td-f2f56d) takes 0.2 to 0.9 s per map (Islands 69632 probes, Hourglass and M13 127936), then comes from the cache (`Data/Cache/relit/`).
- **GeneratedNormalMaps:** no cost at the player defaults (Bump maps off; the bullet below the "Surface detail" table, td-434fbd); Bump maps themselves cost +0.49 ms RT on Field (7.44 -> 7.93) and +0.09 ms non-RT.
- **Vehicle dirt** (td-c15b84), the lightmap receivers (td-a614e7), the night tint (td-ef0c2a): no measurable frame cost at the two places (inside the current vs baseline delta).
- **Machine load:** the first run of each pair on Field and Islands RT (19:03 to 19:08) had 80 to 480 frames over 9 ms spread over the whole run and 0.5 to 2 ms more CPU time per frame (frame minus fence); runs of the same exe a few minutes earlier and later had 2 to 12 and no CPU excess. Other agents were compiling at that time (load average about 9). A CPU-side jump in a single run is no regression until a back-to-back rerun shows it (td-434fbd was filed from such a run; its interleaved re-run, bullet below the "Surface detail" table, found no cost). Those runs are replaced by the reruns in the table.
- **Full sets** (all 33 entries, every entry `result OK`, exit code 0, no validation or device-lost lines in any `vulkan.log`): baseline vs current, Relit world off, RT and non-RT, against a second current RT set as noise reference (bit-identical to the first): every view within mean error 0.1/255 (the grain between two binaries) except the moving-vehicle and parked-tank views (`dolly_vehicle` 0.36 to 0.55, `impacts_metal` 0.36 to 0.42, `dolly_grass` 0.27 to 0.35, 0.6 to 1.4 % of pixels over 8/255), which are the lighter dust band of the vehicle dirt change (td-c15b84, intended). `snow`, `geo_snow` and `surface_close_snow` 0.00: the Glacier bevel fix (td-1b5463) is in the HD set both exes read. Relit world on vs off: large changes as designed; outliers are tracked: Field at night washed out bright outdoors (waterfall entry mean 59/255, `sd_fld_hon_wall` 62, td-adb613), Field rooms (td-5d798a, td-a4e495), power plants dark on the probe path (td-5463f9, `int_gpwr_mct` 31.6), Islands building shadows (td-68a1c3).
- **Readability** (`tests/render/relit_metrics.py`, unit contrast or ratio):

| view | measure | baseline RT | current RT | Relit RT | baseline non-RT | current non-RT | Relit non-RT |
|---|---|---:|---:|---:|---:|---:|---:|
| rd_day_soldier_shade | unit contrast | 0.26 | 0.26 | 0.28 | 0.63 | 0.63 | 0.67 |
| rd_day_tank_shade | unit contrast | 0.67 | 0.67 | 0.70 | 0.57 | 0.57 | 0.68 |
| rd_night_soldier_shade | unit contrast | 0.33 | 0.33 | 0.30 | 0.21 | 0.21 | 0.04 |
| rd_night_tank_shade | unit contrast | 0.13 | 0.13 | 0.08 | 0.11 | 0.11 | 0.11 |
| rd_nfar_soldier_near | unit contrast | 0.82 | 0.82 | 0.83 | 0.80 | 0.80 | 0.82 |
| rd_nfar_tank_near | unit contrast | 0.69 | 0.69 | 0.70 | 0.75 | 0.75 | 0.74 |
| islands_nod_ref | shade/sun | 0.60 | 0.60 | 0.69 | 0.50 | 0.50 | 0.50 |
| islands_wf_exterior | shade/sun | 0.97 | 0.97 | 0.97 | 0.93 | 0.93 | 0.92 |
| int_ref_mct | band/band_ref | 0.31 | 0.31 | 0.30 | 0.47 | 0.47 | 0.42 |
| int_hon_mct | band/band_ref | 1.15 | 1.15 | 1.16 | 1.14 | 1.14 | 1.17 |

- With Relit world off nothing moved. With it on, the night soldier on the non-RT path nearly disappears (0.21 -> 0.04, td-24bfe5) and the RT night tank loses contrast (0.13 -> 0.08, td-6760c0); Relit world stays off by default until those are fixed (td-40b89e).
- Parallax mapping (td-4186ef) and later merges are not in this batch.

## Regression batch 2 (2026-12-29)

Covers the eleven issues merged after batch 1's build: td-550cbc (glowing surfaces and ceiling fixtures in the probe bake), td-1f7901 (Relit world RT verification, M13 blend), td-93e783 (non-RT verification), td-4186ef (parallax occlusion mapping, on by default), td-1e1122 (night averted contrast off), td-adb613 (Field night outdoor light on the RT path), td-434fbd (GeneratedNormalMaps cost re-run), td-6760c0 (night averted share 0.2), td-5463f9 (probe layers 2 m apart), td-68a1c3 (cast shadows by day keep 0.8 of their indirect light), td-fdc127 (roughness per material class, HD version 25). Baseline = batch 1's current build, main `1b782c5f` (`renegade_td-b11650.exe`; its sets `td-b11650_s_cur_*` / `_s_relit_*` reused as they are, captured with HD version 24), current = main `0910a2eb` (`renegade_td-60d37e.exe`) with the game folder's HD set brought to version 25 first (`run_make_hd.py --game --meshes 1`, 107 s: meshes 60 s, material maps 47 s, textures kept). Settings as in batch 1 (`--upscaler dlss --render-scale 0.67 --visual-defaults --smooth-vehicles on`, `OPENW3D_HD_TEXTURES=1`, non-RT = `OPENW3D_RT=0`, benches 30 s). The interior row benches `int_gpwr_mct` (C&C_Hourglass GDI power plant towards the MCT: walls, floor and ceiling lamps within the parallax range, the worst room of the Relit world checks). Runs `td-60d37e_b_*`, `_s_*`, `_c_*` under `build/rrtest/`; summaries, reports, side-by-sides, readability and frame-mean numbers in `~/renegade-captures/td-60d37e/`.

| place | path | baseline | current | ParallaxMapping off | Relit world on |
|---|---|---:|---:|---:|---:|
| Field spawn | RT | 7.44 (p99 7.7) | 7.52 / 7.53 (8.1) | 7.41 (8.0) | 7.89 / 7.91 (8.6 / 8.3) |
| Field spawn | non-RT | 5.96 (6.8) | 6.16 (7.0) | 5.98 (6.8) | 6.40 (7.2) |
| Islands `beach_n` | RT | 5.10 (5.3) | 5.13 (5.3) | 5.10 (6.3) | 5.13 (5.4) |
| Islands `beach_n` | non-RT | 4.19 (4.3) | 4.23 (4.4) | 4.21 (4.3) | 4.42 (5.2) |
| Hourglass `int_gpwr_mct` | RT | | 7.65 (8.4) | 7.38 (8.4) | 8.22 (9.0) |
| Hourglass `int_gpwr_mct` | non-RT | | 5.74 / 5.80 (5.9) | 5.44 (7.9) | 6.06 (6.3) |

Frame average ms (p99 ms in brackets); two numbers are two runs.

- **Parallax mapping** (td-4186ef, the only new default-on cost): world raster +0.13 ms on Field RT (1.10 -> 1.23, frame +0.11), +0.18 ms frame non-RT; Islands `beach_n` +0.02..0.03 (little treated wall within 12 m); the power plant interior, walls and floor all within the 12 m fade, +0.27 ms RT (world raster 0.72 -> 1.00) and +0.30 ms non-RT. That is the whole current vs baseline delta with defaults (Field RT +0.08, non-RT +0.20); no other pass moved by 0.05 ms or more, draws and triangles per frame unchanged.
- **Relit world on** (td-090ff9's numbers, 30 s instead of 60): Field RT +0.37 ms (lights 0.07 -> 0.37 ms), the power plant interior RT +0.57 ms (lights +0.62: the ceiling lamps and glowing panels), Islands RT 0; non-RT +0.24 (Field), +0.19 (Islands), +0.29 (power plant): the probe shading. Same as batch 1 (Field RT +0.34, non-RT +0.22): the glowing-surface bake (td-550cbc), the night changes and the cast-shade rule cost nothing per frame.
- **Probe bake at level load** with the layers 2 m apart (td-5463f9, `_relit_probes.log` in the game folder): Field 4 x 2 m, 128 512 probes in 0.39..0.52 s (73 344 at 4 m in 0.22..0.41 s before), Islands 8 x 2 m, 189 184 in 0.65 s (69 632 at 8 m), Glacier_Flying 4 x 2 m, 182 208 in 1.12 s (95 488 in 0.54..0.59 s), Hourglass 4 x 2 m, 235 136 in 0.74..1.15 s; a cached level loads in 0.01 s.
- **Roughness per material class** (td-fdc127): no shader change, the frame costs above include the HD version 25 maps.
- **Machine load:** the first two Field RT Relit runs (and one Hourglass non-RT Relit run during this batch's own gate compile) had CPU excess (frame minus fence 1.7..3.8 ms, p99 11..28 ms, frames over 9 ms spread over the run). An interleaved current / baseline / current / baseline Relit re-run (`_relit_r3`, `_base_r1`, `_r4`, `_base_r2`) put the excess on the baseline exe's runs this time (302 and 305 frames over 9 ms vs 25 and 8), so it followed the time, not the build; the table has the clean runs.
- **Full sets** (all 33 entries in all four sets, every entry `result OK`, exit code 0, no validation or device-lost lines in any `vulkan.log`), batch 1 current vs now, Relit world off. Few views stay within batch 1's binary grain (0.1): HD version 25 and parallax change most walls near the camera. Parallax alone (same exe, `--parallax-mapping off` captures of `geo_islands` and `surface_close_snow`): up to 3.9 mean error RT (`geo_isl_gdi_corner`, 14.9 % of pixels over 8/255), 7.1 non-RT, relief as td-4186ef showed. The rest is the HD version 25 material maps: `geo_isl_wf_rails` 27.6 (27.3 with parallax off), `snow_wf_exterior` 10.9, `sd_snow_agt_wall` 11.3, `sd_isl_wf_panel` 11.4, the door panel in `rain_shadow_wall` / `islands_shadow_wall` 7.3..7.4 and in `geo_fld_silo` at night 7.0: the scratched metal panels take a broad bright sheen that washes their texture out near the camera (td-d3e0e5; td-fdc127 expected the sheen to go). Moving views (`dolly_*`, `impacts_*`, `firing`) 1.6..7 from the walls in them. Non-RT the same pattern, `geo_isl_wf_rails` 19.9.
- **Relit world on, batch 1 vs now:** C&C_Field at night is fixed (td-adb613, td-1e1122, td-6760c0): frame means against Relit world off now 0.92..1.07 outdoors (batch 1 1.04..1.40), the waterfall canyon 1.08..1.49 (batch 1 2.02..2.61; `fall_side` 1.49 is the brightest left), `sd_fld_hon_wall` 1.17 (1.97), `dolly_wire` 0.98..0.99 (1.23); `geo_fld_rock_close` 0.79 is the one view darker than Relit world off. Field interiors unchanged (`sd_fld_int_ref_wall` 1.33 in both). The cast-shade rule (td-68a1c3) is day only and Field is a night map, so the only outdoor shadow views stay the three Islands ones (`islands_nod_ref` 0.69 -> 0.63, Relit off 0.61); the set has no M-mission. Per-view numbers: `metrics/field_night_frame_means.txt`.
- **Relit world on without RT, batch 1 vs now:** the rooms brighten with the glowing-surface bake and the 2 m layers: frame means against Relit world off `int_ref_mct` 1.59 -> 2.50, `int_ref_corridor` 1.62 -> 2.48, `int_hon_mct` 1.05 -> 1.57, `int_barracks_e` 0.99 -> 1.55, `sd_isl_hon_interior` 0.74 -> 1.40 (the red Nod walls turn cream): td-e33887, to be checked first on the current main (the probe roll-off and level-light merges came after this build). No probe-grid blotches. Islands water now as dark as with Relit world off (1.02; batch 1 1.11), outdoors 1.01..1.07. Per-view numbers: `metrics/nort_relit_frame_means.txt`.
- **Readability** (`tests/render/relit_metrics.py` with the regions as of this batch: `rd_night_tank_shade` measures against the wall beside the hull since 239e4e5f, so batch 1's sets are re-measured here and its old numbers above are not comparable for that row):

| view | measure | batch 1 RT | now RT | batch 1 Relit RT | now Relit RT | batch 1 non-RT | now non-RT | batch 1 Relit non-RT | now Relit non-RT |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rd_day_soldier_shade | unit contrast | 0.26 | 0.25 | 0.28 | 0.26 | 0.63 | 0.61 | 0.67 | 0.76 |
| rd_day_tank_shade | unit contrast | 0.67 | 0.64 | 0.70 | 0.67 | 0.57 | 0.54 | 0.68 | 0.66 |
| rd_night_soldier_shade | unit contrast | 0.33 | 0.32 | 0.30 | 0.34 | 0.21 | 0.20 | 0.04 | 0.01 |
| rd_night_tank_shade | unit contrast | 0.04 | 0.02 | 0.00 | 0.02 | 0.28 | 0.26 | 0.17 | 0.22 |
| rd_nfar_soldier_near | unit contrast | 0.82 | 0.82 | 0.83 | 0.81 | 0.80 | 0.80 | 0.82 | 0.82 |
| rd_nfar_tank_near | unit contrast | 0.69 | 0.66 | 0.70 | 0.64 | 0.75 | 0.75 | 0.74 | 0.71 |
| islands_nod_ref | shade/sun | 0.60 | 0.61 | 0.69 | 0.63 | 0.50 | 0.50 | 0.50 | 0.50 |
| islands_wf_exterior | shade/sun | 0.97 | 0.96 | 0.97 | 0.92 | 0.93 | 0.93 | 0.92 | 0.92 |
| int_ref_mct | band/band_ref | 0.31 | 0.32 | 0.30 | 0.31 | 0.47 | 0.47 | 0.42 | 0.46 |
| int_hon_mct | band/band_ref | 1.15 | 1.15 | 1.16 | 1.15 | 1.14 | 1.14 | 1.17 | 1.14 |
| int_gpwr_mct | light/floor | 0.94 | 0.90 | 1.01 | 0.98 | 0.50 | 0.51 | 0.97 | 2.54 |
| int_npwr_mct | light/floor | 0.72 | 0.72 | 0.59 | 0.60 | 0.32 | 0.34 | 0.94 | 0.97 |

- **Parallax and readability** (td-4186ef's deferred check): `readability_day` with `--parallax-mapping off` vs on, same exe: soldier 0.25 / 0.25, tank 0.65 / 0.64 RT; 0.61 / 0.61 and 0.55 / 0.54 non-RT; `readability_night_far` with Relit world on bit-identical in the unit regions. Parallax does not cost readability; the 0.02..0.03 lower day tank contrast against batch 1 comes with the HD version 25 wall behind it (td-d3e0e5).
- Relit world RT: the night soldier is back above batch 1 (0.34), Islands shade near Relit world off. Non-RT with Relit world on the night soldier still vanishes (0.01) in this build; td-24bfe5's fix (bound and floor x bake at night) merged after `0910a2eb` and belongs to the next batch, as do the later Relit world brightness merges (probe roll-off, level lights in the bake, RT level lights bounded by the bake: `efb7de91`, `922fa891`, `0e851770`). `int_gpwr_mct` non-RT Relit 2.54 is the floor under the MCT brighter than the far floor (td-5463f9's change: the floor read the layer under the ceiling before).

## Regression batch 3 (2026-12-30)

Covers the thirteen issues merged after batch 2's build: td-24bfe5 (non-RT night probe bound and floor), td-5d798a (glowing-surface roll-off cap), td-978789 (RT glowing-surface lights from the level's list), td-a4e495 (probe knee roll-off, level lights in the bake), td-0d4f45 (prelit meshes keep their vertex normals), td-1e765f (LUMA build fix), td-770ed1 (RT level lights bounded by the bake), td-fa95c9 (gate builds the shaders), td-3c3565 (LevelGradesStrength), td-800048 (effects_sun view), td-4585cb (SurfaceWear, grime), td-2176d7 (smoke prepass sun rays from the upper particle), td-0e4fc3 (live-check noise floor). Baseline = batch 2's build, main `0910a2eb` (`renegade_td-60d37e.exe`; its sets `td-60d37e_s_cur_*` / `_s_relit_*` reused, same HD version 25 as now), current = main `6a98d5fc` (`renegade_td-ac2fe5.exe`). Settings as in batch 2 (`--upscaler dlss --render-scale 0.67 --visual-defaults --smooth-vehicles on`, `OPENW3D_HD_TEXTURES=1`, non-RT = `OPENW3D_RT=0`, benches 30 s; Hourglass row = `int_gpwr_mct`). Runs `td-ac2fe5_b_*` and `_s_*` under `build/rrtest/`; table, reports, side-by-sides and readability numbers in `~/renegade-captures/td-ac2fe5/`.

| place | path | baseline | current | SurfaceWear off | LevelGradesStrength 0 | Relit world on | Relit on, level glow list off | baseline, Relit on |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Field spawn | RT | 7.59 (p99 9.3) | 7.61 (8.2) | 7.57 (8.1) | 7.55 (8.2) | 8.42 / 8.43 / 8.43 (9.2) | 7.96 (8.5) | 7.87 / 7.86 (8.3 / 8.2) |
| Field spawn | non-RT | 6.14 / 6.12 (6.6 / 6.5) | 6.17 (7.0) | 6.16 (7.2) | | 6.39 (6.9) | | 6.35 (7.2) |
| Islands `beach_n` | RT | 5.08 / 5.10 (5.4) | 5.12 (5.7) | 5.11 (5.3) | | 5.17 (5.4) | | |
| Islands `beach_n` | non-RT | 4.22 (5.1) | 4.23 (4.4) | 4.27 (6.6) | | 4.42 (5.2) | | 4.39 (4.5) |
| Hourglass `int_gpwr_mct` | RT | 7.64 (8.3) | 7.70 (8.3) | 7.64 (8.3) | | 9.18 / 9.20 / 9.19 (9.9..10.6) | 8.30 (9.5) | 8.20 / 8.20 (9.0) |
| Hourglass `int_gpwr_mct` | non-RT | 5.73 (5.9) | 5.79 / 5.86 (7.0 / 6.5) | 5.75 (5.9) | | 6.12 (6.3) | | 6.04 (6.2) |

Frame average ms (p99 ms in brackets); several numbers are several runs.

- **SurfaceWear** (td-4585cb, default on): +0.04 ms on Field RT (world raster 1.24 -> 1.26), +0.06 in the power plant RT (world raster 1.01 -> 1.07), Islands RT and non-RT within the scatter, non-RT Field +0.01, power plant +0.04..0.11. Draws and triangles unchanged. That is the whole current vs baseline delta with defaults.
- **LevelGradesStrength** (td-3c3565): 0 vs the default 100 on Field RT 7.55 vs 7.61 ms, within the scatter (0 skips the grade stage, so the stage itself costs at most a few hundredths).
- **Relit world on, RT:** Field +0.56 ms against batch 2's build (7.86 -> 8.42), the power plant +0.99 (8.20 -> 9.19). The level's glow list (td-978789) is +0.47 / +0.89 of it (same exe with `OPENW3D_RT_LEVEL_GLOWS=0`: 7.96 / 8.30): `lights` 0.42 -> 0.58 and `fog march` 1.04 -> 1.32 ms on Field, `lights` 0.62 -> 1.42 in the power plant (24 picked lights where the frame's draws gave 3 to 10). The roll-off cap and the bake bounds (td-5d798a, td-770ed1) are the remaining +0.1. Filed as td-9db91b (no budget applies; Relit world is off by default). Trimmed on 2026-12-30 (`docs/RHI_DESIGN.md`, runs `td-9db91b_b_*`): Field 8.41 -> 8.08 ms, power plant 9.15 -> 8.86; same new exe with the list off 7.88 / 8.09. Islands RT +0.05.
- **Relit world on, non-RT:** Field +0.04, Islands +0.03, power plant +0.08 against batch 2's build: the night probe bound and floor (td-24bfe5) and the knee roll-off (td-a4e495) cost nothing measurable.
- **Machine load:** the first pass had CPU excess (frame minus fence 1.4..2.2 ms, p99 9..29 ms) on Islands RT current, Field non-RT current and the whole Hourglass non-RT row (9.0..10.1 ms with the baseline exe too, against 5.7 in batch 2); back-to-back reruns (`_r2`, `_r3`, interleaved baseline / current) are in the table. A second Islands RT pair was loaded on both exes alike (5.38 / 5.41); the third pair is clean.
- **Full sets** (all 34 entries in the four sets, `effects_sun` new since batch 2, every entry `result OK`, exit code 0), batch 2 vs now, Relit world off. Cause split by switch on the same exe (`_s_wearoff_*`, `_s_wearoff2_rt`, `_s_glowsoff_rt`, `_s_pnoff_wearoff_rt`): with `OPENW3D_SURFACE_WEAR=0` the Field, Islands and Hourglass views are bit-identical to batch 2 except the waterfall and the refinery back rooms, so the rest is the grime (RT up to 3.5 mean error, `islands_shadow_wall`, `field_shadow_wall` 3.1, `sd_isl_hon_interior` 4.2, `int_hon_mct` 3.0; non-RT up to 3.3). Glacier gets no grime (`snow`, `geo_snow`, `surface_close_snow` 0.00..0.33). The level glow list changes nothing with Relit world off (bit-identical). The waterfall (RT 4.5..8.6, non-RT 2.3..7.7, up to 35 % of pixels over 8/255: the water sheet darker, its foam gone) and `int_ref_mct` 2.4 / `int_ref_corridor` 1.6 come from the prelit vertex normals (td-0d4f45, which had to keep the lighting unchanged): with `OPENW3D_PRELIT_NORMALS=0` and wear off both are bit-identical to batch 2. Filed as td-8f8f7b. Moving views (`dolly_wire`, `firing`, `impacts_concrete`, `rain_overcast_seq`) 2.6..3.0: the grime on the walls in them.
- **Smoke** (td-2176d7's deferred check; before = `renegade_td-4585cb.exe`, main with SurfaceWear before the prepass change, noise = a second current run): `effects_sun` 0.3..5.3 mean error (the fix's target), `effects_day` 0.4..4.7 (noise 0.04..0.06), Field night `effects` 0.2..1.6 (noise 0.00). By day the sunlit dust is the intended change, but the cloud is now an even beige veil that hides the dark smoke and the orange fireball behind it; at night the moon reaches the cloud too and the core reads weaker. Filed as td-7b62cb.
- **Relit world on, batch 2 vs now:** non-RT rooms are back near Relit world off (frame means against off: `int_ref_mct` 2.50 -> 1.12, `int_ref_corridor` 2.48 -> 1.11, `int_hon_mct` 1.57 -> 1.01, `int_wf_mct` 1.84 -> 1.04, `int_barracks_e` 1.55 -> 1.04; td-24bfe5, td-a4e495), so td-e33887's finding is fixed on this build. RT: the power plants are lit by their lamps now (`int_gpwr_mct` 0.58 -> 1.20, `int_npwr_mct` 0.89 -> 1.43, td-978789), the weapons factory is level (`int_wf_mct` 1.42 -> 0.98, td-770ed1), the refinery 1.65 -> 1.53. Per-view numbers: `metrics/`.
- **Readability** (`tests/render/relit_metrics.py`):

| view | measure | batch 2 RT | now RT | batch 2 Relit RT | now Relit RT | batch 2 non-RT | now non-RT | batch 2 Relit non-RT | now Relit non-RT |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rd_day_soldier_shade | unit contrast | 0.25 | 0.16 | 0.26 | 0.20 | 0.61 | 0.58 | 0.76 | 0.73 |
| rd_day_tank_shade | unit contrast | 0.64 | 0.62 | 0.67 | 0.65 | 0.54 | 0.52 | 0.66 | 0.64 |
| rd_night_soldier_shade | unit contrast | 0.32 | 0.29 | 0.34 | 0.31 | 0.20 | 0.15 | 0.01 | 0.21 |
| rd_night_tank_shade | unit contrast | 0.02 | 0.03 | 0.02 | 0.04 | 0.26 | 0.23 | 0.22 | 0.27 |
| rd_nfar_soldier_near | unit contrast | 0.82 | 0.81 | 0.81 | 0.80 | 0.80 | 0.78 | 0.82 | 0.81 |
| rd_nfar_tank_near | unit contrast | 0.66 | 0.65 | 0.64 | 0.62 | 0.75 | 0.74 | 0.71 | 0.76 |
| islands_nod_ref | shade/sun | 0.61 | 0.60 | 0.63 | 0.63 | 0.50 | 0.49 | 0.50 | 0.49 |
| islands_wf_exterior | shade/sun | 0.96 | 0.96 | 0.92 | 0.93 | 0.93 | 0.93 | 0.92 | 0.92 |
| int_ref_mct | band/band_ref | 0.32 | 0.31 | 0.31 | 0.73 | 0.47 | 0.47 | 0.46 | 0.47 |
| int_hon_mct | band/band_ref | 1.15 | 1.14 | 1.15 | 1.14 | 1.14 | 1.13 | 1.14 | 1.15 |
| int_gpwr_mct | light/floor | 0.90 | 0.89 | 0.98 | 0.90 | 0.51 | 0.51 | 2.54 | 2.53 |
| int_npwr_mct | light/floor | 0.72 | 0.71 | 0.60 | 0.87 | 0.34 | 0.33 | 0.97 | 0.95 |

- **SurfaceWear and readability** (td-4585cb's deferred check; same exe, wear off vs on): the units are unchanged, the grime darkens the shaded walls behind them by 5..10 %, so a dark soldier against a dark wall loses contrast: RT `rd_day_soldier_shade` 0.25 -> 0.16, non-RT `rd_night_soldier_shade` 0.20 -> 0.15, the rest 0.01..0.03 lower. That is the whole RT drop in the table above. Filed as td-883e3c, fixed 2026-12-30 (the shaded walls keep their mean: RHI_DESIGN "Surface wear").
- Non-RT Relit world at night: the soldier is back (0.01 -> 0.21, td-24bfe5). `int_ref_mct` Relit RT 0.31 -> 0.73 and `int_npwr_mct` 0.60 -> 0.87: the level's lamps now light the painted band and the floor under the light (td-978789).

## Regression batch 4 (2026-12-30)

Covers the issues merged after batch 3's build: td-d3e0e5 (HD version 26 heights), td-03f61e, td-e33887, td-9f3bf7 (lit level meshes relit), td-ff0922, td-39ab01, td-afda04, td-d2e3dc (multi-pass lightmaps relit), td-5c8700, td-c52bd1, td-c73cb8 (rock and terrain on lightmapped draws), td-5d98aa and td-e81ab7 (probe bake), td-8f8f7b (waterfall normals), td-8a089c (parallax on lightmapped draws), td-e25f2f, td-4b76db, td-883e3c (SurfaceWear lift), td-9db91b (glow list trim), td-7b62cb (smoke sun depth), td-d67c4c (fresh marks), td-de0e87, td-4f9e8b, td-dd5e58 (aircraft lamps), td-046995 (grass fringe). Baseline = batch 3's build, main `6a98d5fc` (`renegade_td-ac2fe5.exe`), current = main `3d2f2370` (`renegade_td-a3fb41.exe`). What main got after that is not in here: relief tuning (HD version 27), rooms by day, the moon in the night bake, the glowing-surface bake bound. Settings as in batch 3 (`--upscaler dlss --render-scale 0.67 --visual-defaults --smooth-vehicles on`, `OPENW3D_HD_TEXTURES=1`, non-RT = `OPENW3D_RT=0`, benches 30 s; Hourglass row = `int_gpwr_mct`).

The game folder's HD set went from version 25 to 26 since batch 3, so the baseline exe was captured and benched again with version 26: every comparison below is code only unless it says otherwise. Runs `td-a3fb41_{s,c,b}_*` under `build/rrtest/`; tables, reports, side-by-sides, scripts in `~/renegade-captures/td-a3fb41/`.

| place | path | baseline | current | surface parts off | SurfaceWear off | baseline, Relit on | Relit world on | Relit on, level glow list off |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| Field spawn | RT | 7.82 (p99 8.3) | 7.85 (8.7) | 7.72 (8.4) | 7.83 (8.4) | 8.69 (10.6) | 8.36 (8.9) | 7.90 (8.3) |
| Field spawn | non-RT | 6.16 (6.4) | 6.22 (7.1) | 6.03 (8.1) | 6.17 (6.6) | 6.39 (7.2) | 6.42 (7.2) | |
| Islands `beach_n` | RT | 5.34 / 5.08 (5.9 / 5.5) | 5.13 / 5.12 (5.3 / 5.7) | 5.10 (5.6) | | 5.12 (5.4) | 5.18 (7.0) | |
| Islands `beach_n` | non-RT | 4.24 (5.2) | 4.31 (5.2) | 4.24 (4.4) | | 4.42 (5.2) | 4.44 (4.6) | |
| Hourglass `int_gpwr_mct` | RT | 7.98 (9.6) | 7.98 / 7.76 (8.8 / 10.0) | 7.69 / 7.37 (13.9 / 8.0) | 7.88 (8.8) | 9.42 (10.2) | 9.00 (10.2) | 8.14 (9.2) |
| Hourglass `int_gpwr_mct` | non-RT | 5.86 (6.5) | 5.90 (6.5) | 5.78 (17.2) | 5.88 (9.5) | 6.17 (8.0) | 6.21 (7.3) | |

Frame average ms (p99 ms in brackets); several numbers are several runs. "Surface parts off" = `--generated-normal-maps off --parallax-mapping off --surface-wear off`. A p99 far above its row is CPU load from other work on the machine.

- **Defaults, current vs baseline:** no regression; at most +0.07 ms, inside the scatter. The RT rows are 0.2 to 0.3 ms above batch 3's table for the baseline exe too, so that is the machine or the HD set, not the code.
- **All surface detail parts, on vs off** (Task 7's deferred bench): Field RT +0.13 (world raster +0.12), non-RT +0.18; Islands +0.02 / +0.06; power plant RT +0.28 / +0.39 (world raster +0.41 / +0.33), non-RT +0.13. SurfaceWear alone: Field RT +0.02, non-RT +0.05; power plant RT +0.10, non-RT +0.02.
- **Relit world on, RT:** cheaper than batch 3 (td-9db91b): Field 8.69 -> 8.36 (`fog march` -0.31), power plant 9.42 -> 9.00 (`lights` -0.18, `fog march` -0.13). On minus off is now +0.51 on Field, +0.06 on Islands, +1.03 in the power plant (`lights` +1.25); the level glow list is still +0.46 / +0.87 of it. Non-RT +0.20 / +0.14 / +0.31, unchanged.
- **Aircraft lamps** (td-dd5e58; Field at night, transport helicopter, Orca and Apache hovering in view, `OPENW3D_AIRCRAFT_LAMPS` 0 vs 1): without RT +0.39 ms (6.83 -> 7.22), with RT +0.32 (8.01 -> 8.33, `lights` +0.36).
- **Fresh marks** (td-d67c4c; firing at a wall, `OPENW3D_TRACE_FRESH` 0 vs default, two interleaved pairs): 8.51 / 8.35 vs 8.41 / 8.32 ms, no cost.
- **Smoke sun depth** (td-7b62cb; fight smoke, `OPENW3D_SMOKE_SUN_DEPTH` 0 vs default, two pairs): 14.39 / 14.30 vs 14.29 / 14.32 ms, smoke march +0.04 / +0.03.
- **Grass fringe** (td-046995; parent `11bd76a2` vs current): M01 gorge 8.86 / 8.79 -> 9.00 / 8.94 ms (+0.13 / +0.15), Field ledge 7.60 -> 7.62, Islands foliage 7.48 -> 7.52.
- **Rock, terrain and parallax on lightmapped draws** (td-c73cb8, td-8a089c; `PrelitMode=2`, the menu's default, RT, `OPENW3D_ROCK_LIGHTMAPPED` and `OPENW3D_PARALLAX_LIGHTMAPPED` 0 vs default): an Islands rock close-up 7.29 -> 7.74 ms, with Bump maps on 7.34 -> 9.46 / 9.39 (world raster 1.00 -> 2.62); Field spawn with Bump maps on 7.40 / 7.40 -> 8.00 / 8.07. That is what `PrelitMode=0` pays for the same picture (rock 9.36, Field 8.12), so mode 2 has caught up and nothing is too expensive for what it draws.
- **Relit world in the lightmap modes, RT** (td-d2e3dc's deferred bench; `int_gpwr_mct`): far more than mode 0's +1.03 ms, and not because of the relight. Lit walls with emissive 1 count as glowing surfaces (Hourglass 274 in mode 0, 617 in mode 2, 566 in mode 1; Field 198 -> 531, Islands 162 -> 542). Filed as td-b2a424; batch 3's build has it too, the regression batches' captures all ran in mode 0. Rooms get wrong light from it: `int_npwr_mct` in mode 2 is at 0.59 of mode 0 (`sbs/mode2_false_lamps.jpg`).

| PrelitMode | Relit off | Relit on | on, level glow list off | batch 3's build, on |
|---|---:|---:|---:|---:|
| 0 (vertex colours) | 7.98 / 7.76 | 9.00 | 8.14 | 9.42 |
| 1 (multi-pass, not in the menu) | 7.73 | 12.79 / 12.80 | 8.44 | 13.42 |
| 2 (multi-texture, the menu's default) | 7.02 | 10.12 | | |

- **Relit world without RT in `PrelitMode=2`** changes next to nothing in the rooms of Field and Hourglass (off vs on 0.00..1.0/255 mean, but for a view that looks outside, 3.5), while mode 0's rooms change clearly. Filed as td-122cf2.
- **Probe bake at level load** (bake version 11): Canyon 0.61 s, Complex 0.65..0.70, Mesa 0.89, Volcano 0.93..1.12, City_Flying 1.02..1.28, Under 1.21, Walls_Flying 1.36.
- **Full sets** (RT and non-RT, Relit world off and on, baseline and current, 322 images a set; every entry exit code 0). One start out of about 160 crashed: `RefineryGameObj::Think` asks a null base controller for a harvester. Old code, filed as td-18f965; the entry's rerun is clean.
- **Look at the defaults, baseline vs current:** no regression found. What moved is intended: the waterfall has its foam back (mean error 4.6..10.4, td-8f8f7b), the smoke by day shows its core again (`effects_sun` / `effects_day` `seq_004` 4.7 / 4.6 against a run noise of 0.00; at night 0.8..2.1, td-7b62cb), and shaded walls keep their brightness under the grime (rooms 3.9..5.7, `dolly_wire` 3.5, td-883e3c). With `OPENW3D_SURFACE_WEAR=0` on both exes 65 of 87 views are below 0.05 and only the waterfall, the refinery's back rooms (1.6..2.3, td-8f8f7b), `field_wf_exterior` (1.1) and small grass differences are left.
- **HD version 25 vs 26, same exe** (td-d3e0e5): the bigger change to the eye, all on walls with grooves and panels: `geo_isl_wf_rails` 19.4 (0.85x as bright), `sd_snow_agt_wall` 10.0, `sd_fld_hon_wall` 9.7, `snow_wf_exterior` 9.1, `geo_fld_wf` 6.9.
- **Weak glowing surfaces without an upscaler** (td-9db91b's open question; `OPENW3D_RT_GLOW_WEAK` 0 vs default, native resolution, 13 rooms): identical with Relit world off, at most 0.25/255 mean and 0.4 % of pixels over 8/255 with it on.
- **Relit world on, baseline vs current:** Glacier is relit now (`snow_nod_ref` 24, `snow_obelisk` 15, td-9f3bf7), the refinery lost its blue cast (td-c52bd1), the power plants are brighter without RT (`int_gpwr_mct` 1.35x, `int_npwr_door` 1.19x, td-e81ab7), no new cream cast. Farthest from Relit world off: RT `int_ref_corridor` 1.53, `int_ref_mct` 1.47, non-RT `int_gpwr_mct` 1.53. The RT refinery and power plants were bounded on main after this build (RHI_DESIGN "Relit world: glowing-surface bake bound").
- **Rooms on seven more levels, non-RT, Relit on over off** (deferred from td-5d98aa and td-e81ab7): Under and City_Flying mostly 0.83..1.07, but the GDI refinery on Mesa, Canyon, Volcano, Walls_Flying and Complex 1.53..2.16, their weapons factory 1.57..1.95, the airstrip 0.68..0.76 on three of them. Filed as td-5eee7a, fixed on main since (RHI_DESIGN "Relit world: rooms by day").
- **Reading room stills:** a view that jumps straight into a building shows sun patches on its walls, because the roof was never drawn and casts no shadow yet. Seen from outside first they are gone, so it is the harness, not the renderer.
- **Readability** (`tests/render/relit_metrics.py`; day and night):

| view | measure | batch 3 RT | now RT | batch 3 Relit RT | now Relit RT | batch 3 non-RT | now non-RT | batch 3 Relit non-RT | now Relit non-RT |
|---|---|---:|---:|---:|---:|---:|---:|---:|---:|
| rd_day_soldier_shade | unit contrast | 0.16 | 0.26 | 0.20 | 0.30 | 0.58 | 0.64 | 0.73 | 0.73 |
| rd_day_tank_shade | unit contrast | 0.62 | 0.65 | 0.65 | 0.67 | 0.52 | 0.55 | 0.64 | 0.66 |
| rd_night_soldier_shade | unit contrast | 0.29 | 0.36 | 0.31 | 0.37 | 0.15 | 0.29 | 0.21 | 0.37 |
| rd_night_tank_shade | unit contrast | 0.03 | 0.01 | 0.04 | 0.01 | 0.23 | 0.28 | 0.27 | 0.32 |
| rd_nfar_soldier_near | unit contrast | 0.81 | 0.82 | 0.80 | 0.81 | 0.78 | 0.81 | 0.81 | 0.82 |
| rd_nfar_tank_near | unit contrast | 0.65 | 0.66 | 0.62 | 0.63 | 0.74 | 0.74 | 0.76 | 0.77 |
| islands_nod_ref | shade/sun | 0.59 | 0.61 | 0.63 | 0.64 | 0.49 | 0.51 | 0.49 | 0.51 |
| islands_wf_exterior | shade/sun | 0.97 | 0.97 | 0.93 | 0.93 | 0.93 | 0.93 | 0.92 | 0.92 |
| int_ref_mct | band/band_ref | 0.31 | 0.35 | 0.73 | 0.76 | 0.47 | 0.52 | 0.47 | 0.52 |
| int_hon_mct | band/band_ref | 1.14 | 1.15 | 1.14 | 1.15 | 1.13 | 1.15 | 1.15 | 1.16 |
| int_gpwr_mct | light/floor | 0.89 | 0.98 | 0.90 | 0.93 | 0.51 | 0.57 | 2.53 | 1.72 |
| int_npwr_mct | light/floor | 0.71 | 0.77 | 0.87 | 0.90 | 0.33 | 0.35 | 0.95 | 1.20 |

- The units are as easy to see as before SurfaceWear or easier (td-883e3c), and Relit world stays within 0.05 of off or above it. The one weak spot is old: a tank in the shade at night has next to no contrast with RT (0.01, batch 2 0.02).

## Relit world (2026-12-30)

What the RelitWorld option costs, on minus off (Task 6 step 4 of `docs/plans/2026-12-29-relit-world.md`). Collected from the runs of Regression batch 3 (2026-12-30, main `6a98d5fc`, `renegade_td-ac2fe5.exe`, on and off with the same exe) and of the later trim of the level glow list (2026-12-30, `renegade_td-9db91b_base.exe` = main `d441ca43` before it, then its branch, merged as `c3cecd89`); no new run was made for this section. Reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults --smooth-vehicles on` (DLSS 67 % of 3440x1440, render 2293x960), `OPENW3D_HD_TEXTURES=1`, non-RT = `OPENW3D_RT=0`, benches 30 s instead of the plan's 60. No budget applies (user decision 2026-12-29) and the option is on by default since 2026-12-30 (`docs/RHI_DESIGN.md` "Relit world: the default"). "Worst interior" is `int_gpwr_mct`, the C&C_Hourglass GDI power plant towards the MCT.

| place | path | off | on, `6a98d5fc` | on minus off | on, after the trim | after the trim minus off (across builds) |
|---|---|---:|---:|---:|---:|---:|
| Field spawn | RT | 7.61 | 8.42 | +0.81 | 8.08 | about +0.47 |
| Field spawn | non-RT | 6.17 | 6.39 | +0.22 | not affected (RT only) | |
| Islands `beach_n` | RT | 5.12 | 5.17 | +0.05 | not run | |
| Islands `beach_n` | non-RT | 4.23 | 4.42 | +0.19 | not affected | |
| Worst interior | RT | 7.70 | 9.18 | +1.48 | 8.86 | about +1.16 |
| Worst interior | non-RT | 5.79 / 5.86 | 6.12 | +0.26..0.33 | not affected | |

Frame average ms. GPU ms of the RT passes that move by 0.05 ms or more:

| place | pass | off | on, `6a98d5fc` | on, after the trim |
|---|---|---:|---:|---:|
| Field spawn | `lights` | 0.07 | 0.58 | 0.50 |
| Field spawn | `fog march` | 1.00 | 1.31 | 1.08 |
| Field spawn | RT total | 6.03 | 6.85 | 6.51 |
| Worst interior | `lights` | 0 (does not run) | 1.42 | 1.24 |
| Worst interior | `fog march` | 0.84 | 0.99 | 0.86 |
| Worst interior | RT total | 6.14 | 7.67 | 7.34 |

- **RT:** the cost is the light of glowing surfaces, not the relighting: `relight rays` and `relight filter` are the same on and off within 0.01 ms. It follows the number of lamps in reach, so Islands `beach_n` pays nothing (+0.05 is inside the scatter, no pass is slower) and a room full of ceiling lamps the most.
- **Non-RT:** +0.2 to +0.3 ms everywhere, the probe shading in `ffp.frag`. The passes are not timed separately on this path.
- **The columns after the trim** compare two builds: "on" is the trim's branch, "off" is `6a98d5fc`. The "on" runs right before the trim match batch 3 (Field 8.41 vs 8.42 ms, interior 9.15 vs 9.18), so the difference should hold to a few hundredths, but off was not benched again.
- One-time cost without RT: the probe bake at level load, 0.4 to 1.2 s per map, then read from the cache ("Regression batch 2").

## Volumetric smoke against particle count (2026-12-25)

How does the smoke pass (`rt_smoke.comp`, on by default) scale with the number of smoke particles, and what does culling the particles per workgroup gain? Cross build, `rrtest.py bench --seconds 40`, Reflex off, C&C_Field spawn, default settings (`--ini td-f5ed7f_def1080.ini` / `td-f5ed7f_def1440.ini`, see "RT scene with default settings": smoke is the only RT feature). Scene: `OPENW3D_CAPTURE_EFFECTS=Explosion_Barrel_Toxic OPENW3D_CAPTURE_EMITTER=e_dsp_smokebig` plus `OPENW3D_CAPTURE_EMITTER_COUNT=n` (n wreck plumes 4 m apart in a row across the view, about 12 particles each when settled; 64 is the knob's maximum). Particle count = median of the `RT: volumetric smoke, N particles` lines (`OPENW3D_RT_LOG=1`). "Old" = main before the change, "new" = with tile culling; `OPENW3D_SMOKE_TILE_CULL=0` on the new build gives the old cost (3.77 / 5.22 ms in two runs of 64 plumes, the first after removing a shared index list that cost occupancy, see RHI_DESIGN.md). Run names `td-8d4a2b_<1440|1080|1440dlss|1440taau>_n<n>` (old) and `td-8d4a2b_v2_*` (new) under `build/rrtest/`.

| Run | Particles | smoke+fire old | smoke+fire new | Frame old | Frame new |
|---|---:|---:|---:|---:|---:|
| Native 3440x1440, 1 plume | 12 | 0.77 ms | 0.72 ms | 2.37 ms | 2.35 ms |
| Native 3440x1440, 8 plumes | 52 | 1.54 ms | 0.88 ms | 2.97 ms | 2.39 ms |
| Native 3440x1440, 25 plumes | 136 | 2.25 ms | 0.94 ms | 3.67 ms | 2.43 ms |
| Native 3440x1440, 64 plumes | 277 | 4.15 ms | 1.25 ms | 5.62 ms | 2.73 ms |
| Native 1920x1080, 1 plume | 12 | 0.21 ms | 0.16 ms | 1.78 ms | 1.77 ms |
| Native 1920x1080, 25 plumes | 135 | 0.81 ms | | 1.82 ms | |
| Native 1920x1080, 64 plumes | 270 | 1.54 ms | 0.37 ms | 2.28 ms | 1.81 ms |
| DLSS 67 % (2293x960), 1 plume | 12 | 0.39 ms | | 3.15 ms | |
| DLSS 67 %, 64 plumes | 276 | 2.10 ms | 0.74 ms | 4.85 ms | 3.45 ms |
| TAAU 67 % (2305x965), 1 plume | 12 | 0.48 ms | | 2.37 ms | |
| TAAU 67 %, 64 plumes | 277 | 1.90 ms | 0.69 ms | 3.23 ms | 2.41 ms |
| Native 3440x1440, 64 plumes, smoke off (`OPENW3D_SMOKE=0`) | | | | 2.14 ms | |

- Old: the cost grows about linearly with the particle count (every pixel tested every particle), 4.15 ms at 277 particles natively at 3440x1440 and 1.54 ms at 1080p, so the issue's close rule (below 0.5 ms at 1440p with 300 particles) failed. With `OPENW3D_SMOKE_STEPS=4` instead of 32 the 64-plume run still took 3.56 ms: the intersection loop, not the march, was most of it.
- New: 64 plumes cost 1.25 ms natively (-2.9 ms per frame, the frame 5.62 -> 2.73 ms), 0.37 ms at 1080p, 0.7 ms with DLSS or TAAU 67 %. One plume is unchanged (its few particles were never the cost).
- The single plume itself varies a lot over a run, 0.35-2.7 ms per 60-frame profile at the same 12 particles: when it drifts over the camera, most pixels march 32 lit samples. That part is the march (td follow-up: half-resolution march for smoke coverage); the floor of about 0.35 ms at 3440x1440 is the full-screen pass plus its image copy (td follow-up: composite in place).
- Image check (`rrtest.py diff --noise`, 25 plumes, native 3440x1440): culling on vs off within run-to-run noise in all 8 views (at most 0.015 % of the pixels above 8/255, mean error at most 0.008, against noise of up to 33 % in the views full of drifting smoke). The culling only drops particles a ray cannot meet, so any difference is the smoke's run-to-run motion.
- Proxy limits: AMD and Intel (shared memory atomics, occupancy) not measured; native 1080p stands in for a weaker GPU.

## Volumetric smoke: half-resolution march for smoke coverage (2026-12-26)

Does marching the smoke at half resolution when smoke covers much of the view (not only when fire fills it) pay off? Same setup as "Volumetric smoke against particle count" (cross build, `rrtest.py bench --seconds 40`, Reflex off, C&C_Field spawn, `--ini td-f5ed7f_def1440.ini` / `td-f5ed7f_def1080.ini`, `OPENW3D_CAPTURE_EFFECTS=Explosion_Barrel_Toxic OPENW3D_CAPTURE_EMITTER=e_dsp_smokebig OPENW3D_CAPTURE_EMITTER_COUNT=n OPENW3D_RT_LOG=1`). One build; "full" = `OPENW3D_SMOKE_HALF_COVERAGE=0` (the old behaviour: no fire here, so always full resolution), "new" = default (half above 0.35 of the view covered, back below 0.25). "Smoke march" = mean of the RT profile's "smoke march" (both dispatches of the half path), "worst" = the highest 60-frame profile of the run; "half" = share of the `volumetric smoke` log lines in half resolution. Run names `td-dd922f_v3_<1440|1080|1440dlss|1440taau>_n<n>_cov<0|def>` under `build/rrtest/`.

| Run | Particles | March full | March new | Worst full | Worst new | Half | Frame full / new | Frame p99 full / new |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Native 3440x1440, 1 plume | 12 | 0.68 ms | 0.49 ms | 2.43 ms | 1.26 ms | 75 % | 3.98 / 3.77 ms | 5.6 / 4.5 ms |
| Native 3440x1440, 64 plumes | 277 | 1.07 ms | 0.83 ms | 2.75 ms | 1.48 ms | 100 % | 4.27 / 3.82 ms | 6.0 / 4.5 ms |
| Native 1920x1080, 1 plume | 12 | 0.12 ms | 0.12 ms | 0.48 ms | 0.40 ms | 4 % | 1.89 / 1.87 ms | 2.2 / 2.2 ms |
| Native 1920x1080, 64 plumes | 278 | 0.20 ms | 0.23 ms | 0.77 ms | 0.49 ms | 100 % | 1.94 / 1.93 ms | 2.3 / 2.3 ms |
| DLSS 67 % (2293x960), 1 plume | 12 | 0.33 ms | 0.25 ms | 1.18 ms | 0.63 ms | 76 % | 4.02 / 3.82 ms | 4.8 / 4.3 ms |
| DLSS 67 %, 64 plumes | 278 | 0.49 ms | 0.39 ms | 1.37 ms | 0.72 ms | 100 % | 4.17 / 4.07 ms | 5.0 / 4.4 ms |
| TAAU 67 % (2305x965), 1 plume | 12 | 0.32 ms | 0.24 ms | 1.17 ms | 0.60 ms | 76 % | 2.68 / 2.58 ms | 3.4 / 3.0 ms |

- At 3440x1440 and with DLSS/TAAU the half path halves the worst profiles (a plume drifting past the camera: 2.4 -> 1.3 ms natively) and lowers the mean by 0.1-0.2 ms; frame p99 drops by about 1 ms natively. The floor with the plume out of view stays at about 0.2 ms (it runs at full resolution then).
- At 1920x1080 the gain is gone: the extra dispatch and the depth-aware spread cost about what the quarter of the march saves (64 plumes +0.03 ms mean, the worst profile still 0.77 -> 0.49 ms). The 1080 aspect also puts the plume beside the camera out of view more often (one plume half in 4 % of the frames, against 75 % at 21:9).
- A first trigger with the fire's measure (projected areas summed over all particles, wherever they lie) read 4.5-5.3 views with one plume beside the camera, so it was always half and raised the floor from 0.21 to 0.28 ms; see RHI_DESIGN.md for the view-clipped measure that replaced it.
- Image check (`rrtest.py diff --noise`, native 3440x1440, 8 views): with 25 plumes two full-resolution captures are identical (noise 0), and the default build differs in three views by at most 0.027 % of the pixels above 8/255 (mean error at most 0.21, `OPENW3D_FIRE_HALF=1` the same): a faint, even softening of the smoke's billows, no edge artifacts, not visible side by side (spawn_n, plume in front of the camera). With one plume and with DLSS 67 % the run-to-run noise (drifting smoke, up to 32 % of the pixels) covers any difference; all views within it. Captures `td-dd922f_cap_<1440|dlss>_n<n>_<never_a|never_b|always|def>`.
- Not measured: DLSS ghosting in motion (stills only; the smoke pass writes no reactive mask, as before with fire), AMD/Intel.

## Volumetric smoke: copy back only the changed tiles (2026-12-27)

What does the smoke pass's full-image copy back to the world image cost, and what does copying only the 8x8 tiles the march changed gain? Same scene as "Volumetric smoke against particle count" (cross build, `rrtest.py bench --seconds 40`, Reflex off, C&C_Field spawn, `OPENW3D_CAPTURE_EFFECTS=Explosion_Barrel_Toxic OPENW3D_CAPTURE_EMITTER=e_dsp_smokebig OPENW3D_CAPTURE_EMITTER_COUNT=n OPENW3D_RT_LOG=1`, `--upscaler none --render-scale 1`), but with `--hdr on`: the `td-f5ed7f_def*.ini` files pin `HDR=0` from before HDR defaulted to on, and the tile copy needs the RGBA16F storage world image (`Rt_In_Place`). One build; "full" = `OPENW3D_SMOKE_TILE_COPY=0` (the old full-image `Copy_Image`), "tiles" = default. "Copy" is the new RT profile row `smoke copy`, "march" the `smoke march` row; two runs each, alternating, values are their mean. Run names `td-f6518d_hdr_<1440|1080>_n<n>_copy<0|1>_r<1|2>` under `build/rrtest/`.

| Run | Particles | Copy full | Copy tiles | March full | March tiles | RT total full / tiles | Frame full / tiles |
|---|---:|---:|---:|---:|---:|---:|---:|
| Native 3440x1440, 1 plume | 12 | 0.08 ms | 0.007 ms | 0.55 ms | 0.46 ms | 1.90 / 1.72 ms | 5.66 / 5.47 ms |
| Native 3440x1440, 64 plumes | 277 | 0.08 ms | 0.009 ms | 0.88 ms | 0.78 ms | 2.31 / 2.10 ms | 6.00 / 5.81 ms |
| Native 1920x1080, 64 plumes | 277 | 0.04 ms | 0.002 ms | 0.25 ms | 0.22 ms | 0.95 / 0.88 ms | 2.47 / 2.42 ms |

- About -0.18 ms of RT time per frame natively at 3440x1440 and -0.07 ms at 1080p, the frame -0.19 / -0.05 ms. Half of it is the copy (0.08 ms of a 40 MB RGBA16F image natively), the other half the march, which no longer writes the tiles it leaves alone.
- The 0.35 ms floor the earlier section guessed to be "the full-screen pass plus its image copy" is mostly the march: the copy was 0.08 ms with HDR and 0.04 ms without (RGBA8 world image, where the full copy stays; first runs `td-f6518d_<1440|1080>_n<n>_copy<0|1>` with HDR off show the same 0.04 ms in both).
- Image check (`rrtest.py diff --noise`, native 3440x1440, HDR on, 8 views): 25 plumes within noise in all views (the same pixels differ as between two captures of the full copy); a fuel-barrel fire with heat shimmer (`OPENW3D_CAPTURE_EFFECTS=Explosion_Barrel_Fuel`) and 25 plumes with the half-resolution path forced (`OPENW3D_FIRE_HALF=1`) are pixel-identical to the full copy. Captures `td-f6518d_cap_1440_<n25|fire|n25_half>_copy<0|1>*`.
- Not measured: AMD/Intel, DLSS/TAAU (the saving scales with the render resolution, like the 1080p row).

## Volumetric smoke: blue noise march offset (2026-12-27)

What does the blue noise march offset (`docs/RHI_DESIGN.md` "Volumetric smoke: blue noise march offset, no stripes") cost against the old interleaved gradient noise? The heavy fight of the `effects` set (`OPENW3D_CAPTURE_BLASTS` one blast every 5 steps, repeating, `OPENW3D_CAPTURE_EFFECTS_AT="45 -27"`, `--views tests/render/visual_set/effects.views`), cross build, own INI (DLSS 67 % of 3440x1440, RT shadows, AO, GI, relight, volumetric smoke on), `rrtest.py bench --seconds 30`. One build; "old" adds `OPENW3D_SMOKE_JITTER=0`. Two runs each, alternating. Run names `td-7fdc8f_fight_<blue|ign>_r<1|2>` under `build/rrtest/`, copies in `~/renegade-captures/td-7fdc8f/bench/`.

| Run | `smoke march` | RT total | Frame | p99 |
|---|---:|---:|---:|---:|
| Old offset, run 1 / 2 | 4.82 / 4.95 ms | 10.07 / 10.12 ms | 11.70 / 11.59 ms | 24.6 / 13.0 ms |
| Blue noise, run 1 / 2 | 5.09 / 5.00 ms | 10.37 / 10.29 ms | 11.67 / 11.64 ms | 14.0 / 14.9 ms |

- `smoke march` +0.17 ms (4.88 -> 5.05 ms, 3.5 %), RT total +0.24 ms; the frame is the same within noise (11.65 / 11.66 ms). The one buffer read per marched pixel is cheap (the 4 KB tile stays in cache); the likely part is that neighbouring pixels now start at unrelated depths, so the early exit at transmittance 0.01 diverges more within a warp. `smoke prepass` unchanged (0.15 ms).
- Not measured: AMD/Intel, native resolution, scenes with little smoke (the march only runs where a ray meets a particle).

## FFP fragment shader: register count and a lean variant (2026-12-25)

Every world draw used one fragment module (`ffp.frag`) that holds all special materials (sky clouds, waterfalls, crystals, cracked soil, tiberium ground, soft particles) behind uniform branches, so ordinary draws paid for the worst path's register allocation. Measured with the new switches: `OPENW3D_RT_PROFILE` now also logs the `world raster` time (`vk_profile.cpp`), `OPENW3D_PIPELINE_STATS=1` logs the driver's statistics of the fragment stage of each new FFP pipeline (`VK_KHR_pipeline_executable_properties`, works under Proton). Cross build with the tool, C&C_Field spawn, own settings, `--upscaler dlss --render-scale 0.67` (2293x960) unless noted.

Fragment stage statistics (NVIDIA driver, RTX 5060 Ti; same for every FFP pipeline of a module):

| Module | Registers per thread | Local memory |
|---|---:|---:|
| Full `ffp.frag` | 64 | 32 bytes (spills) |
| All special paths and bump/ground detail removed (upper bound, measurement build) | 33 | 0 |
| Lean: special paths and soft particles removed, bump maps and ground detail kept (`-DLEAN`) | 36 | 0 |
| Rock (`-DROCK`, unchanged) | 80 | 48-64 bytes |

(The driver reports local memory as a 64-bit value whose upper 32 bits are always 0x10; the numbers are the lower 32 bits.)

The upper-bound build applied to every draw (wrong image for the special draws) took the world raster from 0.92 to 0.55 ms and the frame from 4.65 to 4.41 ms (20 s runs), past the issue's thresholds (0.8 ms raster, fewer registers). So the lean variant landed: draws with `fall[0].x == 0` and no soft fade (`particle_params.x <= 0`) use it, every other draw and rocks keep their module (pipeline key bit; `OPENW3D_FFP_LEAN=0` turns it off). At the spawn 31 of 33 FFP pipelines are lean; the one full pipeline is the sky.

| Run | Frame | p99 | `world raster` | RT total |
|---|---:|---:|---:|---:|
| DLSS 67 %, `OPENW3D_FFP_LEAN=0` (3 runs) | 4.63 / 4.48 / 4.61 ms | 5.0 / 4.9 / 5.1 ms | 0.89 / 0.68 / 0.89 ms | 1.46 / 1.46 / 1.42 ms |
| DLSS 67 %, lean (3 runs) | 4.46 / 4.29 / 4.20 ms | 5.0 / 4.7 / 4.4 ms | 0.65 / 0.56 / 0.52 ms | 1.53 / 1.50 / 1.41 ms |
| Native 3440x1440, `OPENW3D_FFP_LEAN=0` | 6.10 ms | 6.7 ms | 1.42 ms | 3.99 ms |
| Native, lean | 5.83 ms | 6.4 ms | 1.16 ms | 4.00 ms |

- Runs alternated off/on; the machine drifted by up to 0.3 ms between runs of the same build, so compare the means: frame 4.57 -> 4.32 ms (-0.25 ms) and world raster 0.82 -> 0.58 ms with DLSS 67 %, frame -0.27 ms natively. A fourth lean run (4.99 ms, p99 7.8 ms, p50 4.50 ms) had a hitch and was repeated; it is left out.
- Image check: `rrtest.py diff` of captures lean vs off with two captures of the off build as noise reference, C&C_Field and C&C_Complex. Static views are identical (0 difference); the rest differ on swaying trees and grass only, with mean error and changed pixels at or below the noise. Single views exceed the noise reference's max difference by 1-4/255, and which views do changes with the reference capture used (off_a or off_b), so that is run-to-run noise.
- By eye: the sky with its clouds is identical. Crystals, tiberium ground and the waterfalls are not in the capture views close enough to judge; those draws keep the full module by construction (they set `fall[0].x`, so the lean key bit is never set for them).

## Grass pass in grass-heavy views (2026-12-25)

What does the grass pass (`vk_grass.cpp`, on by default at 30 tufts/m² up to 110 m) cost where there is a lot of it, and does it depend on the render resolution? The feature sweep above measured only the Field spawn (15 506 tufts, 0.07 ms). Cross build of main 2026-12-25 (commit 237ddce), own `openw3d.ini`, Reflex off, `OPENW3D_GRASS_LOG=1` (its line every 20 frames gives tufts and triangles drawn and the GPU time of the grass pass). Views: `rrtest.py capture` with `--capture-views` (eye 1.7 m above the two densest grass cells that the planting log reports, looking across the meadows in several directions) and `--capture-preroll 240`, so each view logs the timer 12 times; the table has the highest value per view. Time is frozen in a capture, so these are static views. Three settings: user (`--upscaler dlss --render-scale 0.67`, 2293x960), native (`--upscaler none --render-scale 1`, 3440x1440) and a 1080-line proxy (`--upscaler none --render-scale 0.75`, 2580x1080). Run names `td-0987a1_cap_<user|native|r1080>`, `td-0987a1_user_spawn`, `td-0987a1_islands` under `build/rrtest/`.

Views file (C&C_Field, `name eye target`):

```
meadowA_e   21 15 33.3   51 15 30.3
meadowA_se  21 15 33.3   42 -6 30.3
meadowA_s   21 15 33.3   21 -15 30.3
meadowA_w   21 15 33.3   -9 15 30.3
meadowB_e   -9 -159 21.9   21 -159 18.9
meadowB_w   -9 -159 21.9   -39 -159 18.9
meadowB_n   -9 -159 21.9   -9 -129 18.9
meadowB_s   -9 -159 21.9   -9 -189 18.9
```

| View | Tufts drawn | Triangles drawn | Grass GPU user (2293x960) | native (3440x1440) | 2580x1080 |
|---|---:|---:|---:|---:|---:|
| Spawn (bench, 45 s) | 15 506 | 186 640 | 0.07 ms | 0.06 ms | 0.06 ms |
| meadowA_e | 47 577 | 1 696 584 | 0.25 ms | 0.22 ms | 0.22 ms |
| meadowA_se | 45 959 | 1 656 808 | 0.25 ms | 0.22 ms | 0.22 ms |
| meadowA_s | 19 832 | 991 696 | 0.23 ms | 0.20 ms | 0.20 ms |
| meadowA_w | 13 734 | 680 272 | 0.13 ms | 0.12 ms | 0.12 ms |
| meadowB_e | 34 778 | 1 276 256 | 0.25 ms | 0.22 ms | 0.20 ms |
| meadowB_w | 30 907 | 1 060 568 | 0.21 ms | 0.19 ms | 0.17 ms |
| meadowB_n | 31 016 | 1 077 808 | 0.18 ms | 0.17 ms | 0.16 ms |
| meadowB_s | 34 054 | 1 321 040 | 0.24 ms | 0.22 ms | 0.20 ms |

Planting (`Grass_Plant`, CPU, once per grassy surface on the frame it is first drawn): C&C_Field 9 areas, 366 885 tufts, 20.7 ms in total (the two large mossrock patches 7.5 and 10.0 ms); C&C_Islands 2 areas, 229 186 tufts, 13.9 ms (12.3 + 1.6 ms). On both maps every area is planted before the first timer line, i.e. within the first 20 frames of the level, and nothing is planted later in the run.

Findings:
- The grass pass costs at most 0.25 ms at the user's settings even looking across the densest meadow on Field (47 577 tufts, 1.7 M triangles), under the 0.5 ms threshold of the screen-size LOD idea. So the LOD was not built (close rule of the issue).
- The cost does not depend on the render resolution: the same views cost 0.22 ms at 3440x1440, 0.20-0.22 ms at 2580x1080 and 0.25 ms at 2293x960. It follows the triangle count (about 0.15 ms per million triangles), so the pass is bound by vertex and setup work, not by pixels. A level of detail by projected blade size would therefore save little on this GPU: at the user's settings it can at most remove part of 0.25 ms in the worst view and nothing at the spawn.
- Planting is a one-off CPU cost at level start (about 21 ms on Field, 14 ms on Islands), possibly in a single frame; it is not a hitch during play on these maps. Moving it into the level load (td follow-up) would hide that first-frame stall.
- Proxy limits: only this RTX 5060 Ti measured. GPUs with weaker geometry throughput (iGPUs, older AMD/Intel) may pay more per triangle; that is where a triangle-count LOD (by distance or a density option) would help, not resolution scaling. Occlusion culling was not looked at: the meadow views have few buildings in front of the grass.

Follow-up, planting spread over frames (2026-12-26): a per-frame log (`OPENW3D_GRASS_LOG=1`, cross build, `rrtest.py bench --seconds 20` on C&C_Field, runs `td-a12e5e_before` and `td-a12e5e_after3`) showed that all seven areas planted in that run were planted in one frame (frame 49, 21.5 ms of CPU time). Planting at level load is not possible as such: the surfaces are found from the draws of the world camera, which exist only once the level is drawn. So `Grass_Plant` now goes in steps within a planting budget of 3 ms per frame (`vk_grass_budget.h`, `OPENW3D_GRASS_PLANT_MS`, 0 = all at once as before); a surface carries on where it stopped in the next frame and is drawn once complete, and the random sequence carries over, so the tufts are the same (same counts per area in both runs). Result: at most 3.23 ms of planting per frame in frames 49 to 54, all grass shown from frame 54 (six frames after the first, about 50 ms), frame times of the run unchanged (8.05 vs 8.08 ms average).

Follow-up, render capture stills (2026-12-26): the capture harness captures a view three frames after the camera jumped there, sooner than a spread planting of the surfaces that came into view completes (Islands, `islands_shore_water`: new surfaces planted over frames 204 to 212, no grass on the slope in front of the wall, mean err 3.55 against `td-6b402e_vu12_rt`). Waiting longer (a repeated preroll) was tried and dropped: noise and upscaler jitter follow the frame number, so every later view changed (mean err 3 to 5). So still captures plant at once (`RhiDevice::SetSpreadWorkAtOnce`, `Grass_Plant_Budget`), while `--capture-play` keeps the budget, since it measures frame times; an explicit `OPENW3D_GRASS_PLANT_MS` wins in both. Result: the Islands set (`--upscaler dlss --render-scale 0.67 --visual-defaults`, run `td-b206bc_after2`) is bit-identical to `td-6b402e_vu12_rt` on all ten views. Captures: `~/renegade-captures/td-b206bc/`.

## RT surface pass: trace only around the drawn surface (2026-12-25)

The `surface` pass (`rt_surface.comp`, one ray from the eye per pixel for all ray traced passes) cost 1.15 ms native with only surface detail (bump maps, relighting off) and emissive lights needing it. Cross build of main 4fab93c with DLSS via `rrtest.py bench --seconds 45`, own INI, Reflex off, C&C_Field spawn. Run names `td-e05a79_*` under `build/rrtest/`.

Breakdown at 3440x1440 with temporary shader variants (not committed):

| Variant | `surface` |
|---|---:|
| Old (ray from the eye to 5 % past the depth) | 1.15 ms |
| No ray at all (depth, grass, store only) | 0.23 ms |
| Ray forced opaque (no alpha tests) | 1.08 ms, same as with them |
| Ray starts at the depth minus the tolerance | 1.08 ms |
| Ray within depth ± tolerance (committed) | 1.00 / 0.99 ms |

So about 0.9 ms is the ray query itself and alpha tests of foliage cost nothing here; skipping the way from the eye and stopping at the tolerance (the only hits `rt_surface.comp` takes) saves 0.15 ms. The remaining 0.77 ms of traversal over a window of 4 % of the distance suggested the cost is in the TLAS (many overlapping level instances) rather than in ray length; measured in the next section: it is mostly not.

| Run | Frame | p99 | `surface` |
|---|---:|---:|---:|
| Native, old | 5.87 ms | 6.8 ms | 1.15 ms |
| Native, new | 5.67 / 5.52 ms | 6.3 / 6.5 ms | 1.00 / 0.99 ms |
| DLSS 67 % (2293x960), old | 4.49 / 4.22 ms | 5.0 / 4.4 ms | 0.54 / 0.52 ms |
| DLSS 67 %, new | 4.46 / 4.16 ms | 4.9 / 4.3 ms | 0.53 / 0.45 ms |

- The first DLSS pair ran with the new build in a slower state of every pass (`scene` 0.27, `lights` 0.55 ms against 0.22 / 0.50), so the second pair (old and new back to back) is the one to read: -0.07 ms. Frame times drift between runs; compare the pass.
- Image check (`rrtest.py diff --noise`, two captures of the old build as reference): within noise except two static spawn views. `spawn_w` changes on the floor at the bottom right next to the held weapon (max 23/255, mean 0.005): an object of the scene in front of the floor that the picture does not show (the player's body or the weapon's scene copy) used to stop the ray before the depth, so the floor there had no surface and no surface detail; now it has. `spawn_n` has single scattered pixels (max 20/255, mean 0.001).

## RT surface pass: where the ray's cost goes (2026-12-27)

Question: is the rest of the `surface` ray (about 0.9 ms native at 3440x1440 after the depth-window trim above) TLAS traversal over many overlapping level instances, so that merging static level meshes into fewer instances would pay? Cross build of main 7a42bf4, `rrtest.py bench --seconds 30`, C&C_Field spawn, native, own INI with `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off` (only lights and relight detail need the surface). Variants of the ray query in `rt_surface.comp` through a temporary specialization constant (not committed). Run names `td-f38b0c_*` under `build/rrtest/`.

The scene at the spawn (`OPENW3D_RT_DUMP_FRAME=1500`, world boxes from the dumped BLAS bounds and transforms): 152 instances with 4835 triangles in all. 47 static level instances (mask 1, 1135 triangles, identity transforms) with huge sparse boxes (19 triangles over 226 x 144 x 27 m, 23 over 214 x 111 x 27 m, ...), 96 dynamically lit objects (mask 2, 2016 triangles, all boxes under 7 m: props, fences, units), 3 shadow-only (the player's body) and 6 view model instances. At each box's centre 6 boxes overlap (median, at most 10).

| Variant of the query | `surface` |
|---|---:|
| Committed (closest hit within depth ± tolerance, alpha tests) | 1.00 / 1.00 ms |
| No ray at all | 0.09 ms |
| Ray mask 0x80 (no instance has it: the TLAS is walked, every instance culled) | 0.32 ms |
| Ray mask 1 (static level only) | 0.62 / 0.62 ms |
| `RT_SEEN` without the view model (mask 8) | 0.97 ms |
| `RT_SEEN` without dynamically lit objects (mask 2) | 0.65 ms |
| Segment of ± 1 mm around the depth instead of ± tolerance | 0.90 ms |
| Opaque flag, single `rayQueryProceedEXT`, no alpha code in the shader | 1.00 ms |
| Opaque plus `TerminateOnFirstHit` | 0.81 ms |
| Committed plus `TerminateOnFirstHit` | 0.81 ms |

Findings:
- The TLAS walk itself costs about 0.23 ms (mask 0x80 against no ray). The other 0.68 ms is descending into the instances a ray does reach and finding its hit there. About 5 G rays/s for the whole query, a plausible rate for this GPU (RTX 5060 Ti), so the ray is not doing anything unusual.
- Ray length does not matter any more (± 1 mm: -0.10 ms), and neither do alpha tests or the shader's register use (opaque variant without the alpha code: same 1.00 ms).
- The masks split the cost by what the pixels show, not by how much the instances overlap: leaving out the small dynamically lit objects saves 0.35 ms because those pixels then miss (no BLAS descent, no material read), not because their boxes overlap much (all under 7 m).
- Overlap within the window does cost something: `TerminateOnFirstHit` saves 0.19 ms, the upper bound for searching further candidates after the first hit. Merging the 47 static level instances into one BLAS would take back only part of that (the dynamic objects stay separate instances), estimated under 0.1 ms native and half that at DLSS 67 %. Not done.
- `TerminateOnFirstHit` is not usable as is: capture diff against the committed query (`rrtest.py diff --noise`, two captures of the committed query as reference) shows the wrong surface on up to 0.52 % of the pixels (`spawn_e`, max 232/255; `spawn_n` and `spawn_s` similar, overviews 0.02 %), where the window holds two surfaces and the first hit found is not the drawn one.
- So the TLAS is not where a large saving is. The only route to most of the 0.9 ms is to not trace at all: a visibility buffer from the raster (instance and primitive IDs per pixel) would leave about the 0.09 ms of the no-ray variant, but touches every FFP draw (follow-up td issue).

## RT surface pass: visibility buffer evaluation (2026-12-27)

Question: does the gain of dropping the `surface` ray (0.90 -> 0.09 ms native above) survive at DLSS render scale, where it matters for most players, before a visibility buffer is designed? Cross build of main 4df8724 with DLSS, `rrtest.py bench --seconds 30`, C&C_Field spawn, user settings (own INI), `--upscaler dlss --render-scale 0.67` (2293x960). The no-ray variant stores "nothing found" right before the ray query in `rt_surface.comp` (temporary, not committed). Runs `td-52ba3b_dlss_{ray,noray}{,2}` under `build/rrtest/`.

| Run | `surface` | frame avg |
|---|---:|---:|
| Committed ray | 0.45 / 0.45 ms | 6.99 / 7.05 ms |
| No ray | 0.04 / 0.04 ms | 5.03 / 5.08 ms |

Findings:
- The ray costs 0.41 ms at DLSS 67 %, 0.81 ms native: it scales with the pixel count (0.44 of the native pixels), so the saving halves but stays the largest single item of the pass. The frame drop of the no-ray run (2 ms) is not the saving: without surfaces the shadow, relight and indirect passes find nothing to do.
- A visibility buffer would add a raster attachment and a per-pixel triangle test; estimated net about 0.25-0.3 ms at DLSS 67 % (about 4 % of this 7.0 ms frame), about 0.6 ms native, less where grass pixels keep their downward ray. Design and estimate: `docs/specs/rt-visibility-buffer.md`. Not built here: it touches every pipeline in the world rendering scope and the pipeline manifest; follow-up issue.

## Frame ring and staging buffer use (2026-12-25)

Question: does any frame hit the mid-frame flush that `Allocate_Ring` (`vk_draw.cpp`) and `Allocate_Staging` (`vk_device.cpp`) do when the 64 MB per-frame ring or the 64 MB staging buffer is full? `Flush_And_Wait` submits the frame and waits on its fence, so the GPU drains and the CPU stalls; it would show up as a p99 spike. The `perf:` line now carries the peak use of both buffers and the number of such flushes per 300 frames (see "Reading the results"); `rrtest.py bench` reports the maximum peak and the summed flushes over all in-game lines.

Cross build (DLSS 67 %, user settings), `rrtest.py bench`, 60 s at the spawn. Runs `td-34256d_<map>` under `build/rrtest/`.

| Map | Frame avg / p99 | Ring peak | Ring flushes | Staging peak, first line (start, menu, load) | Staging peak, play | Staging flushes |
|---|---:|---:|---:|---:|---:|---:|
| C&C_Field | 4.20 / 4.30 ms | 1.0 MB | 0 | 29.5 MB | 5.3 MB (second line), else 0.1-0.5 MB | 0 |
| C&C_Islands | 4.30 / 4.40 ms | 0.4 MB | 0 | 7.8 MB | 5.3 MB (third line), else 0.1 MB | 0 |
| C&C_City | 4.20 / 4.30 ms | 0.3 MB | 0 | 7.8 MB | 0.1 MB | 0 |

Findings:
- No mid-frame flush happens anywhere, from the program start through the level load to the end of play, on all three maps. The ring peaks at 1.0 MB, 1.6 % of `RING_SIZE`; the staging buffer at 29.5 MB (46 %) in the window that holds the Field level start, and at 0.1 MB per frame in steady play. That meets the close rule (no flush, ring below 50 %), so neither buffer was resized.
- The ring is far larger than needed: a frame at the spawn copies under 1 MB of vertices, indices and constants. Shrinking it would save host-visible memory (2 x 64 MB) but not time; not done.
- The counters stay in: one compare per ring or staging allocation, an increment only on a flush. They are logged only with `OPENW3D_PERF_LOG`.
- Limits: spawn views only, no fight, no large vehicle battle or many particles in view (the harness cannot produce one). The staging headroom at level start on a map with more or larger textures (HD textures on) is the one place to watch; a flush there would happen during load, where it is acceptable.

## Volumetric fog per quality level (2026-12-25)

Volumetric fog cost 2.15 ms in the feature sweep above (quality 3 at user settings), the largest single feature. Cross build of main ab028f8 with DLSS, `rrtest.py bench --seconds 45`, own INI plus `--volumetric-fog on`, quality via `OPENW3D_VOLUMETRIC_QUALITY`, Reflex off, C&C_Field spawn. The profile now has a step `fog march` (the half-resolution march, `OPENW3D_RT_PROFILE=2`); `fog` is then the full-resolution upsample and copy only. Run names `td-b073bd_*` under `build/rrtest/`.

| Run (DLSS 67 %, 2293x960) | Frame | Cost | `fog march` | `fog` | `weather` | world raster |
|---|---:|---:|---:|---:|---:|---:|
| Fog off | 4.15 ms | | | | | 0.55 ms |
| Quality 1 (8 steps, 2 stretches) | 5.37 ms | 1.22 ms | 0.45 ms | 0.20 ms | 0.15 ms | 0.94 ms |
| Quality 2 (12 steps, 3 stretches, default) | 5.55 ms | 1.40 ms | 0.65 ms | 0.20 ms | 0.11 ms | 0.94 ms |
| Quality 3 old (12 steps, 12 stretches) | 6.37 / 6.34 ms | 2.20 ms | 1.43 ms | 0.19 ms | 0.10 ms | 0.94 ms |
| Quality 3 with 4 stretches | 5.67 ms | | 0.69 ms | 0.20 ms | | |
| Quality 3 new (6 stretches) | 5.74 / 5.75 ms | 1.60 ms | 0.79 ms | 0.20 ms | 0.11 ms | 0.94 ms |

Native 3440x1440 (`--upscaler none --render-scale 1`): fog off 5.45 ms; quality 3 old 10.34 ms (`fog march` 3.15, `fog` 0.43 ms); new 8.86 ms (`fog march` 1.77, `fog` 0.47 ms).

Where the quality 3 march goes (temporary shader variants, not committed, DLSS 67 %): without the sun shadow ray 0.67 ms, without the lamp shadow ray 0.92 ms, without the light grid loop (no lamp picked at all) 0.92 ms. So the sun rays were about 0.76 ms, the lamp rays 0.51 ms, and looping over the cell's lights per sample costs nothing measurable here; the scout's candidates "cap lights per cell" and "lamp once per stretch" (already so) have nothing to gain. The cost is the number of stretches (each one sun and one lamp ray). It is not linear: 12 -> 6 stretches saves 0.64 ms, 6 -> 4 another 0.10, 4 -> 3 (quality 2) 0.04 (why 12 cost that much more is not measured). Fewer stretches lose little light: below 12 the stretches are of equal length in distance, while 12 gave every sample its own ray, and the quadratic spacing crowds the first samples into a few centimetres in front of the eye, where they scatter almost nothing.

Change: quality 3 uses 6 stretches (twice medium instead of four times), `vk_volumetric_quality.h`. -0.6 ms per frame with DLSS (fog cost 2.20 -> 1.60 ms), -1.5 ms native. Quality 1 and 2 are unchanged.

- Image check (`rrtest.py diff --noise`, DLSS 67 %, two captures of 12 stretches as the noise reference): at most 0.006 % of the pixels above 8/255, mean error at most 0.07, max 44/255 (noise max 48/255). Outside the noise of a static capture (which is nearly zero away from foliage), but the fog itself changes the overview views by a mean error of 14-17 against fog off, so the difference is about 0.5 % of the effect: a different noise pattern of the shared shadow rays, averaged by DLSS and the 3 x 3 upsample.
- What remains with fog on, at quality 3 new and DLSS: march 0.79, upsample 0.20, clouds (`weather`) 0.11 ms, and the world raster grows by 0.39 ms (0.94 ms native) for every quality level, so it is not the march (td follow-ups for the raster growth and the upsample). The raster growth was the clouds, see "Volumetric fog and the world raster" below.
- Not tried: a lower-resolution froxel march with temporal reprojection. At 0.79 ms the march is no longer the larger part of the fog's cost at user settings.

## Volumetric fog and the world raster (2026-12-26)

The 0.39 ms (DLSS) / 0.94 ms (native) that the world raster grew with `--volumetric-fog on` in the runs above was the sky's cloud layer, not the fog. In the build measured there (`ab028f8`) the clouds were switched on by the fog (`CloudsOn = VolumetricOn` in `vk_weather.cpp`), and they are drawn in the world raster by the sky shader (nine steps through the cloud layer per sky pixel). Since `f7af3774` (VU-03) the clouds have their own option (`--clouds`, on by default), and nothing in the world phase depends on the fog switch any more: `VolumetricOn` is read only by the fog pass, the RT scene decision and the haze skip.

Cross build of main `7ae3b2d`, `rrtest.py bench --seconds 30`, own INI, `--upscaler dlss --render-scale 0.67` (2293x960), `OPENW3D_RT_PROFILE=2`, C&C_Field spawn. Run names `td-9e3bb3_*` under `build/rrtest/`.

| Run | Frame | `fog march` | `fog` + `fog resolve` | `weather` | world raster |
|---|---:|---:|---:|---:|---:|
| Fog off, clouds on | 6.74 ms | | | 0.09 ms | 1.08 ms |
| Fog on (quality 2), clouds on | 8.01 ms | 1.03 ms | 0.27 ms | 0.10 ms | 1.08 ms |
| Fog off, clouds off | 6.26 ms | | | | 0.71 ms |

- The fog no longer changes the world raster (1.08 ms both ways). Clouds off takes it from 1.08 to 0.71 ms (-0.37 ms), the same amount the fog used to add, and matching the VU-03 row of the visual upgrade table (world raster 0.72 vs 0.33 ms on Field).
- Nothing removed: the cloud cost is the Clouds option's own, already measured and tuned with VU-03 (twelve steps dropped to nine). Frame times of this day are about 2.5 ms higher than in the runs above at the same settings; compare only within this table.

## Volumetric fog upsample (2026-12-26)

The full-resolution upsample (`fog` in the profile, after `fog march` and `fog resolve`) rebuilt a world position (inverse view-projection, divide, square root) for each of its 9 half-resolution taps plus the pixel, then wrote to RtOutput and copied that over the world image. Change (`rt_volumetric.comp` apply_fog, `vk_volumetric_quality.h` Fog_Tap_Distance): a tap's view distance is its view depth (one dot product) times the pixel's own distance per unit view depth, and where the world image is a storage image (Rt_In_Place) the pass writes into it directly, no copy. Cross build of `86cb354` (old) and the change (new), `rrtest.py bench --seconds 45`, own INI plus `--volumetric-fog on` (quality 2), Reflex off, C&C_Field spawn. Run names `td-06d88d_*` under `build/rrtest/`.

| Run | Frame old | Frame new | `fog` old | `fog` new |
|---|---:|---:|---:|---:|
| DLSS 67 % (2293x960) | 8.06 ms | 7.95 ms | 0.20 ms | 0.10 ms |
| Native 3440x1440 | 17.60 ms | 17.34 ms | 0.47 ms | 0.25 ms |

- `fog march` and `fog resolve` are unchanged (1.03 / 0.06 ms DLSS, 2.22 / 0.17 ms native). The frame time gain matches the pass (-0.11 / -0.25 ms).
- Image check (`rrtest.py diff --noise`, two captures of the old build as the noise reference, which are identical to each other): native at most 2/255 and a mean error of at most 0.012, from the approximated tap distance (the ray length changes by well under 0.2 % over 2 pixels, against a 5 % weight tolerance). DLSS 67 %: at most 0.006 % of the pixels above 8/255, max 36/255, mean error at most 0.024, as faint speckle spread over the terrain; the same 1-2/255 input difference amplified by DLSS, as seen with other passes above.
- Not done: storing the taps' distances in the march (the history already holds view depths, the plain march does not); with the taps now one dot product each, the 9 depth fetches are what is left.

## Volumetric fog lamp halos and history (2026-12-26)

Light medium (lamp halos) plus the temporal resolve of the half-resolution fog (`docs/RHI_DESIGN.md`, "Volumetric fog: lamp halos and temporal accumulation"). Cross build, `rrtest.py bench` (60 s, C&C_Field), `--upscaler dlss --render-scale 0.67 --visual-defaults --volumetric-fog on` (quality 2), `OPENW3D_RT_PROFILE=1`. "Without" is the same build with `OPENW3D_VOLUMETRIC_TEMPORAL=0 OPENW3D_VOLUMETRIC_LAMP_HALO=0 OPENW3D_VOLUMETRIC_SHAFT_BOOST=1` (the shader of the parent commit).

| Run (DLSS 67 %, 2293x960) | Frame avg | p99 | `fog` |
|---|---:|---:|---:|
| Without halos and history | 5.77 ms | 5.90 ms | 0.76 ms |
| With, first version (flat halo sphere over the lamp's range) | 5.90 ms | 6.00 ms | 0.88 ms |
| With (default of the option: halo fading from the lamp to min(range, 8 m)) | 6.00 ms | 6.20 ms | 0.97 ms |

+0.21 ms of fog; the fall-off looks at every lamp of the light-grid cell per sample where the flat sphere stopped at the first one. Option, default off: not counted in the visual upgrade budget. Results: `~/renegade-captures/td-e3b8a4/bench_*`, `rework/bench_rework`.

## Feature cost sweep part 2: trees, smoke, fire, water, dynamic lights (2026-12-25)

The first sweep (above) found no tree, fire, smoke, water or fight at the Field and Islands spawns. This one benches a scene that has them all. Cross build of main 2026-12-25 (commit 9f28f40 plus the bench options below), `rrtest.py bench --seconds 45`, own `openw3d.ini` (as in the first sweep: water off, grass and trees on, draw distance 150), Reflex off, user settings (`--upscaler dlss --render-scale 0.67`, 2293x960) and native (`--upscaler none --render-scale 1`, 3440x1440).

Scene, C&C_Islands: the camera fixed above the south beach looking north over the sea and the islands (`--capture-views` file with `beach_n 20 -185 25 20 -60 -2`; new: a play run now keeps the camera at the first view of that file), 12 palms in view (the most of six candidate views on Islands; the map has 20), 20 477 grass tufts, sea water everywhere. On the beach at (20, -125): four burning-wreck fire emitters (`OPENW3D_CAPTURE_EMITTER=e_dsp_firebig`, `OPENW3D_CAPTURE_EMITTER_COUNT=4`) and a harmless explosion every 1/3 s (`OPENW3D_CAPTURE_BLASTS="30 10 Ground Explosion 01 - Harmless,Ground Explosion 02 - Harmless,Ground Explosion 03 - Harmless,Explosion_Shell_Harmless"`, new: during a play run the list repeats and the steps are 1/30 s of wall time, so every run sees the same 133 blasts whatever its frame rate), with `OPENW3D_CAPTURE_EFFECTS=Explosion_Shell_Harmless OPENW3D_CAPTURE_EFFECTS_AT="20 -125"`. That gives about 280 volumetric smoke particles and 1 dynamic light at a time (at most 2; new log `OPENW3D_RT_LIGHTS_LOG=1`: mean and highest number of dynamic lights and glowing surfaces per 60 frames). No glowing surface is in view, so the `lights` pass here is the dynamic lights only. Run names `td-62bd17_<user|native>_<feature>` under `build/rrtest/`.

Each setting starts and ends with a reference run. The user-settings refs drifted by 0.23 ms (5.42 / 5.65 ms; those runs are mostly CPU-bound, fence wait 0.1-0.3 ms), so deltas below about 0.25 ms are noise there; native refs 7.00 / 7.09 ms. Deltas are against the mean of both refs; positive = the feature costs that much.

| Feature | Switch | User: frame | User: delta | Native: frame | Native: delta | Pass that changes |
|---|---|---:|---:|---:|---:|---|
| Reference `ref1` / `ref2` | | 5.42 / 5.65 ms | | 7.00 / 7.09 ms | | `smoke+fire` 1.69 / 1.75 ms, 3.63 / 3.70 native |
| Trees off | `OPENW3D_TREES=0` | 5.44 ms | 0.10 ms (noise) | 6.99 ms | 0.05 ms | tree timer 0.02 ms (0.03 native), 12 trees, 10 935 triangles |
| Grass off | `--grass off` | 5.52 ms | 0.02 ms | 7.02 ms | 0.02 ms | grass timer 0.08-0.09 ms |
| Volumetric smoke off | `--volumetric-smoke off` | 6.14 ms | **-0.60 ms** | 5.13 ms | **1.91 ms (27 %)** | `smoke+fire` 1.69 -> 0.62 (3.63 -> 1.24 native) |
| Fire volumes off | `OPENW3D_FIRE=0` | 5.81 ms | -0.27 ms | 6.01 ms | **1.03 ms (15 %)** | `smoke+fire` 1.69 -> 1.34 (3.63 -> 2.77 native) |
| Dynamic lights off | `--dynamic-lights off` | 5.60 ms | -0.06 ms | 6.95 ms | 0.09 ms | `lights` 0.07 -> 0 (0.13 -> 0 native) |
| Draw distance 150 -> 100 % | `--draw-distance 100` | | | 6.98 ms | 0.06 ms | the same 12 trees |
| Water on (off in the INI) | `--water on` | 5.87 ms | **0.33 ms (6 %)** | 7.54 ms | **0.50 ms (7 %)** | `water+reflections` 0.28 ms (0.56 native) |

A heavier fight, native only, 30 s runs (`td-62bd17_fight_*`): no fire emitters, a real explosion every 1/15 s (`OPENW3D_CAPTURE_BLASTS="30 2 Explosion_Tank_01,Explosion_Shell_Heavy,Explosion_Rocket_Light,Explosion_Grenade_01,Explosion_Barrel_Fuel,Ground Explosion 01,Explosion_Shell_Artillery,Explosion_Rocket_SAM"`). That gives 8.4 dynamic lights on average (at most 11) and about 890 smoke particles (at most 948, the cap is 1024).

| Fight, native | Frame | p99 | `smoke+fire` | `lights` | Smoke particles |
|---|---:|---:|---:|---:|---:|
| Reference | 11.37 ms | 18.9 ms | 8.71 ms | 0.24 ms | 893 |
| Dynamic lights off | 11.07 ms | 18.6 ms | 8.60 ms | 0 | 889 |
| Volumetric smoke off | 9.38 ms | 10.7 ms | 1.82 ms | 0.28 ms | 325 (fire only) |
| Fire volumes off | 9.22 ms | 21.2 ms | 5.95 ms | 0.21 ms | 574 |
| Reference, user settings (DLSS 67 %) | 7.91 ms | 19.7 ms | 3.98 ms | 0.11 ms | 894 |

Findings:
- Trees are cheap: 12 palms cost 0.02 ms with DLSS and 0.03 ms natively (tree timer), the off run is within noise. On mission M03, loaded as a practice map, 25 palms in a capture view cost 0.03 ms (2293x960). Draw distance 100 instead of 150 draws the same trees here. Far below the 0.5 ms the scout set for a distance LOD or instancing follow-up, so none was filed. Islands is the most wooded MP map (20 palms in all; Hourglass has 8 palms, Under a few snowy pines, and no other MP map references a tree model).
- Dynamic lights are cheap too: the `lights` pass costs 0.07 ms with DLSS and 0.13 ms natively for about 1 light, and 0.24 ms natively for 8 lights (at most 11) in the heavy fight. That is far below the 1 ms at which the scout wanted per-tile light lists, so none was filed. The frame deltas (0.09 / 0.30 ms natively) are about the pass time.
- Volumetric smoke and fire are the expensive part of a fight. With four burning wrecks and light explosions the `smoke+fire` pass costs 1.7 ms with DLSS and 3.6 ms natively (about 280 particles); in the heavy fight 4.0 ms with DLSS and 8.7 ms natively (about 890 particles; p99 19 ms). Smoke is most of it (off: 3.6 -> 1.2 ms natively), fire volumes about a quarter (3.6 -> 2.8 ms). The smoke study above stopped at about 280 particles; a real fight goes three times past that. Follow-up td issue for the smoke and fire pass at fight particle counts.
- At user settings switching smoke off makes the frame slower, not faster (5.54 -> 6.14 ms): with the option off the particles are drawn as ordinary alpha-blended sprites again (`WantsVolumeParticles`), and those runs were CPU-bound (fence wait 0). The GPU pass time still drops by 1.07 ms. Fire off behaves alike at user settings (-0.27 ms, within the drift). So at the user's settings the volumetric path is no loss even where its pass is expensive; on a GPU-bound setup (native) it costs 1.9 ms here.
- Grass with 20 477 tufts in view: 0.08-0.09 ms, the off run within noise, in line with "Grass pass in grass-heavy views".
- Water, off for this player, costs 0.33 ms with DLSS and 0.50 ms natively where the sea fills half of the view (`water+reflections` 0.28 / 0.56 ms).
- Limits: one GPU (this machine), one view. Islands has no glowing surface in this view, so emissive lights were not part of this sweep (measured in the first one).

## Smoke and fire pass at fight particle counts (2026-12-25)

The heavy fight of "Feature cost sweep part 2" (C&C_Islands beach view, a real explosion every 1/15 s, about 890 smoke particles) cost 8.7 ms in `smoke+fire` natively. Same scene and options as there (`td-62bd17_fight_*`), cross build of main e2cf6e6, `rrtest.py bench --seconds 30`, native 3440x1440 unless noted. The profile now has two steps inside the pass (`OPENW3D_RT_PROFILE=2`, `vk_smoke.cpp`): `smoke prepass` (lighting each particle) and `smoke march` (the per-pixel pass: tile list, intersection, march); `smoke+fire` is then the copy and the sparks only. Median 887-896 particles in every run. Run names `td-37f0c6_*` under `build/rrtest/`.

Where the time goes (old shader):

| Run | `smoke march` | `smoke prepass` | rest of `smoke+fire` | Frame |
|---|---:|---:|---:|---:|
| Reference (3 runs) | 7.92 / 8.00 / 8.09 ms | 0.38 ms | 0.18 ms | 11.0-11.2 ms |
| `OPENW3D_SMOKE_STEPS=8` (32 by default) | 3.91 ms | 0.37 ms | 0.18 ms | 7.75 ms |
| `OPENW3D_FIRE_HALF=1` (the half resolution march of close fire, forced) | 5.43 ms | 0.34 ms | 0.18 ms | 9.01 ms |

- The prepass (sun shadow rays, the O(n^2) plume self-shadowing and fire glow loops) is 0.4 ms at 900 particles: not the problem.
- From 32 and 8 steps: about 2.6 ms does not depend on the step count (tile list, per-pixel intersection and hit list), about 5.3 ms is the 32 samples.
- The half resolution march saves only 2.5 ms: its full resolution pass (mode 2) builds the whole hit list again for every pixel before it upsamples.
- Tried and dropped: skipping, per sample, the particles whose sphere (widened by the self-shadow step) cannot hold the sample. Exact, but it needed two more per-hit arrays and cost +1.6 ms (9.67 / 9.60 against 8.00 / 8.09 ms, alternating runs). So the per-hit arrays themselves are expensive: they are indexed at run time and live in local memory. With 8 hit slots instead of 16 (not kept, it changes the image where more than 8 particles overlap) the march took 4.18 ms.

Change (`rt_smoke.comp`): the hit list keeps two arrays instead of four. The particle index and the fire flag go into the low 11 bits of the entry distance's float bits (one uint that still sorts by distance); the distance loses at most 2^-12 of itself, rounded down, so an interval only starts a little earlier.

| Run | `smoke march` | Frame | p99 |
|---|---:|---:|---:|
| Native, old (3 runs) | 7.92 / 8.00 / 8.09 ms | 11.24 / 11.01 / 11.07 ms | 16-19 ms |
| Native, fire flag packed into the index (3 arrays, intermediate) | 7.16 ms | 10.36 ms | 13.6 ms |
| Native, new (2 arrays) | 6.58 / 6.38 ms | 9.86 / 9.70 ms | 12.9 / 13.1 ms |
| DLSS 67 % (2293x960), old | 3.42 ms | 7.49 ms | 9.2 ms |
| DLSS 67 %, new | 2.83 ms | 6.97 ms | 8.1 ms |

- -1.6 ms per frame natively (march -19 %), -0.6 ms with DLSS at fight particle counts.
- Image check (`rrtest.py diff`, Field, 25 wreck plumes as in "Volumetric smoke against particle count", native): this scene does not repeat exactly between runs. Two captures of the new build differ by a mean error of up to 10 in the spawn views (old vs old happened to match). Where two runs do agree, old and new are the same: `spawn_w` identical (0 pixels differ), `spawn_s` mean error 0.009, overview views like the new-vs-new pair.
- Not done (td follow-ups): a full resolution pass for the half resolution march that does not rebuild the hit list (done, next section); fewer hit slots or a cheaper hit list (only 16 slots in the hot loop cost about 2.4 ms at this count against 8; a cheaper list is done, see "Hit list: one array").
- Proxy limits: one GPU (RTX 5060 Ti). How much local memory costs depends on the GPU's cache; AMD and Intel not measured.

### Half resolution march: full resolution pass without the hit list (2026-12-25)

The full resolution pass of the half resolution march (mode 2 in `rt_smoke.comp`) built the whole sorted hit list for every pixel, though it only needs to know whether the ray meets any particle (else the scene stays as it is) and the heat haze. It now has its own loop over the chunk: haze plus a plain sphere test that stops testing after the first hit, no per-hit arrays. The result is the same by construction (the old pass also only asked `hits == 0`). The march of mode 0 keeps its loop as it was: the first try, an extra `mode == 2` test inside that loop, made it about 0.1 ms slower (6.40 / 6.42 ms against 6.29-6.38 ms in runs without a hitch, alternating).

Same fight scene as above (C&C_Islands beach view, `td-62bd17_fight_*` options), cross build of main c93be4e, `rrtest.py bench --seconds 30`, native 3440x1440, 894-898 particles (median) in every run. "Old" is the same build with main's `rt_smoke.comp`. Run names `td-0af616_*` under `build/rrtest/`.

| Run | `smoke march` | Frame | p99 |
|---|---:|---:|---:|
| `OPENW3D_FIRE_HALF=1`, old (3 runs) | 4.20 / 4.20 / 4.07 ms | 7.82 / 7.81 / 7.72 ms | 15.6-16.1 ms (10.2 in the third) |
| `OPENW3D_FIRE_HALF=1`, new (2 runs) | 3.64 / 3.70 ms | 7.39 / 7.39 ms | 8.7-9.5 ms |
| Full resolution (default), old (6 runs) | 6.29-6.38 ms, 6.75 ms in one | 9.66-9.99 ms | 13.0-13.2 ms, 30.8 in the 6.75 run |
| Full resolution, new (4 runs) | 6.28 / 6.31 / 6.53 / 6.56 ms | 9.65-9.84 ms | 12.0 / 12.7 ms, 21.0 / 21.5 in the 6.5 runs |

- The half resolution march gets 0.5 ms cheaper (-13 %) and its frame 0.4 ms faster; the hitches of the old build in this mode (p99 16 ms) are gone. It now saves 2.7 ms against the full resolution march instead of 2.2 ms.
- The full resolution march is unchanged within the drift of this scene: runs with a hitch (p99 above 20 ms) also march slower, in both builds.
- What is left of the half resolution march at 3.7 ms: the half resolution pass itself (a quarter of the pixels but 48 samples instead of 32) and the tile list, intersection and haze of the full resolution pass. Not measured separately.
- Image check: not done; the scene does not repeat between runs (see above), and the pass's output is the same by construction.

### Hit list: one array (2026-12-25)

The hit list of the march (mode 0 and the half resolution pass, mode 1, in `rt_smoke.comp`) kept two per-hit arrays, the packed entry key and the exit distance. Both are indexed at run time, so they live in local memory, and every insertion shifts both. The exit distance array is gone: the end of the march is worked out again from the kept particles after the list is built (same data and arithmetic as the list, one sphere read per kept hit and pixel), and the march tests a fire particle by whether the sample lies in its sphere instead of comparing with its entry and exit distance. Inside the sphere and between the two distances are the same thing here, since the march never passes the scene's depth. The test for smoke particles at night without sun, which also skipped samples outside the interval, is gone: outside its sphere a smoke particle's falloff is 0 and it is skipped a few lines later anyway. 16 slots stay, so the image does not change where many particles overlap.

Same fight scene as above (C&C_Islands beach view, `td-62bd17_fight_*` options), cross build of main a7f41b7, `rrtest.py bench --seconds 30`, native 3440x1440, 893-898 particles (median) in every run, old and new alternating. "Old" is the same build with main's `rt_smoke.comp`. Run names `td-b30c29_*` under `build/rrtest/`.

| Run | `smoke march` | Frame | p99 |
|---|---:|---:|---:|
| Full resolution (default), old (2 runs) | 6.27 / 6.29 ms | 9.68 / 9.66 ms | 13.0 / 13.0 ms |
| Full resolution, new (2 runs) | 5.30 / 5.29 ms | 8.79 / 8.83 ms | 12.6 / 12.4 ms |
| `OPENW3D_FIRE_HALF=1`, old (2 runs) | 3.64 / 3.75 ms | 7.33 / 7.43 ms | 9.5 / 16.9 ms |
| `OPENW3D_FIRE_HALF=1`, new (3 runs) | 3.07 / 3.00 / 2.98 ms | 6.83 / 6.80 / 6.76 ms | 14.8 / 14.7 / 9.1 ms |

- The full resolution march gets 1.0 ms cheaper (-16 %), the frame 0.85 ms faster; the half resolution march 0.65 ms (-18 %), its frame 0.6 ms. The p99 of the half resolution runs swings between 9 and 17 ms in both builds (hitches of this scene, see above).
- Image check (`rrtest.py capture` + `diff`, C&C_Islands, the emitters at (20, -125) as in the fight scene, `--capture-settle 600`, views `close_n 20 -133 2.5 20 -125 1` and `mid_n 20 -150 6 20 -125 3`): four `e_dsp_firebig` wrecks (fire volumes in view) and 25 `e_dsp_smokebig` plumes. The capture does not repeat exactly here either: two old runs differ by a mean error of up to 1.13 (fire) and 1.01 (smoke) in `close_n`. Old against new is of the same size: fire 1.48 / 0.17 (`close_n` / `mid_n`) against 1.13 / 0.45 between two old runs, smoke 0.08 to 1.10 depending on which runs are paired (old3 vs new 0.08 / 0.14, old vs old3 1.01 / 0.16). No difference visible in the images.
- Not measured: night without sun (the removed smoke test there is equivalent, see above), other GPUs.

## Draw path: per-draw copy, CPU time and ring memory (2026-12-25)

Question: what does the per-draw copy of vertices and indices into the frame ring (`DrawIndexedPrimitive`, `vk_draw.cpp`) cost, and would caching static geometry in GPU buffers pay, on weak CPUs or on PCs without Resizable BAR where the rings may land in system RAM? New counters (see "Reading the results"): draws, MB copied, CPU ms in `DrawIndexedPrimitive` and in its copies per frame, plus the memory type of the rings. Cross build of main e2cf6e6 plus the counters, `rrtest.py bench --seconds 45`, own INI, `--draw-distance 150`, Reflex off; user settings `--upscaler dlss --render-scale 0.67` (2293x960) and native `--upscaler none --render-scale 1` (3440x1440). Run names `td-b0621a_<map>_<user|native>[_host]` under `build/rrtest/`.

Ring placement on this machine (RTX 5060 Ti, ReBAR on): both rings in memory type 4, `DEVICE_LOCAL|HOST_VISIBLE|HOST_COHERENT`, the 16 GB device-local heap (237 MB used at startup). Staging is in host memory (`HOST_CACHED`), as intended for a transfer source. With `OPENW3D_RING_MEMORY=host` the rings move to type 2, `HOST_VISIBLE|HOST_COHERENT` in the 23 GB host heap.

| Run | Frame avg / p99 | Fence wait | Draws | Copied | CPU in draws | World raster (GPU) |
|---|---:|---:|---:|---:|---:|---:|
| Field, user | 4.21 / 4.30 ms | 1.17 ms | 247 | 0.80 MB | 2.33 ms | 0.55 ms |
| Field, user, rings in host memory | 4.23 / 4.40 ms | 1.19 ms | 246 | 0.79 MB | 2.32 ms | 0.59 ms |
| Field, native | 5.45 / 6.50 ms | 2.66 ms | 247 | 0.79 MB | 2.03 ms | 0.96 ms |
| Field, native, rings in host memory | 5.38 / 5.80 ms | 2.55 ms | 249 | 0.79 MB | 2.05 ms | 1.00 ms |
| City, user | 4.11 / 4.20 ms | 2.86 ms | 57 | 0.24 MB | 0.58 ms | 0.42 ms |
| City, user, rings in host memory | 4.13 / 4.20 ms | 2.90 ms | 57 | 0.24 MB | 0.57 ms | 0.42 ms |
| City, native | 5.54 / 5.70 ms | 4.45 ms | 57 | 0.23 MB | 0.51 ms | 0.82 ms |
| City, native, rings in host memory | 5.62 / 6.40 ms | 4.48 ms | 57 | 0.23 MB | 0.54 ms | 0.84 ms |
| Islands overview (`beach_n` view of the feature sweep part 2), user, 30 s | 2.99 / 3.20 ms | 0.56 ms | 192 | 0.65 MB | 1.90 ms | |

Where the CPU time in `DrawIndexedPrimitive` goes, per frame at the Field spawn (user settings, about 232 calls), from temporary section timers (not committed): copies into the ring 0.03 ms (0.06 ms with the ring allocation), welded normals 0.14, building `DrawConstants` and the rest up to `Begin_Rendering` 0.63, `Get_Pipeline` 0.31, dynamic state, descriptor push, binds and `vkCmdDrawIndexed` 1.03, everything else under 0.1 ms. On the Islands overview the same split: copies 0.023 ms of 1.90 ms.

Findings:
- The copy itself is cheap: 0.2-0.8 MB per frame and 0.02-0.03 ms of CPU. A static geometry cache would save at most that on the CPU; it would not touch the other 2 ms. The ring peak stays at 1 MB of 64 MB (as in "Frame ring and staging buffer use").
- Rings in host memory (the no-ReBAR proxy) cost the GPU 0.04 ms of world raster at Field and 0.01-0.02 ms at City; the frame changes within noise. At under 1 MB per frame the PCIe reads do not matter. Estimate for a PC without ReBAR: this card runs at PCIe 5.0 x8 (about 32 GB/s); the same card on a PCIe 3.0 board gets x8 at about 8 GB/s, a quarter, so about 0.16 ms if the 0.04 ms scaled with bandwidth alone, still below the close rule (an estimate, not measured). Integrated GPUs share memory anyway; the rings there sit in their single device-local heap.
- But draw submission is most of the CPU frame: 2.0-2.3 ms at Field and 1.9 ms on the Islands overview, against about 2.4-3 ms of CPU time per frame (frame minus fence wait). That is about 9 us per draw on this CPU (Ryzen 7 9800X3D, under Proton). Half of it is the 15-20 Vulkan commands each draw records unconditionally (all dynamic state, the push descriptor, the binds), each one a call through winevulkan under Proton; another third is the constants and the pipeline lookup. A 4-core or laptop CPU at half the single-thread speed would spend an estimated 4-5 ms here, which alone caps the frame rate near 200 fps. Follow-up td issue for skipping redundant state and descriptor commands.
- Close rule of the issue: the copy (the part a cache would remove) costs 0.03 ms, below 0.3 ms, and the host-memory proxy changes GPU time by 0.04 ms, below 0.2 ms. No static geometry cache.
- Limits: one machine with ReBAR, so the no-ReBAR and low-end CPU numbers are estimates. City's spawn view sees only 57 draws; the Islands overview and Field are the heavier scenes. Counted only with `OPENW3D_PERF_LOG` (two clock reads per draw, plus two around the copy).

## Draw path: redundant state skip (2026-12-25)

Question: how much of the 2.3 ms CPU in `DrawIndexedPrimitive` at Field (previous section) goes away when the draw path skips dynamic state commands whose value did not change and binds the ring as index buffer once (`DrawStateShadow`, `vk_draw_state.h`)? Close rule: under 10 % less CPU in draws means document and stop. Cross build of main 1574353 (base) and the branch, `rrtest.py bench --seconds 45 -- --draw-distance 150 --reflex off --upscaler dlss --render-scale 0.67` (2293x960 -> 3440x1440), own INI. Runs `td-f3a8d8_base`, `td-f3a8d8_new`, `td-f3a8d8_new2` under `build/rrtest/`.

| Run | Frame avg / p99 | Fence wait | Draws | CPU in draws |
|---|---:|---:|---:|---:|
| Field, base | 4.21 / 4.30 ms | 1.14 ms | 246 | 2.351 ms |
| Field, state skip | 4.21 / 4.30 ms | 1.22 ms | 247 | 2.278 ms |
| Field, state skip, second run | 4.21 / 4.30 ms | 1.22 ms | 247 | 2.277 ms |

Findings:
- 0.07 ms (3 %) less CPU in draws, about 0.3 us per draw. The saved time shows up as fence wait; the frame does not change (GPU-bound here). Below the close rule: no descriptor rework (constants through a dynamic-offset UBO or push constants), no `Get_Pipeline` profiling.
- So the skipped `vkCmdSet*` calls were cheap; the 1.03 ms section of the previous findings is presumably dominated by what remains per draw: the 5-write `vkCmdPushDescriptorSetKHR`, the vertex binds and `vkCmdDrawIndexed` (each draw's constants and vertices sit at new ring offsets; not timed separately).
- Images: `capture-set` of base, branch and a second base run; `diff-set` base vs branch is within the base-vs-base noise in every view (interior and snow mostly bit-identical; the views marked over noise differ by grain on rocks and effects with the same max diff as the noise run, no missing or broken geometry). Validation layer not checked (not installed for Proton here).

## Draw path: getenv in Get_Sampler (2026-12-27)

Question (follow-up of the redundant state skip): is the per-draw push descriptor worth replacing by constants in a dynamic-offset UBO or push constants and vertex data at stride-aligned ring offsets? First a prototype measurement with temporary section timers (not committed) around each part of the descriptor and draw code at the end of `DrawIndexedPrimitive`. Cross build of main aaaa9689, `rrtest.py bench --seconds 45 -- --draw-distance 150 --reflex off --upscaler dlss --render-scale 0.67` (2293x960 -> 3440x1440), own INI; the INI now has RT features on, so the frame is 8.2 ms and not comparable with the 4.2 ms of the sections above. Runs `td-1c3a78_*` under `build/rrtest/`.

Section timers, per frame at the Field spawn (about 250 draws; the timers add their own cost):

| Section | Before | After the fix |
|---|---:|---:|
| Dynamic state (pipeline bind, viewport, raster, depth, stencil, blend) | 0.05 ms | 0.06 ms |
| Building the descriptor infos | 1.2-1.4 ms | 0.38 ms |
| of that: `Get_Sampler` | 1.37-1.51 ms (with its calls outside this section) | 0.28 ms |
| of that: `World_Redirect() && Temporal_Active()` in `Get_Sampler` | 1.23-1.35 ms | 0.08 ms |
| `vkCmdPushDescriptorSetKHR` | 0.04 ms | 0.05 ms |
| `vkCmdBindVertexBuffers` (+ the skipped index bind) | 0.02 ms | 0.03 ms |
| `vkCmdDrawIndexed` | 0.02 ms | 0.03 ms |

Findings:
- The push, the binds and the draw together cost about 0.1 ms per frame (0.4 us per draw): the descriptor rework of the question could save at most that, so it is not done.
- The time was in `getenv`: `Get_Sampler` (up to five calls per draw) checks `Temporal_Active()`, which asks `Rhi_Get_Upscaler()`, which read `OPENW3D_UPSCALER` from the environment on every call. Under Proton the environment has a few hundred entries and each lookup cost about 1 us. Other `Temporal_Active()` and render scale calls in the draw path did the same.
- Fix: `OPENW3D_UPSCALER` and `OPENW3D_RENDER_SCALE` are read once (`RhiEnvOnce`, `rhi_env_once.h`, used in `rhi.cpp`); the game never changes its own environment. `OPENW3D_MOTION_LOG`, read per moving object draw, is cached the same way.

Clean benches without the section timers, two runs each, base = the same tree with main's `rhi.cpp` and `vk_upscale.cpp`:

| Run | Frame avg / p99 | Fence wait | Draws | CPU in draws |
|---|---:|---:|---:|---:|
| Field, base | 8.23 / 9.6 ms | 4.04 ms | 250 | 3.062 ms |
| Field, base, second run | 8.22 / 8.7 ms | 4.48 ms | 251 | 2.771 ms |
| Field, env read once | 8.18 / 8.8 ms | 6.51 ms | 251 | 0.631 ms |
| Field, env read once, second run | 8.22 / 9.5 ms | 6.52 ms | 250 | 0.635 ms |

- CPU in draws drops from 2.8-3.1 ms to 0.63 ms per frame (-78 %, about 2.5 us per draw instead of 11-12). This frame is GPU-bound, so the frame time does not change; the saved time shows up as fence wait (+2.0-2.5 ms). On a CPU-bound machine (a slower CPU, RT off, a low render scale) it is frame time.
- Images: not captured; the change returns the same values as before (the environment is read once instead of every time), so the output is the same by construction.
- Native Windows: the UCRT's `getenv` also takes a lock and scans the environment, but a much shorter one than Proton's, so the saving there is presumably smaller (not measured).

## Visual upgrade baseline (2026-12-25)

The look and cost that every visual upgrade (`docs/specs/visual-upgrade.md`) is measured against. Cross build of main `167d0651`, started by `rrtest.py` directly through Proton (no Steam, no bgmod), RTX 5060 Ti, 3440x1440 borderless, `--upscaler dlss --render-scale 0.67` (2293x960 -> 3440x1440), Reflex off, the player's `openw3d.ini`: bump maps, smooth silhouettes, soft particles, volumetric smoke, HD textures, dynamic and emissive lights, grass and HDR on; volumetric fog, water, motion blur, depth of field and every `RayTraced*` feature off.

That INI already has all five RT features off, so the plan's two settings, "reference" (no RT arguments) and "RT off" (`--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`), are the same configuration: their benches are equal within 0.01 ms and their captures differ only by grass sway (below). A third setting with all five forced on (`--rt-shadows on --rt-ao on --rt-reflections on --rt-gi on --rt-relight on`) is added so the audit has the ray traced look too. The `lights` and `surface` passes run in all three: they belong to dynamic lights and bump maps, which the `--rt-*` arguments do not switch.

Capture sets (`capture-set`, all five entries OK, 45 views each) under `build/rrtest/` and in `~/renegade-captures/td-3ac215/baseline/` (`~/renegade-captures/td-9d15fe/baseline` links there), with the `diff-set` reports in `rendiff/` and the bench summaries in `bench/`:

| Set | Settings |
|---|---|
| `vu_base_rt` | reference: no RT arguments (INI: all RT features off) |
| `vu_base_rt_noise` | the same again, noise reference for `vu_base_rt` |
| `vu_base_nort` | `--rt-* off` (same configuration as `vu_base_rt` with this INI) |
| `vu_base_rton` | `--rt-* on`: shadows, AO, reflections, GI and relighting |

Benches, 60 s each, all on the first attempt (no focus loss). Islands with `--views tests/render/visual_set/islands.views` (camera at `islands_beach_n`), Field at the spawn point. Run names `vu_base_<islands|field>_<rt|nort|rton>`:

| Run | Frame | fps | p99 | Fence wait | RT passes |
|---|---:|---:|---:|---:|---:|
| Islands, reference (`rt`) | 2.99 ms | 335 | 3.0 ms | 0.67 ms | 0.45 ms |
| Islands, RT off (`nort`) | 3.00 ms | 334 | 3.0 ms | 0.67 ms | 0.45 ms |
| Islands, all RT on (`rton`) | 3.71 ms | 270 | 3.8 ms | 1.26 ms | 1.20 ms |
| Field, reference (`rt`) | 4.16 ms | 240 | 4.3 ms | 1.28 ms | 1.35 ms |
| Field, RT off (`nort`) | 4.17 ms | 240 | 4.3 ms | 1.31 ms | 1.35 ms |
| Field, all RT on (`rton`) | 6.77 ms | 148 | 7.0 ms | 3.58 ms | 3.97 ms |

- RT passes of the reference rows: Islands `scene` 0.22, `surface` 0.15, `relight rays` 0.08 (surface detail, not relighting) ms; Field adds `lights` 0.50 and has `surface` 0.45 ms. World raster 0.27 ms (Islands) and 0.53 ms (Field). All RT on, Field: `relight rays` 0.82, `shadows rays` 0.70, `lights` 0.55, `indirect rays` 0.44, `surface` 0.45, `relight filter` 0.29, `shadows filter` 0.25 ms.
- Islands at `islands_beach_n` is mostly CPU time (fence wait 0.67 of 2.99 ms; 1.8 ms CPU in draw calls), so up to about 0.6 ms of new GPU work can hide there without moving the frame time. Judge an upgrade's cost by its pass times in the `RT profile` and by the Field rows too, not only by the Islands frame time.
- Budget for all visual upgrades: frame time of row Islands/RT plus at most 3 ms, that is at most about 6.0 ms at `islands_beach_n` with these settings.

Run-to-run noise, `diff-set vu_base_rt vu_base_rt_noise` (largest value per entry over its views):

| Entry | Mean error | Pixels > 8/255 | Max diff |
|---|---:|---:|---:|
| `islands` | 0.39 | 1.46 % | 124 |
| `field` | 0.12 | 0.32 % | 84 |
| `snow` | 0.04 | 0.12 % | 50 |
| `interior` | 0.004 | 0.005 % | 35 |
| `effects` | 11.6 | 52.8 % | 237 |

- `islands`, `field`: swaying grass and foliage (the diff images show nothing else). That is far above the 0.006 % noted for plain captures earlier, because the set's views look at much more grass. One noise pair also understates it: `vu_base_rt` against `vu_base_nort` (the same configuration, a third run) reaches 5.4 % of pixels and max 155 on `islands_shadow_wall`, again only grass. A `diff-set --noise` flag on a grass-heavy Islands view needs a look at the diff image before it counts as a change.
- `snow`, `interior`: practically deterministic; six interior and six snow views are pixel-identical between runs.
- `effects`: `seq_000` and `seq_001` are close (at most 0.5 %), `seq_002` to `seq_007` differ by 4 to 53 % of the pixels. Same mean brightness, but every edge moves: the blasts shake the camera, and the particles are random. Swapping views does not help, so these frames are compared by eye, and a pixel diff of them says nothing. Fixed later, see "Repeatable effects captures" below.

Repeatable effects captures (2026-12-25, after the baseline). The capture harness now keeps a camera it fixes free of camera shake, starts the game clock (WW3D sync time and `TimeManager` total seconds) at a fixed 600 s, restarts the renderer's frame counters (RT noise pattern, upscaler jitter, blast seeds) when the level is up, and reseeds the effect random generators (`rand`, `Vector3Randomizer`, particle tables, random UV mappers, `FreeRandom`) from the frame number in every fixed-step frame of the level. Two runs of the same build, `diff-set td-1b5ed2_full_a td-1b5ed2_full_b` (largest value per entry):

| Entry | Mean error | Pixels > 8/255 | Max diff |
|---|---:|---:|---:|
| `islands` | 0.76 | 3.22 % | 139 |
| `field` | 0.11 | 0.32 % | 111 |
| `snow` | 0.15 | 0.04 % | 29 |
| `interior` | 0.18 | 0.03 % | 59 |
| `effects` | 1.49 | 5.10 % | 223 |

- `effects`: the edges no longer move; what is left sits only inside the fireballs and the smoke (same outline, different inner pattern), at 0.3 to 5 % of the pixels per frame. It is the GPU smoke and fire passes: with `OPENW3D_SMOKE=0 OPENW3D_FIRE=0` the eight frames of two runs differ by at most 0.002 % of the pixels (max diff 41). So a pixel diff of the effects frames now speaks for the sprites, the lights and the blast geometry; changes inside the smoke and fire still need the diff image and a look by eye. Fixed later, see "Repeatable smoke and fire" below. The manifest has a `settle sync_time ... total_seconds ...` line, equal in every run.
- `islands`, `field`: still the swaying grass, as before (same range as the baseline's noise pairs).
- Runs and diff reports in `~/renegade-captures/td-1b5ed2/` (`runs/`, `rendiff/`).

Repeatable smoke and fire (2026-12-26). Two causes inside the GPU passes: each fire particle group took its noise seed (which fireball pattern it shows) from its heap address, which differs from run to run, and the volumetric smoke's noise drifted with the wall clock (`steady_clock` since the start) instead of game time. Now the groups get their seeds in the order they first draw fire (`fire_group_seed.h`, restarted by the harness when the level is up) and the smoke drifts with game time (`vk_smoke_time.h`). Two runs of the same build, `diff-set td-4f59d8_fix2_a td-4f59d8_fix2_b`, `--only effects`, smoke and fire on:

| Fix | Mean error | Pixels > 8/255 | Max diff |
|---|---:|---:|---:|
| smoke time only (`td-4f59d8_fix_a/b`) | 1.61 | 5.55 % | 203 |
| smoke time and fire seeds (`td-4f59d8_fix2_a/b`) | 0.035 | 0.014 % | 46 |

- What is left is the swaying grass in the background (grass, trees, water and rain still animate with the wall clock, `Rt_Wave_Time`; td-6806c7). A pixel diff of the effects frames now speaks for the smoke and fire too. Since 2026-12-26 `Rt_Wave_Time` follows the game time too (`vk_wave_time.h`), so grass and water no longer differ between runs by load time.
- Runs and diff reports in `~/renegade-captures/td-4f59d8/` (`runs/`, `rendiff/`).

## Visual upgrade budget

All improvements of the visual upgrade phase 2 (`docs/plans/2026-12-25-visual-upgrade-phase2.md`, VU-01 to VU-20) together may cost at most about 3 ms per frame on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %), counted against row Islands/RT of "Visual upgrade baseline (2026-12-25)" at `islands_beach_n` and against the Field rows the same way. Each item gets one row when it lands: its cost is the frame time with the item on minus off (60 s bench each, `--visual-defaults`, everything else at code defaults) plus its own pass time from the `RT profile`. Items that default to off (VU-04 volumetric fog, VU-20 vignette and grain) and items that only run without ray tracing (VU-07, VU-08, VU-12, VU-17) do not count toward the total on the reference machine; their rows give the cost for a player who turns them on or has no RT. If the running total goes over 3 ms, the item is not committed.

Budget raised (user decision 2026-12-26, with VU-10): the running limit is now 3.5 ms per frame on either map; VU-10 may use the headroom.

Sharpening is outside the running total (user decision 2026-12-26): it is a separate user request with its own switch (`--sharpen`, `SharpenStrength`, `ClarityStrength`), not one of VU-01 to VU-20. Its row in the table gives its cost; the running total column leaves it out and names the total with it in brackets.

VU-18 runs inside the HDR tone map pass, which `--visual-defaults` left off at the time (HDR defaulted to off in code): its benches and captures add `--hdr on`. Since 2026-12-25 HDR defaults to on, so later runs need no `--hdr on`. Runs `vu18_<islands|field>_<on|off>` under `build/rrtest/`, copies in `~/renegade-captures/td-170d18/bench/`. The tone map has no row of its own in the `RT profile`; the few extra ALU per pixel do not show in the frame time.

VU-01 is the first RT item that turns the RT lighting pipeline on by itself: with AO on, the RT scene, the surface pass, the lighting rays and the denoise filter run every frame (`Rt_Lighting_On`), so its cost is the whole pipeline, not only the AO rays. VU-02 (RT sun shadows) runs in the same lighting pass and pays only its extra rays on top.

Why Field costs more than Islands: the surface pass (0.45 / 0.15 ms) and the denoise filter (0.48 / 0.18 ms, traces no rays at all) both run only on the tiles with a lit surface and scale by the same factor of about 3, so most of the difference is screen coverage: the Field spawn view is filled with ground and buildings, the Islands `beach_n` view is largely sky and water. On top of that a Field AO ray costs about twice as much per pixel. Experiments on Field (25 s runs, `~/renegade-captures/td-59efc6/experiments/`): the AO rays cost scales linearly with the ray count (4 rays 1.32 ms, 2 rays 0.67, 1 ray 0.34); AO radius 1 m instead of 2 m saved only 0.14 ms (radius is not the cost); rays with `gl_RayFlagsOpaqueEXT` (no alpha tests) cost the same (alpha-tested geometry is not the cost); denoise 2 passes instead of 3 saves 0.16 ms.

First attempt (4 rays always): +0.80 Islands / +2.43 Field. Rework: one AO ray per pixel when a temporal upscaler runs (its accumulation averages the per-frame noise pattern; in still frames 1 ray and 4 rays differ by PSNR 54-76 dB, foliage aside where the grass sways), four rays without one (`Rt_Ao_Samples`, `vk_rt_defaults.h`). Without an upscaler the cost is the old one (native 3440x1440, Field: rays 2.96 ms). The 3 denoise passes stay: 2 passes (`OPENW3D_RT_DENOISE=2`, 0.16 ms less at Field) were judged in motion under DLSS 67 % (td-62a64e: `capture-set` of `field` and `interior` with `OPENW3D_CAPTURE_DOLLY="0.1 0.05 0"` and `"0.03 0.015 0"`, plus still captures) and leave visible blotches of shadow and AO noise on lit flat surfaces, clearest on the GDI door of `field_shadow_wall` (up to 0.44 % of the pixels above 8/255 against 3 passes, two runs of the same setting are pixel-identical); the widest step (4) is what smooths them, and the upscaler does not average them away. Captures and side-by-sides in `~/renegade-captures/td-62a64e/`. What is left (scene 0.22, surface 0.45, filter 0.48 at Field) is the RT pipeline every RT lighting item shares. Runs `vu01_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-59efc6/bench/`, first attempt in `attempt1_4rays/`.

VU-02 adds only its sun rays to the RT lighting pass that VU-01 already runs: on and off differ in the `shadows rays` row of the RT profile alone (scene, surface and the shared denoise filter are the same). One shadow ray per pixel (`OPENW3D_RT_SHADOW_SAMPLES` 1). Field again costs about three times Islands, for the same reason as the AO rays (lit surfaces cover the view). Both runs with AO on (`--visual-defaults`), the off runs add `--rt-shadows off`. Runs `vu02_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-74dcb8/bench/`.

VU-01b retunes VU-01 so the AO is visible by eye (`docs/RHI_DESIGN.md` "RT ambient occlusion clearly visible"). Its row is the new constants against the old ones, both with AO and shadows on (old: `OPENW3D_RT_AO_STRENGTH=0.6 OPENW3D_RT_AO_RADIUS=2 OPENW3D_RT_AO_FALLOFF=1 OPENW3D_RT_AO_FLOOR=0.35`); the extra cost is the longer AO ray (4 m) on Field. With the sun shadows on by default the AO itself now costs only its rays on top of the shared pipeline: on against off (`--rt-ao off`) +0.05 ms Islands (3.29 / 3.24), +0.36 ms Field (4.55 / 4.19; AO rays 0.74 vs shadow-only 0.39). The absolute frame times of this session are about 0.3 ms above the VU-02 runs on Field with both items on (4.47 old tuning vs 4.20), run-to-run drift of the machine; the row uses same-session pairs only. Runs `vu01b_<islands|field>_<on|off|old>`, copies in `~/renegade-captures/td-f7a442/bench/`.

VU-03 (sun-lit clouds) costs mostly its sky shader: nine steps through the cloud layer per sky pixel, each with a few looks at the noise picture, plus the 0.11 ms cloud shadow pass with RT. The audit's estimate of 0.15 ms counted only the shadow pass. Twelve steps cost 0.14 ms more for an almost identical picture and were dropped. Without RT the shadow pass is gone and the shader cost stays. Runs `vu03_<islands|field>_<on|off>` (experiments `vu03_field_on2`, `vu03_*_on9`), copies in `~/renegade-captures/td-14b41c/bench/`.

HDR on by default (2026-12-25): internal RGBA16F rendering, bloom and tone mapping (not HDR display output; menu "Internal HDR, bloom") now default on for new installs, so `--visual-defaults` turns on with it everything that sits on the HDR image (filmic grade VU-18, aerial haze, the fire core and white blend). Its row is the whole HDR chain at code defaults against `--hdr off`: on Field +0.23 ms (4.74 on / 4.51 off; fence wait +0.21, world raster and RT rows within run-to-run drift), on Islands within noise (3.20 / 3.26). Measured on a build before VU-03 (clouds) landed; clouds are drawn in the sky shader with and without HDR, so the difference stands. Runs `td0872d7_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-0872d7/bench/`.

VU-04 (volumetric fog, `docs/RHI_DESIGN.md` "Volumetric fog: near-player ramp and haze share") stays an option, off by default, so its row does not count toward the total. Cost at quality 1 (`OPENW3D_VOLUMETRIC_QUALITY=1`, the off runs without `--volumetric-fog on`): +0.29 ms Islands, +0.55 ms Field, well below the audit's 1.22 ms for quality 1 on Field (measured before the shared-shadow-ray rework of the march). The ramp and the haze share change nothing in the cost. Runs `td-adc53b_vu04_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-adc53b/bench/`.

VU-05 (aerial perspective, `docs/RHI_DESIGN.md` "Aerial perspective") is one full-screen compute pass at render resolution before the tone map, with and without RT: 0.03 ms on both maps in the `RT profile` (row `haze`), the frame time moves by +0.01 ms (within noise). The row takes the pass time. Without RT the same pass runs, so the cost is the same there. Runs `td-9972a4_vu05_<islands|field>_<on|off>` (off runs add `--aerial-haze off`), copies in `~/renegade-captures/td-9972a4/bench/`.

VU-06 (`docs/RHI_DESIGN.md` "RT indirect light by default") turns on RT indirect light and RT level relighting together (user decision 2026-12-26: GI alone changed only dynamically lit surfaces and was not visible). GI alone, 4 rays, cost +0.56 ms on Field; at 1 ray +0.25 ms. Relighting with 2 bounce rays brought Field to +0.67 ms (running total 3.27 ms); 1 bounce ray looks the same in the still captures (52-60 dB) and brings it to +0.38 ms. Relighting takes over relit pixels from the sun shadow and AO pass, so that pass gets cheaper and pays back part of the cost. On Islands the frame is CPU-bound in these runs (the off run's frame time is the higher one), so the row takes the RT total. The off runs add `--rt-gi off --rt-relight off`. Runs `td-d10b34_vu06b_<islands|field>_<on|off>` (experiment `td-d10b34_vu06b_field_on_relight1`), copies in `~/renegade-captures/td-d10b34/vu06b/bench/`.

VU-07 (sun shadow maps, `docs/RHI_DESIGN.md` "Sun shadow maps without ray tracing") only runs without ray tracing, so its row does not count toward the total; it gives the cost for a player without RT. Both benches with `OPENW3D_RT=0` (a real device without ray queries), the off runs add `--shadow-maps off`. The cost is the caster pass (static casters into three 2048 cascades plus the top-down roof layer, dynamic casters into three more) and the 3 x 3 comparison taps per lit pixel: +0.10 ms Islands, +0.21 ms Field (fence wait +0.07 / +0.10, CPU in draws +0.01 / +0.05). Runs `td-3e0f86_vu07_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-3e0f86/bench/`.

VU-08 (screen-space AO, `docs/RHI_DESIGN.md` "Screen-space AO without ray tracing") only runs where the RT AO does not, so its row does not count toward the total; it gives the cost for a player without RT. Both benches with `OPENW3D_RT=0`, the off runs add `--ssao off`. The cost is three compute passes: the horizon search at half resolution (2 slices x 2 sides x 6 taps per AO pixel, 1147 x 480 at DLSS 67 %), a 5 x 5 depth-aware blur and the full-resolution upsample and apply: +0.10 ms Islands (much of the view is sky, which the passes skip early), +0.37 ms Field (fence wait +0.09 / +0.31, CPU unchanged). Runs `td-56cfc8_vu08_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-56cfc8/bench/`.

VU-09 (RT water, `docs/RHI_DESIGN.md` "RT water by default") only flips the default of the existing Water option. On Islands at `beach_n` the cost is +0.34 ms: the `water+reflections` pass takes 0.14 ms, and CPU in draws rises by 0.36 ms (2.07 vs 1.71 ms/frame) while the fence wait drops by 0.29 ms, so the frame becomes partly CPU-bound. The CPU part was suspected to be the waterfall test in `Device::Draw*` (`vk_draw.cpp`, part of the Water option); a follow-up measured it and found no such cost (next paragraph). Field has no water at the spawn: no water pass, frame time within noise. The off runs add `--water off`. An earlier measurement of the same switch (row "Water on (off in the INI)" above) gave +0.33 ms. Runs `td-38ee02_vu09_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-38ee02/bench/`.

Follow-up on the VU-09 CPU cost (2026-12-26, `81d9b681`, same settings, 40 s runs): CPU in draws at `islands_beach_n` is 1.742 / 1.746 ms with Water on (two runs), 1.762 ms with Water on but the waterfall test off (`OPENW3D_FALLS=0`) and 1.735 ms with `--water off`, all within noise; frame time on minus off is +0.13 ms, about the `water+reflections` pass (0.15 ms). `OPENW3D_FALL_LOG=1` logs no waterfall at that view, so `Falls` stays empty and the block in `vk_draw.cpp` only evaluates its `sheet` condition per draw. The +0.36 ms of the VU-09 run is not a steady cost: its per-300-frame `perf:` lines read about 3.2 ms CPU in draws for the first 22 samples (about 30 s), then 1.72 ms like the off run, so a transient (most likely load from other processes on the machine; the Field on/off runs of that day swing between 2.1 and 2.5 ms the same way, on and off alike) fell into the averaged window. Lesson: check the `perf:` lines of a run for a step before reading a CPU difference from the summary. Nothing was changed in the code. These runs set `OPENW3D_PIPELINE_PREBUILD=0`, because the game exited at level load with the prebuild on (separate issue). Runs `td-a37a23_base_<on|on2|falls0|wateroff>` and `td-a37a23_fall_log`, copies in `~/renegade-captures/td-a37a23/bench/`.

Sharpening (`docs/RHI_DESIGN.md` "Sharpening: Clarity and CAS") is three compute passes at the output resolution (3440 x 1440 here, after DLSS): two half-resolution 15-tap luma blurs and the full-resolution Clarity + CAS pass. Its own profile row `sharpen` (marks around the pass) gives 0.34 ms on both maps; the frame time moves by +0.13 ms Islands and +0.06 ms Field, so part of it overlaps. The first version, which computed the Clarity of all nine CAS taps per pixel, cost 0.50 ms (frame +0.52 / +0.45); the shipped one computes each pixel's Clarity once per 8 x 8 group in shared memory, with bit-identical output. Slightly above the 0.3 ms target; the blur passes are the next place to save if needed. The off runs add `--sharpen off`. Runs `td-b71271_<islands|field>_<on2|off>` (first version `_on`), copies in `~/renegade-captures/td-b71271/bench/`.

VU-10 (generated materials, `docs/RHI_DESIGN.md` "Generated materials in shading") adds a sun highlight and sky reflection in the world raster draws, read per pixel from the HD pack's material maps (one more texture read on draws with a map). Islands: within noise (4.09 on / 4.10 off). Field: +0.24 ms in two interleaved same-session pairs (5.67 / 5.42 and 5.67 / 5.43), GPU time in the world raster (the CPU waits longer on the fence, draw CPU unchanged at 2.3 ms). A first pair measured +0.69 ms, but from about 40 s on its "on" run went to 7 to 9 ms with the draw CPU doubled (2.7 to 5.5 ms) at unchanged draws, staging and pipelines: load from other processes, discarded. The first attempt with per-texture averages cost +0.13 ms on Field; the per-pixel maps cost more, which the raised 3.5 ms limit (user decision 2026-12-26) allows. Maps are loaded on first use (PNG decode and upload, main thread); the on runs' p99 is 6.5 ms against 5.5 off. Runs `td-eb34e5_vu10_<islands|field>_<on|off>` and `td-eb34e5_vu10_field_<on|off><2|3>`, copies in `~/renegade-captures/td-eb34e5/bench/`.

VU-11 (close-range detail textures, `docs/RHI_DESIGN.md` "Close-range detail textures") adds up to six texture reads (two layers on at most three world planes, usually one plane) on ground, rock, sand, snow, ice and concrete pixels: +0.02 ms on both maps, at the edge of run-to-run noise, below the audit's 0.1 ms estimate. Field measured as two interleaved pairs (on, off, off, on). Without RT the same raster code runs. Runs `td-899baf_vu11_<islands|field>_<on|off>[2]`, copies in `~/renegade-captures/td-899baf/bench/`.

VU-12 (raster water, `docs/RHI_DESIGN.md` "Raster water without ray tracing") only runs where the RT water does not, so its row does not count toward the total; it gives the cost for a player without RT. Both benches with `OPENW3D_RT=0`, the off runs add `--water off`. The cost at Islands `beach_n` is the longer water shader on the one water draw (six waves, Fresnel, sky, foam noise) and one more copy of the scene depth per frame before it (the soft particles' copy, which ends the render pass once): +0.09 ms (3.62 on / 3.53 off; fence wait +0.06, CPU in draws +0.04), steady over the whole run. Field has no water at the spawn: +0.04 ms, noise. With RT the raster path is off and the RT captures are bit-identical to the VU-11 ones. Runs `td-6b402e_vu12_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-6b402e/bench/`.

VU-13 (weapon lights, `docs/RHI_DESIGN.md` "Stronger lights for heavy explosions") flips the default of the existing weapon lights to on and makes heavy explosions light a larger area, brighter and from higher up. The off runs add `--dynamic-lights off`. Islands at `beach_n` has no fight: the `lights` pass does not run, frame time within noise. Field at the spawn: +0.10 ms, the `lights` pass 0.05 ms (no blasts; fence wait +0.08). Neither spawn has a fight, so a third pair ran the `effects` blasts (`OPENW3D_CAPTURE_BLASTS` of the visual set, one every 5 steps, repeating, `effects.views` camera, 30 s): 5.8 dynamic lights at a time (at most 7, `OPENW3D_RT_LIGHTS_LOG=1`), `lights` pass 0.33 ms on, 0 off, frame 10.77 / 10.59 ms (+0.18); with the parent's scale and `--dynamic-lights on` the pass took 0.25 ms, so the larger radii cost 0.08 ms. Runs `td-532d51_vu13_<islands|field|fight>_<on|off>` and `td-532d51_vu13_fight_oldscale`, copies in `~/renegade-captures/td-532d51/bench/`.

VU-14 (fire core and white blend, `docs/RHI_DESIGN.md` "Fire core and white blend") changes a few constants in the fire colour and one comparison in the tone map pass: no new pass, no new samples. It has no switch of its own, so the off runs are the parent build (`acfd89fd`) with the same arguments. The pass that holds the tone map (`resolve+upscale`) is the same to 0.001 ms on both maps. The frame times moved by run-to-run noise only: the first Islands on run gave +0.47 ms (p99 6.9 ms, fence wait lower), a repeat gave -0.01 ms; on Field the average is pulled by p99 spikes (p50 +0.1 / +0.2 ms in two runs, RT total +0.03). The row takes 0. Runs `td-cd2682_vu14_<islands|field>_<on|on2|off>`, copies in `~/renegade-captures/td-cd2682/bench/`.

VU-15 (debris by default, `docs/RHI_DESIGN.md` "Explosion debris", paragraph "Debris by default") flips the default of the existing explosion debris to on and lets heavy explosions that kill no vehicle throw 4 to 8 chunks (damage radius from 4 m), drawn 2.5 times larger and launched 1.5 to 2 times as fast so they read outside the fireball. It is CPU-side (client rigid bodies, a few extra mesh draws), no renderer change. The off runs add `--debris off`. Neither spawn view has an explosion, so Islands and Field are within noise (no chunk ever spawns; those runs are from the first version with 2 to 4 small chunks, which changes nothing there). The fight pair runs the `effects` blasts of the visual set (`OPENW3D_CAPTURE_BLASTS` one every 5 steps, repeating, `effects.views` camera, 30 s): frame 10.91 on / 10.87 off (+0.04, noise; p99 16.0 / 14.9), CPU in draws 3.78 / 3.52 ms (+0.26) for about 30 more draws per frame (344 / 314), hidden behind the GPU (fence wait 6.08 / 6.55); RT total 9.93 / 9.78 (+0.15, the chunks in the RT scene). `smoke march` 4.95 / 4.93 and `lights` 0.34 / 0.33: chunks do not thin out smoke or fire (they skip the LOD budget). On a CPU-bound machine the fight could cost up to the 0.26 ms of draw CPU. Measured on `3781302f`, then rebased onto `a88ef356` (tree crowns in the non-RT shadow maps, not on this path). Runs `td-7445aa_vu15_<islands|field>_<on|off>` and `td-7445aa_r2_vu15_fight_<on|off>`, copies in `~/renegade-captures/td-7445aa/bench/` (the first version's fight runs in `bench/r1/`).

VU-16 (smoke column, `docs/RHI_DESIGN.md` "Smoke column after heavy explosions") adds a client-side particle emitter after explosions with a damage radius of 4 m and more: 28 particles a column, at most three columns, marched as volumetric smoke with RT and drawn as sprites without. No new pass. The off runs add `--env OPENW3D_SMOKE_COLUMN=0` to the same build. Neither spawn view has an explosion, so Islands and Field are within noise (4.47 / 4.45 and 6.00 / 5.94 ms, RT total +0.01 / +0.04). The fight pair runs the `effects` blasts (`OPENW3D_CAPTURE_BLASTS` one every 5 steps, repeating, `effects.views` camera, 30 s): `smoke march` 4.95 on / 4.78 off (+0.17), RT total 9.86 / 9.68 (+0.18), within the 0.2 ms the plan allows; about 4 more draws a frame (346 / 342). The frame average went the other way (11.08 on / 11.46 off, p99 17.0 / 15.1) because the off run had more CPU in draws (7.58 / 4.87 ms): CPU noise. The volumetric smoke cap (1024 particles a frame) bounds the march in a fight anyway. Runs `td-4bedce_vu16_<islands|field|fight>_<on|off>` on `baaedd0d`, copies in `~/renegade-captures/td-4bedce/bench/`.

VU-17 (lit particles without RT, `docs/RHI_DESIGN.md` "Lit particles without ray tracing") only runs without ray queries, so its row does not count toward the total. All runs with `OPENW3D_RT=0` and `--soft-particles on` (soft particles defaulted to off then; on since 2026-12-27, paragraph below); the off runs add `--env OPENW3D_PARTICLE_LIGHT=0`. The cost is a few ALU and two derivatives per smoke pixel in `ffp.frag`, no pass and no resource: Islands `beach_n` 3.69 on / 3.62 off, Field spawn 4.25 / 4.40, the `effects` fight (30 s, blasts one every 5 steps, `effects.views` camera) 7.41 / 7.45, all within noise; draws per frame unchanged (191, 229, 596). With RT the raster light is off (`Soft particles: on, lit: on`). Runs `td-aac485_vu17_<islands|field|fight>_<on|off>`, copies in `~/renegade-captures/td-aac485/bench/`.

VU-20 (vignette and film grain, `docs/RHI_DESIGN.md` "Vignette and film grain") is an option, off by default, so its row does not count toward the total. It is one compute pass at the output resolution after the sharpening (row `lens` of the RT profile): 0.08 ms Islands, 0.09 ms Field; the frame time moves by +0.10 / +0.20 ms (Field's RT rows besides `lens` also drift by +0.1 ms between the runs: relight rays 0.55 / 0.50). The on runs add `--lens on`. Measured with the first, round vignette; the shipped screen-shaped one differs by one multiply per pixel. Runs `td-ee22db_vu20_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-ee22db/bench/`.

Soft particles on by default (2026-12-27, `docs/RHI_DESIGN.md` "Soft particles on by default"): VU-17 lights smoke sprites without ray queries only when soft particles are on, so the default is now on for every GPU (user decision, option A), and the row counts toward the total. Same build, `--visual-defaults`, the off runs add `--soft-particles off`. The cost is the scene-depth copy before the first soft particle (at most 4 a frame), the fade per particle pixel and with RT the RT particle light in `ffp_particle.vert`: the `world raster` row rises by 0.00 ms on Islands `beach_n` (no particles in view), 0.09 ms at the Field spawn and 0.13 ms in the `effects` fight (30 s, blasts one every 5 steps, `effects.views`), while the frame time moves by +0.00, +0.04 and +0.03 ms (within noise; RT rows unchanged). Forcing the RT scene on (`Rt_Enabled_Wanted`, `Rt_Scene_Wanted`) costs nothing at code defaults, because water, weapon lights, volumetric smoke and the RT lighting are on and want the scene anyway. Worst case, a player with every other RT feature off (`--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off --water off --dynamic-lights off --emissive-lights off`, smoke still on), Field spawn: +0.08 ms (4.54 / 4.46; `scene` 0.22 in both, the Field weather pass keeps the scene on there as well; world raster +0.05, CPU in draws +0.03). Without ray queries the new default turns on the VU-17 light and the fade (cost in the VU-17 row); a 20 s run with no `--soft-particles` flag logs `Soft particles: on, lit: raster (no ray queries)` with `OPENW3D_RT=0` and `Soft particles: on, lit: on` with RT. Visual change with RT: small. `capture-set` of `effects`, `islands` and `field`, the late `effects` sequence (`OPENW3D_CAPTURE_SEQUENCE="60 8 30"`) and the VU-17 Islands blast set (`islands_fx.json`): every view with particles is over the run-to-run noise, but by mean error 0.003 to 0.055 (at most 0.04 % of the pixels above 8/255, PSNR 56 to 69 dB); not visible by eye in the side-by-sides. The blast fireballs and the smoke column are the ray-marched fire and volumetric smoke there, so the sprite fade has little to work on, and the RT particle light reaches only the few sprites without a normal (td-9bd144). Runs `td-c3740f_rt_<islands|field|fight>_<on|off>`, `td-c3740f_rtmin_field_<on|off>`, `td-c3740f_<rt|nort>_field_default`, sets `td-c3740f_rt_<std|late|fx>_<off|on|off2>`; copies in `~/renegade-captures/td-c3740f/`.

VU-19 (bloom tuning, `docs/RHI_DESIGN.md` "Bloom tuning") changes constants and one depth read per box in the bloom's first step: the passes are the same, so on and off cost the same within noise. The off runs set the old look by env (`OPENW3D_BLOOM=2 OPENW3D_BLOOM_THRESHOLD=0.4 OPENW3D_BLOOM_GLOW_GAIN=1 OPENW3D_BLOOM_GLOW_THRESHOLD=0.4`, the old knee started at 0.4). Runs `td-ca7a55_vu19_<islands|field>_<on|off>`, copies in `~/renegade-captures/td-ca7a55/bench/`.

| Item | Toggle (default) | Islands ms | Field ms | Running total Islands / Field | Date | Build |
|---|---|---:|---:|---|---|---|
| VU-18 filmic tone mapping and grading (needs HDR) | `--filmic` (on) | 0.00 (2.49 on / 2.50 off, -0.01, noise) | 0.00 (2.69 / 2.68, +0.00) | 0.00 / 0.00 | 2026-12-25 | `1f787f7a` |
| VU-01 RT ambient occlusion (needs ray queries), 1 ray with a temporal upscaler | `--rt-ao` (on) | 0.60 (3.10 on / 2.50 off; scene 0.23 + rays 0.07 + filter 0.18 + surface 0.15) | 1.46 (4.14 / 2.68; scene 0.22 + rays 0.34 + filter 0.48 + surface 0.45) | 0.60 / 1.46 | 2026-12-25 | `db820f38` |
| VU-02 RT sun shadows (needs ray queries), strength 0.7, shade floor 0.3 | `--rt-shadows` (on) | 0.09 (3.00 on / 2.91 off; shadow rays 0.16 vs 0.07) | 0.29 (4.20 / 3.91; shadow rays 0.63 vs 0.35) | 0.69 / 1.75 | 2026-12-25 | `8388b2cd` |
| VU-01b RT AO retune (strength 2.5, radius 4 m, cubic falloff, floor 0.25), against the VU-01 constants | `--rt-ao` (on), `RayTracedAOStrength` 100 | -0.01 (3.29 new / 3.30 old, noise; AO rays 0.21 vs 0.20) | 0.08 (4.55 / 4.47; AO rays 0.74 vs 0.64) | 0.69 / 1.83 | 2026-12-25 | `146573f0` |
| VU-03 sun-lit clouds (also without RT; shadows need ray queries) | `--clouds` (on) | 0.50 (3.51 on / 3.01 off; weather 0.11 + sky shading in world raster 0.56 vs 0.19) | 0.51 (4.80 / 4.28; weather 0.11 + world raster 0.72 vs 0.33) | 1.19 / 2.34 | 2026-12-25 | `fd090e0f` |
| HDR rendering (internal) on by default, with everything built on it (filmic, haze, fire, bloom) | `--hdr` (on, was off) | 0.00 (3.20 on / 3.26 off, -0.06, noise) | 0.23 (4.74 / 4.51) | 1.19 / 2.57 | 2026-12-25 | `995ed6b0` (before rebase onto VU-03: `c55123ad`) |
| VU-04 volumetric fog near-player ramp and haze share (needs ray queries), quality 1; **option, default off, not counted** | `--volumetric-fog` (off) | 0.29 (3.99 on / 3.70 off; fog march 0.13 + fog 0.16) | 0.55 (5.55 / 5.00; fog march 0.36 + fog 0.20) | 1.19 / 2.57 (unchanged) | 2026-12-26 | `09b9ec6e` |
| VU-05 aerial perspective (distance and height haze; also without RT; needs HDR) | `--aerial-haze` (on) | 0.03 (3.69 on / 3.68 off; haze 0.03) | 0.03 (5.01 / 5.00; haze 0.03) | 1.22 / 2.60 | 2026-12-26 | `4c0dbc72` |
| VU-06 RT indirect light and level relighting (needs ray queries), 1 GI ray and 1 relight ray with a temporal upscaler | `--rt-gi`, `--rt-relight` (on) | 0.20 (RT total 1.11 on / 0.91 off; frame time CPU-bound, 3.91 / 4.21, noise) | 0.38 (5.41 / 5.04; RT total +0.40: relight rays 0.50 + filter 0.29 + GI rays 0.12 + filter 0.11, shadow and AO rays -0.45 and filter -0.23 on relit pixels) | 1.42 / 2.98 | 2026-12-26 | `5dd3ecb5` |
| VU-07 cascaded sun shadow maps (only without ray queries; RT sun shadows win); **non-RT only, not counted** | `--shadow-maps` (on) | 0.10 (3.01 on / 2.90 off, `OPENW3D_RT=0`) | 0.21 (3.30 / 3.09, `OPENW3D_RT=0`) | 1.42 / 2.98 (unchanged) | 2026-12-26 | `943f34f4` |
| VU-08 screen-space AO (only without the RT AO; needs HDR); **non-RT only, not counted** | `--ssao` (on) | 0.10 (3.11 on / 3.01 off, `OPENW3D_RT=0`) | 0.37 (3.67 / 3.30, `OPENW3D_RT=0`) | 1.42 / 2.98 (unchanged) | 2026-12-26 | `778afc1e` |
| VU-09 RT water, waterfalls and wet ground (needs ray queries) | `--water` (on, was off) | 0.34 (4.43 on / 4.09 off; water+reflections 0.14, CPU in draws 2.07 vs 1.71, a transient: see the follow-up below the VU-09 paragraph) | 0.00 (5.67 / 5.74, -0.07, noise; no water at the spawn) | 1.76 / 2.98 | 2026-12-26 | `6c67d7de` |
| Sharpening: Clarity + CAS after the upscaler (also without RT, HDR on or off) | `--sharpen` (on), `SharpenStrength` 45, `ClarityStrength` 40 | 0.34 (pass `sharpen` 0.34; frame 5.77 on / 5.64 off) | 0.34 (pass 0.34; 5.80 / 5.74) | 1.76 / 2.98 (unchanged; not a VU item, **not counted**, 2.10 / 3.32 with it) | 2026-12-26 | `4b5a105f` + tiled `sharpen.comp` |
| VU-10 generated materials in shading (per-pixel roughness, metalness, AO from the HD pack's material maps; also without RT) | `--materials` (on) | 0.00 (4.09 on / 4.10 off, noise) | 0.24 (5.67 / 5.42 and 5.67 / 5.43; world raster GPU) | 1.76 / 3.22 (2.10 / 3.56 with Sharpening) | 2026-12-26 | `555b05f4` |
| VU-11 close-range detail textures (six procedural tiles from the HD setup, world-space, under 15 m; also without RT) | `--detail-textures` (on) | 0.02 (4.46 on / 4.44 off) | 0.02 (5.87 / 5.86 and 5.90 / 5.88) | 1.78 / 3.24 (2.12 / 3.58 with Sharpening) | 2026-12-26 | `2457c3ab` |
| VU-12 raster water: waves, sky reflection, depth colour, shore foam, glint (only without the RT water); **non-RT only, not counted** | `--water` (on) | 0.09 (3.62 on / 3.53 off, `OPENW3D_RT=0`) | 0.04 (4.19 / 4.15, `OPENW3D_RT=0`, noise; no water at the spawn) | 1.78 / 3.24 (unchanged) | 2026-12-26 | `4536544d` |
| VU-13 weapon lights on by default (needs ray queries), heavy explosions larger, brighter and higher | `--dynamic-lights` (on, was off) | 0.00 (4.46 on / 4.50 off, -0.04, noise; no fight, `lights` 0) | 0.10 (5.97 / 5.87; `lights` 0.05). Fight: `lights` 0.33 (0.25 with the old scale), frame +0.18 | 1.78 / 3.34 | 2026-12-26 | `5b5e92a0` |
| VU-14 fire core and HDR white blend (constants; the white-is-white mix tests the scene light without bloom; with FILMIC) | none (existing `HDR`, `--filmic`) | 0.00 (4.46 on / 4.47 off; repeat run, the first gave 4.93, CPU-bound noise; resolve+upscale 2.00 / 2.00) | 0.00 (p50 6.00 / 5.90 and 6.10 / 5.90, avg skewed by p99 spikes; RT total +0.03, resolve+upscale 2.01 / 2.01) | 1.78 / 3.34 (unchanged) | 2026-12-26 | `1df3f64b` |
| VU-15 explosion debris on by default, heavy non-vehicle explosions 4-8 chunks at 2.5x size (CPU side, also without RT) | `--debris` (on, was off) | 0.00 (4.46 on / 4.45 off, noise; no explosion in view) | -0.01 (5.96 / 5.97, noise). Fight: frame +0.04 (10.91 / 10.87, noise), CPU in draws +0.26, RT total +0.15 | 1.78 / 3.34 (unchanged) | 2026-12-26 | `3781302f` |
| VU-16 lingering smoke column after heavy explosions (damage radius from 4 m, at most 3, 8-12 s; volumetric with RT, sprites without) | none (`OPENW3D_SMOKE_COLUMN=0` off; on) | 0.00 (4.47 on / 4.45 off, noise; no explosion in view) | 0.00 (6.00 / 5.94, noise). Fight: `smoke march` +0.17, RT total +0.18 | 1.78 / 3.34 (unchanged) | 2026-12-26 | `baaedd0d` |
| VU-17 lit smoke sprites without ray tracing (sun, alpha-gradient normal, glow in the sun colour; part of soft particles); **non-RT only, not counted** | `--soft-particles` (on since 2026-12-27, was off), `OPENW3D_PARTICLE_LIGHT=0` off | 0.06 (3.69 on / 3.62 off, `OPENW3D_RT=0`, noise; no smoke in view) | -0.15 (4.25 / 4.40, noise). Fight: -0.04 (7.41 / 7.45, noise) | 1.78 / 3.34 (unchanged) | 2026-12-26 | `e5101ce6` |
| VU-19 bloom tuning (threshold 1, strength 0.5; self-lit surfaces from 0.3 x 6, sky excluded by depth; needs HDR) | none (existing `HDR`; `OPENW3D_BLOOM*` env) | 0.00 (4.44 on / 4.45 off, noise; resolve+upscale 1.99 / 2.00) | 0.00 (5.98 / 6.00 avg, p50 5.90 / 5.90; resolve+upscale 2.02 / 2.02) | 1.78 / 3.34 (unchanged) | 2026-12-26 | `5bfc7f01` |
| VU-20 vignette (corners 0.85, edges 0.91) and film grain (+-0.015, midtone-weighted) after the upscaler (needs HDR; also without RT); **option, default off, not counted** | `--lens` (off) | 0.08 (pass `lens` 0.08; frame 4.50 on / 4.40 off) | 0.09 (pass 0.09; 6.14 / 5.94) | 1.78 / 3.34 (unchanged) | 2026-12-26 | `6aeb81e8` |
| VU-18b grading strength (contrast around display mid-grey 0.46, stronger per-level grades; constants only, needs HDR) | `--filmic` (on) | 0.00 (same pass and instructions, not benched) | 0.00 (same) | 1.78 / 3.34 (unchanged) | 2026-12-27 | `b4b940a7` + VU-18b |
| Soft particles on by default (depth fade; with RT the RT particle light, without it the VU-17 raster light; keeps the RT scene on) | `--soft-particles` (on, was off) | 0.00 (4.59 on / 4.59 off; world raster 0.55 / 0.55) | 0.04 (6.30 / 6.26; world raster 0.89 / 0.80). Fight: +0.03 (11.04 / 11.02; world raster 1.18 / 1.05) | 1.78 / 3.38 | 2026-12-27 | `52b555e7` |
| Screen-space contact shadows toward the sun (only without RT sun shadows; needs HDR; two compute passes at render resolution, 16 steps); **non-RT only, not counted** | `--contact-shadows` (on) | 0.14 / 0.19 in two pairs (4.85 on / 4.71 off, 4.60 / 4.41; `OPENW3D_RT=0`) | within run noise (4.93 / 4.76 and 4.71 / 5.19, `OPENW3D_RT=0`) | unchanged | 2026-12-28 | branch `td/td-eb5851` |
| Vehicle headlights as spot lights (screen-space surfaces without the RT dynamic light pass, beam in the air in every mode; one compute pass at render resolution, only on frames with a beam); C&C_Field, four vehicles with beams at the refinery (`OPENW3D_CAPTURE_VEHICLES`, td-8ae321), not the standard scene | `--headlights` (on) | 0.21 (5.65 on / 5.44 off; `OPENW3D_RT=0`) | 0.41 (7.90 / 7.50; includes the beams' RT shadow rays, which off now also removes) |
| Contact shadows toward the 4 strongest local lights near the camera too (one more 16-step march per light in reach; part of contact shadows, only without RT sun shadows); **non-RT only, not counted** | `--contact-shadows` (on), `OPENW3D_CONTACT_LIGHTS=0..4` | 0.36 inside the GDI barracks at the Field spawn (5.09 with 4 lights / 4.73 with `OPENW3D_CONTACT_LIGHTS=0`; `OPENW3D_RT=0`, DLSS 0.67, 2293x960) | not benched (lights near the camera only; outdoors by day the lamps are damped) | unchanged | 2026-12-28 | branch `td/td-f4c736` |
| Contact shadows toward local lights: the march covers at most half the way to the lamp and ignores hits within 1.0-1.5 m of it (its fixture); **non-RT only, not counted** | `--contact-shadows` (on) | within run noise inside the GDI barracks at the Field spawn (6.24 before / 6.17 after, 6.37 / 6.48 in a second pair; `OPENW3D_RT=0`, DLSS 0.67, 2293x960); the marches only get shorter | not benched | unchanged | 2026-12-29 | branch `td/td-9c5cd7` |

## Visual upgrade result (2026-12-27)

The closing check of phase 2 (VU-01 to VU-20, `docs/plans/2026-12-25-visual-upgrade-phase2.md`, Task 22): the final look and cost at code defaults against "Visual upgrade baseline (2026-12-25)". Cross build of `b25ad93d`, same machine and settings as the baseline (RTX 5060 Ti, 3440x1440 borderless, DLSS 67 %, Reflex off), `REF="--upscaler dlss --render-scale 0.67 --visual-defaults"`. Benches 60 s each, all on the first attempt; Islands at `islands_beach_n` (`--views tests/render/visual_set/islands.views`), Field at the spawn.

Drift control: the same build with every VU item off and the baseline INI's features on (`$REF` plus `--filmic off --rt-ao off --rt-shadows off --clouds off --aerial-haze off --rt-gi off --rt-relight off --water off --materials off --detail-textures off --debris off --sharpen off --shadow-maps off --ssao off --bump-maps on --smooth-silhouettes on --soft-particles on --emissive-lights on --dynamic-lights on`, `OPENW3D_SMOKE_COLUMN=0` and the old bloom env of the VU-19 row) gives 3.00 ms Islands and 4.20 ms Field, the baseline rows to 0.04 ms. So the machine has not drifted since 2026-12-25 and the baseline rows are compared directly. The higher absolute times of some budget rows above (Islands off runs at 4.4 ms) are other settings and other sessions, not drift of this comparison.

| Run | Frame | fps | p99 | Fence wait | CPU in draws | Against baseline |
|---|---:|---:|---:|---:|---:|---:|
| Islands, final (`td-839446_vu_final_islands`) | 4.58 ms | 218 | 4.7 ms | 1.93 ms | 1.97 ms | +1.59 (row `rt` 2.99) |
| Field, final (`td-839446_vu_final_field`) | 6.23 ms | 161 | 7.2 ms | 2.92 ms | 2.34 ms | +2.07 (row `rt` 4.16) |
| Islands, final, `OPENW3D_RT=0` (`_islands_nort`) | 3.72 ms | 269 | 5.6 ms | 1.12 ms | 2.01 ms | +0.72 (row `nort` 3.00); +1.11 against the same build with `OPENW3D_RT=0` and all items off (2.61) |
| Field, final, `OPENW3D_RT=0` (`_field_nort`) | 4.12 ms | 243 | 4.3 ms | 1.22 ms | 2.25 ms | -0.05 (row `nort` 4.17); +0.98 against the same build with `OPENW3D_RT=0` and all items off (3.14) |
| Islands, final plus the baseline INI's bump maps, smooth silhouettes, soft particles and emissive lights (`_ini_islands`) | 4.65 ms | 215 | 4.8 ms | 1.85 ms | 2.11 ms | +1.66 |
| Field, same (`_ini_field`) | 6.93 ms | 144 | 7.4 ms | 3.42 ms | 2.56 ms | +2.77 |

- **Budget: met.** With RT, all visual upgrades together cost +1.59 ms on Islands and +2.07 ms on Field at code defaults, under the 3 ms of the plan and the 3.5 ms raised limit, Sharpening (outside the total, pass 0.33 ms) included. `--visual-defaults` leaves four features off that the baseline INI had on (bump maps, smooth silhouettes, soft particles, emissive lights; the emissive `lights` pass alone is 0.50 ms on Field). With those on as well, like for like with the baseline, it is +1.66 / +2.77 ms, still inside 3 ms; on Field it is close.
- **Budget table against the measured total.** The table's running total is 1.78 ms Islands / 3.34 ms Field (2.12 / 3.68 with Sharpening). The measured total is lower: 1.59 / 2.07 ms. The rows were measured in separate sessions, partly with drift, and the items overlap: relighting takes over relit pixels from the shadow and AO pass (VU-06), and on Islands new GPU work hides behind the CPU (fence wait was 0.42 ms in the baseline configuration). The sum of the rows is a safe upper bound, not the real cost.
- **Where the time goes with RT (Field, final):** world raster 0.80 ms (0.57 in the baseline configuration: clouds in the sky shader, materials, detail textures), relight rays 0.50 + filter 0.42, shadows rays 0.23 + filter 0.35, surface 0.45, scene 0.22, indirect rays 0.12 + filter 0.17, sharpen 0.33, weather 0.10, haze 0.03. `resolve+upscale` (2.0 ms, mostly DLSS) shows in the RT profile of the final runs only; the upscaler ran in the baseline as well (same `--upscaler dlss`), so this looks like a profile row that only appears with the newer passes, not new cost (not verified pass by pass).
- **Without RT (`OPENW3D_RT=0`):** +1.11 ms on Islands and +0.98 ms on Field against the same build with every item off, below the audit's estimate of about 1.5 ms. The plan's check, "not slower than the baseline plus the non-RT-only items' recorded costs" (VU-07, VU-08, VU-12, VU-17: 0.35 ms Islands, 0.62 ms Field), holds on Field (4.12 against at most 4.79) and misses on Islands by 0.37 ms (3.72 against at most 3.35). The check leaves out the items that run on both paths: the cloud sky shader of VU-03 (about 0.39 ms without its RT shadow pass), Sharpening (0.13 ms frame), aerial haze (0.03 ms), materials and detail textures; with those the expected Islands cost is about 1.1 ms, as measured. The per-300-frame `perf:` lines show no step in any final run; the Islands non-RT run has a few single spikes (4.1 to 5.8 ms per 300 frames) on a steady 3.58 ms, so its steady miss is about 0.23 ms.
- Capture sets `td-839446_vu_final` and `td-839446_vu_final_nort` (all 8 entries OK). `diff-set vu_base_rt td-839446_vu_final --noise vu_base_rt vu_base_rt_noise`: all 45 baseline views change over noise (mean error 5.4 on `field_distance_haze` to 26.9 on `islands_shadow_wall`, no black or NaN-speckled view); `diff-set vu_base_nort td-839446_vu_final_nort`: all 45 change (mean error 3.7 on `snow_guard_tower` to 38.9 on `effects/seq_004`). Both exit 1 only for the `missing` rows of `firing`, `rain` and `waterfall`, entries added to the set after the baseline. Per-finding status in `docs/visual-audit.md`, "Status after phase 2".
- Copies under `~/renegade-captures/td-839446/`: `after/` (both sets), `before` (link to the baseline sets of td-3ac215), `rendiff/` (both diff reports), `bench/` (all ten bench runs, including `td-839446_vu_baseconf_<islands|field>[_nort]`), and `final/rt/`, `final/nort/`: one side-by-side PNG per baseline view (baseline left, final right).

## Geometry baseline (2026-12-27)

Starting point of visual upgrade phase 3 (geometry detail, `docs/specs/visual-geometry.md`, plan `docs/plans/2026-12-27-visual-geometry-audit.md`). Cross build of `b37f81de` (main `a1df561a` plus the triangle counter of this section), RTX 5060 Ti, 3440x1440, Proton, reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults` (2293x960 -> 3440x1440); the non-RT rows add `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`. Benches are 60 s, Islands with the camera at `islands_beach_n` (`--views tests/render/visual_set/islands.views`), Field at the spawn. Runs `td-0ece2d_geo_base_<islands|field>_<rt|nort>` under `build/rrtest/`.

| Run | Frame avg / p99 | Fence wait | Draws | Triangles (world pass) | Tessellated draws | CPU in draws | World raster (GPU) | RT total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Islands, RT | 4.51 / 7.0 ms | 3.11 ms | 192 | 4281 | 0 | 0.335 ms | 0.55 ms | 3.68 ms |
| Islands, non-RT | 3.93 / 4.9 ms | 2.79 ms | 192 | 4281 | 0 | 0.354 ms | 0.81 ms | 2.88 ms |
| Field, RT | 6.20 / 7.0 ms | 4.91 ms | 231 | 5241 | 0 | 0.375 ms | 0.89 ms | 5.00 ms |
| Field, non-RT | 5.00 / 5.8 ms | 3.63 ms | 228 | 5167 | 0 | 0.395 ms | 1.58 ms | 3.10 ms |

- Triangles are per frame, from the new `tris` column of the `perf:` line: the triangles of the world-pass draws through `DrawIndexedPrimitive` (lists, strips and fans; a PN-tessellated draw counts its input triangles). Trees (`Tree_Draw`), grass and the other instanced passes have their own draws and are not in it; the HUD and other draws outside the world pass add about 230 triangles at Islands and are not counted either. The original meshes are that coarse: about 22 triangles per world draw.
- Tessellated draws are 0 in every row: Smooth silhouettes (PN triangles) is off at code defaults (`Smooth silhouettes (PN triangles): off` in the log). A 20 s check with `--smooth-silhouettes on` at Islands (rebased build, run `td-0ece2d_tmp_tri`) gives 111 tessellated draws of 192 and the same 4281 triangles, since tessellated draws count their input triangles.
- Islands is no longer CPU-bound at these settings: CPU in draws is 0.34 ms (1.7 to 1.8 ms in the VU-09 rows of 2026-12-26 above), and the fence wait is 3.1 ms. GPU cost still shows as frame time on Islands only partly, so judge it by `world raster` and the pass times, as before.
- Image sets: `geo_base_rt`, `geo_base_rt_noise` and `geo_base_nort` (runs `td-0ece2d_geo_base_*`), all twelve entries of the visual test set including the four geometry close-up entries. Noise (`diff-set geo_base_rt geo_base_rt_noise`): every static view is identical (PSNR inf) except `geo_fld_obelisk` (mean 0.002, max 27), `snow_gdi_ref` (0.006, max 20) and the two `int_barracks_door` views (at most 0.011, max 37); the `firing` sequence differs from its third frame (mean up to 0.062, max 125, moving projectiles), as in earlier sets. Nothing is over the noise.
- Copies: `~/renegade-captures/td-f9ded7/baseline/` (`rt/`, `nort/`, `noise/`, `noise_diff/`, `bench/<islands|field>_<rt|nort>/` with `summary.json` and the Vulkan log).

Geometry budget: GPU pass times of these rows plus at most 2 ms; CPU on Islands: `CPU in draws` of row Islands/RT plus at most 0.2 ms.

## Geometry baseline on main (2026-12-27)

Reference image sets for the phase 3 geometry tasks (plan `docs/plans/2026-12-27-visual-geometry-improvements.md`, Task 1 step 1), taken again because `e132cfdb` changed blended surfaces after the `geo_base_*` sets above (audit finding 16). Cross build of main `ec1f6733` (exe `renegade_td-d3291a.exe`), same machine, reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults`; non-RT sets add `--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`, bump sets add `--bump-maps on`. All twelve entries of the visual test set.

| Set | Run under `build/rrtest/` | Settings |
|---|---|---|
| `geo_main_rt` | `td-d3291a_geo_main_rt` | REF |
| `geo_main_rt_noise` | `td-d3291a_geo_main_rt_noise` | REF, second run of the same exe |
| `geo_main_nort` | `td-d3291a_geo_main_nort` | REF, non-RT |
| `geo_main_bump_rt` | `td-d3291a_geo_main_bump_rt` | REF `--bump-maps on` |
| `geo_main_bump_nort` | `td-d3291a_geo_main_bump_nort` | REF `--bump-maps on`, non-RT |

- Noise (`diff-set geo_main_rt geo_main_rt_noise`): every view identical (PSNR inf), the `firing` sequence included, except `int_barracks_door_in` (mean 0.004, max 27), `int_barracks_door_out` (0.011, max 31), `fall_side` (0.043, max 74) and `fall_side_lo` (0.008, max 13).
- Copies: `~/renegade-captures/td-d3291a/baseline/` (`rt/`, `rt_noise/`, `nort/`, `bump_rt/`, `bump_nort/`, `noise_diff/`).

## Geometry budget

Running cost of the phase 3 geometry items against the budgets of `docs/specs/visual-geometry.md` (decisions 1 and 2): at most 2 ms GPU per frame for all items together on the reference machine (RTX 5060 Ti, 3440x1440, DLSS 67 %), at most 0.2 ms added CPU per frame on Islands. GPU from the item's own pass times (on minus off, worst case place, Islands `islands_beach_n`, Field spawn), CPU from `CPU in draws` plus the item's own CPU row on Islands, on minus off.

| Item | Toggle (default) | GPU ms worst / Islands / Field | CPU ms Islands | Total GPU / CPU | Date | Build |
|---|---|---:|---:|---:|---|---|
| Ground clutter | `GroundClutter` (on, density high) | 0.027 / 0.000 / 0.006 | 0.001 | 0.027 / 0.001 | 2026-12-27 | `7c04fca9` |
| Smooth vehicles, level 2 | `SmoothVehicles` (on; setup option, level 1 default) | 0.031 / 0.000 / 0.003 | 0.003 | 0.058 / 0.004 | 2026-12-27 | `506ab452` |
| Rock displacement, 70 cm | `RockDisplacement` (on, height 70 cm; acts with Bump maps) | 0.346 / 0.003 / 0.000 | 0.000 | 0.404 / 0.004 | 2026-12-27 | `1c3231fd` |
| All three together: clutter high, smooth vehicles level 2, rock displacement 100 cm, Bump maps on | as above | 0.384 rock + 0.131 vehicles + 0.020 wall foot = 0.535 (worst cases of different views) / -0.006 / 0.011 | -0.004 (noise, counted 0) | 0.535 / 0.004 of 2 / 0.2 | 2026-12-27 | `a8f68f04` |

Closed (phase 3 Task 4): all three items together use about a quarter of the 2 ms GPU budget and nothing measurable of the 0.2 ms CPU budget on Islands. Details in "Geometry budget: all items on" below.

## Geometry budget: all items on (2026-12-27)

Phase 3 Task 4 (plan `docs/plans/2026-12-27-visual-geometry-improvements.md`): every geometry item on at its most expensive setting against all of them off, after the LOD probe was removed. Cross build of branch `td/td-5f6370` at `a8f68f04` (exe `renegade_td-5f6370.exe`), reference settings plus `--bump-maps on` in every run, benches 60 s, RT on. "on" is `--ground-clutter on --smooth-vehicles on --rock-displacement on` with `OPENW3D_ROCK_DISPLACEMENT_HEIGHT=100` and level 2 files from `hd_meshes.make(..., 2)` (118.9 MB, 2539 meshes changed); "off" is the same exe with all three off. `--smooth-vehicles on` must be given: capture and bench runs count the INI default as off (`hdmesh.h`). Places: Islands `islands_beach_n`, Field spawn, the rock close-up (`geo_isl_rock_close`), the Islands wall foot (`geo_isl_gdi_wall_foot`) and the `geo_vehicles` row (five vehicle models from 16 m). Runs `td-5f6370_geo_all_<place>_<off|on2>` under `build/rrtest/` (the `_on` runs without `2` had no smooth vehicles and are not used).

| Run | Frame avg / p99 | Fence wait | Draws | Triangles | Tessellated draws | CPU in draws | World raster (GPU) | RT scene | RT total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Islands `islands_beach_n`, off | 4.56 / 4.7 ms | 3.42 ms | 192 | 4281 | 0 | 0.362 ms | 0.618 ms | 0.12 ms | 3.69 ms |
| Islands `islands_beach_n`, on | 4.57 / 5.3 ms | 3.43 ms | 192 | 5271 | 10 | 0.358 ms | 0.612 ms | 0.12 ms | 3.69 ms |
| Field spawn, off | 6.33 / 6.7 ms | 5.03 ms | 229 | 5178 | 0 | 0.376 ms | 0.979 ms | 0.12 ms | 5.04 ms |
| Field spawn, on | 6.35 / 7.5 ms | 4.94 ms | 229 | 20674 | 9 | 0.415 ms | 0.990 ms | 0.12 ms | 5.06 ms |
| rock close-up, off | 6.74 / 7.3 ms | 5.76 ms | 127 | 3702 | 0 | 0.250 ms | 1.640 ms | 0.08 ms | 4.84 ms |
| rock close-up, on | 6.03 / 6.2 ms | 5.05 ms | 127 | 4722 | 25 | 0.252 ms | 2.024 ms | 0.08 ms | 3.77 ms |
| wall foot, off | 6.57 / 6.7 ms | 5.44 ms | 197 | 3566 | 0 | 0.348 ms | 1.471 ms | 0.12 ms | 4.83 ms |
| wall foot, on | 6.61 / 6.8 ms | 5.41 ms | 198 | 15675 | 1 | 0.383 ms | 1.491 ms | 0.13 ms | 4.84 ms |
| vehicles, off (second run; the first had p99 8.9 ms and CPU in draws 0.829 ms) | 6.23 / 7.0 ms | 4.35 ms | 396 | 10462 | 0 | 0.653 ms | 1.129 ms | 0.13 ms | 4.75 ms |
| vehicles, on | 6.39 / 7.1 ms | 4.22 ms | 479 | 87904 | 12 | 0.839 ms | 1.190 ms | 0.20 ms | 4.84 ms |

- GPU: rock displacement at 100 cm costs +0.384 ms world raster at the close-up (70 cm: +0.346 ms), the level 2 vehicles +0.061 ms world raster and +0.07 ms RT scene at the vehicle row, clutter +0.020 ms at the wall foot; Islands and Field within noise (-0.006 / +0.011 ms). Sum of the worst cases 0.535 ms of 2 ms; they come from different views, so no frame pays all of it. The rock close-up frame is again faster with displacement on (relight rays and filter, see "Rock displacement (RockDisplacement)").
- CPU on Islands: `CPU in draws` -0.004 ms, within noise (0 of 0.2 ms). Outside the budget's place: +0.186 ms at the vehicle row (83 more draws, level 2 hub triangles, as td-9497d7 measured), +0.039 ms at the Field spawn, +0.035 ms at the wall foot.
- Default look (step 3): `capture-set td-5f6370_geo_final -- REF` against `geo_main_rt` differs over the noise in almost every view, but main has 42 commits since that baseline (`ec1f6733`: sorting pool, headlights, grass shadow maps without RT, clutter colour), so the check was made on this exe alone: defaults (`geo_final`, `geo_final_nort`) against all three off (`geo_alloff`, `geo_alloff_nort`), noise pair `geo_final` / `geo_final_noise` (at most mean 0.042, `fall_side`). Over the noise only ground clutter: rubble at wall and cliff feet (`geo_isl_nod_wall_foot` RT mean 2.78 / 10.1 % of pixels over 8/255, `islands_foliage` 1.65, `geo_isl_gdi_wall_foot` 1.30, `islands_shadow_wall` 1.08; non-RT `geo_isl_nod_wall_foot` only 0.47, because without RT that wall foot lies in the sun shadow map and the rubble is dark there) and sparse pebbles on soil in the Field, effect and firing views (0.01 to 0.88); heatmaps show nothing else (`final/side_by_side/`, off left, on middle, heatmap right). Smooth vehicles count as off in capture runs (`geo_final_nosv` with `--smooth-vehicles off` is identical to `geo_final`) and rock displacement needs Bump maps, so neither changes the default captures. Interiors: RT at most mean 0.022 (barracks, outside visible through the doors; refinery corridor 0.010 with max 7 levels and no pixel over 8/255), non-RT only the two barracks door views.
- Copies: `~/renegade-captures/td-5f6370/` (`final/` diff reports and side-by-sides, `bench_summary.md`, `run_all.sh`, `run2.sh`, `run3.sh` and logs). The image sets stay under `build/rrtest/` (disk nearly full).

## Ground clutter (GroundClutter) (2026-12-27)

GEO-01 (`docs/RHI_DESIGN.md` "Ground clutter"): the scatter probe as an option, chunks capped at 25 cm across, three rubble shapes, density low/high. Cross build of branch `td/td-d3291a` at `7c04fca9` for the benches and live checks (before the rebase onto the colour fix; the colour does not change cost) (exe `renegade_td-d3291a_gc.exe`), reference settings, `OPENW3D_GROUND_CLUTTER_LOG=1`, benches 60 s, RT on; "off" rows are the same exe with `--ground-clutter off`. The worst-case place is the `geo_isl_gdi_wall_foot` camera (`-82 62 1.2` looking at `-88 68 0.2`). Runs `td-d3291a_geo01_<islands|wallfoot|field>_<on|off>` under `build/rrtest/`.

| Run | Frame avg / p99 | Fence wait | Draws | CPU in draws | World raster (GPU) | RT total | Clutter drawn / draws | Clutter CPU (cull, record) | Clutter GPU | Instances | Planting |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---|
| Islands `islands_beach_n`, on | 4.50 / 5.1 ms | 3.38 ms | 192 | 0.330 ms | 0.57 ms | 3.68 ms | 0 / 0 | 0.001 ms | 0.000 ms | 36 416 | 164 frames, median 1.00, max 1.02 ms |
| Islands `islands_beach_n`, off | 4.50 / 4.7 ms | 3.41 ms | 192 | 0.339 ms | 0.57 ms | 3.68 ms | | | | | |
| Islands wall foot, on | 6.46 / 6.6 ms | 5.31 ms | 197 | 0.349 ms | 1.38 ms | 4.79 ms | 7195 / 2 | 0.010 ms | 0.027 ms | 36 621 | 91 frames, median 1.00, max 1.07 ms |
| Islands wall foot, off | 6.44 / 7.3 ms | 5.33 ms | 197 | 0.337 ms | 1.36 ms | 4.79 ms | | | | | |
| Field spawn, on | 6.24 / 6.6 ms | 4.88 ms | 231 | 0.394 ms | 0.91 ms | 5.05 ms | 1099 / 2 | 0.008 ms | 0.006 ms | 7909 | 29 frames, median 1.00, max 1.03 ms |
| Field spawn, off | 6.24 / 6.9 ms | 4.97 ms | 230 | 0.367 ms | 0.89 ms | 5.04 ms | | | | | |

- Cost: the clutter pass is at most 0.027 ms GPU (wall foot) and 0.010 ms CPU; frame times and `CPU in draws` differ on minus off by run-to-run noise only (Islands -0.009 ms, wall foot +0.012 ms, Field +0.027 ms in `CPU in draws`, one run each). Budget row above. As in the probe, the beach view has no clutter in view.
- Planting stays within its 1 ms budget: the largest planting time of one frame is 1.07 ms (wall foot), against steady CPU of 0.010 ms once planted.
- Captures (`capture-set td-d3291a_geo01_<before|after|nort_before|nort_after>`, `--only geo_islands geo_field geo_snow islands field snow`, before = `--ground-clutter off`; `td-d3291a_geo01_low` with `OPENW3D_GROUND_CLUTTER_DENSITY=1`): `diff-set` before/after against the noise pair of the baseline above is over the noise in every view but `islands_beach_n` (identical), RT and non-RT; largest means `geo_isl_nod_wall_foot` 0.49, `geo_snow_pillar` 0.39, `geo_fld_bumps` 0.25. The capture sets were taken again after the rebase onto the colour fix (td-555503), same exe as the benches otherwise.
- By eye (side-by-sides `~/renegade-captures/td-d3291a/side_by_side/`): clearly visible rubble at the wall foot of `geo_fld_rock_lamp` (RT and non-RT, at night) and ice-coloured chunks on the floor and at the pillar's foot in `geo_snow_pillar`, with varied shapes; at `field_shadow_wall` the rubble takes the gravel's colour and brightness and is visible but subtle; low density visibly thinner. On Islands (`geo_isl_gdi_wall_foot`, `geo_isl_nod_wall_foot`, `geo_isl_gdi_corner`) the wall feet are grass, the grass is 0.38 to 0.40 m tall and the 25 cm chunks are hidden in it (0.08 to 0.9 % of pixels change); fixed by cutting the grass short there ("Ground clutter: short grass at wall feet"). A first version with sizes mostly at the small end (8 to 10 cm, r squared) was faint even on bare ground; sizes are now mostly near the cap.
- Colour (td-555503, on main before this change): no dark mulch on the ice and no bright chunks at night without RT any more; the price is lower contrast where the rubble lies on gravel of its own brightness. A first capture run without the colour fix (dark grey chunks on ice, bright at night) made the clutter stand out more.
- Live (`live-check`, validation on, Field `field_shadow_wall`): GroundClutter on and off and the density apply in 0.4 to 1.3 ms with no validation errors; six on/off round trips leak nothing. Off matches a fresh start exactly; on and density low and Grass back on (with clutter on) differ from a fresh start by 0.7 to 0.9 % of pixels (mean 1.7), all of it clutter chunks in other places: where an instance lands depends on the order in which walls and ground surfaces are first seen (a surface's random stream is shared by its own scatter and its wall band), and a live re-plant sees them in a different order than a level start. The look is the same; `live-check` reports `match` false for density and Grass because their fresh pairs had zero noise.
- Copies: `~/renegade-captures/td-d3291a/` (`baseline/`, `before/<rt|nort>`, `after/<rt|nort|low>`, `rendiff/<rt|nort|main_rt_vs_after|main_nort_vs_nort_after>`, `bench/<run>/` with `summary.json` and the Vulkan log, `live/`, `side_by_side/`).

## Ground clutter: short grass at wall feet (2026-12-27)

`docs/RHI_DESIGN.md` "Ground clutter: short grass at wall feet". Cross builds of this change: after `renegade_td-31b5c8_after.exe`, before `renegade_td-31b5c8_before.exe` = the same tree with `grass.vert` of main (the cut is computed but not applied, so the look is main's). Reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults`, `capture-set --only geo_islands islands geo_field field`, RT and non-RT (`--rt-shadows off --rt-ao off --rt-reflections off --rt-gi off --rt-relight off`); runs `td-31b5c8_<before|before2|after|nort_before|nort_after>`.

- `diff-set` before/after (noise pair before/before2 is bit-identical): the grassy Islands views change, largest `geo_isl_nod_wall_foot` mean 2.58 / 9.3 % of pixels (non-RT 2.94 / 8.0 %), `geo_isl_gdi_wall_foot` 1.29 / 3.4 %, `islands_foliage` 1.63 / 4.5 %, `islands_shadow_wall` 1.06 / 2.6 %; Field (gravel, little grass at walls) at most 0.034 mean, rock-only and sky views identical.
- By eye (`~/renegade-captures/td-31b5c8/side_by_side/`): at `geo_isl_nod_wall_foot` the rubble along the wall is now clearly visible where before only tall grass stood, RT and non-RT; from mid distance (`islands_shadow_wall`) the band reads as a short trampled strip along the wall with a soft edge.
- Cost: on the GPU one multiply per blade vertex. CPU: one hash lookup per tuft at planting, and a pass over the grass cells near new walls when walls turn up after the grass (most walls come with the ground in the same frame, before planting starts). Not benched; a live GroundClutter Apply re-cuts all grass near walls in the frame after it.
- Copies: `~/renegade-captures/td-31b5c8/` (`before/<rt|rt2|nort>`, `after/<rt|nort>`, `rendiff/<rt|nort>`, `side_by_side/`).

## Grass: a fringe on the foot of green rock walls (2026-12-30)

`docs/RHI_DESIGN.md` "Grass: a fringe on the foot of green rock walls". Captures with the player's settings (ray tracing, DLSS, 3440x1440 from 2293x960) and `OPENW3D_HD_TEXTURES=1`; the counts are the last `OPENW3D_GRASS_LOG` line of each run. The grass pass times are from the log of single capture runs; benched in "Regression batch 4": M01 gorge +0.14 ms a frame, the Field ledge and the Islands foliage view +0.03.

| Map | Tufts planted before | after | change | Grass pass before | after |
|---|---:|---:|---:|---:|---:|
| M01 (gorge views) | 370260 | 386118 | +4.3 % | 0.22 ms | 0.28 ms |
| C&C_Field | 648647 | 680147 | +4.9 % | 0.12 ms | 0.15 ms |
| C&C_Islands | 728205 | 729470 | +0.2 % | 0.17 ms | 0.18 ms |

- By eye (`~/renegade-captures/td-046995/side_by_side/`): in the M01 gorge the bald strip in front of both walls is gone and the blades go on up the green foot, thinning out before the bare rock (`m01_gorge_south_close` 23 % of pixels changed, `m01_gorge_in` 11 %). On Field and Islands the hard lines on grassy ledges are filled (`field_ledge_e` 3.6 %, `islands_top` 4.8 %); in front of Islands' bare rock the grass is as before (`islands_foliage`, `islands_rock_foot` below 0.5 %).
- CPU: planting a layer's fringe took at most 4.5 ms (Field), spread over frames by the planting budget. Memory: 4 bytes more per tuft (1.5 to 3 MB).
- Copies: `~/renegade-captures/td-046995/` (`before/`, `after/`, `rendiff/`, `side_by_side/`, `views/`).

## Ground clutter: nothing on narrow strips (2026-12-27)

`docs/RHI_DESIGN.md` "Ground clutter: nothing on narrow strips". The line of rocks high on the cave wall in `geo_snow_pillar` (C&C_Glacier_Flying) lay on the sloped top of a thin rock fin (0.85 m wide, rising from 1 to 8 m between two walls of `l02_mnt02`), seen from the cave floor only where they poked over its edge. Cross build of branch `td/td-5ec940`; before is the same tree with `vk_scatter.cpp` and `vk_scatter_place.h` of main, same exe name, reference settings, RT on (runs `td-5ec940_before`, `td-5ec940_after3` under `build/rrtest/`, entries `geo_snow`, `snow`, `geo_field`, `geo_islands`).

| Map | Instances before | after | change |
|---|---:|---:|---:|
| C&C_Glacier_Flying (`geo_snow`) | 125 371 | 121 489 | -3.1 % |
| C&C_Field (`geo_field`) | 36 748 | 36 673 | -0.2 % |
| C&C_Islands (`geo_islands`) | 134 734 | 133 334 | -1.0 % |

- By eye: the chunks on the fin in `geo_snow_pillar` are gone (`side_by_side/geo_snow_pillar_fin_crop.png`); open ground and wall feet look the same. Every view changes a little (largest mean 0.34, `snow_ground_closeup`; 1.3 % of pixels): an instance left out no longer draws from the surface's random stream, so the instances after it lie elsewhere at the same density.
- Where it bites (diagnostic build that paints skipped instances magenta, `paint/`): on Glacier the tops of the narrow walls and rims between cave floor and corridors and thin rock ridges; on Islands rock ridges outside the play area. No wall-foot rubble.
- A first version took a wall as dropping when its part nearest a spot 0.5 m above the point was low. Leaning walls sunk into the floor (Islands tunnels) passed that, and 1 626 wall-foot rubble instances on Islands were lost (`strip_views/crop_-130_-20.png`); the wall's part near the point, clipped to a square, fixed it.
- Cost: one wall-cell lookup per candidate at planting, counted in the planting work (budget unchanged, 1 ms per frame). No GPU change.
- Copies: `~/renegade-captures/td-5ec940/` (`before/`, `after/`, `rendiff/` with `summary.md`, `side_by_side/`, `paint/`, `strip_views/`, `diag/` with the logs and the diagnostic patch; `*_first_attempt` is the first version).

## Smooth vehicles (SmoothVehicles) (2026-12-27)

GEO-02 (`docs/RHI_DESIGN.md` "Smooth vehicles"): the subdivision probe as the HD generator's `make_hd.py --meshes 1|2` (`setup/hd/hd_meshes.py`) and the game option `SmoothVehicles`. Cross build of branch `td/td-986219` at `506ab452` (exe `renegade_td-986219.exe`), reference settings, benches 60 s, RT on; "off" rows are the same exe with `--smooth-vehicles off`, the files generated into the rrtest game folder with `--no-textures`. The worst-case place is the `geo_vehicles` row (five vehicle models from 16 m, `OPENW3D_RT_LOG=1`). Runs `td-986219_geo02_<veh|islands|field>_<off|l1|l2|l2_noskin>` under `build/rrtest/`.

Generation (all 449 vehicle and prop files of `always.dat` / `Always2.dat`): level 1 2.9 s and 44 MB, level 2 5.5 s and 118 MB; 401 files written, 2493 meshes changed; skipped 427 meshes the engine sorts (`"blended"`), 383 collision-only meshes, 13 `dsp_*` skins. Fewer than the probe's 3477 meshes / 141 MB because sorted meshes are now left out.

| Run | Frame avg / p99 | Fence wait | Draws | Triangles | CPU in draws | Copied | World raster (GPU) | RT CPU: skinned copies / BLAS |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| vehicles, off | 6.13 / 6.8 ms | 4.37 ms | 394 | 10433 | 0.621 ms | 1.3 MB | 0.987 ms | 0.018 / 0.034 ms |
| vehicles, level 1 | 6.09 / 6.7 ms | 4.09 ms | 399 | 26044 | 0.706 ms | 1.9 MB | 1.001 ms | 0.027 / 0.037 ms |
| vehicles, level 2 | 6.20 / 6.8 ms | 4.38 ms | 401 | 86469 | 0.700 ms | 4.0 MB | 1.018 ms | 0.040 / 0.037 ms |
| vehicles, level 2 without skins | 6.13 / 6.7 ms | 4.09 ms | 398 | 73744 | 0.742 ms | 3.4 MB | 1.016 ms | 0.018 / 0.035 ms |
| Islands `islands_beach_n`, off | 4.52 / 4.6 ms | 3.43 ms | 192 | 4281 | 0.337 ms | 0.6 MB | 0.571 ms | |
| Islands, level 1 | 4.51 / 4.7 ms | 3.42 ms | 192 | 4479 | 0.335 ms | 0.6 MB | 0.570 ms | |
| Islands, level 2 | 4.53 / 4.8 ms | 3.43 ms | 192 | 5271 | 0.340 ms | 0.6 MB | 0.571 ms | |
| Field spawn, off | 6.28 / 6.6 ms | 5.09 ms | 229 | 5183 | 0.345 ms | 0.7 MB | 0.903 ms | |
| Field, level 1 | 6.26 / 7.0 ms | 4.91 ms | 229 | 8276 | 0.381 ms | 0.8 MB | 0.900 ms | |
| Field, level 2 | 6.27 / 7.2 ms | 5.07 ms | 230 | 20866 | 0.355 ms | 1.2 MB | 0.906 ms | |

- Cost: level 2 at the vehicle row +0.031 ms world raster and +0.08 ms `CPU in draws` (8.3 times the triangles, 7 more draws: the render-only copies of the hit meshes); Islands +0.003 ms CPU, Field +0.003 ms GPU. Level 1 is within the noise everywhere. Without the sorted meshes the draw explosion of the probe (2071 draws at level 2) does not happen. Budget row above (level 2, the worse level).
- Skins (Task 2 step 5): vehicle skins at level 2 cost 0.022 ms of RT CPU skinned copies and no BLAS time; `CPU in draws` is within run-to-run noise (0.700 with, 0.742 without). Mammoth driving (`td-986219_geo02_mammoth_motion_<off|l1|l2>`, the sequence of td-3c2d18): no stretching or gaps at the treads at either level (`sidebyside/zoom_mammoth_treads_seq5_off_l1_l2.png`). `skins=True` stays the default.
- Captures (`capture-set td-986219_geo02_<before|nort_before|l1_after|l2_after|l1_nort_after|l2_nort_after>`, `--only geo_vehicles field islands`): every `geo_vehicles` view changes, RT and non-RT; Humvee wheels mean 2.25 (level 1) / 2.38 (level 2), 7.3 / 7.7 % of pixels over 8/255; Mammoth 1.70 / 1.85; medium tank turret 0.72 / 0.84 (non-RT 1.02). `OPENW3D_HD_MESHES_LOG`: all five models loaded their replacements. The Field and Islands views change by mean 0.01 to 0.16 over the baseline noise pair, but two runs of "off" of different exes and sessions (`diff-set geo_main_rt geo02_before`) differ by the same amount (up to 0.24), and the heatmaps show speckle on grass and ground, no vehicle or prop: run-to-run noise, not the meshes.
- By eye (`sidebyside/*_off_l1_l2*.png`, top to bottom off / level 1 / level 2): the Humvee tyres are clearly round; the medium tank turret's plates stay angular with a softer front edge; textures are not smeared. The Nod buggy's tyres stay polygonal: their first pass blends, so the engine sorts them and the generator leaves them out (follow-up td-74b06e, now that td-9198a2 and td-b90689 fixed the sorting pool cost).
- Not done: the play check (drive, shoot at wheels and turrets) and LOD popping (td-09a559).
- Copies: `~/renegade-captures/td-986219/` (`gen/` generation logs and `meshes.json`, `before/`, `after/`, `rendiff/`, `bench/`, `motion/`, `sidebyside/`, `run_all.sh`).

**Sorted meshes with a small blended part (td-74b06e, 2026-12-27).** The generator skipped every mesh the engine sorts, which kept the Nod buggy's tyres polygonal. Of the 790 sorted meshes in the 449 files, 755 are wholly blended (decals, logos, glass, shadow cards, muzzle flashes: flat, nothing to round) and 35 mix opaque and blended triangles in their first pass (`sorted_stats.tsv`). `hd_meshes.py` now subdivides a sorted mesh when at most half of its triangles blend (`blended_share`, `MAX_BLENDED_SHARE`) and it has no static sort level: 33 meshes, the tyres of the Nod buggy, the Nod truck and the mobile artillery (4 to 20 blended hub triangles of 12 to 44) and the medium tank's hatch. The medium tank's gun (62 of 78 blended) and the recon bike's suspension skin (8 of 12) stay. Generation: 2526 meshes changed (was 2493), level 1 3.0 s / 44.2 MB, level 2 5.6 s / 118.7 MB, 401 files. Cross build of `td/td-74b06e` (exe `renegade_td-74b06e.exe`), reference settings, RT on, benches 60 s; "old level 2" is the same exe with files from main's generator. Runs `td-74b06e_*` under `build/rrtest/`:

| Run | Frame avg / p99 | Fence wait | Draws | Triangles | CPU in draws | Copied | RT scene (GPU) |
|---|---:|---:|---:|---:|---:|---:|---:|
| vehicles, off | 6.07 / 6.6 ms | 4.19 ms | 395 | 10450 | 0.66 ms | 1.3 MB | 0.13 ms |
| vehicles, old level 2 (sorted meshes skipped) | 6.15 / 6.8 ms | 4.08 ms | 398 | 85730 | 0.77 ms | 4.0 MB | 0.14 ms |
| vehicles, level 2 | 6.25 / 7.4 ms | 3.84 ms | 773 | 88769 | 1.06 ms | 4.7 MB | 0.20 ms |
| vehicles, level 2, repeat | 6.21 / 7.1 ms | 3.96 ms | 774 | 89091 | 0.99 ms | 4.7 MB | 0.20 ms |
| vehicles, level 1 | 6.10 / 6.8 ms | 4.22 ms | 500 | 26543 | 0.71 ms | 2.1 MB | 0.13 ms |
| Islands `islands_beach_n`, off | 4.51 / 4.7 ms | 3.43 ms | 192 | 4280 | 0.34 ms | 0.6 MB | 0.12 ms |
| Islands, level 2 | 4.52 / 4.6 ms | 3.40 ms | 192 | 5271 | 0.34 ms | 0.6 MB | 0.12 ms |

- Budget (0.2 ms CPU on Islands): no change on Islands (no buggy, truck or artillery in view). Worst case, the `geo_vehicles` row with one buggy close up at level 2: +0.25 ms `CPU in draws` (mean of the two runs) and +0.06 ms RT scene against the old level 2, frame +0.08 ms, still GPU-bound (fence wait 3.9 ms). The 375 extra draws are the buggy's blended hub triangles, 16 times as many at level 2, depth sorted against the translucent wheel shells (`V_WHEEL_xx3`) and split at every switch; level 1 adds 100 draws and +0.05 ms (within the noise of the off run). Follow-up td-9497d7: keep the blended triangles unsplit (split only edges that touch an opaque triangle, as for skins), which should bring the draws back near 400.
- Captures (`capture-set td-74b06e_<old_l2|new_l2|new_l1> --only geo_vehicles`, and `capture td-74b06e_nod_<off|old_l2|new_l2|new_l1>` with the Nod truck and mobile artillery in the medium tank's and mammoth's places): against the old level 2 only the buggy's wheels change (`geo_veh_buggy` mean 0.25, 1.0 % of pixels over 8/255; the buggy in the background of `geo_veh_humvee_wheels` 0.21; the other views 0.01 to 0.07, heatmaps without vehicle shapes). By eye: the buggy's tyres are round instead of polygonal at the silhouette, the hub decal stays in place (`sidebyside/geo_veh_buggy_old_new_l2_zoom.png`, old left); the Nod truck's tyre is rounder too (`sidebyside/nod_truck_wheel_off_old_new_l2_zoom.png`, off / old / new). The mobile artillery's wheels are not in a close view.
- Copies: `~/renegade-captures/td-74b06e/` (`before/`, `after/`, `rendiff/`, `bench/`, `sidebyside/`, `report_l1.json`, `report_l2.json`, `sorted_stats.tsv`, `run_all.sh`).

**Blended hub triangles kept unsplit (td-9497d7, 2026-12-27).** `subdivide()` takes a per-triangle `keep` mask (`blended_tris`, carried from level to level through the parent triangle): an edge gets a new vertex only if one of its copies belongs to an opaque triangle, so blended triangles are split only along edges they share with opaque ones (into two or three, no T-junctions, as for skins). Most hub decals are their own geometry (buggy wheels 1 and 2, every Nod truck wheel, mobile artillery wheels 0 and 1): they keep their 4 triangles at every level. The buggy's top LOD wheels (20 blended of 44) and some artillery wheels and the medium tank's hatch share edges with the tread, and those border triangles are still split. Blended triangles of the mixed meshes at level 2: buggy 1904 -> 512, Nod truck 816 -> 96, mobile artillery 544 -> 160, medium tank 68 -> 26. Generation unchanged (level 2 6.1 s / 118.9 MB, level 1 3.0 s / 44.3 MB). Cross build of `td/td-9497d7` (exe `renegade_td-9497d7.exe`), same settings and `geo_vehicles` bench as above; "old level 2" is main's generator (td-74b06e). Runs `td-9497d7_*` under `build/rrtest/`:

| Run | Frame avg / p99 | Fence wait | Draws | Triangles | CPU in draws | Copied | RT scene (GPU) |
|---|---:|---:|---:|---:|---:|---:|---:|
| vehicles, off | 6.08 / 6.7 ms | 4.28 ms | 395 | 10440 | 0.62 ms | 1.3 MB | 0.13 ms |
| vehicles, old level 2 (blended triangles split) | 6.21 / 7.0 ms | 3.95 ms | 774 | 88801 | 0.99 ms | 4.7 MB | 0.20 ms |
| vehicles, level 2 | 6.20 / 6.9 ms | 3.91 ms | 479 | 88022 | 0.90 ms | 4.2 MB | 0.20 ms |
| vehicles, level 2, repeat | 6.20 / 7.0 ms | 4.25 ms | 479 | 88011 | 0.78 ms | 4.2 MB | 0.20 ms |
| vehicles, level 1 | 6.09 / 6.7 ms | 4.16 ms | 430 | 26437 | 0.70 ms | 2.0 MB | 0.13 ms |

- Draws at level 2 774 -> 479 (level 1 500 -> 430), not back to 398: the remaining extra draws are the buggy's top LOD hub triangles that border the tread. `CPU in draws` 0.99 -> 0.84 ms (mean of the two runs, which spread 0.12 ms), about +0.07 ms against the old level 2 that skipped sorted meshes (0.77 ms in the td-74b06e runs). Islands has no buggy, truck or artillery in view (unchanged by td-74b06e), not rerun.
- Captures (`capture-set td-9497d7_<old_l2|new_l2> --only geo_vehicles`, `capture td-9497d7_nod_<old_l2|new_l2>`): by eye identical, tyres round, hub decal intact, no cracks along the decal (`sidebyside/geo_veh_buggy_old_new_l2_zoom.png`, old left); diff at most 0.46 % of pixels over 8/255 (`geo_veh_buggy`, mean 0.13), the other views 0.25 % or less.
- Copies: `~/renegade-captures/td-9497d7/` (`before/`, `after/`, `rendiff/`, `bench/`, `sidebyside/`, `bench_summary.md`, `run_all.sh`).

## Skin shading (SkinShading) (2026-12-28)

Subsurface scattering on character skin found by the material maps' alpha (`docs/RHI_DESIGN.md` "Skin shading"). Cross build of branch `td/td-eb358b` (exe `renegade_td-eb358b.exe`), version 12 material maps made from the installed set in a hardlinked variant (`OPENW3D_HD_TEXTURES_DIR`), player INI (RT on), `--skin-shading off|on`.

| Scene | Views | Mean error / pixels > 8/255 | By eye |
|---|---|---:|---|
| 24 soldiers on C&C_Field (night: lamps, moonlight) | `close1`, `head`, `near2` (`OPENW3D_CAPTURE_SOLDIERS_AT="56 -36 128"`) | 0.13 / 0.7 % (`head`) | dark grey faces turn warm brown (`night_field_face_off_on.png`) |
| 8 soldiers on C&C_Hourglass (day, sun), RT | `dayface`, `dayface3q`, `daybody` (soldiers at x -15, y -122 .. -108) | 1.4 / 0.4 % | grey-green stone-like faces become warm skin, red on the shaded cheek and jaw (`day_face_center_off_on.png`) |
| same, `OPENW3D_RT=0` | the same | 1.5 / 0.2 % | the same change (`dayraster_face_center_off_on.png`) |
| M01 intro cutscene (`OPENW3D_CAPTURE_CAMPAIGN=1`, frames 200 + 80 n) | 14 frames | up to 6.6 % (timing noise of the intro) | officer's face and raised arm warmer (`cutscene_m01_seq9_off_on.png`) |

The day views' mean error over the whole frame is cloud animation noise; the pixels over 8/255 lie on the characters. **Cost:** 64 soldiers in view on C&C_Field (`crowd`, `rrtest.py bench --seconds 30`, twice each): 7.89 / 7.89 ms frame average, p99 9.40 / 9.40 ms, CPU in draws 1.36 / 1.35 ms (off / on): noise. Captures `~/renegade-captures/td-eb358b/`.

## Smooth buildings (SmoothBuildings) (2026-12-28)

Bevelled hard edges on the base structures (`docs/RHI_DESIGN.md` "Smooth buildings"), level 1 (25 to 60 cm by the length of the edge). Cross build of branch `td/td-da644b` (exe `renegade_td-da644b.exe`), generated meshes in a test HD folder (`OPENW3D_HD_TEXTURES_DIR`, hard links to the installed set plus a generated `meshes/`; the installed set untouched), only `--smooth-buildings off|on` differs, player INI otherwise (RT on). Captures of the reworked version (after the first review): `~/renegade-captures/td-da644b/r2/` (`before/` off, `after_r4/` the final meshes, `sbs_r4/` side-by-sides with a 1x crop in native pixels of the area that changed most, `rendiff_r4/`; `after/` and `after_r3/` are intermediate steps), views and scripts in `views/` (`islands_close` and `field_close` are corners at 7 m, picked from the shells' long hard edges). The first version's captures are one folder up (`after/`, `sbs/`), with `first_12cm/` and `second_25cm_with_fillets/`.

**Look** (pixels over 8/255 from `rrtest.py diff`, `--grass off --ground-clutter off` so swaying grass does not count):

| Scene | Views | Pixels > 8/255 | By eye |
|---|---|---:|---|
| Corners at 7 m, C&C_Islands (Hand of Nod, refinery, weapons factory, airstrip tower) | 6 | 0.4 to 8.4 % | rounded corners and trims plain at 1x (`sbs_r4/islands_close__isl_c_wep_0.jpg`: the weapons factory's corner and gold trims) |
| Corners at 7 m, C&C_Field (night) | 6 | 0.0 to 4.4 % | visible on the Hand of Nod pillars and Obelisk, darker scene |
| C&C_Islands bases | 7 | 1.1 to 14.1 % | the Hand of Nod's front corner and roof rims rounded (`sbs_r4/islands_bld__isl_hnd_corner.jpg`) |
| C&C_Field exteriors | 7 | 0.4 to 11.5 % | corners and roof edges rounded at a few metres, a softer highlight further away |
| C&C_Field interiors | 9 | 0.3 to 7.0 % | door frames, pillars, console edges rounded, floor joints unchanged |
| C&C_Under | 3 | 1.1 to 1.2 % | distant views, small |

Fixed in the rework: a black slit and cream strips on the Islands Hand of Nod's corner (lightmap UVs read outside their atlas patch, and holes where a strip ended beside a corner that stayed), streaks on a strip half beside a thin trim (both halves now as wide as the narrower side allows). Collision: walking into the GDI power plant's inner wall on C&C_Field stops the soldier at the same place with buildings off and on (x 82.33 to 82.38 in both, `walk/`); a walk into an outside corner was not possible with the test hooks (the console teleport does not run in a capture play).

**Cost**: C&C_Islands, GDI base in view (`views/bench_isl.views`), `rrtest.py bench --seconds 40` (`r2/bench/` is `build/rrtest/td-da644b_bench_r4_{off,on}`; the first version's runs are in `bench/`):

| Run | Frame avg / p99 | Fence wait | Triangles counted | Draws | CPU in draws |
|---|---:|---:|---:|---:|---:|
| off | 7.30 / 8.9 ms | 5.9 ms | 7.2k | 282 | 0.50 ms |
| on | 7.30 / 9.4 ms | 6.0 ms | 10.9k | 284 | 0.45 ms |

- No measurable frame cost: +51 % of the triangles counted in that view (building meshes are small to begin with), the same draws, GPU-bound either way. Files: about 60 MB more at level 1, a few seconds more generation time.

### Campaign buildings (td-d165b9, 2026-12-28)

Smooth buildings on the campaign maps' own buildings, picked by shape (`docs/RHI_DESIGN.md` "Smooth buildings", campaign bullet), level 1, edges over 70 degrees. Exe `renegade_xwin.exe` (main, no game change in this branch), meshes generated into a test HD folder (hard links to the installed set plus `meshes/`), only `--smooth-buildings off|on` differs, `--grass off --ground-clutter off`, player INI otherwise. Captures `~/renegade-captures/td-d165b9/`: `before/` and `after/` per map (M01, M03, M05, M10; 27 views at 7 and 16 m from building corners, eye 1.7 m over the ground under it, `views/`, generated by `genviews.py` from the picked mesh groups), `sbs/` side-by-sides with a 3x crop, `rendiff/`, `noise/` (two off runs of M01). The first set (`r2_ridges_bevelled/`) bevelled edges over 40 degrees like the base structures and smeared the ridged tops of the M03 village walls into streaks.

| map | views | mean error | pixels over 8/255 | noise (two off runs) |
|---|---:|---:|---:|---:|
| M01 (church, compound, guard tower, barn) | 12 | 1.5 to 2.0 | 0.19 to 1.9 % | 0.03 to 0.18 % (one animated view 1.1 %) |
| M03 (Nod tower, refinery, village walls) | 6 | 1.9 to 9.1 | 2.0 to 19 % | |
| M05 (village houses, night) | 5 | 1.3 to 2.8 | 1.3 to 6.4 % | |
| M10 (ruins) | 4 | 1.4 to 1.7 | 0.7 to 1.4 % | |

Bench, M05, two village views, 40 s, two runs each (`bench/`): off 4.84 / 4.75 ms, on 4.82 / 4.79 ms; 12.0k / 12.5k against 12.5k / 12.6k triangles per frame (the bench path passes few buildings). Disk: about 115 MB more at either level; all meshes 254 MB at level 1 (887 files, 26 s on the reference PC) and 381 MB at level 2 (31 s).

## Smooth characters (SmoothCharacters) (2026-12-28)

The character models (`c_*`) through the smooth mesh generator with their own switch (`docs/RHI_DESIGN.md` "Smooth characters"). Cross build of branch `td/td-4d4931` (exe `renegade_td-4d4931.exe`), generated files in test HD folders (`OPENW3D_HD_TEXTURES_DIR`, links to the installed set plus a `meshes/` folder of level 1 or 2; the installed set untouched), `--smooth-vehicles off` in every run so only the characters change, RT on (the player's INI). Captures, side-by-sides, rendiff reports, bench summaries and scripts: `~/renegade-captures/td-4d4931/`.

**Crease settings.** First captures with the vehicles' settings (crease 35 degrees, lone-fold ratio 0.5) changed almost nothing by eye: on the minigunner body 300 of 811 welded edges bend more than 35 degrees and the lone-fold rule takes 228 more, so about two thirds stay hard (bend percentiles 50/75/90: 21/53/78 degrees; Havoc 25/57/80). Variants on the same soldiers (`experiments/`, `sidebyside/var_*`, `nopn_*`): crease 65 or 80 degrees with the fold rule off; 80 rounds the helmet dome, shoulders and forearms visibly, so characters use `CHARACTER_CREASE_DEG` 80, `CHARACTER_FOLD_RATIO` 0. Generation: 314 of the 465 `c_*` files written (the rest are animations and hierarchies), 538 meshes, 30 MB at level 1, 82 MB at level 2, about a second more of the generator's 4 / 9 s.

**Look** (Smooth silhouettes off unless said; pixels over 8/255 from `rrtest.py diff`, `rendiff/`):

| Scene | Views | Off vs level 1 | Off vs level 2 | By eye |
|---|---|---:|---:|---|
| 64 soldiers on C&C_Field (`OPENW3D_CAPTURE_SOLDIERS=64`, `_AT="56 -36 128"`), multiplayer crowd | `crowd 64 -46 3.5 54 -33 1.0` | 0.3 % | 0.4 % | silhouettes only, small at that size |
| same, close up | `close1`, `head` (1.2 m and 0.8 m from the front row) | 2.7 %, 3.6 % | 3.2 %, 4.3 % | helmet dome round instead of faceted, chin and shoulders round, pouch corners softer (`sidebyside/head_soldier_off_l1_l2.png`, `close1_soldier_off_l1_l2.png`) |
| same, player INI (Smooth silhouettes on) | `close1`, `head` | 3.8 %, 5.0 % | | PN triangles already round the stock helmet's outline; the change is mostly shading and the inner edges, small by eye (`pn_on_head_off_l1.png`) |
| M01 intro cutscene (`OPENW3D_CAPTURE_CAMPAIGN=1`, frames 900, 950, 1000) | Havoc and soldiers at 2-4 m | 7.7 % | 7.9 % | raised arm, shoulders and cap rounder (`cutclose_seq0_soldier_off_l1_l2.png`); part of the difference is animation timing, the cutscene does not repeat exactly |
| soldiers in action (`_ANIM="H_A_A0A1,H_A_DIV1,H_A_CRESENTKICK,H_A_BODYSLAM"`, sequence 90-115) | `close1` | | 7.4 % | no stretching or cracks at hips, shoulders, elbows in running, diving and kicking poses (`motion_runner_seq2_off_l2.png`, `motion_diver_seq2_off_l2.png`) |

**Cost**: the crowd above in action (`OPENW3D_CAPTURE_SOLDIERS_MOVE="3 2"`), view `crowd`, `rrtest.py bench --seconds 40`, `--upscaler dlss --render-scale 0.67`, player INI (RT on, Smooth silhouettes on: 409 tessellated draws), `OPENW3D_RT_LOG=1`, two runs each (`bench/`):

| Run | Frame avg / p99 | Fence wait | Triangles | CPU in draws | Copied | RT scene |
|---|---:|---:|---:|---:|---:|---:|
| off | 7.59 / 9.7, 7.62 / 9.0 ms | 3.9 ms | 67k | 1.43 / 1.41 ms | 5.7 MB | 0.175 ms |
| level 1 | 7.83 / 8.5, 7.87 / 9.2 ms | 2.7 ms | 181k | 2.55 / 2.56 ms | 11.8 MB | 0.234 ms |
| level 2 | 9.27 / 10.7, 9.19 / 10.5 ms | 0 | 600k | 5.72 / 5.69 ms | 32.7 MB | 0.415 ms |

- Level 1 (the setup's default): +0.25 ms frame, +1.1 ms CPU in draws at 64 animated soldiers in view (the skin deformation and copies of 2.7 times the triangles; about 0.02 ms per soldier); still GPU-bound (fence wait 2.7 ms). Level 2: CPU-bound, +1.6 ms frame, +4.3 ms CPU in draws, 33 MB copied a frame. The crowd is a worst case; a multiplayer view rarely has more than a dozen soldiers close. Level 2 for characters is worth it only on fast CPUs; the setup's level applies to vehicles and characters alike, and SmoothCharacters can be switched off on its own.
- Triangles per character are below td-dbe865's all-edges probe (crowd level 2: 830k there, 600k here) because two-bone edges stay unsplit (td-3c2d18).

## Rock displacement (RockDisplacement) (2026-12-27)

GEO-03 (`docs/RHI_DESIGN.md` "Rock displacement"): the displaced-rock probe as the option `RockDisplacement` with the height `RockDisplacementHeight` (default 70 cm). Cross build of branch `td/td-95cb3b` at `1c3231fd` (exe `renegade_td-95cb3b.exe`), reference settings plus `--bump-maps on` (the relief is part of Bump maps, off at code defaults), benches 60 s, RT on; "off" rows are the same exe with `--rock-displacement off`. Worst-case place: `geo_isl_rock_close` (camera `-35 -105 8` looking at `-35 -56 8`). Runs `td-95cb3b_*` under `build/rrtest/`.

| Run | Frame avg / p99 | Fence wait | Draws | Tessellated draws | CPU in draws | World raster (GPU) | Relight rays / filter | RT total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Islands `islands_beach_n`, off | 4.56 / 4.7 ms | 3.42 ms | 192 | 0 | 0.356 ms | 0.612 ms | 0.17 / 0.32 ms | 3.69 ms |
| Islands `islands_beach_n`, on | 4.57 / 4.8 ms | 3.46 ms | 192 | 10 | 0.350 ms | 0.615 ms | 0.17 / 0.32 ms | 3.70 ms |
| Field spawn, off | 6.35 / 7.0 ms | 4.92 ms | 229 | 0 | 0.411 ms | 0.989 ms | 0.51 / 0.42 ms | 5.06 ms |
| Field spawn, on | 6.35 / 7.3 ms | 4.99 ms | 229 | 9 | 0.395 ms | 0.988 ms | 0.51 / 0.42 ms | 5.05 ms |
| rock close-up, off | 6.75 / 6.9 ms | 5.76 ms | 127 | 0 | 0.255 ms | 1.673 ms | 0.70 / 0.60 ms | 4.84 ms |
| rock close-up, on | 6.06 / 6.8 ms | 5.08 ms | 127 | 25 | 0.252 ms | 2.019 ms | 0.17 / 0.22 ms | 3.80 ms |

- Cost: +0.346 ms world raster where rock fills the screen, +0.003 ms at the Islands beach, none at the Field spawn (as the probe: +0.35 ms). CPU within noise (Islands -0.006 ms, counted as 0). Budget row above.
- The close-up frame is faster with displacement on, because the relight rays and filter take 0.17 / 0.22 ms instead of 0.70 / 0.60 ms there (the probe's 30 s runs showed the same, then put down to run-to-run variation; reproduced here, so systematic). Cause not found; a guess: relight rays start from the depth buffer, which with displacement lies up to 70 cm outside the traced (undisplaced) rock, so rays leave the rock at once instead of grazing it. Not visible as an error in the RT side-by-sides; the world raster cost above is what the budget counts.
- Captures (`capture-set td-95cb3b_geo03_<before|after|after_noise|nort_before|nort_after>`, `--only geo_islands geo_field geo_snow islands field snow`): the rock views far over the noise as in the probe (RT `islands_cliff_rock` mean 14.4 / 54.5 % of pixels over 8/255, `geo_isl_rock_close` 13.5, `islands_foliage` 11.2, `geo_isl_rock_grass` 8.7, `geo_isl_rock_sea` 7.6, `islands_shore_water` 5.5, `geo_isl_rock_sky` 4.2, `islands_sky_sun` 3.8; non-RT about the same, `islands_cliff_rock` 13.1); Field rock views 1 to 3 (`geo_fld_rock_lamp` 2.9), snow within noise. The noise pair is pixel-identical, so tiny changes elsewhere (Field views without rock close by, 0.001 to 1.1, `field_nod_shadow_corner` the largest) are flagged too; probably distant rock and RT light bounced from it (not checked view by view).
- By eye (`side_by_side/rt_<view>.png`, `nort_<view>.png`, before above, after below): lumpy outlines of the rock arch and its foot bulging over the path (`islands_sky_sun`), the sea rock's right edge (`geo_isl_rock_sky`), real bumps with occlusion on the close faces (`geo_isl_rock_close`, `islands_cliff_rock`). Clearly visible. Heights 35 / 70 / 100 cm (`heights_*_35_70_100.png`, `OPENW3D_ROCK_DISPLACEMENT_HEIGHT`): 35 against 100 mean 11.9 at the close-up, 4.6 at `geo_isl_rock_sky`; the sea rock's outline grows visibly from row to row.
- Default look (`td-95cb3b_geo03_default` vs `_default_off`, reference settings without `--bump-maps on`): every view at most mean 0.010, as run noise elsewhere. No tessellation (`OPENW3D_NO_TESSELLATION=1`, `--bump-maps on`) against `geo03_before`: at most mean 0.012; the log says "Rock displacement could not be turned on".
- Validation (Khronos layer 1.4.370 forced through the host loader, `docs/RHI_DESIGN.md` "World-phase boundaries: by-eye and validation checks"; logs `validation/*.txt`): 0 errors with displacement on, off and without tessellation, and in every live check; only the known `Undefined-Value-ShaderOutputNotConsumed-DynamicRendering` warning (10 per run). In the live checks the log file holds the last of the four runs.
- Live (`live-check`, view `geo_isl_rock_close`, `OPENW3D_BUMP=1` where Bump maps must stay on): off->on matches a fresh start (mean 0.03) with apply 0.2 ms; on->off (0.2 ms), height 70->100 cm (no apply at all, as intended) and Bump maps on->off (19 ms) each show the switch (visible) and land at mean 1.2 to 1.3 / max 15 against a fresh start, below 8/255 on 99.998 % of pixels. Not caused by the displacement: the unrelated Filmic on->off on the same view lands at the same 1.28 / max 15, and the height check on a rock-free map (`geo_snow_wall_close`) matches (0.012). Bump maps off->on matches (0.03).
- Popping and swimming: 14 views 1.5 m apart from 40 m to 20 m in front of the close-up cliff (`fine.views`, the fade range 22 to 36 m): the change from one step to the next is the same with displacement on and off (12.6 to 19.6 against 13.1 to 19.6 mean), no step stands out; the effect against off grows smoothly from 5.2 at 40 m to 10.3 at 20 m. The checked-in line `tests/render/visual_set/geo_islands_steps.views` (40, 25, 15, 10, 5 m): mean 5.2, 8.3, 10.0, 9.7, 11.4 against off. Stills only; no capture while moving.
- Copies: `~/renegade-captures/td-95cb3b/` (`before/`, `after/`, `rendiff/`, `bench/`, `side_by_side/`, `heights/`, `default/`, `notess/`, `live/`, `rt_corner/`, `steps/`, `validation/`, `vklayer/`, the run scripts and views files).

## Geometry probe 2: offline subdivision of round meshes (2026-12-27)

Can offline subdivision on the player's PC (spec `docs/specs/visual-geometry.md`, decision 5) add visible roundness? Probe script `tools/geometry/subdiv_probe.py` (now `setup/hd/hd_meshes.py`; Loop subdivision, creases at dihedral angles over `--crease-deg` 35 and at authored normal splits, UV seams kept, normals recomputed per smoothing group; reads the `.w3d` files from the player's archives at run time, writes loose files outside git), staged into the game folder only for the run with `rrtest.py capture|capture-set|bench --stage-dir`. Exe `renegade_td-0ece2d.exe` for before and after (the deployed main exe lacks the `geo_vehicles` model row), reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults`. Runs `td-e63a1b_*` under `build/rrtest/`.

**Collision first:** of the 213 meshes of the five `geo_vehicles` models, 120 carry a collision flag (all `0x20`, projectile: every hull, turret, wheel and barrel of the visible LODs is also the mesh shots hit), 53 are skinned (treads, suspension) and 2 camera aligned (muzzle flashes). With the strict rule (collision meshes never replaced) only 38 small meshes change: logos, seats, wheel shadow quads. The probe therefore has `--split-collision`: the collision mesh stays byte for byte as it was, only `W3D_MESH_FLAG_HIDDEN` added (`MeshClass::Cast_*` ignore the hidden flag, so hit tests see the same mesh), and a subdivided render-only copy is added beside it to every HLOD level that used it, on the same bone. Map terrain cannot use this: staging Field's `mp_field.w3d` split this way (235 of 240 meshes collision, 6.3 MB) hid the whole level, since the level places its meshes by themselves and not through the file's HLOD (run `td-e63a1b_subdiv`, copied as evidence). Map rocks, building shells and pipes of the multiplayer maps are all in such terrain files, so this probe cannot touch them.

| Set (`geo_vehicles`) | Mean err | > 8/255 | Seen in the side-by-sides |
|---|---:|---:|---|
| full Loop, level 2 (`td-e63a1b_subdiv2`) | 0.62-6.42 | 2.0-15.3 % | Tyre outlines rounder, but textures swim: wheel hubs, doors and the Mammoth's track pods smeared, window corners rounded. Unusable. |
| normal-only, level 2 (`td-e63a1b_subdiv_n`, default of the script) | 0.39-2.72 | 1.1-8.5 % | Humvee and buggy tyres clearly round instead of 8- or 10-sided, hub and door textures unchanged. The medium tank's turret front and other angular armour plates (dihedrals under 35 degrees) are softened into a bulge: wrong for those shapes. Mammoth pods keep their shape with slightly smoother shading. |
| Smooth silhouettes on, no subdivision (`td-e63a1b_pn`) | 0.25-1.55 | 0.7-4.0 % | PN rounds shading and inner surfaces a little, but the tyre outlines stay as polygonal as before (side-by-side `sidebyside/pn_vs_subdiv_humvee.png`: PN above, subdivision below); subdivision is the clearly visible way to round silhouettes. |

- Normal-only: Loop's new positions are kept only along the vertex normal (edge points along the mean of their ends'), so flat parts keep every vertex where the texture maps it and only curved parts round; classic Loop is `--full-loop`.
- `geo_field` (before2 vs subdiv_n): every view within 0.018 mean error, `geo_fld_rock_close` identical: the staged rock and pipe props (`dsp_rock1-5`, `dsp_*pipe*`, `dsp_tibtank`) and `mgref_ag_1`, `mgwep_ag_1` are not in those views; Field's rocks, pipes and buildings are terrain (above).
- Buildings on purpose (`mgref_ag_1`, `mgwep_ag_1`, 48 and 68 triangles of exterior trim, no collision flags): written, but not in view, so not judged here.

**Cost.** Bench at the `geo_vehicles` setup (Field, the five models in a row, camera at the first view of `geo_vehicles.views`, 30 s):

| Run | Frame avg / p99 | Fence wait | Draws | Triangles (world pass) | CPU in draws | World raster (GPU) | RT total |
|---|---:|---:|---:|---:|---:|---:|---:|
| before (`td-e63a1b_bench_before`) | 6.27 / 8.5 ms | 1.91 ms | 488 | 10844 | 0.74 ms | 1.04 ms | 4.91 ms |
| level 1 normal-only, split (`td-e63a1b_bench_subdiv_l1`) | 50.2 / 53.4 ms | 0-2 ms | 652 | 17120 | 1.23 ms | | 6.30 ms |
| level 2 normal-only, split (`td-e63a1b_bench_subdiv`) | about 500 ms (game step clamped at 200 ms, no play frames counted) | | | | | 1.38 ms | 9.58 ms |

- The staged models make the game CPU-bound far outside the draw calls: about 48 ms per frame at level 1 (the fence wait drops to zero, `CPU in draws` is only 1.2 ms). Found and already fixed on main, see "Where the 48 ms went" below.

**Where the 48 ms went (2026-12-27).** RT kept-skin BLAS builds on the CPU, fixed by commit `1267af06` ("RT skin refit: keep only dynamic draws whose key comes back next frame"), which landed after the probe. With `OPENW3D_RT_LOG=1`, a build of the parent of that commit (`td-415272_subdiv_l1_pre`, 50.6 ms) logs `BLAS builds 47.5 ms/frame` of CPU and about 256 BLAS built per frame with only 384-448 triangles between them (283-295 of them dynamic), 8171 kept: tiny dynamic draws whose key is new every frame, each made a kept skin that lived until the 30-frame eviction. The renderer's own counter accounts for the whole frame, so no sampling profiler was needed. Where the draws come from: 64 of the subdivided render meshes have an alpha-blended pass (logos and decals with SRC_ALPHA / ONE_MINUS_SRC_ALPHA, glass and window passes, the decal pass of the buggy's wheels, the medium tank's gun). Those meshes are sorted (`SortingRendererClass`): `Flush_Sorting_Pool` puts all overlapping sorted meshes into one pool, sorts their triangles by depth and issues a new draw at every switch from one mesh's triangles to another's, each draw with that mesh's whole vertex range, from the dynamic vertex buffer. Four or sixteen times as many triangles on decals that lie close together interleave far more, so the pool splits into hundreds of draws of one or two triangles. That is also where the extra draws come from (the hidden collision originals are not drawn). Bench as above with `OPENW3D_RT_LOG=1` (runs `td-415272_*`, copies in `~/renegade-captures/td-415272/bench/`):

| Run | Exe | Frame avg / p99 | Fence wait | Draws | Triangles | CPU in draws | Copied | RT CPU: skinned copies / BLAS builds |
|---|---|---:|---:|---:|---:|---:|---:|---:|
| before (`pre_before`) | parent of `1267af06` | 6.20 / 7.0 ms | 1.93 ms | 488 | 10844 | 0.77 ms | 1.6 MB | 0.05 / 2.48 ms |
| level 1 (`subdiv_l1_pre`) | parent of `1267af06` | 50.6 / 58.3 ms | 0 | 836 | 21410 | 1.26 ms | 4.3 MB | 0.22 / 47.5 ms |
| before (`main_before`) | main `1267af06` | 6.22 / 7.0 ms | 4.30 ms | 488 | 10844 | 0.74 ms | 1.6 MB | 0.05 / 0.14 ms |
| level 1 (`main_l1`) | main | 6.28 / 6.9 ms | 3.41 ms | 843 | 21563 | 1.30 ms | 4.4 MB | 0.19 / 0.39 ms |
| level 2 (`main_l2`) | main | 8.31 / 8.8 ms | 0 | 2071 | 63476 | 4.97 ms | 34.2 MB | 1.97 / 1.83 ms |
| level 2, blended meshes not subdivided (`main_l2_noblend`) | main | 6.44 / 7.8 ms | 4.56 ms | 491 | 59994 | 0.77 ms | 3.2 MB | 0.04 / 0.12 ms |

- The old probe exe `renegade_td-0ece2d.exe` with the same staged files still runs 47.9 ms (`subdiv_l1_oldexe`); its draw counter reads lower (650) than later builds for the same scene, so compare draws only within one exe.
- Before the fix even the unmodified vehicles cost 2.5 ms of CPU BLAS builds per frame (`pre_before`), now 0.14 ms.
- On main, level 1 costs 0.06 ms per frame, inside the noise. Level 2 is still CPU-bound (+2.1 ms, fence wait 0): five times the draws, 34 MB copied per frame (each pool draw copies its mesh's whole vertex range) and 3.8 ms of RT CPU work for the per-draw dynamic geometry. All of it comes from the sorted meshes: with the 64 blended meshes left unsubdivided (`main_l2_noblend`, a throwaway variant of the probe kept as `~/renegade-captures/td-415272/subdiv_probe_skip_blended.py`), draws, copies and CPU are back at the before values, with 5.5 times the triangles for +0.2 ms GPU-bound frame time. Not subdividing blended meshes loses little for flat decals and glass but keeps the buggy's wheels (blended first pass) polygonal; doing it without that loss needs the sorting pool or the RT path to stop splitting a mesh into per-switch draws (follow-up issue).
- With that, the 2 ms GPU / 0.2 ms CPU budget can be judged for the opaque meshes: level 1 is free and level 2 costs about 0.2 ms with blended meshes left out. Blended meshes at level 2 overshoot the CPU budget by ten times.
- Generation: the five vehicles take 0.16 s (level 1) / 0.28 s (level 2) and 3.0 / 7.8 MB. All 449 vehicle and prop files of `always.dat`/`Always2.dat` (`v_*`, `dsp_*`, `p_*`, `w_rock*`; 128356 triangles, 3272 meshes changed, 261 skipped) take 2.2 s / 4.8 s and 49 / 135 MB, far inside the few minutes / 1 GB limit (decision 5).
- Not checked: a drive and collision play run with the staged vehicles (the bench above already runs at 20 fps or less, so it would not show normal handling); LOD switch popping; RT shadow and AO errors on the copies.
- Copies: `~/renegade-captures/td-f9ded7/subdiv/` (`before/`, `full_loop_l2/`, `normal_l2/`, `pn/`, `terrain_split_broken/`, `rendiff/`, `bench/`, `report/` with the probe's `report.json` files).

**Sorting pool: a vertex block per run (2026-12-27).** `Flush_Sorting_Pool` now writes the dynamic vertex buffer after the depth sort, one block per run (consecutive triangles of one mesh, one draw) with just the vertices that run uses, each once (`Code/ww3d2/sortingrun.h`, padded to 3 vertices because `DX8Wrapper::Draw` widens smaller draws to the whole buffer). Draws and their order stay the same, so the image does too; each draw now copies its few vertices instead of its mesh's whole range. Drawing each run with only the smallest to largest index it uses was tried first and is not enough: a subdivided mesh appends its new vertices at the end, so a small run still spans most of it (8.58 -> 7.57 ms, 35 -> 25 MB). `OPENW3D_SORT_RUN_RANGE=0` gives the old layout for comparisons. Bench as above with level 2 normal-only `--split-collision` files from the current probe (lone folds on, so 81940 triangles instead of 63476; 239 meshes, `report_l2.json`), one exe `renegade_td-9198a2.exe`, the old layout by the variable:

| Run | Frame avg / p99 | Fence wait | Draws | Copied | CPU in draws (copies) | RT CPU: skinned copies / BLAS builds |
|---|---:|---:|---:|---:|---:|---:|
| old layout (`l2c_off`) | 8.55 / 9.1 ms | 0 | 2071 | 35.1 MB | 5.12 ms (0.62) | 2.03 / 1.86 ms |
| block per run (`l2c_on2`) | 6.48 / 7.0 ms | 0.58 ms | 2070 | 6.6 MB | 2.95 ms (0.29) | 0.26 / 1.32 ms |

- The first `l2c_on` run had one hitch (p99 13.6 ms, average 6.79 ms); the repeat `l2c_on2` has none.
- Captures of the seven `geo_vehicles` views with the staged files: bit-identical except `geo_veh_row`, which is within the noise of two runs of the new layout (max 20 vs 21). The stock game's eight Field views: within noise too.
- Still left at level 2: the 2070 draws themselves (about 1.6k more than without the blended meshes, 1.3 ms of RT BLAS builds for their per-draw geometry and the draw overhead). Fixed since by drawing the opaque meshes of the pool first, see "Sorting pool: opaque meshes first" below.
- Copies: `~/renegade-captures/td-9198a2/` (`bench/`, `captures/`, `rendiff/`, `report_l2.json`).

**Sorting pool: opaque meshes first (2026-12-27).** What was left of the 2070 draws above: sorted meshes are not all blended. A mesh is sorted when its first pass blends on any polygon, so the buggy's wheels (opaque tread, blended hub in one pass) and other meshes like them bring opaque triangles into the pool, and the depth sort split them at every switch like the blended ones. RT records exactly those (opaque, depth-writing) and built a BLAS per run from the dynamic vertex buffer every frame. An opaque triangle that writes depth with a LESS/LEQUAL test does not depend on the drawing order, so `Flush_Sorting_Pool` now draws such meshes first, one draw each, and sorts only the rest (`sortingrun.h`: `Sorting_Order_Independent`, `Sorting_Hoist_Order`). An opaque pass over an earlier sorted pass of the same vertices keeps its place (`Sorting_Hoistable`; passes of one mesh lie at the same depth, so drawing it first would reverse the pass order; this does not happen in the views below). `OPENW3D_SORT_HOIST=0` sorts every mesh again, for comparisons. Same setup as the "Subdivided skins" vehicles row (level 2 with skins, `stage_old/l2` of td-dbe865), one exe `renegade_td-b90689.exe`, the old behaviour by the variable, runs `td-b90689_l2_<off|on|on2|final>`:

| Run | Frame avg / p99 | Fence wait | Draws | Copied | CPU in draws | RT CPU: skinned copies / BLAS builds |
|---|---:|---:|---:|---:|---:|---:|
| all sorted (`l2_off`) | 6.52 / 7.1 ms | 0.58 ms | 2092 | 7.9 MB | 2.90 ms | 0.29 / 1.36 ms |
| opaque first (`l2_on`) | 6.30 / 8.2 ms | 3.83 ms | 815 | 6.0 MB | 1.09 ms | 0.10 / 0.08 ms |
| opaque first, repeat (`l2_on2`) | 6.27 / 6.9 ms | 3.81 ms | 814 | 6.0 MB | 1.10 ms | 0.10 / 0.08 ms |

- The frame is GPU-bound again (fence wait 3.8 ms); the frame time drops less than the CPU work because that is what now waits. `l2_on` had one hitch (p99 8.2 ms), the repeat and the final exe (`l2_final`, 6.27 / 6.9 ms, 814 draws) none. Before subdivision the scene has 488 draws.
- Image: captures are deterministic here (two runs of one exe bit-identical). The stock game's eight Field views: identical. The seven `geo_vehicles` views, staged level 2 and stock models alike: mammoth and medium tank barrel identical, the others change on at most 0.07 % of the pixels (mean error up to 0.05, max 35/255), almost all of it on the buggy's tyres, whose tread is a little darker (`sidebyside/stock_buggy_tyre_off_on.png`, `sidebyside/humvee_wheels_off_on.png`: old left/top, new right/bottom). With RT off the same views differ the same way, and a stable sort in both modes did not change it, so it is neither RT nor ties in the sort. Most likely cause (inferred, not traced): the translucent wheel shell (`V_WHEEL_xx3`, blended, no depth write, a few large triangles) was ordered against the tread by triangle centre depth, which is wrong for large triangles, so the tread was sometimes drawn over parts of the shell that lie in front of it. Now the depth buffer decides per pixel, and the shell darkens the tread wherever it is in front.
- Copies: `~/renegade-captures/td-b90689/` (`bench/`, `captures/`, `rendiff/`, `sidebyside/`).

**Lone folds and skins (2026-12-27).** Two gaps of the first probe closed in the script (same exe `renegade_td-0ece2d.exe` and reference settings, level 2 normal-only with `--split-collision`, run `td-eeede5_fold_l2`):

- Angular armour: the medium tank's cupola (turret) has folds of 25-33 degrees inside one smoothing group, the Humvee's tyre tread bends by 32.7 degrees: the angle cannot tell them apart. What does is the neighbourhood: a tread strip bends the same way on both of its sides, a turret plate has one fold and otherwise hard creases or nearly flat edges. `lone_folds` joins faces over edges bent less than 1 degree into plates and keeps a soft edge (1 degree up to `--crease-deg`) as a crease unless both plates have another soft edge bent at least `--fold-ratio` (0.5) times as much; it runs once on the input mesh and the halves of a kept fold stay creases at every level. On the five `geo_vehicles` models: tyres of LOD 0 and 1 keep no fold (they round as before), the medium tank cupola keeps 10 of its 16 soft edges, Humvee chassis 44 of 81, Mammoth chassis 59 of 139. `--fold-ratio 0` gives the first probe's result.
- Skins (treads, suspension, gun belts): the engine stores a skin vertex in the space of its one bone (`MeshModelClass::get_deformed_vertices`, `W3dVertInfStruct`), so the script moves the vertices into model space with the bind pose of the hierarchy (from the same file, or the file the HLOD names, e.g. characters' `s_a_human`), subdivides there and moves every vertex back into its bone's space; a new vertex takes the bone of one end of its edge (one bone per vertex is all the engine can do, so influences are carried, not blended). Skins with weighted influences (BFME / TT layouts) or without a hierarchy are skipped. All 53 skins of the five models are now subdivided; of the character files (`c_*.w3d`) 726 meshes, 4 skipped for a missing hierarchy.

| `geo_vehicles` view | vs before (`td-e63a1b_before2`): mean err / > 8/255 | vs first probe level 2 (`td-e63a1b_subdiv_n`) |
|---|---:|---:|
| medtnk turret | 0.83 / 2.7 % | 1.76 / 4.9 % |
| humvee wheels | 2.51 / 8.2 % | 0.41 / 0.8 % |
| mammoth | 1.85 / 5.7 % | 0.47 / 1.1 % |
| apc | 0.37 / 1.0 % | 0.13 / 0.2 % |

- Side-by-sides (`sidebyside/*_before_oldl2_fold.png`: before, first probe, now): the turret front's plates and the Mammoth's pod edges stay as angular as before, the Humvee and buggy tyres are as round as in the first probe. The treads under the pods show no gaps or torn faces in the bind pose of these views.
- Generation for all 449 vehicle and prop files with `--split-collision`: 3477 meshes (205 more, the skins), 3.3 s / 6.8 s and 51 / 141 MB for level 1 / 2 (first probe 2.2 / 4.8 s, 49 / 135 MB).
- Not measured here: frame cost of the subdivided skins (16 times the triangles in the per-frame skin deformation and RT skin BLAS refits), and treads in motion (a new vertex on an edge between two bones moves rigidly with one of them). Both measured in "Subdivided skins: frame cost and motion" below: they stretch in motion.
- Copies: `~/renegade-captures/td-eeede5/` (`before/`, `after/` with the probe's `report_l2.json`, `rendiff/`, `sidebyside/`).

**Subdivided skins: frame cost and motion (2026-12-27).** The two open points above, on a main build (`renegade_td-dbe865.exe`, main `7187ed94` plus the probe changes below), reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults`, `OPENW3D_RT_LOG=1`. Probe files of `v_*.w3d` and `c_*.w3d` with `--split-collision` (538 files; level 2: 5093 meshes, 260124 -> 4161984 triangles, 255 MB), and the same with the new `--no-skins` (skins left as they are, reason `"skin"`: 853 skins, 665 of them characters). Vehicles: the `geo_vehicles` setup (five bare models standing in their bind pose, 30 s, camera at `geo_veh_row`). Crowd: 64 soldiers running, diving, kicking and sliding 3 m (setup of "RT skin refit under big pose changes": `OPENW3D_CAPTURE_SOLDIERS=64`, `_AT="56 -36 128"`, `_ANIM="H_A_A0A1,H_A_DIV1,H_A_CRESENTKICK,H_A_BODYSLAM"`, `_MOVE="3 2"`, view `crowd`, 40 s). RT CPU and BLAS columns average the last two thirds of the `RT:` log lines. Runs `td-dbe865_<veh|crowd>_<before|l1|l1_noskin|l2|l2_noskin>`:

| Run | Frame avg / p99 | Fence wait | Draws | Triangles | CPU in draws | Copied | RT scene | RT CPU: skinned copies / BLAS builds |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| vehicles before | 6.22 / 6.8 ms | 4.41 ms | 488 | 10844 | 0.69 ms | 1.4 MB | 0.15 ms | 0.03 / 0.12 ms |
| vehicles level 1 | 6.28 / 6.8 ms | 3.52 ms | 851 | 32159 | 1.20 ms | 2.9 MB | 0.19 ms | 0.09 / 0.37 ms |
| vehicles level 1, no skins | 6.31 / 8.1 ms | 3.53 ms | 851 | 25297 | 1.19 ms | 2.5 MB | 0.17 ms | 0.07 / 0.37 ms |
| vehicles level 2 | 6.51 / 7.1 ms | 0.54 ms | 2090 | 116416 | 2.94 ms | 7.9 MB | 0.28 ms | 0.30 / 1.35 ms |
| vehicles level 2, no skins | 6.44 / 7.1 ms | 0.87 ms | 2091 | 82128 | 2.71 ms | 6.3 MB | 0.23 ms | 0.22 / 1.32 ms |
| crowd before | 6.14 / 7.6 ms | 3.08 ms | 526 | 67059 | 0.89 ms | 4.7 MB | 0.22 ms | 0.18 / 0.13 ms |
| crowd level 1 | 6.24 / 6.7 ms | 2.20 ms | 526 | 219616 | 1.45 ms | 11.3 MB | 0.34 ms | 0.46 / 0.23 ms |
| crowd level 2 | 8.17 / 19.1 ms | 0 | 527 | 830383 | 3.96 ms | 36.2 MB | 0.60 ms | 1.73 / 0.63 ms |
| crowd level 2, no skins | 6.09 / 7.6 ms | 3.04 ms | 526 | 67245 | 0.88 ms | 4.7 MB | 0.23 ms | 0.18 / 0.13 ms |

- Cost: the five vehicles' skins are cheap (level 1 within noise, level 2 +0.07 ms frame, +0.23 ms CPU in draws, +0.08 ms RT skinned copies, +0.05 ms RT scene; the rest of level 2's cost is the sorted pool draws above). Characters are almost all skin, so the crowd shows the skin cost alone: level 1 +0.10 ms frame but +0.56 ms CPU in draws (more than the 0.2 ms CPU budget with 64 soldiers), level 2 CPU-bound at +2.0 ms (fence wait 0, p99 19 ms), with 12 times the triangles, 36 MB copied per frame and 1.7 ms of RT skinned copies. No ring or staging flushes; it is the copy and deformation volume.
- Motion (captures, `OPENW3D_CAPTURE_SEQUENCE` with `OPENW3D_CAPTURE_SEQUENCE_VIEW=1`, before vs probe level 2, level 1 for two of them): a Nod light tank and a Mammoth driving with the turret turning (`OPENW3D_CAPTURE_VEHICLE="<preset> 0.05 3"`, frames 120-180, from about 20 m), and 8 soldiers with the four animations at 5 m (frames 90-115). Vehicle skins break as soon as the suspension leaves the bind pose: at level 2 the road wheels of both tanks become a saw-tooth of stretched triangles (`sidebyside/zoom3_mammoth_820_seq5_before_l1_l2.png`, `zoom_ltank_treads_seq5_*`); at level 1 the wheels stay readable but are smeared and darker. The soldiers stretch at the joints: at level 2 a wedge where thigh meets pelvis and jagged spikes at the shoulders (`zoom_kicker_seq5_*`, `crop_soldiers_680_seq3.png`), at level 1 a smaller notch at the hip of the standing leg (`zoom3_soldiers_2240_seq5_before_l1_l2.png`). The cause is the one named above: a new vertex on an edge between two bones follows one of them rigidly, so the halves of every two-bone edge pull apart when the bones turn. The static `geo_vehicles` views cannot show it (bind pose).
- Seams: a new vertex used to take its id (a skin's bone) from the edge end with the lower index, so the two copies of a split edge (UV seam, smoothing group) could follow different bones and crack apart. The probe now takes the end with the lower welded id. In the game data it never happened (vehicle skins 0, character skins 0); the only spots where vertices of one position follow different bones after subdivision are T-junctions already in the source meshes (`c_cook_head` HEAD0, `c_labtec1_l0` BODY_0), which part in the stock game too.
- Result for GEO-02 (plan Task 2, step 5): skins are not subdivided (`skins=False`, reason `"skin"`); visibly wrong in motion at both levels, and expensive for characters. Task 2's file list (`v_*`, `dsp_*`, `p_*`, `w_rock*`) has no characters anyway. Treads keep their original shape next to rounded hulls and tyres.
- Copies: `~/renegade-captures/td-dbe865/` (`bench/` with `summary.md`, `motion/`, `sidebyside/`, `report/` with the probe's report files, the views files and run scripts).

**Subdivided skins without stretching (2026-12-27).** The probe now splits only skin edges whose two ends follow the same bone (on every copy of the welded edge); edges between two bones stay as they are at every level, and a triangle with one or two split edges becomes two or three triangles (no T-junctions). A new vertex then always lies on a single-bone edge and takes that bone, so nothing stretches in motion; next to a bone boundary a triangle fans from the new vertex to the other bone's corner, which turns with the bones like the stock triangle. Same motion captures as above (`renegade_td-dbe865.exe`, same views and sequences, probe files of `v_*` and `c_*` with `--split-collision`), runs `td-3c2d18_<ltank|mammoth|soldiers>_<l1|l2>` against the `td-dbe865_*_before` and `_m2` (old all-edges level 2) runs:

| Skins | Count | Triangles in | Level 1, all edges / single-bone | Level 2, all edges / single-bone |
|---|---:|---:|---:|---:|
| vehicles (`v_*`) | 192 | 6194 | 24776 / 18312 | 99104 / 60500 |
| characters (`c_*`) | 665 | 146247 | 580572 / 434775 | 2317872 / 1466115 |

- Motion: the Mammoth's and the Nod light tank's road wheels keep their shape at both levels (`sidebyside/zoom_mammoth_treads_seq5_before_oldl2_newl1_newl2.png`, `zoom_ltank_treads_seq5_before_oldl2_newl2.png`: the old level 2 saw-tooth is gone, the new rows match the stock wheels). The soldiers lose the hip wedge and the shoulder spikes (`zoom_kicker_seq5_before_oldl2_newl1_newl2.png`, `zoom_soldiers_left_seq5_*`). Characters look like the stock ones in motion; most of their surface is near a bone boundary, so subdivision adds little visible rounding there.
- Cost: not benched again. Vehicle skins were within noise at level 1 and +0.07 ms at level 2 with every edge split, and now have 61 % of those triangles at level 2. Characters keep 63 % of the old level 2 triangles, so the old crowd result (+2.0 ms, CPU-bound) still rules them out at level 2.
- Result: vehicle skins can be subdivided now (GEO-02's `skins` switch, follow-up issue); characters stay out for cost, and Task 2's file list has none anyway.
- GEO-02 (td-12cdaa): the probe's `--skins-only v_*` subdivides skins only in vehicle files. Task 2's 449 files (`v_*`, `dsp_*`, `p_*`, `w_rock*`) hold 205 skins: 192 in `v_*` (subdivided, identical to the all-skins run) and 13 in nine `dsp_*` props (flags, windsocks, swinging chains, Tiberium trees; left as they are, reason `"skin"`, since none was checked in motion). Generation with `--split-collision`: 3464 meshes, 3.6 s / 6.7 s and 50 / 138 MB for level 1 / 2 (all skins: 3477 meshes, 50 / 138 MB). Frame cost not benched again: Task 2, step 5 benches skins on and off with the shipped generator.
- Copies: `~/renegade-captures/td-3c2d18/` (`motion/` with the PNG frames, `sidebyside/`, `report/` with the probe's level 1 and 2 reports, the run script, views and the zoom script).

**Subdivided prop skins (2026-12-27, td-55603c).** The 13 skins of the nine `dsp_*` props (`dsp_flag`, `dsp_nodflag`, `dsp_nodflag2`, `dsp_sockpole`, `dsp_swg_chn`, `dsp_tibtree2`, `dsp_tibtreesm`, `dsp_windsock2`, `dsp_wiredangle`) in motion, stock vs probe level 1 and 2 with every skin subdivided (`--split-collision --skip-blended`, staged with `--stage-dir`). Exe of branch `td/td-55603c`, reference settings, C&C_Field, bare models 5 m in front of a fixed camera, 2.5 m apart, each looping its own animation (new `OPENW3D_CAPTURE_MODELS_ANIM=1`), six frames 7 apart from frame 120 (`OPENW3D_CAPTURE_SEQUENCE="120 6 7"`), three groups (flags; windsocks and chain; Tiberium trees and wire). Runs `td-55603c_<flags|socks|trees>_<before|l1|l2>`.

- Triangles of the 13 skins: 876 stock, 2222 at level 1, 6414 at level 2 (the large Tiberium tree's trunk 245 -> 2822). Negligible next to the vehicles' 60500.
- Motion: no stretching, gaps or spikes at either level on any prop (`sidebyside/zoom2_gdiflag_seq*.png`, `zoom2_tibtree_seq*.png`, `zoom_socks_seq*`, `zoom_trees_seq*`): only single-bone edges are split. The gain is small: flags and windsocks bend between bones (edges that stay unsplit), so they look as before; the hook keeps its hard folds; the Tiberium tree's trunk is slightly smoother. The animation phases of the runs differ by a few frames (the bare models start their loop at spawn), so frames are compared by eye, not with rendiff.
- Bug found on the way: the probe wrote a skin's header box and sphere from its stored vertices, which are in bone space. With the probe files the capture hook (lowest point of the visible meshes on the ground) lifted `dsp_nodflag` and `dsp_nodflag2` 1.47 m and `dsp_flag` 0.37 m; the vehicle skins GEO-02 already ships had the same wrong box. Now the box and sphere come from the bind-pose positions (as the exporter writes them): placement identical to stock (`dsp_nodflag` 0.08 m, as before), header box of `dsp_nodflag` FLAG equal to the stock one within rounding.
- Result: `skins=True` subdivides the skins of `v_*` and `dsp_*` (`SKIN_FILES`); the other source files (`p_*`, `w_rock*`) have no skins.
- Copies: `~/renegade-captures/td-55603c/` (`sidebyside/`, `motion/` with the frames, `report/` with the probe reports, run script and views).

## Geometry probe: scatter (2026-12-27)

Phase 3 candidate 3, procedural rocks and rubble (`OPENW3D_GEO_SCATTER=1`, `docs/RHI_DESIGN.md` "Geometry probe: scatter"). Cross build of branch `td/td-ad2a66`, same machine and reference settings as the geometry baseline above, density default (4 per square metre on rock ground), `OPENW3D_GEO_SCATTER_LOG=1`. Benches 60 s, RT on; "off" rows are the same exe with `OPENW3D_GEO_SCATTER=0`. The dense place is the `geo_isl_gdi_wall_foot` view (GDI building wall foot on Islands, rubble band in view).

| Run | Frame avg / p99 | Fence wait | Draws | CPU in draws | World raster (GPU) | RT total | Scatter drawn / draws | Scatter CPU (cull, record) | Scatter GPU |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Islands `islands_beach_n`, on | 4.50 / 4.7 ms | 3.46 ms | 192 | 0.323 ms | 0.56 ms | 3.70 ms | 0 / 0 | 0.001 ms | 0.000 ms |
| Islands `islands_beach_n`, off | 4.51 / 4.7 ms | 3.42 ms | 192 | 0.331 ms | 0.56 ms | 3.69 ms | | | |
| Islands dense place, on | 6.43 / 6.6 ms | 5.25 ms | 198 | 0.359 ms | 1.37 ms | 4.78 ms | 7195 / 2 | 0.008 ms | 0.032 ms |
| Islands dense place, off | 6.40 / 7.1 ms | 5.26 ms | 197 | 0.346 ms | 1.33 ms | 4.78 ms | | | |
| Field spawn, on | 6.24 / 6.6 ms | 4.90 ms | 229 | 0.380 ms | 0.90 ms | 5.05 ms | 1099 / 2 | 0.006 ms | 0.006 ms |
| Field spawn, off | 6.25 / 6.6 ms | 4.91 ms | 230 | 0.383 ms | 0.89 ms | 5.06 ms | | | |

- Steady state: two draws a frame, scatter CPU at most 0.008 ms and GPU at most 0.032 ms (7195 instances drawn at 2293x960); `CPU in draws` and the frame stay within run-to-run noise (the dense place differs by 0.013 ms in `CPU in draws`, the beach the other way). Well inside 0.2 ms CPU and 2 ms GPU. The beach view has no scatter in view (sand there is open beach facing the sea; sand gets 0.12 of the rock density).
- Planting (first frames, and whenever new ground or walls come into view): Islands 96 frames with planting, median 1.27 ms, max 6.4 ms; Field 18 frames, median 1.34 ms, max 2.65 ms; the dense place max 3.06 ms. The 1 ms budget is overshot because the clock is looked at only between ground triangles and one large terrain triangle in the wall band can take milliseconds (candidates times walls tested; the work count is weighted by wall tests since, which did not change the Islands maximum). To keep frames clean it needs splitting large triangles into steps, or planting on a worker thread. In all, Islands stores 36 000 to 80 000 instances (1.2 to 2.6 MB), Field about 8000.
- Captures (`capture-set td-ad2a66_scatter_rt` and `td-ad2a66_scatter_nort`: `geo_islands`, `geo_field`, `islands`, `field`, `snow`; `diff-set` against `geo_base_rt` with its noise pair and against `geo_base_nort`): every view with walls or rocky ground in view is over the noise (mean up to 2.5, `geo_isl_nod_wall_foot`); `islands_beach_n` and all of `snow` are identical.
- By eye (side-by-sides in `~/renegade-captures/td-f9ded7/scatter/side_by_side/`): clearly visible at wall feet. On Field (`geo_fld_rock_lamp`, `field_shadow_wall`) the rubble lies as piles of chunks at the foot of the Hand of Nod and the barracks. On Islands (`geo_isl_gdi_wall_foot`, `geo_isl_gdi_corner`, `geo_isl_nod_wall_foot`) it is a band along the walls, half hidden in the grass. Rocks on rock ground are few, since most rock in these maps is steeper than the ground limit.
- What fails (input for the audit): (1) colour. Rubble takes the ground's baked light; at Islands wall feet that is dark (baked shade next to walls) and the rubble reads as dark mulch, while at night on Field it is brighter than the relit ground around it, since RT relighting does not reach a colour baked into the instance. Lighting it in the RT passes (or at least normalising its brightness to the ground pixel under it) is needed. (2) The chunks are uniform jittered boxes; a pile looks procedural up close. More shape variety (broken slabs, rods) and a size mix by wall type would help. (3) Snow map: nothing, because no ground picture on C&C_Glacier_Flying is in the soil/rock `Detail` class; it needs a snow/ice ground class. (4) Planting spikes, above. (5) Readability: the largest chunks are about half a metre across and lie only within 1.5 m of walls; they can hide a mine placed at a wall foot. A cap on size (or no rubble on spots where mines are placed) should come with any shipped version.
- RT: no floating or detached shadows (RT lights the instances like the ground below through `GrassHeight`), but also no self or contact shadow; the shader's darker foot stands in.
- Copies: `~/renegade-captures/td-f9ded7/scatter/` (`rt/`, `nort/`, `rendiff/rt`, `rendiff/nort`, `bench/<run>/` with `summary.json` and the Vulkan log, `side_by_side/<rt|nort>_<view>.png`, baseline above, probe below).

### Planting in steps inside a triangle (2026-12-27)

Finding (4) above fixed: planting now pauses inside a ground triangle too (`ScatterCursor` in `vk_scatter_place.h`: the candidate count is drawn first, then at most 64 candidates per step; the clock is looked at every 512 work units, a band candidate counting 1 plus the walls tested and every candidate also the floors and roads tested for the cover). The random sequence carries over, so the same instances land in the same places: the per-surface and per-band counts in the Vulkan log are identical to the probe runs. Cross build of `td/td-e63bee`, same settings and views as the probe benches (`td-ad2a66_bench2_*_s1` against `td-e63bee_*_after2`, dense place `td-e63bee_dense_after3`, under `build/rrtest/`):

| Run | Planting frames before / after | Median before / after | Max before / after | Frame avg / p99 after |
|---|---:|---:|---:|---:|
| Islands `islands_beach_n` | 96 / 164 | 1.26 / 1.00 ms | 6.40 / 1.02 ms | 4.50 / 4.7 ms |
| Islands dense place | 64 / 93 | 1.19 / 1.00 ms | 3.06 / 1.02 ms | 6.44 / 7.0 ms |
| Field spawn | 18 / 28 | 1.21 / 1.00 ms | 2.65 / 1.01 ms | 6.26 / 6.6 ms |

- Same total planting time, spread over more frames at the 1 ms budget; the steady state is unchanged (planting ends within the first seconds).
- A first attempt counted only candidates and walls and stepped 512 candidates at a time: the dense place still had one 2.03 ms frame, the base scatter of a large `snd.tga` surface (19 338 rocks, 8.8 ms in all) under many floors and roads. Counting the cover tests and the 64-candidate step fixed it.
- One dense run had a frame p99 of 9.7 ms with slow frames spread over the whole minute, long after planting ended; the rerun had 7.0 ms (probe: 6.6 ms). Machine noise from other jobs, not planting.

### Snow map: ground lit at run time (2026-12-27)

Finding (c) above: C&C_Glacier_Flying had no scatter because none of its level geometry is prelit (`docs/RHI_DESIGN.md` "Geometry probe: scatter", last item), not because of its picture names. Cross build of branch `td/td-d01a8c`, reference settings; before is the same exe with `OPENW3D_GEO_SCATTER=0` (bit-identical to the probe-off run of the build before the fix on all 16 views). Runs `td-d01a8c_*` under `build/rrtest/`.

| Run (Glacier, camera at `snow_ground_closeup`, RT on, 60 s) | Frame avg / p99 | Fence wait | Draws | CPU in draws | World raster (GPU) | Scatter drawn / draws | Scatter CPU | Scatter GPU |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| on | 5.47 / 5.6 ms | 4.17 ms | 250 | 0.440 ms | 1.01 ms | 4799 / 2 | 0.013 ms | 0.026 ms |
| off | 5.41 / 6.0 ms | 4.20 ms | 251 | 0.402 ms | 0.98 ms | | | |

- 100 719 instances on the map (3.2 MB of the shared buffer), planted over 326 frames at the 1 ms budget (median 1.00 ms, max 1.23 ms). `CPU in draws` is 0.04 ms higher with the probe on (one run each, not checked against a noise pair): every lit level draw is now recorded for scatter, and its lamps are copied while its ground is still to be planted.
- Captures (`td-d01a8c_after_rt` / `_after_nort` against `td-d01a8c_s0_rt` / `_s0_nort`, entries `snow` and `geo_snow`): every view changes (mean up to 1.8, `geo_snow_pillar`; `snow_gdi_ref` 1.2, `snow_ground_closeup` 0.9). By eye: ice-coloured chunks on the cave floor and piles at the foot of ice pillars and cliffs, rubble at the GDI building feet, clearly visible in the side-by-sides; a few chunks remain on a ledge high on one cave wall in `geo_snow_pillar` (the top of a thin rock fin; gone since "Ground clutter: nothing on narrow strips").
- What it took: (1) recording dynamically lit level draws with the probe on, lit by their lamps and material per corner; (2) the snowy rock `l02_mnt02` is most of the map's ground and was rock ground (4 per square metre): 525 000 instances hit the 600 000 cap, so snow, ice and snow-covered rock got their own class (0.25 of the density); (3) the visible ice is a picture blended over `l02_mnt02`, so the chunks were rock grey until they took the blended picture's colour by its alpha; (4) on the larger `l02_mnt02` surface 119 000 of 141 000 instances were on cave roofs (flat, either winding counts as ground): flat triangles whose vertex normals point down now get none.
- Copies: `~/renegade-captures/td-d01a8c/` (`before/<rt|nort>`, `after/<rt|nort>`, `rendiff/<rt|nort>` with `rendiff_<rt|nort>.txt`, `side_by_side/<rt|nort>_<view>.png`, `bench/` with both runs and the views file).

### Scatter colour (2026-12-27)

Follow-up of "Geometry probe: scatter" above, finding (1): rubble as dark mulch at Islands wall feet and too bright at night on Field. Cross build of branch `td/td-555503`, reference settings of the geometry baseline, RT on unless noted, `OPENW3D_GEO_SCATTER=1`; the scatter-off sets are the same exe with `=0`. Measure: in each view the pixels the scatter changes (max channel difference over 24/255 against the scatter-off set), mean luma of the rubble there against the ground it hides in the off set. Views with fewer than 10 000 such pixels (sampled every second pixel) are left out: there it is sky and cloud noise, not rubble.

| View (RT) | before (main) | after |
|---|---:|---:|
| `geo_isl_gdi_corner` | 0.44 | 0.86 |
| `geo_isl_gdi_wall_foot` | 0.55 | 0.92 |
| `geo_isl_nod_corner` | 0.60 | 0.80 |
| `geo_isl_nod_wall_foot` | 0.41 | 0.64 |
| `geo_isl_wf_rails` | 0.56 | 0.93 |
| `geo_fld_rock_lamp` | 2.03 | 0.94 |
| `geo_fld_ref_pipe` | 0.96 | 0.59 |
| `geo_fld_bumps` (rocks, no wall) | 1.09 | 1.41 |

- Causes found (log of every tenth instance and of the ground draws' texture stages): (1) the vertex light was read in memory order, B, G, R, and multiplied red by blue light; (2) rubble took 70 % of the wall picture's brightness, so bright concrete rubble lay on dark gravel; (3) the shading (faces 0.48 to 1.28, foot down to 0.55 over 6 cm, per-instance 0.72 to 1.17) made a stone about half as bright as its own colour. Not a cause: ground draws are plain texture x vertex colour (stage 0 MODULATE, no second stage), SSAO and detail textures change nothing (`--ssao off`, `--detail-textures off`: same ratios), and RT relighting applies the same ratio to rubble and gravel (`OPENW3D_RT_RELIGHT_DEBUG=2`).
- Fix: `Scatter_Vertex_Light` (R, G, B from the D3DCOLOR), `Scatter_Instance_Color` (rubble with the wall's hue at 0.9 to 1.1 times the ground's luma), shading where a face turned up like the ground keeps the colour, foot to 0.8 over 4 cm, per instance 0.85 to 1.2.
- By eye (`side_by_side/`): Field `geo_fld_rock_lamp` rubble now has the gravel's dark grey instead of light grey slabs, Islands wall feet grey-brown instead of near black. `geo_isl_nod_wall_foot` stays darker than its surroundings, which there are mostly bright grass blades. `geo_fld_ref_pipe` is darker than its ground by measure (0.96 before only because the bright wall colour made up for the shading); explained in "Scatter colour: the dark rubble at the refinery" below: the measure, not the light.
- Without RT the grass pass samples no shadow map, so rubble (like grass) in the shadow of a wall stays at its baked brightness: `geo_fld_rock_lamp` non-RT 2.5 (was 4.2). A shared limit of the grass pass, not of the colour.
- Copies: `~/renegade-captures/td-555503/` (`off_rt`, `before_rt`, `after_rt`, `off_nort`, `after_nort_first_tuning` (a first, darker tuning), `rendiff/`, `side_by_side/` (off, before, after stacked), `metric/` with the scripts and the tables).

### Scatter colour: the dark rubble at the refinery (2026-12-27)

Follow-up of the table above: `geo_fld_ref_pipe` measured 0.59 while the other Field views measured 0.86 to 0.94; the guess was refinery lamp light baked into the gravel's vertex colour, which the chunks' side faces would get less of. It is the measure. No new runs: the `td-555503` sets (`off_rt`, `before_rt`, `after_rt`) measured again.

- Where the changed pixels are (`mask.py`, changed pixels with a bright hidden pixel in red): half of them in `geo_fld_ref_pipe` lie along the edge of the refinery's concrete apron and the foot of its walls, where chunks on the gravel stand in front of bright concrete (off-set luma about 99) instead of the gravel they lie on. The "ground" of the measure there is the slab and the wall, not the ground.
- The measure again with the changed pixels split by their surroundings in the off set (luma smoothed over a 31 px box, at most 65 is gravel, so bright flecks in the gravel stay with the gravel): on gravel, `geo_fld_ref_pipe` is 0.82 (58.5 ground, 48.0 rubble), as `geo_fld_wf` 0.84 and `geo_fld_rock_lamp` 0.94. In front of bright surroundings it is 0.45; that share is 0.50 of the changed pixels in `geo_fld_ref_pipe`, at most 0.12 in the other Field views (`geo_fld_bumps` 0.12, `geo_fld_rock_lamp` 0.01, `geo_fld_wf` 0.00). Before the colour fix the same split gave 1.23 on gravel and 0.73 in front of bright surroundings, so the fix's change at the refinery (0.67 times on gravel) lies within what the other views saw (`geo_fld_wf` 0.91 to 0.84, 0.92 times; `geo_fld_rock_lamp` 2.05 to 0.94, 0.46 times), not a light of its own.
- No lamp-light defect: if the gravel took lamp light that the chunks lack, the on-gravel ratio would be lower than in the unlit views; it is not. Nothing to change in `Scatter_Instance_Color` or `scatter.frag`. The old measure (`td-555503/metric/rubble_match.py`) should not be read alone in views where scatter lies at the edge of bright slabs or walls; the split one reports both parts and the bright share.
- Limits: the 65 split is tuned to Field's dark gravel; on Islands the bright grass falls on the bright side and the split says nothing there. The surroundings are judged in screen space, so a chunk whose neighbourhood is mostly slab counts as bright even where it lies on gravel.
- Copies: `~/renegade-captures/td-24e998/analysis/` (`mask.py`, `rubble_on_gravel.py`, `mask_<view>.png` for `geo_fld_ref_pipe`, `geo_fld_rock_lamp`, `geo_fld_wf`, tables `after_rt_field.txt`, `before_rt_field.txt`, `after_rt.txt`, `before_rt.txt`).

### Scatter colour: pictures blended over prelit ground (2026-12-27)

Follow-up of the snow map item (3) above: on prelit ground the chunks took the colour of the base picture only, so where a second picture is painted over it they had the wrong one. Cross build of branch `td/td-144dda`, reference settings, RT on, `--only islands geo_islands field geo_field`. Before is the same tree with the scatter sources of the parent commit (incremental rebuild), after and a second after run (noise pair) the change. Runs `td-144dda_before_rt`, `td-144dda_after_rt`, `td-144dda_after2_rt` under `build/rrtest/`.

| View (RT) | changed pixels (max channel > 24/255) | rock luma before | rock luma after | ground around (12 px ring, after) |
|---|---:|---:|---:|---:|
| `geo_fld_bumps` | 20 227 | 0.301 | 0.188 | 0.201 |
| `field_ground_closeup` | 13 187 | 0.323 | 0.203 | 0.193 |
| `field_gdi_ref_sun` | 3 770 | 0.298 | 0.173 | 0.168 |
| `islands_foliage` | 887 | 0.325 | 0.437 | 0.436 |

- Over noise in all Field and `geo_field` views (mean error up to 0.19, `geo_fld_bumps`) and in `islands_cliff_rock`, `islands_distance_haze`, `islands_foliage`, `islands_shore_water` (mean up to 0.06); every `geo_islands` view and the other Islands views bit-identical. Field has the layered surfaces in its ground views (`l11_gravel`, `l03_bushes` under `l03_wetdrt`); on Islands only `grnd1` under `snd` is layered, in few views.
- By eye (`side_by_side/`): on Field the chunks on the gravel were pink-grey and stood out bright against the dark wet dirt painted over it; now they have its dark brown-grey and sit in it (`geo_fld_bumps` was the 1.41 outlier of "Scatter colour" above). On Islands the few changed chunks in the grass get the sand colour; hard to see between the blades.
- Cost: only at planting, one more pass over the frame's later draws per surface still to be planted and one more triangle read per layered triangle. Planting time from `OPENW3D_GROUND_CLUTTER_LOG=1`: Islands 155.2 ms before, 154.5 ms after (174 290 instances both), Field 75.5 / 74.9 ms (60 039 both), within run noise. Drawing is unchanged (same instances, same buffer). No change to the "Geometry budget" totals.
- Not checked: non-RT (the colour is computed on the CPU before the draw, the same for both paths) and C&C_Glacier_Flying (its lit layers go through the same code; now the topmost two non-grass layers instead of the last one).
- Copies: `~/renegade-captures/td-144dda/` (`before/`, `after/`, `after2/`, `rendiff/` with `summary.md`, `side_by_side/` with crops of the changed area, before left).

## Geometry probe 1: displaced rock (2026-12-27)

Phase 3 candidate 1, tessellation with displacement (`OPENW3D_GEO_DISPLACE=1`, `docs/RHI_DESIGN.md` "Geometry probe: displaced rock"). Cross build of branch `td/td-cc54b1`, same machine as the geometry baseline above. **Reference settings plus `--bump-maps on`:** the rock relief the displacement reads is part of Bump maps, off at code defaults, so `--visual-defaults` alone has no rock draws and the `geo_base_*` sets have no rock relief. Before and after are therefore this branch's own sets, the same exe without and with the env variable: `td-cc54b1_bump_rt` (and `_rt_noise`, `_nort`) against `td-cc54b1_disp_rt` / `_disp_nort`, entries `geo_islands`, `geo_field`, `geo_snow`, `islands`, `field`, `snow`, height 70 cm (`OPENW3D_GEO_DISPLACE_CM=70`, now the default), 6 px per segment.

| Run | Frame avg / p99 | Fence wait | Draws | Triangles (input) | Tessellated draws | CPU in draws | World raster (GPU) | RT total |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| Islands `islands_beach_n`, off | 4.56 / 5.9 ms | 3.54 ms | 192 | 4281 | 0 | 0.311 ms | 0.60 ms | 3.70 ms |
| Islands `islands_beach_n`, on | 4.57 / 4.7 ms | 3.63 ms | 192 | 4281 | 10 | 0.288 ms | 0.60 ms | 3.70 ms |
| Field spawn, off | 6.34 / 6.7 ms | 5.18 ms | 228 | 5163 | 0 | 0.342 ms | 0.98 ms | 5.06 ms |
| Field spawn, on | 6.35 / 6.8 ms | 5.15 ms | 229 | 5198 | 9 | 0.354 ms | 0.98 ms | 5.07 ms |
| Islands rock close-up (`geo_isl_rock_close`, 30 s), off | 6.61 / 6.8 ms | 5.69 ms | 127 | 3702 | 0 | 0.219 ms | 1.61 ms | 4.69 ms |
| Islands rock close-up (`geo_isl_rock_close`, 30 s), on | 5.93 / 6.2 ms | 4.96 ms | 127 | 3702 | 25 | 0.235 ms | 1.96 ms | 3.67 ms |

- GPU: +0.35 ms world raster where rock fills the screen (the worst case in the test set); no measurable change at the beach and the Field spawn (rock far or out of view: past 40 m patches stay single triangles). Inside the 2 ms budget. The frame and RT total of the close-up run are lower with the probe on; that is run-to-run variation of the RT passes in a 30 s run, not a gain. Triangles count the input triangles (as PN draws), so the tessellated count is not in the table.
- CPU: `CPU in draws` within noise (+0.016 ms at the close-up, -0.023 ms at the beach); the probe adds no draws and no CPU work per draw (levels and displacement are on the GPU). Inside 0.2 ms.
- Diffs (`diff-set`, RT with the noise pair): every view with rock in it is over the noise, up to mean 14.4 / 54 % of pixels over 8/255 (`islands_cliff_rock`); `islands_beach_n`, `islands_shadow_wall` and all of `snow` and `geo_snow` are identical (no displaced draws in those views; whether C&C_Glacier_Flying has rock draws at all was not checked). Non-RT diffs are about the same on the rock views (`islands_cliff_rock` 13.1).
- By eye (side-by-sides in `~/renegade-captures/td-f9ded7/displace/side_by_side/`, before above, after below): visible, modest. The outlines of cliffs and sea rocks turn lumpy instead of straight (`islands_sky_sun`, `geo_isl_rock_sky`, `geo_isl_rock_grass`, the rock's right edge), the rock face at 2 to 3 m gets real bumps with occlusion between them (`islands_cliff_rock`, `geo_isl_rock_close`), and the rock foot bulges out over the concrete path next to it (`islands_sky_sun`: only outward, so it pushes into neighbours instead of opening gaps). On Field at night (`geo_fld_rock_lamp`) the grassy rock's upper outline is bumpy; the faces change little. Large shapes do not change: the relief map's features are 10 to 50 cm, so the triangles' facets (2 to 10 m) stay readable as facets. 35 cm was hardly visible (`tuning/disp_cm35`), hence the 70 cm default.
- Cracks: none seen in the side-by-sides (welded normals by place, world-place relief, edge-only levels); soil edges over rock were not looked at with dedicated crops. No swimming in stills; popping and swimming while moving were not checked (no motion captures).
- Tuning that failed (`tuning/`): taking the parallax march out where displacement takes over, and halving the relief's slope, lost the cracks and made the faces smoother than before; so did keeping the parallax while mapping the rock at the displaced place (mip from the larger derivatives on micro-triangles). Mapping the rock at the undisplaced place (offset in the rock normal's w) brought the cracks back.
- RT (spec, decision 3): RT shadows, AO and GI trace the undisplaced BLAS. No acne (displacement only goes outward, so shading points lie outside the traced surface), no visible light leaking or detached shadows in the RT views. `geo_isl_gdi_corner` is over the noise with RT (mean 1.33) and identical without; the wall's shading differs while no rock is in the view. Not explained (possibly rock behind the camera in the RT scene's screen-space inputs); open question for the audit.
- Not built: mode 2, terrain and concrete walls (td-21d176); without welded smooth normals like `Rock_Normals` those would crack at hard edges.
- Copies: `~/renegade-captures/td-f9ded7/displace/` (`rt/{before,after}`, `rt_noise/`, `nort/{before,after}`, `rendiff/{rt,nort}`, `bench/<run>/` with `summary.json` and the Vulkan log, `side_by_side/<rt|nort>_<view>.png`, `tuning/` with the failed variants).

## LOD budgets and distance (2026-12-27)

Phase 3 candidate 4, longer LOD distances (`docs/specs/visual-geometry.md`, plan `docs/plans/2026-12-27-visual-geometry-audit.md` Task 7). Cross build of `912c7abf` (probe env `OPENW3D_LOD_BUDGET_SCALE` and the `_lod.log` of `OPENW3D_LOD_LOG=1`, `docs/RHI_DESIGN.md` "Geometry probe: LOD budgets"), same machine and reference settings as the geometry baseline above, RT on. Runs `td-60f461_lod_*` under `build/rrtest/`.

**How LOD is chosen today.** `PhysicsSceneClass::Optimize_LODs` runs the predictive LOD optimizer (`predlod.cpp`) twice a frame, once over the visible dynamic objects with `DynamicLODBudget` and once over the static ones with `StaticLODBudget`; the budget is multiplied by the square of the draw distance scale, and "Max detail LOD" (`MaxLodDetail`, `--max-lod`, `OPENW3D_MAX_LOD`) lifts it (1e9). Only HLODs have levels to choose from (screen-size clamps in `HLodClass::Calculate_Cost_Value_Arrays` only force a minimum level, never a lower maximum); there are no distance switches (the old `DistLODClass` is not used by these maps). Values in effect: the shipped `openw3d.ini` (`setup/installer/files/openw3d.ini`) and the test machine's INI have `MaxLodDetail=1` and `DrawDistance=150`; the test machine's INI has `DynamicLODBudget=10000`, `StaticLODBudget=10000` (the graphics menu's "high" geometry detail, `MAX_LOD_HIGH`). `--visual-defaults` does not reset these two options, so the geometry baseline above and every capture set so far ran with an unlimited budget and the far clip at 450 m. `Static_LOD_Budget 100` in `run_fast` is the console command of `SystemSettingEntryStaticLODBudget`: an absolute budget of 100 polygons, the minimum.

Settings: "x1" is `--max-lod off` with the INI budget, 10000 x 1.5^2 = 22500 per list; "x2"/"x4" add `OPENW3D_LOD_BUDGET_SCALE=2|4`; "unlimited" is `--max-lod on` (the shipped setting); "draw distance 100 / 300" are unlimited with `--draw-distance 100|300`. Benches 60 s, Islands at `islands_beach_n`, Field at the spawn. The LOD columns are averages over the last two thirds of the run from `_lod.log`.

| Run | Frame avg / p99 | Fence wait | Draws | Triangles (world pass) | CPU in draws | World raster (GPU) | RT total | Dynamic objects / below top LOD | Static objects (with LODs) | Optimize_LODs CPU |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Islands, x1 | 4.50 / 4.8 ms | 3.43 ms | 192 | 4281 | 0.329 ms | 0.56 ms | 3.69 ms | 26.4 / 0 | 44 (0) | 0.007 ms |
| Islands, x2 | 4.49 / 4.7 ms | 3.39 ms | 192 | 4281 | 0.339 ms | 0.56 ms | 3.68 ms | 26.3 / 0 | 44 (0) | 0.007 ms |
| Islands, x4 | 4.85 / 5.5 ms | 3.86 ms | 192 | 4281 | 0.299 ms | 0.70 ms | 3.88 ms | 26.3 / 0 | 44 (0) | 0.006 ms |
| Islands, unlimited (shipped) | 4.84 / 5.6 ms | 3.79 ms | 192 | 4281 | 0.317 ms | 0.65 ms | 3.93 ms | 26.3 / 0 | 44 (0) | 0.006 ms |
| Islands, draw distance 100 | 4.84 / 5.5 ms | 3.82 ms | 192 | 4281 | 0.305 ms | 0.69 ms | 3.88 ms | 26.4 / 0 | 44 (0) | 0.006 ms |
| Islands, draw distance 300 | 4.88 / 5.6 ms | 3.84 ms | 192 | 4281 | 0.315 ms | 0.67 ms | 3.94 ms | 26.4 / 0 | 44 (0) | 0.006 ms |
| Field, x1 | 6.23 / 6.9 ms | 4.92 ms | 230 | 5201 | 0.382 ms | 0.89 ms | 5.04 ms | 19.7 / 1 | 61 (0) | 0.009 ms |
| Field, x2 | 6.64 / 8.1 ms | 5.32 ms | 229 | 5183 | 0.368 ms | 1.01 ms | 5.29 ms | 19.5 / 1 | 61 (0) | 0.009 ms |
| Field, x4 | 6.80 / 14.7 ms | 4.68 ms | 228 | 5164 | 0.468 ms | 1.06 ms | 5.31 ms | 19.9 / 1 | 61 (0) | 0.014 ms |
| Field, unlimited (shipped) | 6.63 / 7.5 ms | 5.38 ms | 229 | 5182 | 0.362 ms | 1.02 ms | 5.29 ms | 19.5 / 1 | 61 (0) | 0.009 ms |
| Field, draw distance 100 | 6.62 / 7.3 ms | 5.22 ms | 229 | 5203 | 0.403 ms | 1.00 ms | 5.32 ms | 19.5 / 1 | 61 (0) | 0.010 ms |
| Field, draw distance 300 | 6.58 / 7.3 ms | 5.34 ms | 228 | 5160 | 0.358 ms | 1.00 ms | 5.28 ms | 19.6 / 1 | 61 (0) | 0.009 ms |

- **The budget does not limit detail on these maps.** Even at x1 (22500) no object on Islands is below its top LOD; the visible objects cost about 4500 (Islands) and 6600 (Field) against 22500. Static objects (terrain, buildings, rocks: everything of the level file) have no LODs at all, so neither the budget nor max detail can change them. Draws and triangles are the same for every setting (Field's 5160 to 5203 triangles is the spread of the moving spawn scene, not the setting). On Field one dynamic object stays below its top LOD at every setting, unlimited included, so the budget is not what holds it (not investigated further).
- **Cost:** the LOD settings add nothing: same draws, same triangles, bit-identical images (below). The `CPU in draws` spread (0.30 to 0.47 ms) and the step in frame time and world raster from the x4 runs on (Islands 4.50 -> 4.85 ms, world raster 0.56 -> 0.65 to 0.70 ms, in all later runs whatever the setting) are run-to-run drift of the machine during the run order, not the settings. `Optimize_LODs` itself (both passes, `Prepare_LOD` included) takes 0.006 to 0.014 ms a frame. Against the 0.2 ms CPU limit on Islands: 0 measured; no GPU-side culling or instancing is needed for this candidate.
- **Draw distance does not change geometry either** at these cameras: same draws, triangles and static object counts at 100, 150 and 300 %. The maps fit inside the original 300 m far clip from these views. What changes is the fog range, which scales along with the draw distance (`WeatherMgrClass`): every view differs a little (mean 0.1 to 0.2), the distance views more (`field_distance_haze` mean 1.08 and `islands_beach_n` 1.99 at 100 % vs 150 %); at 100 % the far hills on Field and the far island fade into the haze, 150 % and 300 % look the same by eye (`side_by_side/dd_*`). That is a haze setting, not geometry detail.
- **Captures:** `capture-set` of `islands`, `field` and `geo_vehicles` per setting, plus `lod_vehicles_far`, a probe-only entry (manifest and views in `~/renegade-captures/td-f9ded7/lod/manifest/`, not in the test set): the `geo_vehicles` row seen from about 40 to 90 m (along the row from the south, from the south-west, and from high in the east at 60 and 90 m; the first try's eye points were behind a wall and the refinery, kept in `side_by_side/old_blocked_views/`). `diff-set` against "unlimited" with a second "unlimited" run as noise: x1, x2 and x4 have no view over the noise (the far views bit-identical; x2 of the first, blocked far views one view at mean 0.007, max 17). Unlimited against `geo_base_rt` (with its noise pair): within the noise on all views but `geo_veh_row` (mean 0.012, max 25).
- **A binding budget, to check that the views would show a switch:** `OPENW3D_LOD_BUDGET_SCALE=0.1 --max-lod off --draw-distance 100` (budget 1000, below what the scene costs) changes the far views a lot (mean 1.6, max 247 at `lod_veh_e60` / `lod_veh_e90`), mostly because the refinery lamp's large glow sprite drops out; the five vehicles, 20 to 40 pixels tall at that range, look the same by eye (`side_by_side/budget_*_crop.png`). So even a budget far below the original game's settings (5000 medium, 10000 high) does not show as coarser vehicles at that range and resolution; the budgets matter for scenes with many dynamic objects (crowds, a full vehicle fight), not measured here.
- **Verdict for the audit:** no visible gain. Longer LOD distances cannot add geometric detail here: the shipped INI already draws every object at its top LOD with a draw distance beyond the maps, and the static level geometry has a single LOD. Raising the budgets costs nothing and changes nothing; the candidate needs no own proposal beyond, possibly, making the code defaults match the shipped INI (`MaxLodDetail` is 0 and `DrawDistance` 100 in code, `docs/RHI_DESIGN.md` options table), which matters only for players without the setup's INI.
- Copies: `~/renegade-captures/td-f9ded7/lod/` (`sets/<setting>/` and `sets/<setting>_far/`, `rendiff/`, `bench/<setting>_<map>/` with `summary.json`, `lod.log` and the Vulkan log, `bench/table.md`, `side_by_side/` with `dd_<view>.png` (draw distance 100 / 150 / 300) and `budget_<view>[_crop].png` (budget 1000 / x1 / x4 / unlimited), `manifest/`).

## BLAS batch at level start (2026-12-26)

How big is the first frame's BLAS batch, and does it cause a spike? Cross build, `rrtest.py bench --seconds 15`, `--rt-shadows on` (the player's INI otherwise: 2293x960 rendered, 3440x1440 output), `OPENW3D_RT_LOG=1` (logs every frame that builds static geometry, with the batch's scratch). Largest batch per map, from `vulkan.log`:

| map | first batch | later batches (first seconds) | frame avg / p99 |
|---|---|---|---|
| C&C_Field | 112 BLAS, 3553 tris (7 skinned), 0.07 MB scratch | 46 BLAS / 0.03 MB at frame 64, then 20-odd per frame (mostly skinned) | 6.57 / 7.90 ms |
| C&C_Under | 63 BLAS, 3080 tris, 0.04 MB | 7 skinned per frame | 7.59 / 8.60 ms |
| C&C_Islands | 36 BLAS, 2470 tris, 0.03 MB | 7 skinned per frame | 6.61 / 8.00 ms |

- The first in-game seconds have one frame of 20-24 ms (play.log frame 32 to 58) on every map, and Field has it with the RT scene off too (`OPENW3D_SMOKE=0`, all RT features off: 23.7 ms at frame 58), so it does not come from the BLAS builds. Batches of 0.07 MB scratch and a few thousand triangles are far from the 5 ms / 64 MB at which a standing per-frame budget would pay; none was added. A failed scratch allocation now retries with a halved budget (`docs/RHI_DESIGN.md`, "BLAS batch: scratch failure retries in smaller batches").
- Run names `td-b63d16_<Field|Under|Islands>_start`, `td-b63d16_Field_rtoff`, `td-b63d16_val_<fail3|nofail>` (forced failures under the validation layer, `--upscaler none`: 14.8 ms frames with the layer) under `build/rrtest/`.

## Pipeline builds with a cold cache (2026-12-26)

How long do graphics pipeline builds freeze the game when neither our pipeline cache nor the driver's own shader cache has them (first start, game or driver update, new GPU), and what does the pipeline manifest prebuild remove? Cross build, `rrtest.py bench` (60 s at the C&C_Field spawn, the player's INI: 2293x960 rendered, 3440x1440 output, RTX 5060 Ti under Proton). Cold = `OPENW3D_PIPELINE_CACHE=0 __GL_SHADER_DISK_CACHE=0` (our cache neither loaded nor saved, NVIDIA's disk cache off); warm = our cache on, NVIDIA's off. Every build is now logged (`Pipeline built: <kind> <ms> (frame <n>, #<count>)` in `_vulkan.log`). Device frame 4 is the main menu, 34-47 the loading screen, 48 the first in-game frame, play.log starts about 150 frames later (capture settle).

| run | builds | total | menu (frame 4) | first in-game frame | later in-game | play frames > 20 ms |
|---|---:|---:|---:|---:|---:|---|
| cold, before (`td-bd9588_cold1`) | 35 | 2737 ms | 709 ms | 1688 ms (frame 49) | 273 ms (frame 75, ffp) + 68 ms (frame 356, traces) | 1, 72.8 ms (the traces build) |
| cold, effects scene before (`td-bd9588_fx_cold`) | 42 | | | | 275 + 66 + 53 + 16 ms at frame 77 (ffp, two traces, fire) | |
| cold, manifest session 1 (`td-bd9588_mcold3`, FFP-only manifest from the run before) | 35 | 769 ms | 669 ms | 31.7 ms (grass, not yet in the manifest) | 0.4 + 67.1 ms (traces) | 1, 71.8 ms |
| cold, manifest session 2 (`td-bd9588_mcold4`) | 35 | 674 ms | 671 ms | 2.7 ms | 0.4 + 0.2 ms | 0 |
| cold, manifest session 3 (`td-bd9588_mcold5`) | 35 | 676 ms | 672 ms | 2.7 ms | 0.4 + 0.2 ms | 0 |
| cold, first session without manifest, default INI (`ad7415_r_first_none`, 30 s) | 33 | 3166 ms | 735 ms | 1790 ms | 286 ms (frame 55, ffp) + 287 ms (frame 351, ffp) + 68 ms (frame 361, traces) | 2, 200 and 72 ms |
| cold, first session with the shipped default manifest, default INI (`ad7415_o_first_shipped`, `_canyon`: Field / Canyon) | 33 / 32 | 823 / 1054 ms | 726 / 724 ms | 96 / 329 ms | 1 / 0 ms | 0 |
| same, shipped list in alphabetical map order instead of by run count (`ad7415_r_first_shipped`, `_canyon`) | 33 / 32 | 958 / 742 ms | 720 / 724 ms | 32 / 18 ms | 206 ms (frame 55, ffp) / 0 ms | 0 (frame 55 is before play.log) |
| td-61d3ed exe, shipped list untagged (= main's order), Field (`td-61d3ed_plain_Field`) | 28 | | 220-240 ms (+ 298-310 ms at the level start) | 291 ms (rock 256 + 31 ms) | 0.5 ms | 0 |
| same, tagged: Field's entries first, in its build order (`td-61d3ed_rank_Field`, `_rank2_Field`) | 28 | | 220-240 ms (+ 298-310 ms at the level start) | 116 / 5 ms | 0.5 ms | 0 |
| same, untagged, Canyon (`td-61d3ed_plain_Canyon`, `_plain2_Canyon`) | 27 | | 220-240 ms (+ 298-310 ms at the level start) | 357 / 404 ms (ffp 350-354 ms) | 0 ms | 0 |
| same, tagged, Canyon's entries first but in run-count order (`td-61d3ed_tagged_Canyon`) | 27 | | 220-240 ms (+ 298-310 ms at the level start) | 377 ms (ffp 352 ms, place 38) | 0 ms | 0 |
| same, tagged, Canyon's entries first in its build order (`td-61d3ed_rank_Canyon`, `_rank2_Canyon`) | 27 | | 220-240 ms (+ 298-310 ms at the level start) | 207 / 203 ms (rock 181-186 ms, place 15, in flight on a worker) | 0 ms | 0 |
| td-db6bda exe, tagged, Canyon, draws compile on their own (`OPENW3D_PIPELINE_PREBUILD_WAIT=0`; `td-db6bda_nowait1_Canyon`, `_nowait2_Canyon`) | | | | 216 / 204 ms (rock 41 + 172 / 25 + 176 ms, both in flight on a worker) | 0 ms | 0 |
| same, draws wait for the worker (default; `td-db6bda_wait1_Canyon`, `_wait2_Canyon`, `_wait1b_Canyon`, `_wait2b_Canyon`) | | | | 230 / 221 / 197 / 211 ms (waits 69 + 155, 42 + 174, 17 + 175, 35 + 170 ms; 5 ms of builds) | 0 ms | 0 |
| td-1d70eb exe, tagged, Canyon, 1 / 4 / 6 / 8 / 8 workers (`OPENW3D_PIPELINE_PREBUILD_THREADS`, `OPENW3D_PIPELINE_PREBUILD_TRACE=1`; `td-1d70eb_t1_Canyon`, `_t4_`, `_t6_`, `_t8_`, `_t8b_Canyon`) | | | | waits 2078 / 216 (32 + 184) / 52 / 0 / 0 ms; 4-8 ms of builds | 0.2 ms (traces) | 0 |
| same, default worker count (8 on this 16-thread CPU; `td-1d70eb_d1_Canyon`, `_d2_Canyon`) | | | | waits 0 / 21 ms; 4.5 / 4.7 ms of builds | 0.2 ms | 0 |
| same exe, Field, 4 workers / 8 / default (8) (`td-1d70eb_t4_Field`, `_t8_Field`, `_d1_Field`, `_d2_Field`) | | | | waits 24 (10 + 14) / 0 / 0 / 0 ms; 3.8-4.0 ms of builds | | 0 |
| td-8f3e16 exe, Canyon, 4 workers, entries by compile cost (default; `td-8f3e16_t4on1_Canyon` to `_t4on7_`) | | | | waits 0 / 93 / 80 / 80 / 94 / 78 / 77 ms; builds done at 816-831 ms of the prebuild; 4.6-5.2 ms of builds | 0.2 ms (traces) | 0 |
| same exe, Canyon, 4 workers, build order (`OPENW3D_PIPELINE_PREBUILD_ORDER=0`; `td-8f3e16_t4off1_Canyon` to `_t4off7_`) | | | | waits 230 (51 + 180) / 227 / 214 / 212 / 225 / 203 / 205 ms; builds done at 942-957 ms | 0.2 ms | 0 |
| same exe, Field, 4 workers, by cost / build order (`td-8f3e16_t4on1_Field`, `_t4off1_Field`) | | | | waits 0 / 27 (26 + 1) ms | | 0 |
| same exe, Canyon, 2 workers, by cost / build order (`td-8f3e16_t2on1_Canyon`, `_t2off1_Canyon`) | | | | waits 645 / 862 ms (5 / 4 waits); builds done at 1527 / 1586 ms | | 0 |
| same exe, Canyon, default worker count (8), by cost (`td-8f3e16_don1_Canyon`, `_don2_Canyon`) | | | | waits 0 / 0 ms | | 0 |
| warm, before (`td-bd9588_warm1`, `_warm2`) | 35 | 4.7 / 5.0 ms | 1.4 ms | 2.7 / 3.0 ms | 0.6 ms | 2, 26-27 ms (not pipelines, see "BLAS batch at level start") |
| warm, manifest (`td-bd9588_mwarm1`, `_mwarm2`) | 35 | 4.9 / 4.8 ms | 1.4 ms | 2.9 / 2.7 ms | 0.6 ms | 1-2, 27 ms (same) |

- **Cold cost per pipeline:** 100-225 ms for an FFP variant, 270-300 ms for the full `ffp.frag`, ~390 ms for a rock pipeline, 67 ms traces, 28 ms grass, 16 ms fire. NVIDIA compiles some variants in 0.0 ms (same shader code as one it just built), so 35 builds are ~20 real compiles.
- **Close rule missed:** in-game builds after the first frame were 340 ms on Field at the spawn and 410 ms in the effects scene, over the 50 ms limit, so the manifest prebuild was implemented (`docs/RHI_DESIGN.md`, "Pipeline manifest and prebuild at level load"; decision in `docs/specs/pipeline-prebuild.md`).
- **Prebuild cost:** cold, 33-35 entries take 2.1-2.3 s of CPU on 4 worker threads, inside the ~8 s loading screen (started at frame 34, done by frame 47, before the first in-game frame). Warm, 35 entries are cache hits: 9-10 ms of worker CPU, done in about 100 ms. Frame times unchanged (avg 6.21-6.27 ms, p99 6.40 ms in all manifest runs except `mcold4`, whose p99 of 8.5 ms comes from one 1000-frame stretch at play frames 3000-4000 with no pipeline build anywhere near; the rerun `mcold5` has p99 6.40).
- **Left:** the 670 ms of menu builds at frame 4 (startup, before any level: the prebuild starts at level load by decision; td-1c9337). The first session after install is covered since the shipped default manifest (`docs/RHI_DESIGN.md`, "Shipped default pipeline manifest"): the `ad7415_*` rows use the setup's default `openw3d.ini` instead of the player's, the player's own manifest moved aside; its 194-entry prebuild takes ~10.4 s of worker CPU (2.7 s wall), longer than the loading screen, and ends a few seconds into play (frame 300-340) without a frame over 20 ms; what is not ready by the first in-game frame is built there (Field 96 ms, Canyon 329 ms; the loading level's entries go first since td-61d3ed, see the `td-61d3ed_*` rows; a draw that needs a pipeline a worker is compiling waits for it since td-db6bda, see below).
- **Image check:** 8-view Field capture new vs base build (a9b09352): bit-identical (max diff 0). `capture-set` interior and effects bit-identical; firing differs by mean error at most 0.025 (grass sway on the wall clock, within the documented 1.0-1.5 run-to-run noise of that entry).
- **Level-first order (td-61d3ed):** the `td-61d3ed_*` rows are one exe (cross build of the branch) with `OPENW3D_PIPELINE_MANIFEST_OWN=0` (no own manifest, the player's file untouched), `OPENW3D_PIPELINE_MANIFEST_SHIPPED` pointing at the shipped list without tags (main's order) or with them, cold caches, default INI, 30 s. Menu: one build at frame 4, then two more (171-182 and 128-131 ms) when the level starts, just before the prebuild, as in main. The frame counter runs on in the menu (frame ~56500 at level start), so "first in-game frame" here is the sum of the synchronous builds after the prebuild started (all on the first one or two in-game frames). The loading screen lasted 0.4-0.8 s from the prebuild start to the first in-game draw, Canyon's 47 tagged entries were done after 1.2 s (a temporary per-entry log, not kept), the prebuild 3.4-3.5 s wall, 13 s of worker CPU, in every run. Frame time unchanged (Field 6.07-6.08 ms avg, Canyon 6.67-6.68 ms). The tagged list was made by remerging `dm_full3` with the tags and `FFP_DETAIL` set on every FFP entry as in commit 372c03a2, so its entries are exactly the shipped ones.
- **Draws wait for in-flight prebuilds (td-db6bda):** the `td-db6bda_*` rows are one exe (cross build of the branch on `b4b940a7`), same environment as the `td-61d3ed_*` rows; in this build the level starts at device frame 34 (no menu idle), the first in-game frame is 48. Both rock pipelines of Canyon's first frame (shipped places 15 and 19) are in flight on a worker when the draw needs them. A draw now waits for the worker instead of compiling the same pipeline a second time, then gets a cache hit (0.6-1.2 ms). The first-frame total did not change: 197-230 ms waiting against 204-216 ms compiling. A temporary per-entry log (`td-db6bda_trace_Canyon`, not kept) shows why: a rock pipeline takes 443-457 ms on a worker while four of them compile in parallel, but 172-176 ms on the render thread. The draws needed places 15 and 19 at 693 and 765 ms after the prebuild started, while the workers had started them at 294 and 489 ms and finished at 751 and 932 ms. So the first wait saved about 110 ms and the second about nothing. What the wait does remove is the duplicate compile (worker CPU and a second driver compile of a 170+ ms pipeline); the first-frame stall itself needs the worker compiles to be faster or to start earlier (td issue "Pipelines: rock pipelines compile 2.5x slower on prebuild workers than on the render thread"). Frame time unchanged (Canyon 6.58-6.61 ms avg in both modes).
- **Worker count (td-1d70eb):** the `td-1d70eb_*` rows are one exe (cross build of the branch on `82b8c0dd`), same environment as the `td-db6bda_*` rows plus the per-entry trace. A rock pipeline costs 435-441 ms on one worker and 446-452 ms with four (thread CPU = wall time), so the workers do not slow each other and the render thread's 172 ms in the td-db6bda runs was only the tail of a worker's compile of the same pipeline. What made the first frame wait is the start time: four workers reached Canyon's rock pipelines (places 15 and 19) only at 295 and 498 ms. With 8 workers they start at 1 and 170-236 ms, and the first frame waits 0-21 ms instead of 216 ms (Field 24 -> 0 ms). Cost: each compile 5-25 % slower (rock 480-575 ms) and 16.3-17.4 s of worker CPU instead of 13.9 s, but the prebuild ends after 2.2-2.3 s instead of 3.6 s. The default is now one worker per physical core, at most 8 (`docs/RHI_DESIGN.md`, "Pipeline prebuild: worker count"); CPUs with up to 8 logical cores keep 4 or fewer as before. Loading lasted 667-698 ms from the prebuild start in six of seven 8-worker runs (4 workers: 682-685 ms) and 777 ms in one (`t8b`). Frame time unchanged (Canyon 6.60-6.62 ms, Field 6.07-6.12 ms avg).
- **Entries by compile cost (td-8f3e16):** the `td-8f3e16_*` rows are one exe (cross build of the branch on `f83207d6`), same environment as the `td-1d70eb_*` rows; `OPENW3D_PIPELINE_PREBUILD_ORDER=0` gives the build order of before for comparison. The level's block is reordered so long compiles start sooner (`docs/RHI_DESIGN.md`, "Pipeline prebuild: level entries by compile cost"). With 4 workers Canyon's first rock pipeline starts at 1 ms and the second at ~360 ms instead of ~295 and ~490 ms; the first frame waits 77-94 ms for that second rock (0 ms in the run whose loading took 767 ms) instead of 203-230 ms, and its builds are done ~125 ms sooner. 2 workers: 645 instead of 862 ms. Prebuild time, worker CPU (13.8-14.1 s with 4 workers) and frame time (Canyon 6.58-6.62 ms, Field 6.07 ms avg) unchanged. Loading from the prebuild start to the first in-game frame: see the RHI_DESIGN section (two long runs not explained).
- **Not measured:** AMD and Intel compile times (only an NVIDIA GPU here; their compilers are often slower, so the cold numbers above are likely a lower bound there), a real driver update (simulated by switching off both caches).

## Write-once GPU data placement (2026-12-26)

Question: grass tufts and the BLAS input buffers (positions, indices, UVs, colours, normals that the any-hit test and hit shading read on every ray) are written once into mapped memory (`VMA_ALLOCATION_CREATE_HOST_ACCESS_SEQUENTIAL_WRITE_BIT`). On a PC without Resizable BAR the host-visible device-local window is about 256 MB; once it is full VMA puts such buffers into host memory, which the GPU reads over PCIe every frame. How much is that data, and what does host placement cost? Close rule: if the forced-host proxy costs under 0.5 ms at 1440p native, no staging into plain VRAM.

New log (`Log_Static_Placement`, `_vulkan.log`, always on): at startup one `Memory: host-visible device-local memory ...` line (none / spans VRAM, i.e. ReBAR or UMA / small window, i.e. no ReBAR); 600 frames after each level start, at each level change and at exit, per class (grass, trees, static BLAS input) the bytes and buffers created since the level started in device-local host-visible, other device-local and host memory, and each BAR heap's usage and budget. `OPENW3D_STATIC_MEMORY=host` keeps these buffers out of the device-local host-visible types (VMA `memoryTypeBits`), so they land in host memory like on a PC whose BAR window is full: the proxy.

Cross build, RTX 5060 Ti (ReBAR on, PCIe 5.0 x8), 3440x1440, `--upscaler none --render-scale 1 --rt-shadows on`, own `openw3d.ini`, Reflex off, grass on (30 tufts/m²). Field and Islands 45 s at the spawn (Islands also `--rt-ao on --rt-reflections on --rt-gi on --rt-relight on`), the densest meadow 30 s with the camera fixed at `meadowA_e` (47 577 tufts, 1.7 M grass triangles in view, from "Grass pass in grass-heavy views"). Run names `td-efe591_<field|islands|meadow>_<mode>` under `build/rrtest/`. `nobar` is a staging path that was built and measured, then dropped (below): the same buffers in plain device-local memory, filled by a copy.

Placement (per level, first 600 frames; the same at level end): Field grass 11.2 MB in 7 buffers (plus the 15 KB shared index buffer, not counted), static BLAS input 0.2-0.3 MB in 164-172 buffers; Islands grass 7.0 MB in 3 buffers, BLAS input 0.1 MB in 64-68 buffers; no trees on either map. All of it in memory type 4 (`DEVICE_LOCAL|HOST_VISIBLE`, the 16 GB heap) by default, in host memory with the proxy. BAR heap usage 1.15 GB of 13 GB budget.

| Run | Frame avg / p99 | Fence wait | World raster | RT total |
|---|---:|---:|---:|---:|
| Field, default (legacy placement) | 14.69 / 15.2 ms | 11.37 ms | 2.17 ms | 12.17 ms |
| Field, proxy: host memory | 14.81 / 15.4 ms | 11.53 ms | 2.22 ms | 12.22 ms |
| Field, staged into device-local | 14.71 / 15.3 ms | 11.42 ms | 2.17 ms | 12.16 ms |
| Islands, all RT, default | 14.85 / 15.2 ms | 13.25 ms | 2.09 ms | 12.48 ms |
| Islands, all RT, proxy: host memory | 14.80 / 15.3 ms | 13.18 ms | 2.09 ms | 12.39 ms |
| Islands, all RT, staged into device-local | 14.81 / 15.2 ms | 13.23 ms | 2.07 ms | 12.44 ms |
| Meadow, default (two runs) | 6.67 / 7.7, 6.68 / 7.6 ms | 3.13 ms | 1.96 ms | 4.19-4.23 ms |
| Meadow, proxy: host memory | 6.82 / 8.1 ms | 3.26 ms | 2.05 ms | 4.25 ms |
| Meadow, staged into device-local (later runs) | 6.69 / 8.0, 6.69 / 7.5 ms | 3.14 ms | 1.96 ms | 4.21 ms |

Findings:
- The data is small: 7-11 MB of grass and well under 1 MB of static BLAS input per level, far below the 96 MB grass cap. It takes a few percent of a 256 MB BAR window, so it does not push the frame rings out either.
- Host memory costs 0.12 ms of frame time at the Field spawn (0.05 ms world raster), nothing measurable on Islands with every RT feature on (the hit shading's attribute reads are not visible), and 0.15 ms in the densest meadow (0.09 ms world raster, the tuft vertex fetch over PCIe). All under the 0.5 ms close rule, so the staging path was not kept (it was built and measured: commit `62f662ad` on the issue branch, same frame times as the default within noise; its first meadow run had a one-off hitch, 7.64 / 13.9 ms, that two later runs did not repeat).
- Estimate for a PC without ReBAR: the same proxy, with the PCIe link of that PC. At PCIe 3.0 x16 (about 16 GB/s, half of this card's link) the meadow cost would be roughly 0.3 ms, still under the rule.
- Limits: one GPU, with ReBAR, so the proxy shows host placement, not a real 256 MB window or another PCIe generation. Only grass and BLAS input on two maps; trees were not on these maps. Skinned-mesh BLAS input (new every frame) stays out of the count and in mapped memory as before.

## RT scene with a crowd of skinned characters (2026-12-27)

What does the RT scene cost with many infantry in view, where every skinned mesh got a brand-new BLAS each frame, and what does refitting persistent skin BLASes gain (docs/RHI_DESIGN.md "Skin BLAS refit")? Cross build, `rrtest.py bench --seconds 40`, Reflex off, own INI plus `--rt-shadows on`, C&C_Field. The crowd: `OPENW3D_CAPTURE_SOLDIERS=n` (n soldiers of the player's preset, `CnC_GDI_MiniGunner_0`, rows of 8, 2 m apart) with `OPENW3D_CAPTURE_SOLDIERS_AT="56 -36 128"`, seen from the views file `crowd 64 -46 3.5 54 -33 1.0` (the bench camera stays there; all soldiers in view, see `~/renegade-captures/td-c812c1/`). `OPENW3D_RT_LOG=1` gives the BLAS counts and, new, the CPU time per frame of the skinned-mesh copies in `Rt_Record_Draw` and of the BLAS work in `Rt_End_World` (buffers, AS objects, recording the builds, freeing last use's AS objects), averaged over the last two thirds of the run. One soldier is 3 skins (BLASes) of about 265 triangles. "Before" = main with only the timers and the spawner added; "after" = the refit; `OPENW3D_RT_SKIN_REFIT=0` on the new build gives the before numbers (64 soldiers DLSS: 7.36 ms, scene 0.40 ms, CPU 0.27 + 0.63 ms). Run names `td-c812c1_<dlss|native>_n<n>` (before), `td-c812c1_refit_*` (after) under `build/rrtest/`.

| Run | Skin BLASes per frame | "scene" GPU before / after | CPU copies before / after | CPU BLAS work before / after | Frame before / after |
|---|---:|---:|---:|---:|---:|
| DLSS 67 % (2293x960), no soldiers | 0 | 0.10 / 0.10 ms | 0 / 0 | 0 / 0 | 6.88 / 6.90 ms |
| DLSS 67 %, 32 soldiers | 96 (25.4k tris) | 0.31 / 0.19 ms | 0.14 / 0.09 ms | 0.33 / 0.07 ms | 7.19 / 7.04 ms |
| DLSS 67 %, 64 soldiers | 192 (50.8k tris) | 0.39 / 0.23 ms | 0.28 / 0.17 ms | 0.63 / 0.13 ms | 7.37 / 7.23 ms |
| Native 3440x1440, no soldiers | 0 | 0.10 / 0.10 ms | 0 / 0 | 0 / 0 | 11.76 / 11.73 ms |
| Native, 32 soldiers | 96 | 0.31 / 0.19 ms | 0.17 / 0.11 ms | 0.39 / 0.08 ms | 12.14 / 12.00 ms |
| Native, 64 soldiers | 192 | 0.39 / 0.22 ms | 0.28 / 0.20 ms | 0.63 / 0.18 ms | 12.21 / 12.18 ms |

- Before: CPU cost grows linearly with the skins in view, about 4.7 us per skin and frame (1.5 us copying, 3.3 us allocating two buffers, creating and destroying an AS object, the size query), so 32 soldiers already cost 0.47-0.56 ms of CPU per frame: over the issue's 0.3 ms mark. The GPU "scene" pass grew by 0.21 ms for the first 32 soldiers and 0.08 ms for the next 32.
- After: per frame about 180 of the 192 skins are refitted (`refits` in the `RT: frame` line), the rest are the staggered full rebuilds (every 32 frames per skin). CPU BLAS work -80 %, copies -35 % (indices, UVs and colours are not copied again), "scene" -0.12 / -0.17 ms. This machine is GPU-bound in these runs (CPU about 2.8 ms of a 7 ms frame), so the frame gains about the GPU saving (-0.13 to -0.15 ms with DLSS); on a weak CPU the 0.4-0.7 ms of CPU saved at 32-64 soldiers count in full.
- The ray passes do not get slower with refitted trees: `shadows rays` and `surface` are equal before and after. The native 64-soldier run's `lights` pass is 0.22 vs 0.30 ms, within the known `lights` drift (0.22-0.29 ms between the before runs alone).
- Image: refit on vs off pixel-identical, both on the still crowd view (`--capture-preroll 30`) and over four frames of a sequence with game time running and the soldiers' idle animation moving (`OPENW3D_CAPTURE_MODELS_AT="66 -48 128" OPENW3D_CAPTURE_SOLDIERS=32 OPENW3D_CAPTURE_MODELS_DIST=6 OPENW3D_CAPTURE_SEQUENCE="70 4 13"`; 24 % of the crowd band changes between its first and last frame). Ray query hits do not depend on the tree, so identical images show the refitted BLASes hold this frame's pose.
- Validation layer 1.4.370 (forced host layer as in RHI_DESIGN.md "World-phase boundaries: by-eye and validation checks"), 32 soldiers, refit on and off: only the known 10 `ShaderOutputNotConsumed` warnings in both.
- Proxy limits: AMD/Intel build and refit speed not measured; one character model (all skins the same size).

## RT skin refit under big pose changes (2026-12-27)

Do refitted skin BLASes (docs/RHI_DESIGN.md "Skin BLAS refit") make the ray passes slower when characters run and fight instead of standing idle? A refit keeps the tree of the last full build and only moves its boxes, so big pose changes and movement loosen them; a full rebuild every 32 frames per skin bounds that. Same setup as "RT scene with a crowd of skinned characters": cross build, `rrtest.py bench --seconds 40`, Reflex off, own INI plus `--upscaler dlss --render-scale 0.67 --rt-shadows on`, C&C_Field, `OPENW3D_CAPTURE_SOLDIERS=64`, `OPENW3D_CAPTURE_SOLDIERS_AT="56 -36 128"`, `OPENW3D_RT_LOG=1`. Views: `crowd 64 -46 3.5 54 -33 1.0` (as before) and `close 59.5 -40.5 2.2 54 -33 1.0` (crowd fills more of the screen). "Action" adds the new `OPENW3D_CAPTURE_SOLDIERS_ANIM="H_A_A0A1,H_A_DIV1,H_A_CRESENTKICK,H_A_BODYSLAM"` (soldier i loops animation i % 4: running 0.73 s, forward dive 0.93 s, kick 0.77 s, body slam 5.9 s) and `OPENW3D_CAPTURE_SOLDIERS_MOVE="3 2"` (each soldier slides 3 m back and forth along its row every 2 s, out of step with its neighbours), so every skin changes pose and place every frame. Compared: refit (default), `OPENW3D_RT_SKIN_REFIT=0` (fresh BLAS every frame, the best tree possible) and `OPENW3D_RT_SKIN_REBUILD=1000000` (refit only, never rebuilt: the worst case). GPU pass times in ms, averages of the last two thirds. Runs `td-a860e9_<view>_<idle|act>[_norefit|_norebuild]` under `build/rrtest/`, captures and table in `~/renegade-captures/td-a860e9/`.

| Run | Frame | scene | shadows rays | surface | relight rays | indirect rays | fog march | lights |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| crowd, idle, refit | 7.28 | 0.224 | 0.020 | 0.340 | 0.620 | 0.025 | 0.534 | 0.121 |
| crowd, idle, fresh build | 7.34 | 0.392 | 0.030 | 0.340 | 0.620 | 0.025 | 0.536 | 0.096 |
| crowd, action, refit (2 runs) | 7.32 / 7.21 | 0.220 / 0.228 | 0.029 / 0.029 | 0.340 / 0.340 | 0.621 / 0.627 | 0.028 / 0.030 | 0.539 / 0.540 | 0.120 / 0.122 |
| crowd, action, fresh build (2 runs) | 7.40 / 7.33 | 0.399 / 0.398 | 0.030 / 0.030 | 0.340 / 0.340 | 0.633 / 0.622 | 0.026 / 0.027 | 0.540 / 0.542 | 0.121 / 0.092 |
| crowd, action, refit, no rebuild | 7.11 | 0.167 | 0.029 | 0.340 | 0.628 | 0.030 | 0.541 | 0.097 |
| close, idle, refit | 7.35 | 0.226 | 0.040 | 0.341 | 0.631 | 0.040 | 0.563 | 0.121 |
| close, idle, fresh build | 7.45 | 0.392 | 0.050 | 0.340 | 0.639 | 0.040 | 0.571 | 0.091 |
| close, action, refit | 7.30 | 0.220 | 0.046 | 0.343 | 0.641 | 0.042 | 0.564 | 0.095 |
| close, action, fresh build | 7.55 | 0.400 | 0.046 | 0.343 | 0.641 | 0.042 | 0.575 | 0.099 |
| close, action, refit, no rebuild | 7.30 | 0.163 | 0.046 | 0.344 | 0.641 | 0.042 | 0.566 | 0.122 |

- No trace cost from refitting under big pose changes: with the action crowd every ray pass is within 0.01 ms of the fresh-build runs, refit or not, in both views. Even never rebuilding (about 5000 frames of refits on each skin's first tree) does not slow any pass. `shadows rays` is the pass that sees the crowd most (0.02-0.05 ms in all); it is equal with action (0.029 vs 0.030, 0.046 vs 0.046). In the idle runs it was 0.01 ms lower with refit than with fresh builds, the opposite of loosened trees.
- `lights` jumps between about 0.09 and 0.12 ms independent of the mode (the known drift); the frame time differences (7.11-7.55 ms) are within run-to-run noise plus the "scene" saving.
- The periodic rebuild itself costs about 0.055 ms of GPU "scene" per frame at 64 soldiers (0.220-0.228 vs 0.163-0.167 ms); CPU BLAS work 0.13-0.16 vs 0.12 ms. Refits per frame: about 196 of 202 skins with the rebuild, all of them without.
- Limits: the harness animations loop, so a pose comes back within at most 6 s and the slide stays within 3 m; poses that never come back (death animations, a character lying for good) and long runs across the map are not covered. The skins' share of the ray passes is small (a few hundredths of a ms), so only a loosening worth more than about 0.005 ms would show. One GPU (RTX 5060 Ti), one character model; AMD/Intel not measured.

## RT skin refit: full rebuild every 256 frames (2026-12-27)

The 32-frame full rebuild of refitted skins cost about 0.055 ms of GPU "scene" at 64 soldiers with no trace benefit measured (previous section), so the default became 256 frames (`RT_SKIN_REBUILD_FRAMES`, vk_rt_skin_refit.h; `OPENW3D_RT_SKIN_REBUILD` still overrides it). Same action crowd and settings as "RT skin refit under big pose changes" (view `crowd`, 64 soldiers running, diving, kicking, sliding; `--upscaler dlss --render-scale 0.67 --rt-shadows on`, `OPENW3D_RT_LOG=1`, `bench --seconds 40`), one build of the change, the old interval with `OPENW3D_RT_SKIN_REBUILD=32`, two runs each. Runs `td-f3fb42_act_<r256|r256b|r32|r32b>` under `build/rrtest/`, table in `~/renegade-captures/td-f3fb42/`.

| run | frame ms | scene | shadows rays | surface | lights | relight rays | indirect rays | refits | CPU BLAS ms |
|---|---|---|---|---|---|---|---|---|---|
| 256 (new default) | 6.53 / 6.58 | 0.175 / 0.177 | 0.027 / 0.029 | 0.340 / 0.340 | 0.123 / 0.121 | 0.625 / 0.628 | 0.029 / 0.029 | ~201 of 202 | 0.125 / 0.117 |
| 32 (old default) | 6.66 / 6.62 | 0.226 / 0.229 | 0.030 / 0.029 | 0.341 / 0.340 | 0.124 / 0.123 | 0.636 / 0.630 | 0.030 / 0.028 | 194-197 of 202 | 0.134 / 0.135 |

- "Scene" -0.05 ms per frame, close to the never-rebuild runs of the previous section (0.163-0.167 ms); CPU BLAS work -0.01 ms. The frame gains about 0.05-0.1 ms (within run-to-run noise beyond the scene saving).
- Ray passes equal within 0.01 ms, as with never rebuilding.
- At 60-150 fps a skin's tree is now at most 2-4 s old. Poses that do not come back: next section.

## RT skin refit with poses that do not come back (2026-12-27)

The earlier refit runs used looping animations and a 3 m slide, so every pose came back within seconds. Here the poses do not: soldiers that fall and lie for good, and soldiers that run round and round so their place and heading keep changing. Two new harness options (`rendercapture.cpp`): an animation name ending in `!` in `OPENW3D_CAPTURE_SOLDIERS_ANIM` plays once and holds its last frame (the soldier is put in the locked animation state, as the Mendoza boss does), and `OPENW3D_CAPTURE_SOLDIERS_MOVE="<metres> <seconds> circle"` makes each soldier run round a circle of that diameter about its place, facing along the path, one lap in that many seconds, each soldier a little out of phase. Same setup as "RT skin refit under big pose changes" (C&C_Field, view `crowd`, 64 soldiers, `--upscaler dlss --render-scale 0.67 --rt-shadows on`, `OPENW3D_RT_LOG=1`, `bench --seconds 40`). "Dead": `OPENW3D_CAPTURE_SOLDIERS_ANIM="H_A_622A!,H_A_632A!,H_A_612A!,H_A_FLMB!"` (the game's death falls, 1.8-3.9 s, then lying; the averaged last two thirds are all lying). "Run": `OPENW3D_CAPTURE_SOLDIERS_ANIM=H_A_A0A1` plus `OPENW3D_CAPTURE_SOLDIERS_MOVE="6 20 circle"` (running on a 6 m circle, the heading turns 18 degrees a second, about 45 degrees between two 256-frame rebuilds, a full turn in 20 s). Modes as before: refit (default, rebuild every 256 frames), `OPENW3D_RT_SKIN_REFIT=0` (fresh build every frame) and `OPENW3D_RT_SKIN_REBUILD=1000000` (never rebuilt: the dead soldiers' trees were built standing, the runners' facing another way). Runs `td-eb9e1f_<dead|run|runb>[_norefit|_norebuild]` under `build/rrtest/`, table and the by-eye frames of both scenes (`seq_dead_crop.png`: lying at about 3 and 13 s; `seq_run_crop.png`) in `~/renegade-captures/td-eb9e1f/`.

| run | frame ms | scene | shadows rays | surface | lights | relight rays | indirect rays | refits | CPU BLAS ms |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| dead, refit | 6.57 | 0.169 | 0.020 | 0.341 | 0.121 | 0.623 | 0.020 | ~202 of 202 | 0.124 |
| dead, fresh build | 6.92 | 0.392 | 0.029 | 0.340 | 0.112 | 0.628 | 0.020 | 0 of 201 | 0.789 |
| dead, refit, no rebuild | 6.54 | 0.160 | 0.021 | 0.340 | 0.100 | 0.630 | 0.020 | 202 of 202 | 0.123 |
| run, refit (2 runs) | 6.55 / 6.55 | 0.183 / 0.182 | 0.026 / 0.030 | 0.340 / 0.340 | 0.105 / 0.122 | 0.628 / 0.620 | 0.029 / 0.025 | ~202 of 202 | 0.125 / 0.124 |
| run, fresh build (2 runs) | 6.80 / 6.81 | 0.400 / 0.401 | 0.030 / 0.029 | 0.340 / 0.340 | 0.121 / 0.099 | 0.622 / 0.631 | 0.022 / 0.026 | 0 of 201 | 0.632 / 0.648 |
| run, refit, no rebuild | 6.51 | 0.172 | 0.021 | 0.340 | 0.096 | 0.622 | 0.025 | 202 of 202 | 0.123 |

- No trace cost from refitted trees with poses that do not come back: every ray pass is within the run-to-run spread of the fresh-build runs, also when the trees are never rebuilt (lying soldiers refitted from the standing tree for about 6000 frames, runners from a tree built facing another way). `shadows rays`, the pass that sees the crowd most, is 0.020-0.030 ms in all runs, with the refit runs at or below the fresh ones, as in the idle and action runs.
- `indirect rays` in the run scene is 0.025 / 0.029 ms with refit and 0.022 / 0.026 ms with fresh builds: the repeat runs overlap, so this is noise, not a loosened tree (never rebuilt: 0.025). `lights` drifts between 0.096 and 0.122 ms independent of the mode, as known.
- Refit against fresh build here: "scene" -0.22 ms, CPU BLAS work -0.5 to -0.67 ms, frame -0.25 to -0.35 ms. The 256-frame rebuild costs about 0.01 ms of "scene" against never rebuilding.
- So the 256-frame rebuild interval is kept; this measurement gives no reason for a shorter one. It stays as a bound on tree age.
- Limits: one GPU (RTX 5060 Ti), one character model, AMD/Intel not measured. The runners stay on 6 m circles in view (the bench camera does not follow), so a run across the map is stood in for by place and heading that keep changing; a pure move without turning leaves a skin's vertices in the same relation to each other and cannot loosen a refitted tree more than this. The skins' share of the ray passes is small (a few hundredths of a ms), so only a loosening worth more than about 0.005 ms would show.

## M01 after the intro: dynamic draws as skins (2026-12-27)

User report: M01 runs at about 3 fps as soon as the player gets control (the intro is smooth), since main 5dada215. Reproduced with the user's savegame right after the intro (`--env OPENW3D_CAPTURE_SAVE=savegame19.sav`, "Start - Nach Intro", `--map M01.mix`), and with the campaign start (`OPENW3D_CAPTURE_CAMPAIGN=1`, 180 s: smooth for the intro, 200 ms frames from about 70 s on). The plain `--map M01.mix` bench at the spawn point does not show it. Bisected with deployed branch exes (fine up to td-c3740f, slow from td-294fb5), then `OPENW3D_RT_SKIN_REFIT=0` on the slow build: the skin BLAS refit. `OPENW3D_RT_LOG=1`: about 300 dynamic draws per frame got new keys every frame, only 11 refits, 9106 BLASes cached, CPU BLAS work 360 ms per frame. Fix: a dynamic draw becomes a kept skin only when its key was drawn last frame too (docs/RHI_DESIGN.md "Skin BLAS refit"). Cross build, own INI, `rrtest.py bench`, savegame19:

| Run | Frames | Frame avg | p50 | p99 | CPU BLAS work | BLASes cached |
|---|---:|---:|---:|---:|---:|---:|
| 5dada215 (`renegade_xwin.exe`), 30 s | 22 counted | 200 ms (every frame) | 200 | 200 | 360 ms | 9106 |
| 5dada215, `OPENW3D_RT_SKIN_REFIT=0`, 20 s | 2744 | 7.28 ms | 7.20 | 9.80 | - | - |
| fix, 30 s | 4217 | 7.02 ms | 7.00 | 7.70 | 0.76 ms | 119 |

- The 64-soldier crowd (setup of "RT scene with a crowd of skinned characters", DLSS 67 %, `--rt-shadows on`) on the fix: 187 of 192 skins refitted per frame, CPU BLAS work 0.126 ms, frame 6.89 ms: the refit's gain stays.
- Runs `td-8fc690_*` under `build/rrtest/`.

## Smooth silhouettes in a crowd: weld rebuilds (2026-12-27)

With smooth silhouettes on, `Get_Welded_Normals` (vk_draw.cpp) rebuilt the welded normals of the **whole** shared dynamic vertex buffer (5000 vertices) after every lock of it, and every skin category's lock bumps the buffer's version. Measured with the new `welds` columns of the `perf:` line (rebuilds per frame, vertices welded per frame, their CPU ms; `rrtest.py bench` stores them as `welds_per_frame`, `weld_vertices_per_frame`, `weld_ms`). Same crowd as "RT scene with a crowd of skinned characters" (`OPENW3D_CAPTURE_SOLDIERS=n`, `OPENW3D_CAPTURE_SOLDIERS_AT="56 -36 128"`, views file `crowd 64 -46 3.5 54 -33 1.0`), cross build, `bench --seconds 40`, own INI plus `--upscaler dlss --render-scale 0.67 --smooth-silhouettes on`. Before = main plus only the counters (`td-9f56cb_before_n<n>`), after = range weld plus kept grouping (`td-9f56cb_after2_n<n>`; `td-9f56cb_after_n<n>` is the range weld alone).

| Run | Rebuilds per frame | Vertices welded per frame before / after | Weld CPU before / range only / after | CPU in draws before / after | Frame before / after |
|---|---:|---:|---:|---:|---:|
| No soldiers | 1.1 | 5517 / 266 | 0.068 / 0.007 / - ms | 0.42 / 0.37 ms | 6.85 / 6.94 ms |
| 32 soldiers | 8.0 | 40001 / 21609 | 0.467 / 0.288 / 0.224 ms | 1.10 / 0.84 ms | 7.06 / 7.09 ms |
| 64 soldiers | 15.0 | 75001 / 42946 | 0.956 / 0.769 / 0.453 ms | 1.91 / 1.36 ms | 7.22 / 7.20 ms |

- Not one rebuild per skin draw as the issue assumed: the engine writes all visible skins of a category in one lock (`DX8SkinFVFCategoryContainer::Render`) and then draws them, so it is one rebuild per lock, about one per 13 skins here. Each still welded all 5000 vertices, about 12.7 ns per vertex on this CPU (0.064 ms per rebuild).
- Welding only the lock's range halves the vertices (a lock holds about 2900 of the 5000); keeping the grouping of coincident vertices between frames (only checked, not hashed again) takes the rest of the gain: 64 soldiers -0.50 ms CPU (-53 %), 32 soldiers -0.24 ms. The frame barely moves because this machine is GPU-bound (fence wait 3.5-5.5 ms); on a weak CPU the saving counts in full. Per welded vertex now about 10.5 ns, so a CPU half as fast would spend about 0.9 ms at 64 soldiers instead of about 1.9 ms.
- The 64-soldier "range only" run was noisy (p99 14.8 ms, another agent's build likely ran); its weld time is an upper bound.
- Image: old path (`OPENW3D_PN_WELD_RANGE=0`) vs new on the still crowd view (32 soldiers, `--capture-preroll 30`) and over four frames of the moving sequence (`OPENW3D_CAPTURE_MODELS_AT="66 -48 128" OPENW3D_CAPTURE_SOLDIERS=32 OPENW3D_CAPTURE_MODELS_DIST=6 OPENW3D_CAPTURE_SEQUENCE="70 4 13"`): pixel-identical (max diff 0). Smooth silhouettes do show in that view (on vs off: 0.32 % of the pixels above 8/255, max diff 146), so the check covers them. Captures and reports: `~/renegade-captures/td-9f56cb/`.

## RT render targets (2026-12-27)

VRAM of the RT render targets from the new `RT targets` log line (VMA allocation sizes, MB = 2^20 bytes), cross build, all RT features on, volumetric fog and smoke on, `--upscaler none --render-scale 1`. "Before" is the same build with `OPENW3D_RT_TARGETS_KEEP=1` (the old behaviour). The 4K rows are not measured: the display is 3440x1440, so they are the 3440x1440 allocations scaled by the pixel count (x1.674).

| case | resolution | before | after | saved |
|---|---|---:|---:|---:|
| all RT on | 3440x1440 | 604.7 | 574.5 | 30.2 (fog 80.6 -> 50.4: RtFogHalf at a quarter) |
| all RT on | 3840x2160 (scaled) | 1012 | 962 | 50 |
| GI and relighting off, bump maps on | 3440x1440 | 483.8 | 332.6 | 151.1 (RtFogHalf 30.2, relight light images 120.9 the detail pass never used) |
| GI and relighting off, bump maps on | 3840x2160 (scaled) | 810 | 557 | 253 |

- Breakdown at 3440x1440, all on: output+surface 120.9, shadows/AO 161.2, indirect 120.9, relight 120.9, histories 0 (native: no temporal upscaler), fog 50.4 MB.
- **Freed on a toggle in game** (`rrtest.py live-check`, Islands, the INI's DLSS 67 %, 2293x960): GI 1 -> 0 309.4 -> 237.7 MB (indirect 53.8 and its history 17.9), relighting 1 -> 0 309.4 -> 237.7 MB (relight 53.8 and its history 17.9). At 3440x1440 native each of the two frees 120.9 MB (more than the 50 MB the issue's close rule asks for). The toggled picture matches a fresh start in both, Vulkan validation 0 errors. `live-check RayTracedGI 0 --from 1 --repeat 6`: the log alternates 309.4 / 237.7 MB, no leak.
- Image check: `capture-set --only field effects` before vs after: all 17 views bit-identical (max diff 0, noise reference before vs before2); the smoke's half-resolution march forced with `OPENW3D_SMOKE_HALF_COVERAGE=0.001` (log: "half resolution"): 8 views bit-identical; GI and relighting off: 8 views bit-identical. Captures and reports in `~/renegade-captures/td-1a0ba1/`.
- Frame time not measured: on the 16 GB reference card the targets never run out of memory, so the gain is bytes, not fps (the fog march writes the same texels as before).

## RT scene keep window (2026-12-27)

Do static BLASes churn when the player looks around at high frame rates? Cross build, `rrtest.py bench` 60 s on `C&C_Islands.mix`, the player's own INI plus `--upscaler none --render-scale 1 --rt-shadows on` (3440x1440 native), `OPENW3D_RT_LOG=1`. The camera looks around from the shore (`tests/render/rt_keep_turn.views`, 4 directions, `OPENW3D_CAPTURE_PLAY_TURN=3`: each direction 3 s, then 9 s out of view). "Old" is the same build with `OPENW3D_RT_KEEP_SECONDS=0` (600 frames as before), "new" the 15 s default. Uncapped ran at about 94 fps here (GPU-bound with all RT passes), so the 600 frames were about 6.4 s; at 144 or 240 fps the old window is shorter and the churn larger. Counts from the `RT keep` log line at the end of the run (since the RT start, level load included).

| run | fps | static BLAS evicted | rebuilt after eviction | per minute | prelit instances kept | resident static BLAS | frame avg / p99 / max ms | RT GPU avg ms | RT GPU of build frames avg / max ms |
|---|---:|---:|---:|---:|---:|---:|---|---:|---|
| old, uncapped | 94 | 789 | 568 | ~620 | 112 | 138 (1.1 MB) | 10.68 / 11.50 / 76.8 | 7.23 | 7.10 / 7.25 |
| old, 60 fps cap | 60 | 27 | 0 | 0 | 141 | 293 (1.7 MB) | 16.72 / 16.70 / 62.2 | 7.38 | none after load |
| new, uncapped | 94 | 202 | 0 | 0 | 141 | 291 (1.5 MB) | 10.66 / 11.40 / 57.0 | 7.22 | 7.56 / 7.63 |
| new, 60 fps cap | 60 | 119 | 0 | 0 | 141 | 291 (1.5 MB) | 16.73 / 16.70 / 74.5 | 7.35 | 7.57 / 7.66 |

- **Churn:** with the old window the uncapped run freed what was out of view for 9 s and rebuilt it on every turn back: 568 rebuilds of the same geometry in under a minute. At 60 fps the 600 frames were 10 s, longer than the 9 s out of view, so nothing was rebuilt: the frame rate alone decided. With the time window neither run rebuilt anything (the evictions left are level-load geometry not drawn again).
- **Missing casters:** the old uncapped run ended with 112 prelit instances in the TLAS against 141 in the other three runs: 29 level pieces behind the camera (shadow and occlusion casters) had left the scene. No capture pair was taken; the instance counts are the evidence.
- **Cost of a rebuild frame:** small on Islands. The rebuilt meshes are small (the whole static set is 1.5 MB of BLAS and attributes), and the frames that built static BLASes had RT GPU times within 0.4 ms of the average. Frame time average and p99 equal within noise; the max is a single load hitch in every run and is noise. Bigger maps with large prelit meshes were not measured.
- **Memory:** keeping the off-screen geometry costs 0.4 MB of BLAS here (1.1 -> 1.5 MB resident); the 15 s window drops to 2.5 s while a device-local heap runs at 90 % of its VMA budget (did not happen: 1558 of 14620 MB).
- Close rule of the issue (< 1 rebuild of the same BLAS per minute uncapped): met with the new window, 0 rebuilds.
- Not measured: a real 144/240 Hz setup (uncapped here is 94 fps), other maps, a memory pressure case. Runs in `build/rrtest/td-7ebbe1_{old,new}_{unc,60}/` of the main checkout.

## Ambient life (AmbientLife) (2026-12-28)

C&C_Islands, 30 s `--capture-play`, 3440x1440 output, same build with `OPENW3D_AMBIENT_LIFE=0` and `1` (`OPENW3D_AMBIENT_FLOCK_DELAY=1`), two runs each: off 8.34 / 8.34 ms average (p99 8.7 / 9.7), on 8.32 / 8.32 ms (p99 8.6 / 8.7). Within noise: a few hundred particles at most (90 per moving vehicle, 180 leaves or 40 dust wisps, a flock, short spark bursts) drawn as ordinary sprites. Summaries in `~/renegade-captures/td-ab5121/bench/`.

## Impact effects (ImpactEffects) (2026-12-29)

C&C_Islands, 30 s `--capture-play` with the camera at `impacts_concrete.views` and the chaingun firing at the GDI wall from play frame 30 to 1900 (`OPENW3D_CAPTURE_FIRE=30 1900 Weapon_Chaingun_Player 1`, about 14 s of continuous hits, the package cap of 48 alive reached), 3440x1440 output, same build with `OPENW3D_IMPACT_EFFECTS=1` and `0`, two runs each. Frame times over frames 60..1900 (the burst):

| Mode | off avg (p99) | on avg (p99) |
|---|---|---|
| RT | 8.419 (10.3) / 8.377 (10.0) ms | 8.381 (9.9) / 8.420 (10.7) ms |
| non-RT (`OPENW3D_RT=0`) | 6.332 (6.9) / 6.349 (6.9) ms | 6.276 (6.8) / 6.374 (7.0) ms |

Within run-to-run scatter in both modes (a few hundred sprites and a few line loops). The runs used builds from before the last look changes (picture shapes, dust size 0.95 to 1.1 m, chip size 0.07 to 0.10 m); the particle counts are the same. Summaries and play logs in `~/renegade-captures/td-fa9c18/bench/`.

## First-person weapon sun fade (ViewModelSunFade) (2026-12-29)

C&C_Islands, 30 s `--capture-play`, 3440x1440 output (2293x960 render), RT off (`OPENW3D_RT=0`), the player strafing in and out of the hangar shade four times (`OPENW3D_CAPTURE_PLAYER_AT="-106 35 135"`, `OPENW3D_PLAY_INPUT` left/right 2 s each), same build with `OPENW3D_VIEWMODEL_SUN_FADE=0` and `1`: off 5.46 ms average (p50 5.50, p99 5.80), on 5.43 ms (p50 5.40, p99 5.70); CPU in draws 0.22 / 0.23 ms. Within noise: the fade recomputes one light environment per frame for a quarter second after each change of the sun verdict. Runs `td-85c481_bench_fade<0|1>`, copies in `~/renegade-captures/td-85c481/bench/`.

## Backlit faces keep some sky (2026-12-29)

`docs/RHI_DESIGN.md` "Backlit faces keep some sky": sky share of the sun-averted rule averaged over the subgroup, sky fill 0.5, floor 0.4. Cross build of branch `td/td-8aaf15` (exe `renegade_td-8aaf15.exe`) against the same tree with main's `rt_relight.comp` (exe `renegade_td-8aaf15_main.exe`, the shader is the only difference), reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults`, Islands at `islands_beach_n`, benches 60 s, two runs each. Runs under `~/renegade-captures/td-8aaf15/`.

| run | frame avg ms | p99 ms | RT total ms | relight rays ms | relight filter ms |
|---|---:|---:|---:|---:|---:|
| main 1 / 2 | 4.40 / 4.40 | 4.50 / 4.50 | 3.59 / 3.60 | 0.17 / 0.18 | 0.31 / 0.31 |
| this 1 / 2 | 4.40 / 4.39 | 4.50 / 4.50 | 3.60 / 3.58 | 0.18 / 0.17 | 0.31 / 0.31 |

No measurable cost. RT off (`--rt-* off --rt-relight off`, also with `--bump-maps off`, and `OPENW3D_RT=0`): the two exes differ in 0.5 % of the pixels by at most 8/255, spread evenly over the frame as grain and edge shimmer, also with `OPENW3D_RT=0`, where no relighting code runs. The logs show the first pipelines of the two exes built one frame apart (frame 47 vs 48), which shifts the temporal noise phase; the same exe under a second name and repeated runs of one exe are bit-identical. Not a rendering change.

## Ceiling fixtures light the room (2026-12-29)

`docs/RHI_DESIGN.md` "Ceiling fixtures light the room". Cross builds: before = main `c0e868be` (`renegade_td-84ae4d_before.exe`), after = branch `td/td-84ae4d` (`renegade_td-84ae4d.exe`). Reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults --emissive-lights on` (2293x960 -> 3440x1440), 60 s benches; interior with the camera at `int_barracks_e` (C&C_Field barracks, two strip lights in reach), outdoors at `islands_beach_n` (C&C_Islands; the Field spawn is inside the barracks). Runs `td-84ae4d_bench_<in|out>_<before|new>` (copies in `~/renegade-captures/td-84ae4d/`).

| place | frame avg ms before -> after | p99 ms | RT total ms | `lights` pass ms |
|---|---:|---:|---:|---:|
| barracks `int_barracks_e` | 6.53 -> 6.65 | 6.8 -> 6.9 | 5.20 -> 5.31 | 0.23 -> 0.36 |
| Islands `islands_beach_n` | 4.40 -> 4.37 | 4.5 -> 4.5 | 3.58 -> 3.57 | (none) |

- The cost is the longer reach (9 m instead of 7) of the ceiling fixtures: more pixels inside a light's range, each with its shadow ray. The number of lights does not change (the lamps were already picked). Within the +0.1-0.3 ms the issue estimated.
- Outdoors no ceiling fixture is in reach: no change.

## Volumetric fog: no history across a camera cut (2026-12-29)

`docs/RHI_DESIGN.md`, "Volumetric fog: no history across a camera cut". The change is one comparison per frame on the CPU (`Fog_History_Reusable`); no pass, ray or image was added, so no bench run was made. Image check: `capture-set` of the visual test set with `--volumetric-fog on` and `off` (`--fov 110`), parent vs this, `diff-set` reports in `~/renegade-captures/td-b7e7d7/rendiff/`.

## Screen-space sun shafts (SunShafts) (2026-12-29)

C&C_Islands, cross build of branch `td/td-0e2ed5`, 3440x1440 output, reference settings `--upscaler dlss --render-scale 0.67 --visual-defaults` plus `--volumetric-fog off` (2293x960 render), benches 45 s with the camera held at one view of the visual test set (`--views`), same exe with `--sun-shafts off` and `on`. "Pass" is the `shafts` mark of `OPENW3D_RT_PROFILE` (GPU time of the three dispatches, mask + blur at half resolution and the add).

| place | path | off avg / p99 ms | on avg / p99 ms | pass ms |
|---|---|---:|---:|---:|
| `islands_sky_sun` (sun in view) | RT | 5.82 / 6.0 | 5.97 / 6.1 | 0.15 |
| `islands_sky_sun` (sun in view) | non-RT | 5.50 / 5.7 | 5.70 / 5.9 | 0.15 |
| `islands_beach_n` (sun behind) | RT | 4.40 / 4.6 | 4.40 / 4.5 | skipped |

- The first version (blur sampling depth and colour at full resolution, 40 samples) cost 0.25 ms in the sun view (RT 5.82 -> 6.06 ms); a separate half-resolution mask brought the pass to 0.16 ms, 32 samples instead of 40 to 0.15 ms, with no visible change.
- With the sun behind the camera, far off screen, below the horizon or at night the pass is not dispatched: no cost. In frames where the volumetric fog runs it is skipped too.
- Runs `td-0e2ed5_bench_*` (first version and the off rows), `td-0e2ed5_bench2_*` (mask, 40 samples), `td-0e2ed5_bench3_*` (final) under `build/rrtest/`, copies of the summaries in `~/renegade-captures/td-0e2ed5/bench/`.
## First-person weapon shadows (ViewModelShadows) (2026-12-29)

`docs/RHI_DESIGN.md` "First-person weapon: per-pixel sun shadow". C&C_Islands, 30 s `--capture-play`, 3440x1440 output (2293x960 render), the player strafing in and out of the hangar shade four times (`OPENW3D_CAPTURE_PLAYER_AT="-106 35 135"`, `OPENW3D_PLAY_INPUT` left/right 2 s each, as for ViewModelSunFade), same build with `OPENW3D_VIEWMODEL_SHADOWS=0` and `1`:

| run | frame avg ms | p50 | p99 | RT total ms |
|---|---:|---:|---:|---:|
| RT off (`OPENW3D_RT=0`, shadow maps), option off / on | 5.48 / 5.49 | 5.50 / 5.50 | 5.80 / 5.90 | - |
| RT on, option off / on | 7.19 / 7.20 | 7.10 / 7.10 | 8.80 / 7.70 | 5.35 / 5.39 |

Within noise: no new pass or ray. With RT the weapon's pixels (about 10 to 15 % of the screen) now take the existing sun shadow rays of the lighting pass and skip its AO rays; without RT the weapon's few draws leave the shadow map and are read as receivers. Runs `td-96654a_bench_rt<0|1>_vms<0|1>`, copies in `~/renegade-captures/td-96654a/bench/`.

## Glass reflection (2026-12-29)

td-1feec3 (docs/RHI_DESIGN.md "Glass reflection"). C&C_Hourglass in daylight, the five glass test models (`OPENW3D_CAPTURE_MODELS=v_gdi_humvee,v_gdi_trnspt,v_nod_apache,v_nod_trnspt,v_pickup01`, `MODELS_AT "-3 -115 180"`, spacing 12), the camera held on the GDI transport's cockpit (`glass_gdi_trnspt_front`: the windows fill a good part of the screen), player INI (RT on, DLSS 67 %, 2293x960 render), 30 s benches alternating. Before = the branch base `a5b083cf` with the installed HD set (version 21), after = this branch with a version 22 set (material maps of the glass pictures and atlases made again). Runs `td-1feec3_bench_*` under `build/rrtest/`.

| Run | Frame avg | p99 | `world raster` | RT total |
|---|---:|---:|---:|---:|
| before 1 / 2 | 8.90 / 8.93 ms | 9.4 / 10.8 ms | 2.19 / 2.18 ms | 6.31 / 6.36 ms |
| after 1 / 2 | 8.97 / 8.95 ms | 11.1 / 9.3 ms | 2.23 / 2.22 ms | 6.34 / 6.31 ms |

- The world raster gets about 0.04 ms dearer in both pairs (2.18 -> 2.23 ms), the frame about as much (8.92 -> 8.96 ms, within the run-to-run spread); the RT passes do not change (the reflection pass is untouched). The glass block runs only on draws whose picture has glass; the rest of the cost is the larger fragment module.
- Image check (rendiff, before vs after, entries field, islands, interior, geo_vehicles, geo_vehicles_day; `~/renegade-captures/td-1feec3/rendiff/summary.md`): Field bit-identical except `field_obelisk` and `field_distance_haze` (0.016 % and 0.001 % of pixels); the others differ at most 8/255 in under 0.01 % of pixels, the known grain between two different binaries. The test set's vehicles (medium tank, mammoth, Humvee, buggy, APC) have no glass texels the raster path reaches, so nothing there changes.

**RT reflections per texel (td-c3bb92, 2026-12-29).** Same scene and view (`glass_gdi_trnspt_front`), RT on, the version 22 variant set, 30 s benches alternating, one exe: `OPENW3D_GLASS_RT=0` (off) vs on. Runs `td-c3bb92_bench_{off1,on1,off2,on2}` under `build/rrtest/` (copies in `~/renegade-captures/td-c3bb92/bench/`).

| run | frame ms | water+reflections ms | world raster ms |
|---|---:|---:|---:|
| off1 | 8.96 | 0.01 | 2.26 |
| on1 | 9.12 | 0.05 | 2.29 |
| off2 | 8.93 | 0.01 | 2.28 |
| on2 | 8.97 | 0.05 | 2.28 |

- The reflection pass now runs on the tiles of the glass vehicles: +0.04 ms. The frame difference (+0.16 and +0.04 ms) is within the run-to-run spread.

## Sun shadow maps at night (2026-12-29)

`docs/RHI_DESIGN.md` "Sun shadow maps at night: the moon shades only its share of the bake". One float of the shadow state is chosen by the level's night flag (`Shadow_Prelit_Strength`); no pass, sample or draw was added, so no bench run was made. Image check: `capture-set` non-RT (islands, field, snow, interior, rain) and RT (islands, field, interior), parent vs this, `diff-set` reports and side by sides in `~/renegade-captures/td-563d38/`.

## Sun shadow maps by day (2026-12-29)

`docs/RHI_DESIGN.md` "Sun shadow maps by day: the sun shades only its share of the bake". One float of the shadow state changes by day (`Shadow_Prelit_Strength`); no pass, sample or draw was added. One non-RT bench run each on C&C_Islands (`rrtest.py bench`, default 30 s, `--upscaler dlss --render-scale 0.67 --visual-defaults` with RT passes, volumetric fog and sun shafts off, render 2293x960), parent vs this: frame avg 5.53 vs 5.55 ms, p50 5.50 vs 5.50 ms, world raster 2.23 vs 2.23 ms; within run-to-run spread, no cost. Image check: `capture-set` non-RT and RT (islands, field, interior, geo_islands, geo_vehicles_day, readability_day), `diff-set` reports and side by sides in `~/renegade-captures/td-1a0092/`.

## Blast light through the smoke (OPENW3D_SMOKE_FLASH_SHADOW) (2026-12-29)

`docs/RHI_DESIGN.md` "Volumetric smoke: blast light through the plume". The heavy fight of the `effects` set (`OPENW3D_CAPTURE_BLASTS` one blast every 5 steps, repeating, `OPENW3D_CAPTURE_EFFECTS_AT="45 -27"`, `--views tests/render/visual_set/effects.views`), cross build, own INI (DLSS 67 % of 3440x1440, render 2293x960, RT and volumetric smoke on), `rrtest.py bench --seconds 30`. One build, `OPENW3D_SMOKE_FLASH_SHADOW=0` (old) and `1` (default), two runs each, alternating:

| run | frame avg ms | p99 | RT total ms | smoke prepass ms | smoke march ms |
|---|---:|---:|---:|---:|---:|
| off r1 / r2 | 14.30 / 14.30 | 19.00 / 17.10 | 12.33 / 12.37 | 0.16 / 0.16 | 5.66 / 5.59 |
| on r1 / r2 | 14.40 / 14.41 | 17.10 / 16.80 | 12.48 / 12.32 | 0.28 / 0.29 | 5.60 / 5.52 |

The prepass grows by 0.12 to 0.13 ms (one optical-depth sum over the particles per particle and dynamic light in reach); the march is unchanged. Frame +0.1 ms, within the issue's estimate (0.05 to 0.15 ms). By day (`ref` at or above 1.2) the occlusion is skipped, so it costs nothing there. Runs `td-2810fe_fight_s<0|1>_r<1|2>` in `~/renegade-captures/td-2810fe/`.

## Blast light through the smoke by day (OPENW3D_SMOKE_FLASH_SHADOW_DAY) (2026-12-29)

`docs/RHI_DESIGN.md` "Volumetric smoke: blast light through the plume by day". The heavy fight of the `effects_day` set on C&C_Hourglass (`OPENW3D_CAPTURE_BLASTS` with its eight explosions, one every 5 steps, repeating, `OPENW3D_CAPTURE_EFFECTS_AT="-15 -115"`, `--views tests/render/visual_set/effects_day.views`), cross build, own INI (DLSS 67 % of 3440x1440, RT and volumetric smoke on), `rrtest.py bench --seconds 30`. One build, `OPENW3D_SMOKE_FLASH_SHADOW_DAY=0` (old daytime look) and `1` (default), two runs each, alternating:

| run | frame avg ms | p99 | RT total ms | smoke prepass ms | smoke march ms |
|---|---:|---:|---:|---:|---:|
| day 0 r1 / r2 | 14.55 / 14.75 | 17.9 / 17.7 | 11.98 / 12.36 | 0.16 / 0.16 | 5.35 / 5.65 |
| day 1 r1 / r2 | 14.69 / 14.78 | 17.7 / 18.7 | 12.24 / 12.15 | 0.28 / 0.29 | 5.44 / 5.36 |

The prepass grows by 0.12 to 0.13 ms during big blasts (the optical-depth sums towards each dynamic light now also run by day), as at night; the march is unchanged (its spread between runs is larger than any change). Frame +0.1 ms on average, within the issue's estimate (0.1 to 0.3 ms); no blast, no cost. Summaries in `~/renegade-captures/td-428dc6/bench/` (runs `td-428dc6_bench_d<0|1>_r<1|2>`).

## Water edge seam and swash (2026-12-29)

`docs/RHI_DESIGN.md` "Water edge without a dark seam, swashing shore foam". Exe of the branch against the same tree with the two shaders of main (`renegade_td-593f88_before.exe`), C&C_Islands, camera held at `islands_shore_water` (`islands.views`), 40 s, two runs each, RT at the reference settings of the player's INI:

| run | frame avg ms | RT total ms | water+reflections ms |
|---|---:|---:|---:|
| before r1 / r2 | 7.36 / 7.26 | 5.33 / 5.33 | 0.30 / 0.30 |
| after r1 / r2 | 7.40 / 7.33 | 5.39 / 5.39 | 0.36 / 0.36 |

The water pass grows by 0.06 ms (the up probe where the refracted ray found nothing; a first version that probed every pixel deeper than 0.6 m cost 0.11 ms). Non-RT (`OPENW3D_RT=0`): frame 5.44 / 5.43 ms, unchanged (the swash is a few ALU per water pixel).

Image check (`capture-set` islands, rain, waterfall, snow, RT and `OPENW3D_RT=0`, `rendiff` via `diff-set`): column x=2300 across the waterline of `islands_shore_water` (6x2 px means, y=1240 to 1252): before 195 158 55 44 75 134 155, after 194 195 196 197 169 137 150; the seam is gone, the lowest value left is the anti-aliased edge of the beach that was there before as well. Views with water change at the shore foam (`islands_shore_water`, `rain_shore_water` 0.43 % of pixels above 8/255); every other view stays within the noise of two binaries (at most 0.13 % of pixels above 8/255, scattered single pixels over grass and distant sea; two builds of this branch are bit-identical there). A held-camera sequence (`OPENW3D_CAPTURE_SEQUENCE="60 8 30"`, `OPENW3D_CAPTURE_SEQUENCE_VIEW=1`) shows the foam band widening and narrowing between frames. Runs `td-593f88_<before|after5>_rt`, `td-593f88_<before|after>_raster`, `td-593f88_seq_*`, `td-593f88_bench5_*`; copies, side-by-sides and rendiff reports in `~/renegade-captures/td-593f88/`.

## Shoreline wet sand band (2026-12-29)

`docs/RHI_DESIGN.md` "Shoreline: wet sand band from the distance to the water". One exe, band off (`OPENW3D_SHORE_WET=0`) against on, C&C_Islands, camera held at `islands_shore_water` (`20 -150 3 60 -200 0`), 40 s, the player's INI (RT reference settings), two runs each RT, one each `OPENW3D_RT=0`:

| run | frame avg ms | p99 ms | RT total ms | world raster ms |
|---|---:|---:|---:|---:|
| off r1 / r2 | 7.16 / 7.09 | 8.9 / 8.5 | 5.41 / 5.39 | 1.45 / 1.43 |
| on r1 / r2 | 7.15 / 7.14 | 7.8 / 7.4 | 5.39 / 5.39 | 1.48 / 1.47 |
| on, map on the worker | 7.14 | 7.9 | 5.38 | 1.46 |
| off / on, `OPENW3D_RT=0` | 5.44 / 5.45 | 5.7 / 5.7 | | |

The world raster pass grows by about 0.03 ms (the band's few ALU and one texture read on prelit ground near water); the frame average stays within the run-to-run spread. The distance map (656 x 656, chamfer transform plus texels) takes 2.1 to 2.4 ms and is made on a worker thread (render thread: the upload only); it is remade only while new seabed turns up (4 maps in the 40 s run). The transform alone went from 3.6 to 1.4 ms (native, -O2) by working per row: first from the row before, then along it.

Image check (`capture-set` islands, rain, snow, waterfall RT; islands, rain `OPENW3D_RT=0`; band off against on, `diff-set`): final build (`on3`): `islands_shore_water` 5.2 % (RT) and 5.0 % (raster) of pixels above 8/255, `rain_shore_water` 5.0 / 4.9 %: the band along the waterline. `islands_distance_haze` 0.29 / 0.22 % and `islands_foliage` 0.23 / 0.15 %: distant shores and the grass's own noise (a difference image shows only those). Snow and waterfall within noise (snow bit-identical but for a few pixels). Noise reference: two band-on runs of Islands differ by a mean error of about 1.5 everywhere, with no pixel above 8/255. A held-camera sequence (`OPENW3D_CAPTURE_SEQUENCE="60 8 30"`, `OPENW3D_CAPTURE_SEQUENCE_VIEW=1`, RT and raster) shows the band's upper edge moving with the foam, the strip next to the water wet in every frame. The timing table was measured before the always-wet strip was added (one more smoothstep per pixel). Runs `td-2ec96a_<off|on|on3>_<rt|raster>`, `td-2ec96a_seq3_*`, `td-2ec96a_bench_*` under `build/rrtest/`; copies, side-by-sides and rendiff reports in `~/renegade-captures/td-2ec96a/`.

## Tiberium crystal shadows (OPENW3D_TIB_SHADOW) (2026-12-29)

`docs/RHI_DESIGN.md` "Tiberium: the crystals' sun shadows on their soil". C&C_Islands, camera held at `tib_gdi_near` (GDI field, the view almost all tiberium soil: a worst case), `rrtest.py bench --seconds 30 --views <that view>`, own INI (DLSS 67 % of 3440x1440, render 2293x960). One build, `OPENW3D_TIB_SHADOW=0` and the default, two runs each, alternating:

| path | shadow | frame avg ms | p50 | p99 | world raster ms |
|---|---|---:|---:|---:|---:|
| RT | off | 8.57 / 8.64 | 8.50 / 8.60 | 9.30 / 9.80 | 1.80 / 1.81 |
| RT | on | 8.74 / 8.78 | 8.70 / 8.80 | 9.40 / 9.90 | 1.94 / 1.95 |
| non-RT (`OPENW3D_RT=0`) | off | 6.33 / 6.35 | 6.30 / 6.30 | 6.70 / 6.70 | |
| non-RT (`OPENW3D_RT=0`) | on | 6.50 / 6.49 | 6.50 / 6.50 | 6.90 / 6.80 | |

About +0.14 ms of world raster (RT) and +0.15 ms per frame (non-RT) on this view; views with less tiberium ground pay in proportion to its pixels, others nothing. Image check: `capture-set` tiberium RT and non-RT (shadow off vs default) plus islands, field, readability_day, effects_day (off vs on), `diff-set` reports and side by sides in `~/renegade-captures/td-f75aa0/`. Runs `td-f75aa0_*` under `build/rrtest/`.

## Volumetric fog on by default (2026-12-29)

`docs/RHI_DESIGN.md` "Volumetric fog on by default". Cross build, `rrtest.py bench --seconds 30`, own INI (DLSS 67 % of 3440x1440, render 2293x960), spawn of each map, fog pinned with `--volumetric-fog on|off` and `OPENW3D_VOLUMETRIC_QUALITY`:

| map | fog | frame avg ms | p99 | `fog march` | `fog resolve` + `fog` | frame cost vs off |
|---|---|---:|---:|---:|---:|---:|
| Field | off (2 runs) | 6.93 / 6.79 | 7.3 / 7.7 | | | |
| Field | quality 1 | 7.75 | 8.9 | 0.57 | 0.16 | +0.89 |
| Field | quality 2 | 7.88 | 8.3 | 0.76 | 0.16 | +1.02 |
| Field | quality 3 (default) | 8.13 | 8.6 | 1.03 | 0.17 | +1.27 |
| Islands | off (2 runs) | 6.92 / 6.81 | 7.6 / 7.7 | | | |
| Islands | quality 1 | 7.38 | 9.0 | 0.57 | | +0.51 |
| Islands | quality 2 | 7.60 | 8.1 | 0.80 | 0.16 | +0.73 |
| Islands | quality 3 (default) | 7.75 | 10.4 | 0.91 | 0.16 | +0.88 |
| Field, non-RT (`OPENW3D_RT=0`) | off / on | 5.41 / 5.38 | 5.6 / 5.6 | | | none (the fog needs ray queries, td-317fb1) |

The fog replaces the aerial haze (-0.04 ms) and, on Islands, the screen-space shafts (-0.15 ms). The Islands quality 1 run is a repeat (the first lost its display under Proton).

Readability rule (unit-to-background contrast at 40-60 m within 10 % of fog off; mean |L(units) - L(empty)| over the unit pixels, ratio to fog off):

| view | q1 | q2 | q3 |
|---|---:|---:|---:|
| rd_day_soldier_far | 1.02 | 1.02 | 1.02 |
| rd_day_tank_far | 1.02 | 1.02 | 1.02 |
| rd_nfar_soldier_far | 1.02 | 1.01 | 1.01 |
| rd_nfar_tank_far | 0.93 | 0.91 | 0.91 |
| rd_nfar_tank_farther | 1.02 | 0.99 | 0.99 |
| near views (rd_day_*_shade, rd_nfar_*_near) | 0.95-1.01 | 0.95-1.01 | 0.95-1.00 |

Image check: `capture-set` islands, field, snow, readability_day, readability_night, readability_night_far with `--visual-defaults --volumetric-fog off` against `--visual-defaults` (the new code default, quality 3 in `vulkan.log`), `diff-set` report and side by sides in `~/renegade-captures/td-e220c2/` (runs `td-e220c2_*` under `build/rrtest/`). Largest changes: `snow_overhang_light` (shafts from the cave roof, mean error 64), `snow_obelisk`, the Field night views (lamp halos, mean error 11-20), distance views (haze).

## Volumetric fog without ray tracing (2026-12-29)

`docs/RHI_DESIGN.md` "Volumetric fog without ray tracing". Cross build, `rrtest.py bench --seconds 30`, own INI (DLSS 67 % of 3440x1440, render 2293x960), spawn of each map, `OPENW3D_RT=0` (the shadow-map fog path), fog pinned with `--volumetric-fog on|off` and `OPENW3D_VOLUMETRIC_QUALITY` (scripts and summaries: `~/renegade-captures/td-317fb1/run_bench.sh`, `build/rrtest/td-317fb1_b_*`):

| map | fog | frame avg ms | p99 | frame cost vs off |
|---|---|---:|---:|---:|
| Field | off (2 runs) | 5.43 / 5.40 | 5.9 / 5.7 | |
| Field | quality 1 (12 steps) | 5.94 | 6.4 | +0.52 |
| Field | quality 2 (16 steps) | 6.05 | 6.4 | +0.64 |
| Field | quality 3 (24 steps, default) | 6.26 | 6.7 | +0.84 |
| Islands | off (2 runs) | 5.54 / 5.49 | 9.0 / 5.9 | |
| Islands | quality 1 | 5.91 | 7.6 | +0.39 |
| Islands | quality 2 | 6.03 | 6.4 | +0.52 |
| Islands | quality 3 (default) | 6.26 | 6.6 | +0.75 |

Net of the aerial haze and the screen-space shafts it replaces. About 0.4 ms less than the RT fog at quality 3 on the same maps (+1.27 / +0.88 ms), with a shadow-map tap per sample in place of shared shadow rays.

Readability rule with RT off (td-e220c2 metric, `~/renegade-captures/td-317fb1/contrast_table.md`, ratio of unit-to-background contrast to fog off):

| view | q1 | q2 | q3 |
|---|---:|---:|---:|
| rd_day_soldier_far | 1.02 | 1.02 | 1.02 |
| rd_day_tank_far | 1.03 | 1.03 | 1.03 |
| rd_nfar_soldier_far | 1.04 | 1.03 | 1.03 |
| rd_nfar_tank_far | 1.03 | 1.02 | 1.02 |
| rd_nfar_tank_farther | 1.04 | 1.03 | 1.03 |
| rd_nfar_tank_near | 0.99 | 0.99 | 0.99 |

## Vehicle dirt (VehicleDirt) (2026-12-29)

`docs/RHI_DESIGN.md` "Vehicle dirt". C&C_Hourglass, camera held at `geo_vday_row` (the five bare vehicle models of `geo_vehicles_day` from 16 m, about a third of the view vehicles), `rrtest.py bench --seconds 30 --views tests/render/visual_set/geo_vehicles_day.views` with that entry's `OPENW3D_CAPTURE_MODELS*` environment and `--smooth-vehicles on`, own INI (DLSS 67 % of 3440x1440, render 2293x960). One build, `OPENW3D_VEHICLE_DIRT=0` and the default, two runs each, alternating:

| path | dirt | frame avg ms | p50 | p99 | world raster ms |
|---|---|---:|---:|---:|---:|
| RT | off | 9.04 / 9.07 | 8.9 / 8.8 | 9.6 / 11.8 | 2.15 / 2.14 |
| RT | on | 9.15 / 9.17 | 9.3 / 9.0 | 10.5 / 10.4 | 2.23 / 2.24 |
| non-RT (`OPENW3D_RT=0`) | off | 6.72 / 6.72 | 6.7 / 6.7 | 7.0 / 7.0 | |
| non-RT (`OPENW3D_RT=0`) | on | 6.85 / 6.86 | 6.8 / 6.8 | 7.2 / 7.2 | |

About +0.09 ms of world raster and +0.1 ms per frame (RT), +0.13 ms per frame (non-RT) on this view, more than the 0.05 ms estimated: vehicle draws leave the lean fragment shader (more registers on all their pixels, not only the dirty ones) and pay two noise lookups and the gradient. Views with fewer vehicle pixels pay in proportion, views without vehicles nothing (the ground colour is a few map lookups per new level draw on the CPU). Runs `td-cb72e4_bench_rt{1,0}_d{0,1}_{1,2}` under `build/rrtest/`.

## Volumetric fog young history (2026-12-29)

Young-history blend of the fog resolve (`docs/RHI_DESIGN.md` "Volumetric fog: young history"). Cross build, `rrtest.py bench --seconds 45` (C&C_Field, `--visual-defaults`, DLSS 67 %, 2293x960, RT on), the same exe with `OPENW3D_VOLUMETRIC_YOUNG_FRAMES` 0 (old resolve), 16 (default) and 1000 (every texel always young: the cost in the 16 frames after a camera cut).

| Run | Frame avg | p99 | `fog resolve` |
|---|---:|---:|---:|
| 0 (off) | 7.33 ms | 7.70 ms | 0.06 ms |
| 16 (default) | 7.36 ms | 7.70 ms | 0.07 ms |
| 1000 (always young) | 7.52 ms | 8.20 ms | 0.25 ms |

A settled view pays nothing measurable (+0.01 ms resolve, within noise); right after a cut the resolve costs about +0.19 ms for up to 16 frames. Runs `td-b24d27_bench_y*` under `build/rrtest/`.
