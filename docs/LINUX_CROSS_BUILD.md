# Building renegade.exe on Linux (cross compile)

The game only runs on Windows (its only Vulkan surface is Win32), but `renegade.exe` can be built on Linux with clang-cl, lld-link and the MSVC CRT plus Windows SDK downloaded by [xwin](https://github.com/Jake-Shadle/xwin). The result runs under Wine/Proton next to an installed copy of the game. First verified on 2026-12-24 (clang 23, CachyOS).

## Limits

- Release only: xwin ships no debug CRT (`msvcrtd.lib`).
- No ATL in xwin, so `W3D_BUILD_OPTION_WEBBROWSER=OFF`.
- The recipe below leaves out FFmpeg, OpenAL and the Streamline/FidelityFX SDKs. That build has **no sound, no movies and no DLSS/FSR**; it falls back to the `binkw32.dll` and `mss32.dll` stubs (built alongside). Good enough for renderer work and benchmarks without an upscaler, not for a release.
- Tools (`W3D_TOOLS`) and the server (`W3D_FDS`) are not covered.

## Requirements

- `clang-cl`, `lld-link`, `llvm-lib`, `llvm-rc`, `llvm-mt` (LLVM), `cmake`, `ninja`, `glslangValidator` (host build is used for the shaders).
- xwin splat: `xwin --accept-license splat --output ~/.xwin` (another place: set `XWIN_DIR`).
- vcpkg (any checkout, here `~/vcpkg`).

The toolchain file is `cmake/toolchains/clang-cl-xwin.cmake`, the vcpkg triplet `cmake/triplets/x64-windows-xwin.cmake`.

## Steps

1. Vulkan dependencies, in vcpkg classic mode. Run it **outside the repo**, or vcpkg picks up `vcpkg.json`, which also wants Qt, ICU and FFmpeg:

   ```
   cd /tmp && ~/vcpkg/vcpkg install volk vulkan-headers vulkan-memory-allocator --classic \
     --triplet x64-windows-xwin --host-triplet x64-linux \
     --overlay-triplets=<repo>/cmake/triplets --x-install-root=<repo>/build/xwin/vcpkg_installed
   ```

2. Configure:

   ```
   cmake -S . -B build/xwin/game -G Ninja -DCMAKE_BUILD_TYPE=Release \
     -DCMAKE_TOOLCHAIN_FILE=$HOME/vcpkg/scripts/buildsystems/vcpkg.cmake \
     -DVCPKG_CHAINLOAD_TOOLCHAIN_FILE=$PWD/cmake/toolchains/clang-cl-xwin.cmake \
     -DVCPKG_TARGET_TRIPLET=x64-windows-xwin -DVCPKG_INSTALLED_DIR=$PWD/build/xwin/vcpkg_installed \
     -DVCPKG_MANIFEST_MODE=OFF -DVCPKG_APPLOCAL_DEPS=OFF -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreadedDLL \
     -DW3D_TOOLS=OFF -DW3D_FDS=OFF -DW3D_BUILD_OPTION_WEBBROWSER=OFF -DW3D_BUILD_OPTION_FFMPEG=OFF \
     -DW3D_EMBED_GIT_INFO=OFF -DBUILD_TESTING=OFF
   ```

   `VCPKG_APPLOCAL_DEPS=OFF` is needed because vcpkg's app-local step calls `powershell.exe`.

3. Build: `cmake --build build/xwin/game --target renegade`. Output: `renegade.exe`, `scripts.dll`, `bandtest.dll`, `binkw32.dll`, `mss32.dll` in `build/xwin/game/`.

## Running a test build

Copy `renegade.exe` into the installed game folder under another name (for example `renegade_xwin.exe`), plus `binkw32.dll` and `mss32.dll`, which the installed release does not have. Keep the installed `renegade.exe`, `scripts.dll` and `bandtest.dll`: they must come from the same source version as the test build, so only do this when the install matches the checked-out release. Its DLL imports are otherwise the same as the MSVC build's (MSVC runtime, `api-ms-win-crt-*`).

To start it from a shell without Steam (for example a capture run), call the prefix's Proton directly. The exe needs an **absolute path**, a relative one is not found (`run_process ... : 2`):

```
cd "<game folder>"
STEAM_COMPAT_DATA_PATH=~/.local/share/Steam/steamapps/compatdata/<appid> \
STEAM_COMPAT_CLIENT_INSTALL_PATH=~/.local/share/Steam SteamAppId=<appid> SteamGameId=<appid> \
<proton dir>/proton run "$PWD/renegade_xwin.exe" --capture-map "C&C_Field.mix" --capture-out cap_x
```

`<proton dir>` is the Proton the prefix was made with (its `version` file names it). Environment overrides such as `OPENW3D_RT_LIGHT_RAYS` go in front, like the others.

For measuring, see [BENCHMARK.md](BENCHMARK.md).
