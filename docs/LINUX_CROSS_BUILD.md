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

## Self-test tool (`tools/linux/rrtest.py`)

`tools/linux/rrtest.py` scripts the steps above plus benchmark and image check, so nobody has to type the shell lines by hand. Python standard library only, run it with `python -I`; `--help` on the tool and on each subcommand lists all options.

```
python -I tools/linux/rrtest.py config      # resolved settings and where each came from
python -I tools/linux/rrtest.py build       # configure (first time) and build build/xwin/game of this checkout
python -I tools/linux/rrtest.py deploy      # copy renegade.exe (+ binkw32/mss32 stubs) into the game folder
python -I tools/linux/rrtest.py undeploy    # remove this checkout's exe from the game folder again
```

- It works on the checkout it lives in: the main tree or any git worktree. `build` uses `<checkout>/build/xwin/game` but the **shared** vcpkg installed dir of the main tree (`<main tree>/build/xwin/vcpkg_installed`, step 1 above, done once), so worktrees do not reinstall anything.
- `deploy` copies under a name per checkout: `renegade_xwin.exe` for the main tree, `renegade_<worktree folder>.exe` for a worktree, so parallel agents do not overwrite each other's build. `--exe <name>` picks another name. It refuses to write `renegade.exe`, `scripts.dll`, `bandtest.dll`, `openw3d.ini` and other files of the install; only the stub DLLs are added when missing or different.
- Every game start (and `deploy`) holds an exclusive `flock` on `/tmp/renegade-test.lock`: a second invocation prints who holds it and waits. Manual runs can join with `flock /tmp/renegade-test.lock <command>`.
- Results (play.log, `vulkan.log`, captures, `summary.json`) go to `<main tree>/build/rrtest/<run name>/`, shared by all checkouts; prefix run names with your issue id. The game's own `_vulkan.log` is moved there after each run; one left over from a manual run is kept as `_vulkan.log.before-rrtest`.

### Machine settings

Nothing machine-specific is committed. Each setting comes from an environment variable, else from the INI file `$RRTEST_CONFIG` or `~/.config/renegade-redux/rrtest.ini` (section `[rrtest]`, key in the second column), else from discovery:

| Variable | INI key | Default / discovery |
|---|---|---|
| `RRTEST_STEAM_ROOT` | `steam_root` | `~/.local/share/Steam` |
| `RRTEST_APPID` | `app_id` | `2229890` (the Steam shortcut the game was added as; check `steamapps/compatdata/`) |
| `RRTEST_COMPAT_DATA` | `compat_data` | `<steam_root>/steamapps/compatdata/<app_id>` |
| `RRTEST_GAME_DIR` | `game_dir` | `<compat_data>/pfx/drive_c/users/steamuser/AppData/Local/Programs/OpenW3D Renegade` |
| `RRTEST_PROTON` | `proton` | the Proton the prefix was made with, read from `<compat_data>/config_info` |
| `RRTEST_VCPKG_ROOT` | `vcpkg_root` | `$VCPKG_ROOT`, else `~/vcpkg` |
| `RRTEST_VCPKG_INSTALLED` | `vcpkg_installed` | `<main tree>/build/xwin/vcpkg_installed` |
| `RRTEST_XWIN_DIR` | `xwin_dir` | `$XWIN_DIR`, else `~/.xwin` |
| `RRTEST_RESULTS` | `results_dir` | `<main tree>/build/rrtest` |
| `RRTEST_LOCK` | `lock_file` | `/tmp/renegade-test.lock` |

Example `~/.config/renegade-redux/rrtest.ini`:

```
[rrtest]
app_id = 1234567890
proton = ~/.steam/root/compatibilitytools.d/GE-Proton10-1/proton
```

Benchmark and capture commands: [BENCHMARK.md](BENCHMARK.md#with-the-self-test-tool).
