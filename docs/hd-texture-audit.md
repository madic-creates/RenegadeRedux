# HD texture audit: can the generated textures look better? (2026-12-28)

What `setup/hd/make_hd.py` (generator version 5) could change to make the HD textures, material maps and detail tiles look noticeably better, what each variant costs, and the ranked follow-ups. This audit changes no generator output; every change below is a follow-up with its own `hd_version.txt` bump. Reference machine: RTX 5060 Ti 16 GB, 3440x1440, the player's own `openw3d.ini` (same for every run).

## Evidence

All pictures stay outside the repo (they are crops of game data): `~/renegade-captures/td-e3952d/`.

- `upscaler/<stem>.png`: 15 sample textures (terrain `cc_grass1`, `l01-rock2`, `d_bh_s_snow1`, `cc_road2`; walls and metal `gdi_wall`, `atr_metal`, `17_ramp_floor`; signs and logos `cc_rdsign`, `dsp_signs`, `ref_gdilogo`; cutouts `bush1`, `deadtree`; vehicles `v_gdi_apc`, `v_nodtank`; character `c_gdi_en_head`), each through make_hd's own `prepare`/`finish` (wrap padding, tone match, alpha handling) with seven 4x ncnn models, side by side with the original (nearest) and Lanczos + unsharp mask. Crop: 192 px of the busiest region at output scale.
- `compression/<stem>.png` and `compression/bc.json`: the shipped model's output of the same 15 textures compressed as shipped (BC1 opaque, BC3 alpha) and as BC7 (`-bc` default and `-bc x`), decoded back; PSNR, worst 8x8 block error, size, time. Crops: 64 px of the worst BC1/BC3 area, 4x nearest.
- In-game: the 169 upscaled textures that the five close-up view sets of the visual test set load (`geo_islands`, `geo_field`, `interior`, `geo_snow`, `geo_vehicles`; list from `OPENW3D_HD_TEXTURES_LOG=1`) were made again per variant and compressed the way make_hd does (BC1 with texconv's levels, `hd_mips` levels + BC3), into a hardlinked copy of `Data/HD` passed with `OPENW3D_HD_TEXTURES_DIR`. Runs `td-e3952d_<variant>_<set>` in `build/rrtest/`, variants:
  - `base`: the installed v5 set;
  - `x4`: the shipped model (`realesrgan-x4plus`) made again with the Linux ncnn build: the comparison baseline, so every variant differs from it only in the model;
  - `lsdir`: `4xLSDIRCompactC3`;
  - `blend`: 50 % `4xLSDIRCompactC3` + 50 % `realesrgan-x4plus`, per pixel.
- `sbs/<set>/<view>.png`: side-by-sides x4plus | lsdir | blend, full frame plus a 1:1 crop of the region that changes most. `rendiff/<variant>_vs_x4_<set>/` and `rendiff/noise_<set>/` (base against x4: the noise floor, including the Windows vs Linux ncnn difference).
- `materials/maps.png`: texture, roughness, metalness, AO and the packed map of eight textures from the installed set.
- `base_overview_0.png`, `base_overview_1.png`: all 40 baseline views, small.
- Scripts that made all of this: `~/.cache/td-e3952d/scripts/` (`variants.py`, `sheet.py`, `bc.py`, `build_variant.py`, `capset.sh`, `sbs.py`).

## Findings

### 1. Upscaler

1. **The shipped model is a safe middle.** `realesrgan-x4plus` gives clean, soft, slightly painted detail on every class, no artefacts on text, decals or alpha edges (`upscaler/*.png`). Its weakness is natural surfaces: grass, gravel, plaster and rock come out smooth, like a blurred photo.
2. **`4xLSDIRCompactC3` adds real fine detail on natural surfaces and is twice as fast.** Grass blades, rock cracks, plaster pores and gravel are crisp (`upscaler/cc_grass1.png`, `l01-rock2.png`, `gdi_wall.png`). In game the difference is clearly visible by eye on ground and walls: the GDI wall on Islands gets pitted concrete instead of a smooth surface (`sbs/geo_islands/geo_isl_gdi_wall_foot.png`), the refinery gravel on Field becomes stones instead of a smear (`sbs/geo_field/geo_fld_ref_pipe.png`, `sbs/geo_vehicles/geo_veh_mammoth.png`), the ice cave wall gets structure (`sbs/snow/geo_snow_wall_close.png`). Mean error against x4 2.1 to 6.5 per set (21 to 29 % of pixels over 8/255 outdoors), noise floor 0.03 to 1.4. Weakness: on painted, hard-edged textures it crunches (grainy edges on the sign and the helmet stripes, `upscaler/cc_rdsign.png`, `c_gdi_en_head.png`), and the regular brick row at the foot of the GDI wall loses some of its regularity (`sbs/geo_islands/geo_isl_gdi_wall_foot.png`). Interiors change little (painted metal, mean 2.3).
3. **The 50 % blend keeps about half of the gain** (mean error 1.2 to 3.9) with no visible crunch; on the walls it is visible but much weaker than `lsdir`.
4. **Rejected models.** `4x_NMKD-Siax_200k`: strongest detail, but blocky square patches on signs, walls and the helmet (`upscaler/cc_rdsign.png`, `gdi_wall.png`). `realesrgan-x4plus-anime` and `realesr-animevideov3`: flatten and posterize natural surfaces, the anime model turns the APC's mesh into worms (`upscaler/v_gdi_apc.png`). `RealESRGAN_General_x4_v3`: as x4plus but softer. `4xNomos8kSC`: as x4plus, a bit sharper, same cost: not worth a change.
5. **What the upscaler cannot fix.** The Islands rock faces are stretched by their UV mapping; at 2 m they are smeared streaks with every model (`sbs/geo_islands/geo_isl_rock_close.png`). The ground streaks at grazing angles in `geo_vehicles` come from filtering, not from the texture. Those need the rock relief, detail tiles or sampling, not a new model.
6. **Cost** (169 textures, 8.6 MP of source, one ncnn process, `-j 1:1:1`; the whole recipe is 56.8 MP):

   | variant | upscaler time, sample | whole recipe, estimate | disk, VRAM | model file |
   |---|---:|---:|---|---:|
   | realesrgan-x4plus (shipped) | 37.1 s + 1.9 s alpha | ~4.3 min | 738 MiB set | 32 MB |
   | 4xLSDIRCompactC3 | 17.5 s + 0.9 s alpha | ~2.0 min | unchanged (same sizes and formats) | 1.2 MB |
   | blend (both models) | 54.6 s + 2.8 s | ~6.3 min | unchanged | 33 MB |

   The upscaler is only part of a full run (texconv and the CPU workers overlap with it). The license of `4xLSDIRCompactC3` (by Phhofm, ncnn conversion from upscayl/custom-models) was not verified: the follow-up must confirm that the setup may ship or download it.

### 2. Compression

7. **BC7 is about 9 to 10 dB better than BC1 and about 4 to 6 dB better than BC3** on the 15 samples (`compression/bc.json`; e.g. `v_gdi_apc` BC1 35.5 dB, BC7 45.0 dB; `cc_grass1` 33.8 / 43.0 dB). Visible only where it matters: on painted vehicle gradients BC1 shows blocky hue steps at 4x zoom (`compression/v_nodtank.png`); on grass, rock and gravel BC1 is invisible (`compression/cc_grass1.png`). `-bc x` adds 0 to 0.4 dB: not worth it.
8. **Cost.** Opaque BC7 is twice the size of BC1, alpha BC7 the same as BC3. The installed set is 504 MiB BC1 (972 files) and 128 MiB BC3 (267 files): BC7 everywhere costs about +504 MiB disk and VRAM. Only vehicles, characters, weapons and logos (162 MiB as BC1, 216 files) would be +162 MiB. texconv BC7 encodes on the GPU (DirectCompute) at about 1.5 to 2 s per 1024 to 2048 texture, BC1 about 1 to 1.5 s under Wine.
9. **The engine cannot read BC7 today.** `DDSFileClass` (`Code/ww3d2/ddsfile.cpp`) accepts only DX9 FourCC DXT1 to DXT5; BC7 needs the DX10 header and a format path through `WW3DFormat` and the RHI. That is the real cost of the change, not the encoder.

### 3. Material maps

There are no normal or height maps under `Data/HD/materials`: each `<stem>_mat.png` is roughness, metalness and AO (256 px), estimated from the texture by `hd_materials.py`; normals come from the engine's generated bump maps.

10. **Three quarters of the maps fall back to "unknown".** 981 of 1333 maps (74 %), and 134 of the 181 textures the five view sets load, match no name category: roughness about 0.9 everywhere, metalness 0 to 0.25 only on "clearly metal-looking" pixels. That includes every vehicle (`v_gdi_medtnk`: metalness black, `materials/maps.png`), all building metal and trim (`gdi_trim`'s brass bars: no metal), cement under other spellings (`gdi_cmnt`, `ref_cemnt`, which also gets metal speckles from the unknown rule), and the ice (`l02_ice`: roughness about 0.9 on a surface that should be glossy). The maps that do match a category look plausible (`atr_metal`: metal on the panels, not on the red paint; grass and rock rough).
11. **Bug: "log" in the wood words matches "logo".** `ref_gdilogo` and `ref_nodlogo` are classified as wood.
12. **The two name tables disagree.** `hd_materials.py` and `vk_detail.h` `Detail_Surface_For_Name` share words only partly: "wall" is concrete for the materials but gets no detail tile; "cmnt", "cemnt", "snd", "grnd", "ice" are known to the detail table but unknown to the materials.

### 4. Detail tiles

13. **116 of 1333 textures get a tile** (gravel 36, rock 34, concrete 23, snow 12, sand 10, ice 1); of the 181 loaded in the close-up views, 19. Surfaces seen at 1 to 4 m without one: building walls and floors (`hnd_wall01`, `ref_wall`, `wp_wall01`, `ob_wall01`, `wallbase`, `l07_stuc04`, `atr_floor`, `gd_flor`, `gdflor-gdi`, `hpad_floor1`, `ob_tile3`), grass ground under other spellings (`grn2`), creek bed (`l05_creek`), roof shingle (`l01-shingle`). The tiles are world-space mapped, so moving objects (vehicles, characters) must stay without one.
14. **The tiles themselves** are fine for what they cover (procedural, 256 px, two layers); the gain is in coverage, not in the pictures.

### 5. Worst-looking textures today

15. From the 40 baseline views (`base_overview_*.png`): the ice cave walls and ceiling on Glacier (flat, dull, roughness wrong: findings 2 and 10), the Field gravel ground at 1 to 5 m (smeared: finding 2), the GDI concrete walls on Islands at wall foot distance (smooth: finding 2), stretched rock faces (finding 5, not a texture problem). Vehicles and interiors already look the most consistent.

## Ranked follow-ups

Each is a td issue (created with this audit); acceptance criteria are in the issue.

1. **Upscaler per surface class: `4xLSDIRCompactC3` for natural and rough surfaces** (td-5f928f) (ground, rock, concrete, plaster walls, snow, ice), x4plus kept for painted, hard-edged and alpha textures (vehicles, characters, weapons, signs, logos, UI-like). Biggest visible gain per cost: clearly visible on ground and walls, faster than today, no size change. Whether walls get the pure model or the blend is decided in the issue by side-by-sides.
   Done in HD version 7 (2026-12-28): `hd_recipe.json` `lsdir` (63 textures: ground, rock, sand, gravel, snow, ice, bark) get the pure model; `lsdir_blend` (118: built walls, concrete, plaster, stucco, brick, cobbles, shingles, roads, tarmac) get the 50 % blend, because the pure model turned the brick row of the GDI wall and the painted refinery wall to noise in the side-by-sides above; lava, water, tiberium, the cave painting and every painted, metal, alpha or vehicle texture stay with x4plus. The model is CC BY 4.0 (Philip Hofmann, `Phhofm/models`), shipped next to x4plus with its licence. Full generation on the reference machine (Linux ncnn, texconv under wine, the same driver for both): 366 s before, 328 s after. In game (`~/renegade-captures/td-5f928f/`): mean change 4.8 to 5.7 on Islands, Field and the vehicle row, 1.9 on Glacier, 0.3 indoors; gravel, grass ground, the GDI wall and the ice cave wall gain clearly visible grain, signs, door panels and vehicles are unchanged.
2. **Material classification: fewer unknowns, ice and vehicles right** (td-fb6731). Extend the name rules (prefixes like `v_`, metal and trim words, cement and ice spellings shared with `vk_detail.h`) plus a per-texture override table, so the RT reflections and roughness have something to work with. Finding 11 has its own small bug issue (td-caaf1f) in case it lands first. **Done (generator version 6, 2026-12-28):** unknown names 981 -> 293 of 1333 maps (22 %), 134 -> 48 of the 181 view-set textures (27 %); new categories painted (vehicles, weapons: metal only on grey unpainted texels), trim (brass and gold metal), ice (`l02_ice` roughness 0.16), snow, sand, effect, character, screen, roof; cement spellings concrete (no more metal speckles); `<log` fixes finding 11; `OVERRIDES` for single textures; `tests/linux/test_hd_materials.py` keeps the ground words in step with `vk_detail.h`. A version 5 set gets only its maps made again (`make_hd.remake_materials`, about 20 s on the CPU). With RT reflections on, every view of `geo_snow`, `interior` and `geo_vehicles` changes over the noise floor; clearest in `geo_snow` (trim sheen, glossy ice), subtle on the night map Field. Captures: `~/renegade-captures/td-fb6731/`.
3. **Detail tiles for building walls and floors** (td-84165d) (concrete tile for walls and plaster, align the two name tables), static surfaces only. **Done (2026-12-28):** `Detail_Surface_For_Name` gives walls, plaster, stucco, floors, roof shingle and the helipad the concrete tile (a rock wall keeps the rock tile), `grn<digit>` the grass tile; polished floors (tiles, marble, terrazzo, wood, glossy stone), metal plate floors, ship interiors, the creek (water) and moving objects (vehicle, character and weapon prefixes, which also drops `v_nod_rocket`, `w_rock`, `w_snddisp`) get none. Textures with a tile 116 -> 181 of 1333, no new tile (no version bump). Interior grain is clearly visible at 1 to 4 m and fades without visible tiling (`int_wf_mct` mean error 5.1, 24 % of pixels over 8/255; `int_ref_corridor` 2.8 / 15 %); `geo_islands` barely changes (its GDI and Nod walls are `ref_cemnt` and similar, already concrete). Polished floors are follow-up td-3eb578. Captures: `~/renegade-captures/td-84165d/`.
4. **BC7 for painted textures** (td-c14c38) (vehicles, characters, weapons, logos): engine DX10/BC7 loader plus encoder switch. Smallest visible gain of the four, at +162 MiB and an engine change; last. **Engine and generator done (generator version 8, 2026-12-28):** DX10 DDS and BC7 through `WW3DFormat` and the Vulkan RHI, a CPU BC7 decoder, the original texture on a GPU without BC7 (`docs/RHI_DESIGN.md` "BC7 HD textures"); `hd_recipe.json` `bc7` lists 264 stems (the painted and character classes of `hd_materials.py` plus logos), 226 of them opaque and BC7: +194.9 MiB (195.0 -> 389.9 MiB). Against the uncompressed upscale BC7 is 7.6 to 9.7 dB better (`v_nodtank` 39.4 -> 49.0 dB, `v_gdi_apc` 35.5 -> 45.1 dB), the blocky steps on painted edges are gone in the 4x crops (`~/renegade-captures/td-c14c38/texture_crops/`). The in-game `geo_vehicles` captures are still to be made (the disk was full).

Not proposed: other upscaler models (finding 4), `-bc x` (finding 7), BC7 for terrain (invisible, +342 MiB).
