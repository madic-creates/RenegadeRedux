# Building renegade.exe on Linux (cross compile)

The game only runs on Windows (its only Vulkan surface is Win32), but `renegade.exe` can be built on Linux with clang-cl, lld-link and the MSVC CRT plus Windows SDK downloaded by [xwin](https://github.com/Jake-Shadle/xwin). The result runs under Wine/Proton next to an installed copy of the game. First verified on 2026-12-24 (clang 23, CachyOS).

## Limits

- Release only: xwin ships no debug CRT (`msvcrtd.lib`).
- No ATL in xwin, so `W3D_BUILD_OPTION_WEBBROWSER=OFF`.
- The plain recipe below leaves out FFmpeg, OpenAL and the Streamline/FidelityFX SDKs. That build has **no sound, no movies and no DLSS/FSR**; it falls back to the `binkw32.dll` and `mss32.dll` stubs (built alongside). Good enough for renderer work and benchmarks without an upscaler. [Sound and movies](#sound-and-movies-ffmpeg-and-openal) adds FFmpeg and OpenAL, step 2a (or `rrtest.py fetch-sdk`) DLSS and Reflex, step 2b (or `rrtest.py fetch-sdk`) FSR.
- The installed release has no FSR DLLs (`amd_fidelityfx_loader_vk.dll`, `amd_fidelityfx_upscaler_vk.dll`; its setup only downloads them when the player accepts AMD's licence). For a run test with `--upscaler fsr` they have to be put into the game folder; `rrtest.py deploy` does that.
- Sound and movies link against the DLLs of an **installed release** (import libraries generated from their exports), not against libraries built here. The test build therefore only runs next to that release's `avcodec-63.dll` etc., which is where it runs anyway.
- The cross-built `renegade.exe` imports `VCRUNTIME140.dll` but not `VCRUNTIME140_1.dll`: clang-cl emits the older C++ exception tables (`__CxxFrameHandler3`), MSVC the FH4 ones that live in `VCRUNTIME140_1.dll`. Both DLLs ship with the release, so this changes nothing at run time.
- Tools (`W3D_TOOLS`) are not covered. A `--media` configure line with `-DW3D_FDS=ON` also builds `renegadeserver` and `moviehd` (checked 2026-12-30, the server was not run). `launcher` does not compile with clang (header case, a resource file, one const conversion).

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

2a. DLSS and Reflex (optional): add `-DW3D_STREAMLINE_DIR=<Streamline SDK root>`. Only the headers (`include/sl.h` and friends) are used at build time; `renegade.exe` loads `sl.interposer.dll` at run time, and the `sl.*.dll` plus `nvngx_dlss.dll` of the installed game (Streamline 2.14.16) are used. Take the headers of the same version, from the GitHub tag archive (75 MB, no binaries needed):

   ```
   curl -L https://codeload.github.com/NVIDIA-RTX/Streamline/tar.gz/refs/tags/v2.14.16 | \
     tar xz -C ~/.cache --wildcards 'Streamline-2.14.16/include/*' 'Streamline-2.14.16/*license*'
   ```

   Then `-DW3D_STREAMLINE_DIR=$HOME/.cache/Streamline-2.14.16`. Do not put the SDK into the repo (license). `sl_security.h` includes `<Softpub.h>`, which xwin only splats as `SoftPub.h`/`softpub.h`; the toolchain adds `cmake/toolchains/xwin-case/` with a forwarder for it. The flags of the toolchain are only read on the first configure: after changing the toolchain, configure with `--fresh`.

2b. FSR (optional): add `-DW3D_FIDELITYFX_DIR=<FidelityFX SDK root>`. Only the headers under `Kits/FidelityFX/api/include` and `Kits/FidelityFX/upscalers/include` are used at build time; `renegade.exe` loads `amd_fidelityfx_loader_vk.dll` from its own folder at run time, which picks `amd_fidelityfx_upscaler_vk.dll`. Use FidelityFX SDK 2.4.0, the version the setup downloads the DLLs from. The SDK repository is about 340 MB, so `rrtest.py fetch-sdk fsr` takes only the ten headers, the licence and the two signed Vulkan DLLs from `raw.githubusercontent.com`, each checked against a pinned sha256. By hand: the same files from `https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/v2.4.0/<path>`, keeping the paths. Do not put the SDK into the repo (license). `vk_fsr.cpp` compiles with clang-cl and the xwin headers as is (checked 2026-12-25).

3. Build: `cmake --build build/xwin/game --target renegade`. Output: `renegade.exe`, `scripts.dll`, `bandtest.dll`, `binkw32.dll`, `mss32.dll` in `build/xwin/game/`.

## Sound and movies (FFmpeg and OpenAL)

The release links FFmpeg n9.1 (`avcodec-63`, `avformat-63`, `avutil-61`, `swresample-7`, `swscale-10`) and OpenAL Soft 1.25.2 (`OpenAL32.dll`), built with vcpkg on Windows. The cross build links the **same DLLs** so that its exe can replace a release build for testing:

- **Import libraries** are generated from the installed release's DLLs: `llvm-readobj --coff-exports` lists the exports, `llvm-dlltool` turns a `.def` file into `avcodec.lib` etc. Exports outside executable sections (`av_*_size`, `*_ffversion`) are marked `DATA`.
- **Headers** come from the exact versions the DLLs were built from: FFmpeg tag `n9.1` (the source path inside `avcodec-63.dll` names it) and OpenAL Soft `1.25.2` (the version string inside `OpenAL32.dll`). The tarballs are pinned by SHA-256 in `tools/linux/rrtest.py`. FFmpeg's two configure-generated public headers (`libavutil/avconfig.h`, `libavutil/ffversion.h`) are written for x86-64.
- A CMake initial-cache script `media-sdk.cmake` presets `FFmpeg_<component>_INCLUDE_DIRS/_LIBRARY`, `OPENAL_INCLUDE_DIR/_LIBRARY` and `FFMPEG_USE_PKG_CONFIG=OFF`. Without the last one `cmake/FindFFmpeg.cmake` asks the host's pkg-config, which finds the Linux FFmpeg and adds its link flags to the Windows link.

Why not vcpkg (`ffmpeg` and `openal-soft` for `x64-windows-xwin`)? vcpkg's `ffmpeg` port is 8.1.1, which gives `avcodec-62.dll`, not the release's `avcodec-63.dll`, and its configure step is not made for a Linux host targeting MSVC. Import libraries plus matching headers need no compile of FFmpeg at all.

All of it is generated by the self-test tool into the shared `<main tree>/build/xwin/media_sdk/` (gitignored, downloads in `build/xwin/media_sdk_downloads/`):

```
python -I tools/linux/rrtest.py media-sdk         # once; again with --force after a release update
python -I tools/linux/rrtest.py build --media     # generates the SDK when missing or the DLLs changed
```

`build --media` configures with `-C <sdk>/media-sdk.cmake -DW3D_BUILD_OPTION_FFMPEG=ON -DW3D_BUILD_OPTION_OPENAL=ON -DW3D_BUILD_OPTION_MILES=OFF` (Bink follows FFmpeg and is off). The build dir keeps its mode afterwards; `build --no-media` switches back to the stubs. By hand, add those four arguments to the configure line of step 2 and drop `-DW3D_BUILD_OPTION_FFMPEG=OFF`.

Such a build has no `binkw32.dll` / `mss32.dll` and does not import them. A start logs to `_logfile.txt` in the game folder, for example:

```
OpenAL: device "OpenAL Soft", 44100 Hz, 1.1 ALSOFT 1.25.2
Movie MOVIES/R_INTRO.BIK: playing MOVIES/R_INTRO.BIK (opened)
```

`(failed to open)` there means the movie decoder is missing (a stub build). A quick check that also saves a frame of the movie: `rrtest.py capture <name> --env OPENW3D_PLAY_MOVIE=MOVIES/R_INTRO.BIK --env OPENW3D_CAPTURE_MOVIE=90` writes `movie.tga` next to the views.

First verified on 2026-12-25: the import set of the cross-built exe equals the release's apart from `VCRUNTIME140_1.dll` (see Limits), the intro movie decodes and OpenAL opens its device under Proton.

## Running a test build

Copy `renegade.exe` into the installed game folder under another name (for example `renegade_xwin.exe`), plus `binkw32.dll` and `mss32.dll` for a build without sound and movies (a `--media` build needs neither). Keep the installed `renegade.exe`, `scripts.dll` and `bandtest.dll`: they must come from the same source version as the test build, so only do this when the install matches the checked-out release. Its DLL imports are otherwise the same as the MSVC build's (MSVC runtime, `api-ms-win-crt-*`).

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
python -I tools/linux/rrtest.py fetch-sdk   # once per machine: Streamline 2.14.16 headers (DLSS, Reflex), FidelityFX 2.4.0 headers + DLLs (FSR)
python -I tools/linux/rrtest.py build       # configure (first time) and build build/xwin/game of this checkout
python -I tools/linux/rrtest.py build --media   # the same with FFmpeg + OpenAL (sound, movies), see above
python -I tools/linux/rrtest.py media-sdk   # (re)generate the import libs + headers build --media uses
python -I tools/linux/rrtest.py deploy      # copy renegade.exe (+ binkw32/mss32 stubs) into the game folder
python -I tools/linux/rrtest.py undeploy    # remove this checkout's exe from the game folder again
```

- It works on the checkout it lives in: the main tree or any git worktree. `build` uses `<checkout>/build/xwin/game` but the **shared** vcpkg installed dir of the main tree (`<main tree>/build/xwin/vcpkg_installed`, step 1 above, done once), so worktrees do not reinstall anything.
- `fetch-sdk` downloads the Streamline tag archive and keeps only `include/` and the license files in `streamline_dir` (default `~/.cache/renegade-redux/streamline-2.14.16`, honours `XDG_CACHE_HOME`; `--archive <file.tar.gz>` uses a downloaded one). `build` then passes `-DW3D_STREAMLINE_DIR` and reconfigures by itself when the SDK appears, moves or is switched off (`build --no-dlss`); without the SDK it prints a note and builds without DLSS/Reflex. `fetch-sdk streamline` or `fetch-sdk fsr` fetches only one of them.
- For FSR `fetch-sdk` puts the FidelityFX 2.4.0 headers, the licence and `bin/amd_fidelityfx_loader_vk.dll` plus `bin/amd_fidelityfx_upscaler_vk.dll` (sha256 pinned, the same as in the setup) into `fidelityfx_dir` (default `~/.cache/renegade-redux/fidelityfx-2.4.0`). `build` passes `-DW3D_FIDELITYFX_DIR` the same way as Streamline (`build --no-fsr` switches it off). `deploy` of a build with FSR adds the two DLLs to the game folder if they are not there; an existing copy (e.g. from the setup) is never replaced, and `undeploy` leaves them, like the stubs. Checked 2026-12-25 under Proton with `--upscaler fsr --render-scale 0.67`: `_vulkan.log` shows `FSR: FidelityFX loader ready` and `FSR: context 3440x1440 (3.1.6)`.
- `deploy` copies under a name per checkout: `renegade_xwin.exe` for the main tree, `renegade_<worktree folder>.exe` for a worktree, so parallel agents do not overwrite each other's build. `--exe <name>` picks another name. It refuses to write `renegade.exe`, `scripts.dll`, `bandtest.dll`, `openw3d.ini` and other files of the install; only the stub DLLs are added when missing or different, and the FSR DLLs when missing (see `fetch-sdk`).
- Every game start (and `deploy`) holds the game lock, `/tmp/renegade-test.lock`; an invocation that cannot start prints who holds it and waits, in the order they came. Two captures may run at the same time, everything else runs alone, see [Game slots](#game-slots-two-captures-at-once). Manual runs can join with `flock /tmp/renegade-test.lock <command>` and then have the machine to themselves.
- A game that does not exit in time (`bench`: `--seconds` + 300 s, `capture`: 600 s) or a Ctrl+C on rrtest ends the game before the lock is released: SIGTERM, then SIGKILL after 10 s, to the launcher's process group (the game runs in its own session), then `wineserver -k` of the Proton build on `<compat_data>/pfx`. So no Wine process keeps the game's single instance for the next run. Without a `files/bin/wineserver` or `dist/bin/wineserver` next to the proton script it only warns.
- Results (play.log, `vulkan.log`, captures, `summary.json`) go to `<main tree>/build/rrtest/<run name>/`, shared by all checkouts; prefix run names with your issue id. The game's own `_vulkan.log` is moved there after each run; one left over from a manual run is kept as `_vulkan.log.before-rrtest`. The other logs the run wrote (`_*`) and files it added to the game folder's top level are copied to `game_files/` in the run's folder: read them there, not in the game folder, because the run may have been in the second slot.
- `lan-check <name> [--option KEY=VALUE --from OLD]` plays a two-instance LAN match on this machine: a listen-server host (`--ip 127.0.0.1`, `--capture-play 150`) in the game folder and, 45 s later (`--join-delay`), a joining client from a second game folder `<game folder> rrtest-lan` next to it (links to the first, own copies of the exe, the DLLs and `openw3d.ini`; marked by `rrtest_lan_second_folder`, deleted after the run, and a folder of that name without the marker is never touched). Both run with `OPENW3D_SECOND_INSTANCE=1` and a private INI in a 1280x720 window, because two fullscreen or borderless instances on one screen leave the client stuck before the main menu. The client captures frames 300 to 1800 and, with `--option`, starts with `KEY=OLD`, sets `KEY=VALUE` at frame 750 and `KEY=OLD` again at 1350 (`--no-back` keeps the new value). `<results>/<name>/{host,client}/` gets each side's captures, `vulkan.log` and `net.log` (`OPENW3D_NET_TEST_LOG`); `verdict.json` is `ok` when the host saw the client's soldier without a gap, the client captured and applied the option without failed groups, the host applied nothing and neither log has a validation error. The lock is held for the whole run.

### Game slots: two captures at once

| Runs beside one other capture | Runs alone |
|---|---|
| `capture`, `capture-set` (lock per entry), the view captures of `default-manifest` | `bench`, `live-check` (it judges the apply time), `lan-check` (two games of its own), `split_video.py`, `deploy`, `undeploy`, `flock /tmp/renegade-test.lock <command>`; captures with `--exclusive`, with `--capture-play` (real time, needs the focus) or with `OPENW3D_PERF_LOG`, `OPENW3D_RT_PROFILE`, `OPENW3D_RT_LOG`, `OPENW3D_PIPELINE_STATS` or `OPENW3D_CAPTURE_RECORD` set (not 0) |

`build`, `diff`, `diff-set` and `compare` start no game and take no lock. Any other time you read from a capture's log (load times, BLAS builds, ...) needs `--exclusive`, the tool cannot know that. `RRTEST_SLOTS=1` (or `slots = 1` in the INI file) gives the old behaviour: every game run is alone.

- **Lock files**: a run that is alone holds `/tmp/renegade-test.lock` exclusively. A capture holds it shared, plus `/tmp/renegade-test.lock.0` or `.1` exclusively (the first free one, its slot). `/tmp/renegade-test.lock.queue` is held by whoever is next, so later captures cannot keep a waiting bench out. All of them are `flock`s: the kernel frees them when the tool ends, also after a crash or kill. Older versions of the tool take the first file exclusively and so exclude everything.
- **Slot 0** is the installed game, as before. **Slot 1** has a Proton prefix and game folder of its own in `~/.cache/renegade-redux/rrtest-slots/<app id>-1` (`RRTEST_SLOT_DIR`), made from the installed prefix on first use. A prefix of its own means its own Wine server (ending one game with `wineserver -k` leaves the other running), its own single-instance mutex and its own pipeline and normal map caches in `%LOCALAPPDATA%`.
- Before every run in slot 1 its game folder is brought to the state of the installed one: the exe that runs, the DLLs and the read-only game data are hard links, `Data/HD`, `Data/Movies` and other folders the game only reads are symlinks, and everything it may write (INIs, `Data/config`, `Data/save`, `Data/Cache`, ...) is a copy. What a run left there is removed, only `Data/Cache` stays. So deploy, INIs, views and savegames go into the installed game folder as before, and nothing slot 1 writes reaches it. `summary.json` has the run's `slot`.
- To rebuild slot 1 (e.g. after reinstalling the game into a new prefix), delete its folder while no game runs.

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
| `RRTEST_MEDIA_SDK` | `media_sdk` | `<main tree>/build/xwin/media_sdk` |
| `RRTEST_RESULTS` | `results_dir` | `<main tree>/build/rrtest` |
| `RRTEST_LOCK` | `lock_file` | `/tmp/renegade-test.lock` |
| `RRTEST_SLOTS` | `slots` | `2` (captures at once; `1`: every game run is alone) |
| `RRTEST_SLOT_DIR` | `slot_dir` | `${XDG_CACHE_HOME:-~/.cache}/renegade-redux/rrtest-slots` (on the game's file system, else the links become copies) |
| `RRTEST_STREAMLINE_DIR` | `streamline_dir` | `${XDG_CACHE_HOME:-~/.cache}/renegade-redux/streamline-2.14.16` (filled by `fetch-sdk`) |
| `RRTEST_FIDELITYFX_DIR` | `fidelityfx_dir` | `${XDG_CACHE_HOME:-~/.cache}/renegade-redux/fidelityfx-2.4.0` (filled by `fetch-sdk`) |

Example `~/.config/renegade-redux/rrtest.ini`:

```
[rrtest]
app_id = 1234567890
proton = ~/.steam/root/compatibilitytools.d/GE-Proton10-1/proton
```

Benchmark and capture commands: [BENCHMARK.md](BENCHMARK.md#with-the-self-test-tool).
