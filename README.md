# Renegade Redux

A modified version of the Command & Conquer: Renegade engine with a new Vulkan renderer, ray traced lighting and many visual upgrades. It is based on [OpenW3D](https://github.com/w3dhub/OpenW3D), which continues the [source code released by Electronic Arts](https://github.com/electronicarts/CnC_Renegade).

**This is a modified version. It is not made, endorsed or supported by Electronic Arts, and it is not an official OpenW3D release.**

**You need your own copy of C&C Renegade.** This repository and the setup contain no game data. The setup copies what it needs from your installation, which stays untouched.

![A tiberium field on C&C_Islands: the original look on the left, Renegade Redux on the right](docs/images/readme_comparison.jpg)

The same tiberium field in the original look and in Renegade Redux. More before and after pictures: [docs/COMPARISON.md](docs/COMPARISON.md), or with a slider in [docs/comparison.html](docs/comparison.html) (download the repository and open it in a browser). In motion: [comparison video of version 0.3.1](https://www.youtube.com/watch?v=tJctmFpw_Ug) and [a walk through the rock gorge of mission 1](https://www.youtube.com/watch?v=sK0c2EDDu-w).

What is new in each version: [releases](https://github.com/madic-creates/RenegadeRedux/releases).

## Install

1. Install C&C Renegade, for example from the [C&C Ultimate Collection on Steam](https://store.steampowered.com/bundle/39394/Command__Conquer_The_Ultimate_Collection/).
2. Download `OpenW3D-Setup.exe` from the [latest release](https://github.com/madic-creates/RenegadeRedux/releases/latest) and run it.
3. Choose your Renegade folder and a new, empty target folder.
4. Optional: let the setup make HD textures, rounder vehicle, character and building shapes, and HD cutscene movies. They are created on your PC from your own game files, which takes a while.

Tested with the Steam version (1.037). Other versions may work; the setup warns you about them.

The setup is in English and German. It starts in the language of Windows, and you can choose the other one.

### Update

Download the new `OpenW3D-Setup.exe` and run it. It finds your installation and offers to update it. If it does not, choose your game folder as the target folder. Close the game first.

An update replaces only the program files. These stay as they are:

- settings, key bindings, savegames and screenshots (one exception when you update version 0.1.0: a HUD scale of 100 % becomes automatic)
- the copied Renegade files and everything you added to the folder yourself
- the HD textures and movies (the textures are made again only if a new version makes better ones)
- the DLSS and FSR files you have already downloaded

If you cancel an update, you still have the version you had before.

### Uninstall

Use the list of apps in Windows. The uninstaller asks whether to keep your savegames and settings. If you keep them, you can later install into the same folder and use them again. If you have several installations, the list shows the newest one; start `unins000.exe` in the folder of another one to remove that.

### Requirements

- 64-bit Windows
- A graphics card with Vulkan 1.3. Ray traced lighting also needs hardware ray tracing (Vulkan ray query).
- About 3.5 GB of free disk space with HD textures, about 5.5 GB with every option; the setup shows the figure for your choice

Version 0.3.1 was built on Linux and tested there with Proton, not yet on Windows.

NVIDIA DLSS and AMD FSR are optional. They are not part of this repository or the setup: if you choose them, the setup shows the vendor's licence and downloads the files from NVIDIA or AMD. Otherwise the game uses its own upscaler.

## What Renegade Redux adds

- Vulkan renderer, 64-bit, replacing Direct3D
- Relit world: sun, sky, bounced light and the lamps of each room replace the light painted into the original levels, with and without ray tracing
- Ray traced shadows, ambient occlusion, reflections and indirect light; shadow maps and screen-space ambient occlusion on graphics cards without ray tracing
- HDR and bloom, filmic colours, eye adaptation, volumetric fog and smoke, temporal upscaling
- Walls, floors and ground with depth, rock relief, material maps, rounder vehicles, characters and buildings
- Grass, fuller trees with wind, tiberium crystals on cracked ground
- Water, waterfalls, moving clouds, rain with puddles
- Volumetric explosions and fire, craters, impact effects that depend on the material, vehicle headlights and aircraft lamps
- HD textures, HUD pictures and cutscene movies made from your own game files
- The right proportions on screens from 4:3 to 32:9, and game texts in English, German or French

Every visual upgrade can be switched off under Options > Configuration, on the Enhancements and Visual upgrade tabs.

## If the game runs too slowly

All of this is under Options > Configuration > Enhancements. Most changes apply when you close the options; those marked with a * need a restart of the game.

1. **Upscaler and render scale:** a lower render scale helps most when the graphics card is the limit, above all at high resolutions. DLSS and FSR need the files that the setup can download.
2. **Ray tracing:** switch off the parts one by one, or all of them.
3. **Volumetric fog:** choose a lower quality or switch it off.
4. **HD textures** need more graphics memory.

## Known issues

- No grass grows while the lighting mode is set to lightmaps, as it is in a new installation. For grass, choose vertex lighting under Options > Configuration > Performance (Expert mode) and restart the game.
- An update from version 0.3.0 leaves Relit world switched off. Turn it on under Options > Configuration > Visual upgrade.
- A hard light edge remains on a wall in the GDI Power Plant on C&C_Hourglass.
- Some tiberium fields end in a straight line of light (C&C_Canyon, mission 1).
- The new effects have had little testing in multiplayer.

## Build

Tested with Visual Studio 2022 (x64) and [vcpkg](https://vcpkg.io). The dependencies are listed in [vcpkg.json](vcpkg.json).

```
cmake --preset win -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows -DW3D_TOOLS=OFF -DW3D_BUILD_OPTION_FFMPEG=ON -DW3D_BUILD_OPTION_OPENAL=ON -DW3D_BUILD_OPTION_MILES=OFF
cmake --build --preset win
```

Optional: `-DW3D_STREAMLINE_DIR=<Streamline SDK>` for DLSS and Reflex, `-DW3D_FIDELITYFX_DIR=<FidelityFX SDK>` for FSR.

- Cross build on Linux: [docs/LINUX_CROSS_BUILD.md](docs/LINUX_CROSS_BUILD.md)
- The renderer's design: [docs/RHI_DESIGN.md](docs/RHI_DESIGN.md)
- The setup and the HD texture generator: [setup/](setup/)
- Tests: [tests/README.md](tests/README.md)

## Credits

- Westwood Studios and Electronic Arts: C&C Renegade and its source code
- The [OpenW3D](https://github.com/w3dhub/OpenW3D) contributors and W3D Hub: the project this version builds on
- Real-ESRGAN, FFmpeg, OpenAL Soft, {fmt}, volk, Vulkan Memory Allocator and the other libraries used

Large parts of the new code were written with the help of an AI assistant (Claude).

## License

GPL v3 with additional terms from Electronic Arts, see [LICENSE.md](LICENSE.md). All trademarks belong to their respective owners.
