# Setup

`installer/build.py` makes `OpenW3D-Setup.exe`, which builds the game from the player's own C&C Renegade installation.

**The setup contains no game data.** The original files are copied from the player's installation, and everything made
from them (HD textures, material maps, a repaired monitor model) is generated on the player's PC.
`installer/tools/payload_check.py` runs at the end of every build and fails if any file in the setup matches a file of
a Renegade installation or of its archives.

- `VERSION`: the version number, the only place for it. The setup shows it, and so does the list of apps in Windows.
- `installer/`: Inno Setup script (`OpenW3D.iss`), its texts in English and German (`messages.iss`), default settings,
  notices, list of the original files to copy (`origfiles.txt`), and `files/vk_pipeline_manifest_default.txt`, the
  pipelines the game prebuilds at the first level load (see below)
- `sizes.json`: measured disk sizes of the options (see "Sizes of the options")
- `hd/`: `make_hd.py`, the HD texture generator (`python make_hd.py --game <game folder>`); `hd_recipe.json` holds only
  names and settings, no image data
- `hd/hd_meshes.py`: smooth vehicle, character and building shapes (setup option "Smooth vehicle, character and building
  shapes", unchecked, level 1 or 2). `make_hd.py --meshes 1|2` subdivides the round parts of the 449 vehicle and prop models (`v_*`, `dsp_*`, `p_*`,
  `w_rock*`) and of the 465 character models (`c_*`: bodies, heads and their LODs) of `always.dat` / `Always2.dat` and writes
  the files in which a mesh changed to `Data/HD/meshes/` plus `meshes.json`, the list the game loads (game options Smooth
  vehicles and Smooth characters, both on by default, do nothing without the files). No GPU needed; on the reference PC
  level 1 takes about 4 s and 75 MB (716 files: 44 MB vehicles and props, 30 MB characters), level 2 about 9 s and 201 MB.
  Characters round more than vehicles (creases only above 80 degrees, no fold rule for armour plates). Collision and hit
  meshes stay byte for byte (kept hidden, with a render-only copy; the characters' hidden hit boxes get none); meshes the
  engine sorts (blended) whose blended part is more than half of the mesh (decals, glass, character shadow cards) are left as
  they are; tyres with a blended hub decal are subdivided (the decal's own triangles are split only where they meet the
  tread). Each file is written under a temporary name and renamed; files in `meshes/` that no `meshes.json` of the
  generator listed are never touched, and the uninstaller removes only the listed ones. Without the HD textures the setup runs
  `make_hd.py --game <folder> --no-textures --meshes n`.
  The base buildings are bevelled, not subdivided (game option Smooth buildings, on by default): their hard edges get a 25 cm
  (level 2: 45 cm) rounded strip, flat walls stay flat. That covers the structure files of `always.dat` (`mg<xxx>_*`,
  `mn<xxx>_*`: interiors, MCTs, parts) and the shells, which are meshes of each map's terrain file (`mp_field.w3d` and so on,
  read from the map archives too; only meshes named after a structure change, the file is listed under `"buildings"` in
  `meshes.json`). Collision meshes keep their flags: the game takes the collision shape from the original file. About 66 MB
  more at either level (60 MB of it the terrain files), under a second more.
