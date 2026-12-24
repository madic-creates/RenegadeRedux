# Measuring frame time

How to measure the renderer's cost reproducibly with the capture harness (`Code/Commando/rendercapture.cpp`). For image comparison, capture the same map twice (`renegade.exe --capture-map <map.mix> --capture-out <dir>`: 8 fixed views as TGAs) and compare them with `python -I tests/render/rendiff.py <baseline_dir> <candidate_dir> --out <report_dir>`, which reports mean error, changed pixels and PSNR per view.

## Run

```
renegade.exe --max-fps 0 --reflex off --capture-map "C&C_Field.mix" --capture-out bench_x --capture-play 60
```

with the environment

```
OPENW3D_PERF_LOG=1 OPENW3D_RT_PROFILE=2 OPENW3D_VSYNC=0
```

- `--capture-play 60` loads the map, settles, then runs 60 s in real time at the spawn point and exits. User input is ignored on purpose.
- **Do not touch the game during the run**: a focus loss sends it to the menu, and those frames (2-3 ms) spoil the average. `play.log` shows it (columns: wall time, game time, frame time, focus, combat active).
- `--max-fps 0` and `OPENW3D_VSYNC=0` remove the limiters, so the frame interval is the real cost.
- `--reflex off`: Reflex sleeps the CPU before each frame, which hides the GPU wait from the perf log. Measured on Proton it also cost about 20 % fps (see below).
- Under Steam launch options, quote the map name: the options go through a shell and `&` would cut the line.
- Each start overwrites `_vulkan.log`: rename it after every run.

Variations used so far: RT features with `--rt-shadows|--rt-ao|--rt-reflections|--rt-gi|--rt-relight on|off`, native resolution with `--upscaler none --render-scale 1`.

## Reading the results

- `bench_x/play.log`: per-frame wall time. Use only frames with focus = 1 and combat = 1, skip the first ~60.
- `_vulkan.log`, `perf:` lines (every 300 frames): average frame interval and where the CPU waited. A large `fence` wait means the CPU waits for the GPU (GPU-bound); frame minus fence wait is roughly the CPU's own time.
- `_vulkan.log`, `RT profile (ms):` lines (every 60 frames): GPU time of each ray traced pass at the render resolution in brackets (`vk_profile.cpp`).

## Baseline (2026-12-24, release 0.2.0)

RTX 5060 Ti, 3440x1440, Proton, C&C_Field spawn point, no fighting.

| Run | Frame | fps | p99 | Fence wait | RT passes |
|---|---:|---:|---:|---:|---:|
| Own settings, DLSS 67 %, Reflex on | 10.1 ms | 99 | 10.5 ms | hidden | 2.8 ms |
| Same, Reflex off | 8.0 ms | 125 | 8.7 ms | 5.2 ms | 3.2 ms |
| All RT features on, DLSS 67 %, Reflex on | 11.9 ms | 84 | 13.0 ms | hidden | 5.4 ms |
| Native, no upscaler, RT features off | 10.2 ms | 98 | 11.1 ms | 7.3 ms | 6.0 ms |

Findings:
- GPU-bound in every run; the CPU needs about 2.8 ms per frame.
- The `lights` pass (dynamic and emissive lights, `rt_dynlight.comp`) is the largest single pass even with no fighting: 1.8-2.0 ms at 2293x960, 4.06 ms native, about 40 % of the native GPU frame. Its cost is the four shadow rays per glowing surface (up to 24 surfaces).
- `relight rays` still runs with relighting off: that is the surface detail (bump maps on prelit geometry), which shares the pass; the shader returns before any ray at strength 0.

## Adaptive shadow rays for glowing surfaces (2026-12-24)

`rt_dynlight.comp` now traces two diagonal rays per glowing surface first and the other two only where they disagree (penumbra); `OPENW3D_RT_LIGHT_RAYS=4` restores four rays always. Same hardware and spot, native 3440x1440, no upscaler, RT features off, Linux cross build (docs/LINUX_CROSS_BUILD.md), Reflex not active (no DLSS):

| Run | Frame | fps | p99 | Fence wait | `lights` |
|---|---:|---:|---:|---:|---:|
| Release 0.2.0 (MSVC) | 10.2 ms | 98 | 11.1 ms | 7.3 ms | 4.06 ms |
| Cross build, `OPENW3D_RT_LIGHT_RAYS=4` | 10.0 ms | 100 | 10.8 ms | 7.5 ms | 4.00 ms |
| Cross build, adaptive (default) | 8.3 ms | 120 | 9.0 ms | 5.9 ms | 2.26 ms |

The cross build matches the MSVC release with four rays, so the gain is the change itself: the pass costs 44 % less, the frame about 20 % less at this resolution.

Image check: `rendiff.py` of C&C_Field captures (8 views, same settings) against `OPENW3D_RT_LIGHT_RAYS=4`: about 1.4 % of the pixels change, by at most 5 of 255; mean error at most 0.012, which two runs of the same build also show (animated objects).