- `hd/make_movies.py`: HD cutscene movies (setup option "HD cutscene movies", unchecked; needs a Vulkan graphics card). It upscales the player's own `Data/Movies/*.BIK` (800 x 600, 15 pictures a second, 14 movies, 21,780 pictures) and writes `Data/HD/movies/<name>.mkv` at twice the size, plus `movies.json` (the files it made) and `version.txt` (last). Each picture goes through `4xLSDIRCompactC3` (4x, the model of the natural surfaces of the HD textures) and Lanczos down to 2x; `moviehd.exe` (`Code/MovieHD`, installed next to the game's FFmpeg DLLs) decodes the Bink files and encodes MPEG-4 video (quantizer 2) with the movie's own sound as FLAC, both with FFmpeg's built-in codecs only, so the setup needs no other program and ships nothing from the game. The sound ends with the last picture (the game's player counts pictures by the file's length). The game plays the `.mkv` instead of the `.BIK` when the option HD movies (`HdMovies`, `--hd-movies`, `OPENW3D_HD_MOVIES`, on by default) is on and the file exists (`Code/BinkMovie/hdmovie.h`); unticking the option plays the originals. Decoding, upscaling and scaling down with encoding overlap, so the graphics card sets the pace: on the reference PC (RTX 5060 Ti) a whole run takes 21 minutes (0.06 s a picture). The upscaled 3200 x 2400 pictures go through `_movies_work` as JPEGs of quality 100, because saving them as PNGs costs 0.7 s of processor time each and kept the graphics card waiting; the difference to PNGs is not visible (at least 50 dB in the finished movie). Wine's JPEG encoder ignores the quality, so the generator first saves a small test picture and uses PNGs if it is not quality 100 (about twice as slow, up to 0.8 GB of work files, `NEED_PNG_MB`). The movies take about 1.7 GB, and the run needs about 0.25 GB more than that at its worst moment; a cancelled run keeps the finished movies and goes on with the rest next time. `hd/movies_version.txt` holds the version and a digest of `make_movies.py` and `moviehd.cpp` (`build.py` stops when they changed and the digest did not); an update keeps the movies, and ticking the option again remakes those of another version. The uninstaller removes the 14 names, the lists and the work folder.

## Update and uninstall

The setup recognises an installation by its uninstall entry in Windows or when its folder is chosen, and updates it.
- `build.py` writes three lists into the setup, and they are installed to `tools/`: `files.txt` (our program files, with
  the version in the first line), `origlist.txt` (copied Renegade files) and `hdlist.txt` (HD files). An update replaces and
  removes only files on the lists `files.txt` of the installed and of the new version. Version 0.1.0 had no list;
  `installer/files-0.1.0.txt` stands in for it.
- The old program files are moved to `_update_backup` and deleted when the new ones are in place. If the update is cancelled
  or fails, they are moved back; if the setup was killed, its next run does that.
- `openw3d.ini` is never replaced. New options therefore need a sensible default in the game's code. The only change ever made
  to it: an update of 0.1.0 removes the line `HudScale=100`, which that version had set for everyone.
- **HD textures:** `hd/hd_version.txt` holds a version number, a checksum of the generator, and the first version that a
  repair can bring up to date. The generator writes the version to `Data/HD/version.txt`; if it differs from that of the
  setup, the update repairs the textures or, if they are too old for that, makes them again. Raise it when a change to `hd/`
  makes the textures or material maps come out differently. `build.py` stops if `hd/` has changed and the checksum has not,
  and prints the new one.
- **Version 2** (setup 0.2.0) makes the smaller levels of textures with an alpha channel itself (`hd/hd_mips.py`). Version 1
  left that to texconv, which turned colours black wherever alpha was 0, also on solid surfaces.
  `python make_hd.py --repair <Data/HD folder>` repairs the textures in any folder in a few seconds.
- **Version 5** added only the meshes: textures of version 4 and later are current (`TEXTURES_SAME_FROM` in `make_hd.py`), so an
  update of a complete version 4 set writes the new stamp (and the meshes when the option is ticked) without running texconv
  or the upscaler.
- **Version 6** changed only the material maps (`hd/hd_materials.py`: name rules for vehicles and weapons, trim, cement and ice spellings, snow, sand, effects, characters and screens, plus a per-texture override table; unknown names went from 74 % to 22 % of the 1333 maps). Textures of version 4 and later stay current; a set older than `MATERIALS_SAME_FROM` gets its maps made again from the installed HD textures (and the originals in the game's archives where a texture has no HD version) in about half a minute, on the CPU, in the update's repair run and in a `--game` run.
- **Version 7** upscales natural and rough surfaces (ground, rock, sand, gravel, snow, ice: `lsdir` in `hd/hd_recipe.json`) with
  `4xLSDIRCompactC3` and walls, concrete, plaster, brick and roads (`lsdir_blend`) with the per-pixel average of both models;
  everything else stays with `realesrgan-x4plus`. Textures change, so only version 7 textures are current and no older set can
  be repaired: an update makes the set again.
- **Version 10** changed only the material maps (`hd/hd_materials.py`): on vehicles, near-black grey texels (the tyres in the atlases, shadowed grime) get no metal and rubber roughness (0.9) instead of the glossy paint range, weapons keep their dark gunmetal; the humvee's grey tyre tread block and tyre ring are listed as rubber (`RUBBER_REGIONS`); the buggy, APC and car tyre treads (`*_trd`) are rubber, not tank tread metal; the terrazzo floor `cht_terraflr` is polished stone, not dirt. Version 9 textures stay current; their maps are made again (`MATERIALS_SAME_FROM` 10).
- **Version 11** added only the character meshes (`c_*`, game option Smooth characters) to `--meshes`: textures and material maps of version 10 stay current, so an update of a complete version 10 set writes the new stamp and, when the option is ticked, makes the meshes again.
- **Version 12** adds the skin channel to the material maps (`hd/hd_materials.py`, alpha: faces, hands and other bare skin of the character pictures, for the game option Skin shading) and the skin share as a sixth column of `materials.txt`. Version 9 textures stay current; their maps are made again (`MATERIALS_SAME_FROM` 12, CPU only, about half a minute).
- **Version 13** added only the bevelled buildings (game option Smooth buildings) to `--meshes`, the same way as version 11: textures of version 9 and material maps of version 12 stay current.
- **Version 14** adds only the HD HUD pictures (`hd_recipe.json` `hud`: the 136 `hud_*` and `hd_reticle*` pictures of the HUD and the purchase screen, for the game option HD HUD): `make_hud` upscales them 4x with `realesrgan-x4plus-anime` (flat UI art with clean lines; the alpha channel by the same network, edge padding instead of the world textures' wrap) and writes BC7 with alpha to `Data/HD/hud/<stem>.dds` (about 42 MB, about half a minute with the upscaler). Textures and material maps of version 13 stay current: the update's repair run (and a `--game` run) makes just these pictures and then the new stamp; without a usable graphics card it warns, keeps the set and its old stamp, and the next update tries again.
- **Version 15** changed only the material maps (`hd/hd_materials.py`), with fewer false metal and gloss surfaces by their content: on a vehicle's atlas the colours that cover much of the picture are its paint, also when grey (Nod's grey and its camouflage), so only the small bare parts (guns, pipes, hatches) are metal, and vehicle paint is matte (0.45 to 0.75 instead of 0.35 to 0.62; weapons keep the old range); on metal, paint of a clear colour, a clear tint (blue-grey hull paint) and white get no metal; floors, decks, walkways, ramps, ladders and ship hulls are rough, half-metal steel; floors other than tiles, marble and the named polished floors are a `floor` class whose roughness (0.40 to 0.88) goes by their grain; the diamond plate floors are metal. Version 9 textures stay current; their maps are made again (`MATERIALS_SAME_FROM` 15).
- **Version 16** changed only the meshes: Smooth buildings also bevels the buildings of the campaign maps (M00 to M13), picked by their shape (`hd_meshes.campaign_buildings`: upright walls at right angles, the flat meshes touching them), and no longer M02's mountain top `MNTTOP1+` that the multiplayer name rule matched. Textures of version 9 and material maps of version 15 stay current; an update makes the meshes again when the option is ticked (about 115 MB more at level 1).
- **Version 19** changed only the material maps (`hd/hd_materials.py` `neighbour_hints`, `hd/make_hd.py` `material_hints`): a texture whose name says nothing (category unknown) takes the category of the other textures on the same W3D meshes of the game's archives where most of their named categories (60 %) agree, also through other unknown names on those meshes; ambiguous names (words of several surface categories, e.g. stone and wall) can be decided the same way among their own categories by at least two neighbours. Only plain surfaces spread (not screens, glass, effects, rust, trim, characters or skin), UI pictures do not vote, and `OVERRIDES` stay. With the game's files 45 of the 293 unknown names get a category (mostly metal on ship, lab and base interiors, concrete, wood), no ambiguous name changes. Version 9 textures stay current; their maps are made again (`MATERIALS_SAME_FROM` 19).
- **Version 21** changed only the material maps (`hd/hd_materials.py` `classify_name`): a texture in `OVERRIDES` takes the rule of its category whose words match its name, or the category's general rule if none does, instead of the category's first rule. The steel beams (`shp_beam`, `cht_beamweb`, `pwr_mtl_beam01`) and `nod_detail` had the tank tread values (roughness 0.50 to 0.80, metal 0.7) and get those of metal (0.30 to 0.65, 0.85); `dsp_plastdrum` had the tyre values (0.70 to 0.92) and gets those of plastic (0.45 to 0.80); the buggy, APC and car tyre treads keep the tyre values. Version 9 textures stay current; their maps are made again (`MATERIALS_SAME_FROM` 21).
- **Version 23** adds height and normal maps (`hd/hd_height.py`, `Data/HD/normals/<stem>_nrm.png`: RGB tangent-space normal, A height, at most 512 px; `normals.txt`: relief depth in cm and relief per texture) for the surfaces with relief (rock, ground, concrete, floors, roofs, wood, metal, plastic, fabric, unknown names; not vehicles, characters, glass, screens, effects, water or grass), made with the material maps from the same picture. The height separates relief from paint: painted colour areas and their borders stay flat (a median of the log luminance is the albedo), thin dark lines become grooves. Version 9 textures stay current; maps and normals are made again (`MATERIALS_SAME_FROM` 23, CPU only, 57 s for all 1333 maps and 762 normal maps on the reference PC; `normals/` 317 MB). The uninstaller removes `Data/HD/normals`.
- **Version 27** changed only the normal maps and, with them, the roughness of concrete, snow and ice (`hd/hd_height.py`): the height of concrete has flat slabs with cut joints, no longer its stains as lumps (`CATEGORY_BANDS`, `CATEGORY_GROOVES`), its fine grain is in the normals only (`NORMAL_BANDS`), and snow and ice pictures with hardly any contrast get a readable relief (`LIFT_RELIEF`, at most `LIFT_MAX` times). Version 9 textures stay current; maps and normals are made again (`MATERIALS_SAME_FROM` 27, CPU only).
- The uninstaller removes the files on the lists and what the game writes (logs, thumbnails), and keeps the rest, unless the
  player chooses to delete everything. It does not follow links that lead out of the folder.

Silent use is described at the top of `OpenW3D.iss`.

## Sizes of the options

The options page shows the approximate size of every option and, below the list, the disk space with the ticked options; the folder page and the summary page show totals too. They include what is generated after the files are copied. Where the numbers come from:

- `sizes.json` holds the measured sizes of the options in MB (2^20 bytes): `mb` stays on the disk, `work_mb` is needed on top while the setup generates the files, `version` is what was measured (HD version, movies version, or the start of the pinned SHA-256 of the DLSS / FSR files). It is the only place for them; no size belongs in `OpenW3D.iss` or `messages.iss`.
- `build.py` measures the program files when it packs them, and the setup measures the player's Renegade files.
- `build.py` ends with a `WARNING` for every option whose version has changed since it was measured. `python -I installer/tools/sizes.py check` says the same without a build.

To measure again after raising `hd/hd_version.txt` or `hd/movies_version.txt`, or after changing the pinned DLSS / FSR files:

- A game folder with a finished, current set is enough for the sizes: `python -I installer/tools/sizes.py measure --game <game folder>`. It updates the options it finds complete and current there, and keeps `work_mb`. The two levels of the smooth shapes need a run each (`make_hd.py --game <folder> --no-textures --meshes 1`, measure, then the same with 2).
- When the way of generating changes (chunk sizes, work files), measure `work_mb` too, by letting the tool watch a full run in a game folder without `Data/HD` (for the movies without `Data/HD/movies`): `python -I installer/tools/sizes.py measure --game <folder> --run python -I hd/make_hd.py --game <folder> --meshes 2`, and the same with `hd/make_movies.py --game <folder>`.
- If the movies need more than `NEED_MB` in `hd/make_movies.py`, raise that too (`tests/linux/test_setup_sizes.py` checks it), and `NEED_PNG_MB` for the way with PNGs.

## Shipped pipeline manifest

`installer/files/vk_pipeline_manifest_default.txt` lists the Vulkan pipelines that capture runs of every map built with
the default settings, so a fresh install prebuilds them at the first level load instead of compiling them in play. It
holds no game data, only pipeline state numbers. Make it again with
`python -I tools/linux/rrtest.py default-manifest <name> --write setup/installer/files/vk_pipeline_manifest_default.txt`
whenever `PIPELINE_MANIFEST_VERSION` (`Code/ww3d2/rhi/vulkan/vk_pipeline_manifest.h`) is raised, a default setting in
`installer/files/openw3d.ini` changes, or new pipelines appear; a file of an old version is ignored by the game. Each
entry is tagged with the maps that built it and its place in their build order (`@ C&C_Field.mix:3 ...`), so the game
prebuilds the loading level's pipelines first; the tool writes the tags, never edit them by hand.

## Building the setup

1. Build the game (see the main README) with `-DW3D_STREAMLINE_DIR` and `-DW3D_FIDELITYFX_DIR` set, so that DLSS,
   Reflex and FSR can be used when a player chooses them.
2. Get the tools. They are not in this repository:
   - `hd/realesrgan/`: `realesrgan-ncnn-vulkan.exe`, `vcomp140.dll`, `models/realesrgan-x4plus.*` and
     `models/realesrgan-x4plus-anime.*` (the HUD pictures) from
     [Real-ESRGAN](https://github.com/xinntao/Real-ESRGAN/releases) (ncnn Vulkan build, 20220424)
   - `hd/realesrgan/models/4xLSDIRCompactC3.param` and `.bin` from
     [upscayl/custom-models](https://github.com/upscayl/custom-models/tree/main/models): the author's
     [ncnn conversion](https://github.com/Phhofm/models/tree/main/4xLSDIRCompact/Version3/C) (CC BY 4.0, `_fp16` files) with
     the input renamed to `data`. SHA-256: `.param` `6e3795fb5b6c68b2c39822e78bf83b575c918f96e9db6c36934a79e7d491d5e1`,
     `.bin` `692aa5e70c86522ce2d72b94f372751339a2fee65f515d06da5d496d8cf93667` (the same bytes as the author's `_fp16.bin`)
   - `hd/texconv/texconv.exe` from [DirectXTex](https://github.com/microsoft/DirectXTex/releases)
   - a downloads folder with `is6/` ([Inno Setup 6](https://jrsoftware.org/isinfo.php)), `py/`
     ([Python](https://www.python.org/downloads/windows/) 3.15.3 embeddable package, x64) and `wheels/` (NumPy 2.5.5 and
     Pillow 13.0.0 for cp315 win_amd64 from [PyPI](https://pypi.org))
3. Run `installer/build.py`; its header lists the arguments. It ends with an error if your Windows user name is in one of the
   packaged files. Compilers and vcpkg leave such paths in programs and libraries; build them in a folder outside your profile.

NVIDIA's `nvngx_dlss.dll` and AMD's `amd_fidelityfx_*.dll` are never packaged. The setup downloads them from the vendors
if the player accepts their licences.
