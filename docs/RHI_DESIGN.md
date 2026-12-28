# Render Hardware Interface (RHI): design for Phase 1

> **Vulkan only since 2026-12-16.** The Direct3D 9 backend (`rhi/d3d9/`), its fallback at start, the
> `W3D_BUILD_OPTION_VULKAN` option and the d3d9, d3dx9 and DxErr libraries are gone. Without a Vulkan 1.3 device
> the game shows an error and exits. D3D9's enums and plain structs remain as vocabulary (headers only).
> Mentions of the D3D9 backend and its baselines below are history. The last commit with it is `25d2ad3a`.
> The only surface code is Win32 (`vkCreateWin32SurfaceKHR`), so Linux and macOS have no renderer until a
> surface for them is added.

Goal: the engine (`ww3d2`, `wwphys`, `Combat`, `Commando`, `BinkMovie`) no longer touches a Direct3D
**device or GPU object**. Everything goes through an abstract `RhiDevice` with one backend per API:
`D3D9` first (behaviour-identical, proven by the capture harness), then `Vulkan`.

## Key decision: D3D9 enums stay the state vocabulary

OpenW3D already builds against freely available D3D9 *headers* (min-dx9-sdk on Windows, DXVK's
headers on Linux). The fixed-function state the engine sets (`D3DRS_*`, `D3DTSS_*`, `D3DTOP_*`,
`D3DTA_*`, `D3DBLEND_*`, `D3DCMP_*`, `D3DFVF_*`, `D3DLIGHT9`, `D3DMATERIAL9`, transform types) is
exactly what a Vulkan fixed-function emulator has to interpret. Renaming ~700 enum uses would add
churn and risk for no functional gain, so:

- **Kept:** D3D9 enums and plain structs as data (they're just numbers and PODs).
- **Removed from engine code:** `IDirect3D9`, `IDirect3DDevice9`, `IDirect3D{Texture,Surface,
  BaseTexture,VertexBuffer,IndexBuffer,SwapChain}9`, `DX8CALL`, `_Get_D3D_Device8()`, `_Get_D3D8()`,
  and D3DX functions. Those live only in `ww3d2/rhi/d3d9/`.

A cosmetic rename of the enums can be done later with a script if wanted.

## Where the seam is

`DX8Wrapper` already caches the complete fixed-function state per draw (256 render states,
texture-stage and sampler states for 2 stages, world/view/projection/texture transforms, 4 lights,
material, textures, VB/IB). That makes it the natural front end:

```
engine code ──► DX8Wrapper (state cache, redundancy filter, stats; API unchanged)
                    │
                    ▼
               RhiDevice (abstract)  ──►  D3D9Device  (1:1 passthrough)
                                     └──►  VulkanDevice (FFP emulation: state → pipeline key +
                                                         uniforms, uber-shader, Phase 2)
```

## Interface sketch

Resources are ref-counted (`Add_Ref`/`Release`) like the COM objects they replace, with similarly
named methods, so call sites migrate mechanically.

```cpp
struct RhiLockedRect { void *Bits; int Pitch; };

class RhiResource   { public: virtual void Add_Ref() = 0; virtual void Release() = 0; ... };
class RhiSurface    : RhiResource { Get_Desc(), Lock(rect, flags, out), Unlock() };
class RhiTexture    : RhiResource { Get_Level_Count(), Get_Level_Desc(l), Get_Surface_Level(l),
                                    Lock(l, rect, flags, out), Unlock(l), Set_LOD(), ... };
class RhiVertexBuffer : RhiResource { Lock(offset, size, flags) -> void*, Unlock(), Get_Desc() };
class RhiIndexBuffer  : RhiResource { same };
class RhiSwapChain    : RhiResource { Present(), Get_Back_Buffer() };   // tools / extra windows

class RhiDevice {
  // lifetime / presentation
  Init(window, width, height, windowed, ...), Reset(...), Shutdown(),
  Begin_Scene(), End_Scene(), Present(), Clear(...), Set_Viewport(...), Set_Gamma_Ramp(...),
  Capture_Back_Buffer(rgb_out, w, h)          // used by the comparison harness
  // resources
  Create_Texture(w, h, levels, usage, format, pool), Create_Surface(...), Create_Render_Target(...),
  Create_Depth_Stencil(...), Create_Vertex_Buffer(bytes, usage, fvf, pool),
  Create_Index_Buffer(bytes, usage, pool), Create_Additional_Swap_Chain(window),
  Update_Texture(src, dst), Update_Surface(...), Get_Render_Target_Data(...),
  Copy_Surface(dst, dst_rect, src, src_rect, filter)        // replaces D3DXLoadSurfaceFromSurface
  Save_Surface(surface, path)                                // replaces D3DXSaveSurfaceToFile
  Set_Render_Target(surface), Set_Depth_Stencil(surface), Get_Back_Buffer(), Get_Front_Buffer_Data()
  // fixed-function state (D3D9 vocabulary)
  Set_Render_State(D3DRENDERSTATETYPE, value), Set_Texture_Stage_State(stage, type, value),
  Set_Sampler_State(stage, type, value), Set_Transform(D3DTRANSFORMSTATETYPE, matrix),
  Set_Light(i, D3DLIGHT9), Light_Enable(i, on), Set_Material(D3DMATERIAL9), Set_Texture(stage, tex),
  Set_FVF(fvf), Set_Stream_Source(vb, stride), Set_Indices(ib),
  // draws
  Draw_Indexed_Primitive(type, base_vertex, min_index, num_vertices, start_index, prim_count),
  Draw_Primitive_UP(...)                       // if any immediate-mode paths remain
  // caps / info
  Get_Caps(D3DCAPS9&), Get_Adapter_Identifier(...), Enumerate_Adapters/Modes(...), Check_Format(...)
};
```

The D3D9 backend wraps each COM object in a tiny class. The Vulkan backend implements the same
contract; `D3DPOOL_MANAGED`/`SYSTEMMEM`/`DEFAULT` become host-visible staging + device-local images.

## Migration steps (each one must reproduce the D3D9 baselines pixel-exactly)

| Step | Change | Files |
|---|---|---|
| 1 | Add `rhi/rhi.h`, `rhi/d3d9/*`; `DX8Wrapper` owns an `RhiDevice*`; all `DX8CALL`s inside the wrapper go through it | dx8wrapper.*, new rhi files |
| 2 | Vertex/index buffers hold `RhiVertexBuffer*`/`RhiIndexBuffer*` | dx8vertexbuffer.*, dx8indexbuffer.*, sortingrenderer.cpp, dx8fvf.cpp |
| 3 | Textures/surfaces hold `RhiTexture*`/`RhiSurface*`; D3DX use replaced by `Copy_Surface`/`Save_Surface` | texture.*, surfaceclass.*, textureloader.*, missingtexture.*, ddsfile.*, ww3d.cpp, texproject.cpp, assetmgr.cpp, pscene_projectors.cpp |
| 4 | Caps/adapter enumeration via backend; remove `_Get_D3D_Device8`/`_Get_D3D8` | dx8caps.*, dx8wrapper.* |
| 5 | Video players upload frames through `RhiTexture` | BinkMovie/* |
| ✔ | `grep IDirect3D` only matches `ww3d2/rhi/d3d9/` | |

Tools (`Code/Tools`, W3DView etc.) keep working through the same `DX8Wrapper`. The two tool call
sites of `Create_Additional_Swap_Chain` move to `RhiSwapChain`.

## Status (2026-12-08)

Steps 1–4 landed together, because the types interlock (`SetTexture` takes a texture,
`GetBackBuffer` returns a surface, and so on), so a device-only step wasn't possible.

- `rhi/rhi.h`: the interface. It mirrors the used D3D9 COM subset, including the trailing
  `HANDLE *shared_handle` parameters, so call sites migrated by type rename alone.
- `rhi/d3d9/rhi_d3d9.cpp`: the D3D9 backend.
  - It loads `d3d9.dll` (DXVK's library on Linux); the library unloads when the interface is released.
  - Surfaces go through a registry, so each COM surface has one wrapper and pointer comparisons
    (render target vs. default target) behave as before.
  - Each wrapper holds one COM reference and counts engine references itself.
- Engine code (`ww3d2`, `wwphys`, `BinkMovie`, `Commando/WINMAIN.CPP`) no longer names any
  `IDirect3D*` type and no longer calls `Direct3DCreate9`.
  - The D3DX texture and surface functions are replaced by `RhiDevice` helpers.
  - The `Code/Tools` call sites were renamed too, but they aren't compiled in the `win-av` preset.
    A `W3D_TOOLS=ON` build (`build/win-tools`) compiles every non-MFC tool and the unit tests (all 6
    pass). The MFC tools (W3DView, WWConfig, LevelEdit, MixViewer, wdump, W3DShellExt) stop at
    `afxwin.h`: Visual Studio's "C++ MFC" component is not installed, so they are still unchecked.
- The last three D3DX *math* calls are gone too: `D3DXGetFVFVertexSize` (`dx8fvf.cpp`, now computed
  from the FVF bits) and the world × view multiply and vector transform in `sortingrenderer.cpp`.
  - A standalone check against `d3dx9.lib` (2 million random matrices and vectors) gives bit-identical
    results, so the sort order is unchanged. The FVF sizes match for every combination the engine can
    produce (`D3DFVF_XYZW`, which old D3DX reports as 0, now gives 16).
  - Only the D3D9 backend (`rhi_d3d9.cpp`) still calls D3DX (its texture and surface helpers).
- **Pitfall found:** `Wrap(Com->CreateX(..., &com), com, out)` reads `com` before the call runs,
  because MSVC evaluates arguments right to left. The D3D call must be its own statement first.

Result: all 5 maps × 8 views match the D3D9 baselines.
- 39 of 40 images are pixel-identical.
- The 40th differed only in the on-screen match clock (one second): `cGameData` counts it down
  with wall-clock frame time, which the capture mode didn't pin. Fixed in `TimeManager`: fixed-tick
  mode now also fixes the real frame time. The baselines were then re-recorded as
  `captures/baseline_d3d9_v2`.

Step 5 (video players) needed nothing extra: they use `TextureClass`/`RhiTexture` through the rename.

## Vulkan backend (Phase 2, 2026-12-08)

Always built (Vulkan is the only backend). It needs vcpkg `volk`,
`vulkan-memory-allocator` and `glslang`, whose `glslangValidator` compiles the shaders to SPIR-V headers at
build time. `--rhi vulkan` is still accepted (older shortcuts and the test scripts); any other value is refused.

Files in `rhi/vulkan/`:
- `vk_interface.cpp`: the adapter, display modes and caps.
  - It reports the caps, format tables and driver identity of a **reference D3D9 HAL**
    (`vk_reference_caps.inl`, generated by `tools/dump_d3d9_caps.cpp` on an RTX 5080). The engine then takes
    exactly the same code paths on both backends.
  - The adapter description is the plain device name. The game resets its video INI when that name changes.
- `vk_device.cpp`: the device, swapchain and frames.
  - Two frames in flight, each with an upload command buffer and a main command buffer.
  - The back buffer is an offscreen image, blitted to the swapchain on Present.
  - Readbacks (`GetRenderTargetData`, screenshots) use staging plus a flush.
  - Images stay in `GENERAL` layout and are ordered with full memory barriers. This is simple and correct;
    measured 2026-12-25, the 35-37 full barriers per frame cost at most about 0.1 ms on an RTX 5060 Ti
    (docs/BENCHMARK.md "Full memory barriers"), so they stay until a GPU shows otherwise.
  - `Set_Default_State` applies D3D9's documented default render, stage and sampler states. **Without it
    nothing renders**: the engine never sets `COLORWRITEENABLE`, so it stays at its default 0xF.
- `vk_resources.cpp`, `vk_format.cpp`: CPU-backed textures, surfaces and buffers in their D3D9 formats,
  uploaded lazily.
  - DXT textures go to the GPU as BC1–3; everything else is converted to B8G8R8A8.
  - Format conversion and filtering replace D3DX.
- `vk_draw.cpp` plus `shaders/ffp.{vert,frag}`: the fixed-function emulation.
  - For each draw, the vertex range in use, the indices and a constants block are copied into a per-frame
    ring buffer. This matches D3D9's semantics: what counts is the buffer contents at draw time.
  - Constants and the two texture stages are bound with push descriptors.
  - Pipelines are keyed on vertex layout, topology, blend state, write mask, fill mode and attachment formats.
    Depth, stencil, culling, depth bias and viewport are dynamic state.
  - The shaders implement:
    - transform, 4 lights (D3D9 lighting equations, material sources)
    - texture-coordinate generation and texture transforms (including projected)
    - every `D3DTOP`, including BUMPENVMAP and DOTPRODUCT3
    - specular add, fog and alpha test
  - Viewport Y is flipped and clip space is shifted by half a pixel, so rasterisation matches D3D9.
- Diagnostics:
  - `OPENW3D_VK_VALIDATION=1` turns on the Khronos validation layer.
  - `OPENW3D_VK_DEBUG_DRAW=1` disables culling and depth testing and paints every fragment magenta.
  - The log goes to `_vulkan.log` in the working directory.

**Fog finding:** the reference driver evaluates fixed-function "vertex" fog **per pixel**, on the
interpolated camera-space position, and uses range when `RANGEFOGENABLE` is set. Interpolating a per-vertex
factor fogged the middle of large water triangles too much (CC_Islands error 0.48 → 0.058 after the change).

Result: `--rhi vulkan` passes the harness against `baseline_d3d9_v2` on all 5 maps × 8 views.

| map | worst mean error (of 255) |
|---|---:|
| CC_City | 0.000 |
| CC_Under | 0.006 |
| CC_Field | 0.013 |
| CC_Volcano | 0.052 |
| CC_Islands | 0.058 |

D3D9 stays at 0.000. The remaining differences are rasteriser and filtering rounding along edges.

Later additions:
- **Fullscreen** is borderless: `DX8Wrapper::Set_Render_Device` sizes a `WS_POPUP` window (not topmost)
  to the monitor the window is on, or `OPENW3D_MONITOR=n` (n-th monitor). The display mode stays; the
  back buffer is scaled to the monitor at present. The window stays on screen when focus is lost, so
  `WW3D::Draws_When_Unfocused` keeps the game and its dialogs drawing, as in windowed mode.
- **Gamma ramp:** `gamma.comp` maps the back buffer through the ramp (64 points, interpolated) into an
  RGBA8 image that is presented instead. Identity ramps skip the pass. Unlike D3D9 it also works in a
  window. The game's defaults (gamma 0.9, contrast 1.3) brighten the image, as D3D9 fullscreen did.
  `OPENW3D_GAMMA=0` turns it off. Captures read the back buffer before the ramp, so baselines are unaffected.
- **Bump formats** upload as signed formats: V8U8 → R8G8_SNORM, Q8W8V8U8 as is, X8L8V8U8 and L6V5U5
  converted to R8G8B8A8_SNORM (luminance in 0..1). They were opaque white before.
- **Performance:** `OPENW3D_PERF_LOG=1` logs the frame interval and where `Present` waits;
  `OPENW3D_VSYNC=0/1` overrides the game's presentation interval. At 1280×720 on an RTX 5080 the game's
  own CPU and GPU work is about 0.4–1.5 ms per frame, with all RT features and DLSS on. The rest of the
  16.7 ms is spent blocked in `vkQueuePresentKHR`: the system holds windowed presentation to the
  display rate even in immediate mode. The GPU never stalls the CPU (fence wait ≈ 0). So the per-draw
  vertex copy (no static vertex-buffer caching) was left as is.

Known gaps:
- Exclusive fullscreen (display mode changes): borderless only.
- A texture that is re-locked several times in one frame shows its last contents to all of that frame's draws.

## Upscaling groundwork (Phase 3, 2026-12-08)

The pieces DLSS and FSR need, built into the RHI and the Vulkan backend. A built-in temporal upscaler
consumes them, both as the vendor-neutral fallback and to validate the inputs.

- **World / HUD separation.** `RhiDevice::SetRenderPhase(WORLD | DEFAULT)` brackets the 3D world:
  - `Combat/combat.cpp` sets WORLD around the background scene, the foreground scene and the dazzle layer.
  - The HUD and screen fades follow natively.
  - D3D9 ignores it.
- **Main camera.** `RhiDevice::SetWorldCamera(view, projection)` is called after the foreground scene
  (`DX8Wrapper::Set_World_Camera_From_Current`). These unjittered matrices feed the motion vectors.
- **Render scale** (`vk_scene.cpp`). In the world phase, back-buffer rendering goes to
  `SceneColor`/`SceneDepth` at `--render-scale <0.25..1>` (env `OPENW3D_RENDER_SCALE`).
  - Viewports and clear rects are scaled.
  - Entering the phase copies the back buffer into the scene targets, or clears them if the back buffer
    holds only a clear (see "World-phase boundaries without copies" below).
  - Leaving it composes them back: a bilinear blit, or the temporal upscaler. Depth is copied back when
    something outside the world first uses it.
  - Render-to-texture passes inside the world phase are not redirected.
- **Temporal upscaler** (`--upscaler none|taau|dlss|fsr`, env `OPENW3D_UPSCALER`; `vk_upscale.cpp`):
  - **Jitter:** Halton(2,3) in 8 phases, in render pixels. It is applied to world draws only, next to
    the D3D9 half-pixel shift.
  - **Texture LOD bias:** `log2(render scale)` for world draws.
  - **Camera motion vectors** (`shaders/motion.comp`): reconstructed from depth with the current
    inverse view-projection and the previous view-projection. They are in render pixels, point from the
    current to the previous position, and exclude the jitter, which is the DLSS/FSR convention.
  - **TAAU** (`shaders/taau.comp`):
    - 3×3 jittered samples, weighted by distance in output pixels.
    - History sampled with Catmull-Rom, reprojected with the motion vector of the nearest-depth
      neighbour.
    - The history is clamped to the neighbourhood's YCoCg variance box.
    - The history alpha holds the accumulated sample weight (cap 12).
  - `OPENW3D_TAAU_DEBUG=1` shows |motion| in red/green and rejected history in blue. With the capture's
    static cameras it is black: motion ≈ 0.02 px and the history is always kept.
- **Verified:**
  - The default path (`--upscaler none`, scale 1.0) still passes all 5 maps on Vulkan, and D3D9 stays
    at 0.000.
  - At render scale 0.5 the HUD stays native-sharp.
  - TAAU removes the stair-stepping of the bilinear path. It is softer than the aliased native image,
    as temporal AA is without sharpening.
- **DLSS and FSR** (`--upscaler dlss|fsr`; `vk_dlss.cpp`, `vk_fsr.cpp`). Both take the same inputs:
  jittered colour, depth and the camera motion vectors at render resolution, plus the output image
  (the RGBA16F history image). If an SDK is missing at run time, the built-in TAAU takes over.
  - **DLAA** is DLSS at a 100% render scale (Streamline's `eDLAA`, anti-aliasing only). On the
    Enhancements tab the render scale list names the quality modes for the chosen upscaler: with DLSS,
    "100% (DLAA)", "67% (Quality)" …; with FSR, "100% (Native AA)" …. `--upscaler dlaa` /
    `OPENW3D_UPSCALER=dlaa` select DLSS at 100%; an older config's `Upscaler=4` loads as DLSS at 100%.
  - **Build:** set `W3D_STREAMLINE_DIR` (NVIDIA Streamline 2.x) and/or `W3D_FIDELITYFX_DIR` (AMD
    FidelityFX SDK 2.x) in CMake. Only headers are used at build time; without them the files compile to
    stubs. The DLLs go next to `renegade.exe`:
    - DLSS: `sl.interposer.dll`, `sl.common.dll`, `sl.dlss.dll`, `nvngx_dlss.dll`.
    - FSR: `amd_fidelityfx_loader_vk.dll`, `amd_fidelityfx_upscaler_vk.dll`.
  - **DLSS through Streamline:**
    - `sl.interposer.dll` is loaded only after its NVIDIA signature is verified. `slInit` runs before
      instance creation, with OTA and downloaded plugins off (no network access) and frame-based tagging.
    - volk loads all of Vulkan through the interposer's `vkGetInstanceProcAddr`
      (`volkInitializeCustom`), so Streamline sees instance/device creation and every present.
    - `--render-scale` picks the mode (≥0.99 DLAA, ≥0.66 Quality, ≥0.58 Balanced, ≥0.49 Performance,
      else Ultra Performance), and DLSS's optimal render size sizes the scene targets.
    - Constants: D3D-layout matrices (row vectors, like Streamline), `clipToPrevClip` = our reprojection,
      motion vector scale `1/render size`, camera motion included, depth not inverted.
    - The jitter is passed as applied to the projection. On C&C_Field at 0.5 this measured 1.40 worst
      mean error against native, against 2.16 with the opposite sign. `OPENW3D_DLSS_JITTER_SIGN=-1`
      flips it.
  - **FSR through the FidelityFX API:**
    - `amd_fidelityfx_loader_vk.dll` is loaded after device creation. The upscaler context is sized for
      the output, with dynamic resolution and non-linear (sRGB) colour; the provider reported is 3.1.6.
    - Everything is passed in the "unordered access" state, which the FidelityFX Vulkan backend maps to
      `VK_IMAGE_LAYOUT_GENERAL`.
    - `OPENW3D_FSR_SHARPNESS=<0..1>` enables RCAS. `OPENW3D_FSR_DEBUG=1|2` turns on API checks or the
      debug view.
  - Both use `ceil(8 · (output/render)²)` Halton jitter phases.
  - **Measured** on C&C_Field at render scale 0.5, 1280×720, worst-view mean error against native
    D3D9 (lower is better), with object motion and camera-cut resets:

    | Upscaler | 3 frames after a cut | Converged (`--capture-preroll 30`) |
    |---|---:|---:|
    | Bilinear | 1.89 | 1.89 |
    | TAAU | 1.38 | 1.37 |
    | FSR 3.1.6 | 1.48 | 1.52 |
    | DLSS (Performance) | 1.40 | 1.30 |

    Before cut resets, TAAU measured 1.98: it blended in history from the previously captured view.
    Visually, DLSS keeps the most texture detail.
- **Per-object motion** (`RhiDevice::SetMotionObject(key, transform)`; `vk_upscale.cpp`):
  - `DX8MeshRendererClass` reports each mesh and its transform around its draws, and resets it after.
    That covers level geometry, vehicles, buildings and the first-person weapon. Skins get per-vertex
    motion instead (below).
  - The backend keeps last frame's transform per key, then sets
    `MotionDelta = inverse(T) · T_prev − I` for the draws. Objects not seen last frame count as not
    moving.
  - In the world pass, opaque depth-writing draws also write `world · MotionDelta`, the world-space
    displacement from now to last frame, to `ObjectMotion` (RGBA16F, render res, a = written). Static
    geometry writes 0, so it hides moving objects behind it.
  - `motion.comp` rebuilds the world position from depth (`inverse(VP)`, divided by w), adds the
    displacement, and projects with last frame's VP. Pixels nobody wrote (sky, water) keep pure camera
    motion.
  - Check: `OPENW3D_MOTION_TEST="x y z"` pretends every object was offset by that translation last
    frame. `OPENW3D_TAAU_DEBUG=2` shows signed motion (0.5 + px/32). With `0 0 0.1` every surface moves
    straight up the screen (x ≈ 0), about −2 px on far walls and −6 to −11 px on nearby ground (render
    pixels at 640×360).
  - Not covered: draws outside `DX8MeshRendererClass` (particles, lines, boxes), which are mostly
    blended anyway.
- **Per-vertex skin motion** (`RhiDevice::SetVertexMotion(first_vertex, count, xyz)`):
  - Skins are deformed on the CPU into world space (`DX8SkinFVFCategoryContainer::Render`). That code
    now keeps each mesh's deformed positions from the previous WW3D frame and builds a
    previous − current delta per vertex for the whole skin vertex buffer.
  - It hands the deltas to the RHI next to the dynamic VB (`DX8Wrapper::Set_Vertex_Motion`, keyed by the
    VB's first vertex) and clears them after the skin passes. Skins then get no object motion on top,
    since their vertices already contain the whole-body movement.
  - The Vulkan backend uploads the slice each draw covers to the ring and binds it as vertex binding 2
    (`in_vertex_motion`, location 8). Other draws read zeros from the default-attribute buffer.
    `ffp.vert` adds it to the object motion.
  - History is dropped when a mesh misses a frame or changes vertex count. A second render in the same
    frame reuses the same previous positions. Sorted (blended) skins are skipped.
  - Check: `OPENW3D_SKIN_MOTION_TEST="0 0 0.1"` (with `OPENW3D_TAAU_DEBUG=2`). Only the first-person
    hands (the skinned mesh in the capture views) change: about −16 px straight up, where the debug view
    saturates. The rigid weapon and the world are unchanged. `OPENW3D_SKIN_MOTION=0` turns the path off.
- **Reactive mask** (`Reactive`, RGBA8 with the mask in r, render res, third world-pass attachment;
  Streamline rejects R8):
  - Blended world draws raise it with a MAX blend: alpha blends write their alpha, additive blends
    their max(rgb), scaled by 0.9 (`OPENW3D_REACTIVE_SCALE`).
  - Opaque draws reset it to 0. Multiplicative blends (decals, shadows) leave it alone.
  - FSR gets it as `reactive`, DLSS as `kBufferTypeBiasCurrentColorHint`.
  - TAAU (binding 6) takes the 3×3 maximum around the pixel and scales the history weight by
    1 − 0.9 · mask. The scores are unchanged (the capture views have almost no effects).
- **Camera cuts:** more than 10 m or 60° of camera change in one frame resets the TAAU history and sends
  `reset` to DLSS/FSR.
- **Measuring temporal quality:** the capture harness renders only 3 frames per view after the camera
  jump. `--capture-preroll <frames>` renders more, to measure converged quality as well as the first
  frames after a cut.
- **Options menu:** the Video tab (`IDD_CONFIG_VIDEO`) has *Upscaler* (Off / TAAU / DLSS / FSR) and
  *Render scale* (100 / 67 / 58 / 50 / 33 %) drop-downs.
  - They are stored in the config's `[Options]` section as `Upscaler` and `RenderScalePercent`, and
    applied at the next start (`cUserOptions::Parse_Command_Line`). `--upscaler` and `--render-scale`
    still override them.
  - Check: with only `Upscaler=1`, `RenderScalePercent=50` in the config, the Field capture is
    pixel-identical to `--upscaler taau --render-scale 0.5`.
- **Left:**
  - A sharpening pass for TAAU.
  - (DLSS Frame Generation is not planned: dropped 2026-12-08.)
  - Switching the upscaler without a restart.

## Ray tracing scene (Phase 4, started 2026-12-08)

- **Device:** when the GPU has them (RTX 5080 here), the Vulkan device enables
  `VK_KHR_acceleration_structure`, `VK_KHR_ray_query`, `VK_KHR_deferred_host_operations` and buffer
  device addresses. `OPENW3D_RT=0` keeps them off.
- **Scene from the draws** (`vk_raytrace.cpp`): the engine has no scene description the RHI could use,
  so the backend collects one from the world pass itself.
  - Every opaque, depth-writing, transformed triangle-list draw (the draws that define the depth buffer)
    becomes a TLAS instance. Its BLAS holds exactly the vertices and indices that draw used, and the
    instance carries the draw's world transform.
  - BLASes of static draws are keyed by a hash of their vertices and indices (`Geometry_Key`, `vk_geometry.cpp`) and built once.
    Until 2026-12-24 the key was (vertex buffer, version, index buffer, version, draw range): the mesh renderer packs many meshes
    into shared buffers and locks them again whenever one joins, so every other mesh in the buffer became new geometry, was built
    again and stayed for 600 frames next to its older copies. M01's intro had 462 instances of 95 different ones, up to 18 at the
    same place, and every ray went through all of them (all passes together 14.8 ms instead of 2.6 ms at 2293x960 on an RTX 5080).
    Trees had the same fault (`Tree_Draw`). `OPENW3D_RT_DUMP_FRAME=n` lists the instances of a frame with their boxes.
    Environment-map passes are still matched to their surface by buffer and range (`ReflectKey`).
    Static level geometry draws the same ranges every frame, so after loading nothing is rebuilt.
    Entries unused for a while are freed (15 s since 2026-12-27, "RT scene keep window by seconds"; 600 frames before).
  - The TLAS is rebuilt every frame from that frame's instances (deduplicated, since multi-pass
    materials draw a mesh several times).
  - Builds and the TLAS run when the world pass ends (`Rt_End_World`), before the upscaler.
  - Dynamic vertex buffers (CPU-skinned characters) get a BLAS built for the frame that drew them
    (`PREFER_FAST_BUILD`), freed after it.
  - Prelit and level instances stay in the TLAS for a while (15 s, 600 frames before 2026-12-27) after they were last drawn, so level
    geometry outside the view (the roof overhead) still blocks the sun.
  - Draws made with another camera than the world camera (the first-person weapon) are left out.
  - Instances carry the surface's lighting class (`SetDrawLighting`, from the mesh's `PRELIT_MASK`):
    mask 1 = prelit/unknown/level geometry, mask 2 = dynamically lit units. Custom-index bit 1 marks dynamically lit
    draws, bit 2 those whose D3D lights include the sun. Level geometry (`SetDrawLevel`: the model belongs to a
    `StaticPhysClass` that is not a `StaticAnimPhysClass`, flagged `RenderObjClass::IS_LEVEL_GEOMETRY`) is mask 1
    even when it is lit at run time: C&C_Glacier_Flying's mountain and ice caves (`l02_mnt02`) are not prelit, so
    they used to be mask 2, and the rays that ask for static geometry only (the fog's "eye under cover" test, the
    "already in the baked shadow" gates for prelit receivers, the weather's roof test) did not see the cave roofs.
    Rays with `RT_CASTS` saw them all along, so RT sun shadows and relighting do not change (A/B on the visual set:
    noise level); with volumetric fog on, the Nod cave (`snow_obelisk`) gets its light shafts. `vk_rt_instance.h`
    (`Rt_Instance_Class`, `Rt_Instance_Persists`), tests in `tests/ww3d2/RtInstanceMaskTests.cpp`.
  - Alpha-tested draws (fences, foliage, grates) are traced with an any-hit alpha test (see below).
    Draws whose stage-0 coordinates are generated or transformed stay out.
  - The scene is only built when a ray-traced pass is enabled; normal play pays nothing.
- **Facing:** the raster culls by screen-space winding (D3D: clockwise = front), ray tracing by
  object-space winding. So `CULL_CCW` instances get `FLIP_FACING` (inverted again for mirrored world
  matrices), and `CULL_NONE` draws get `FACING_CULL_DISABLE`.
- **Check** (`OPENW3D_RT_DEBUG=1` colours, `=2` numbers, `=3` numbers without back-face culling;
  `rt_debug.comp`): trace a ray from the camera through every render pixel and compare the first hit
  with the rasterised depth (tolerance 2% + 5 cm).
  - Pixels that disagree, over the 8 capture views: Field 0.14%, City 0.01%, Islands 0.02%, Under 0.00%,
    Volcano 0.00%. The rest are the skinned hands and alpha-tested or dynamic meshes, which aren't in
    the scene yet.
  - Without `FLIP_FACING`, Field disagreed on 93% of pixels.
- **Camera fix found by the check:** the world camera used to be read *after* the combat scene
  rendered, so on some frames it was the first-person weapon's camera (eye at the origin).
  - On Volcano, 6 of the 8 views had a wrong camera, which also broke their motion vectors.
  - The camera is now reported right after `MainCamera->Apply()`, before the scene renders, and the view
    is taken from the wrapper state (the device sees it only at the next draw).
- **Sun shadows** (`OPENW3D_RT_SHADOWS=1` or the Video option, `rt_lighting.comp`, runs on the world image
  before the upscaler):
  - The sun comes from `PhysicsSceneClass::Get_Sun_Light_Vector` (the direction the light travels;
    the shader gets its negation) via `SetSunLight`, once per frame, next to the world camera.
  - Per pixel: the world position from depth, the normal from depth neighbours, then the shared surface
    lookup (below) gives the surface and its lighting class. Pixels it does not find (the first-person
    weapon, drawn with its own projection; alpha-tested surfaces) are left alone.
  - **Prelit surfaces:** their baked lighting already has the static shadows. Mode 2 (everything
    casts on everything) showed this: interiors went dark. So they get only shadows of dynamic
    casters, and only where no static geometry blocks the sun. Without that rule, a door indoors
    cast a sun shadow onto the floor under the roof.
  - **Dynamically lit surfaces:** test every caster, but only when their lights include the sun. The
    engine adds the sun to an object's lights when a ray from the object's centre reaches it; with RT
    shadows on (`DX8Wrapper::Has_Ray_Traced_Shadows`, `PhysClass::Update_Sun_Status`) also when a ray
    from any corner of its box (at 80%) does, so an object across a shadow edge keeps the sun and the
    ray traced shadow splits it per pixel instead of the whole model switching as it moves. The
    first-person weapon is not in the RT pass (own projection), so nothing would remove that sun
    again: it keeps the centre test (`PhysClass::Enable_Sun_Centre_Only`, `sun_test.h`).
  - The darkening removes the sun's share of the draw's light: `S·N·L / (S·N·L + 1)`, where `S`
    (`RtMaterial::sun_ratio`, per instance) is the sun's diffuse over the ambient term plus half of
    the other lights' diffuse, at `min(2 × strength, 1)` (exact at the default). A shaded part then
    matches what the engine gives an object out of the sun. (Before 2026-12-09 it was
    `strength × N·L`, about half the sun's share: vehicles in a shadow kept a bright sunlit look and
    flipped to the darker one at the centre-ray boundary.) Prelit surfaces: `strength`
    (default 0.5, `OPENW3D_RT_SHADOW_STRENGTH`).
  - While RT shadows are on, the engine skips its projected shadow textures of dynamic objects
    (`HasRayTracedShadows`). Static projectors stay.
  - `OPENW3D_RT_SHADOW_DEBUG=1` shows the classification: red = dynamically lit, dark red = prelit,
    plus green = static geometry blocks the sun, plus blue = a dynamic caster does; magenta =
    dynamically lit without the sun; grey = facing away; black = not in the scene.
  - Soft shadows: rays sample the sun disc (`OPENW3D_RT_SUN_ANGLE`, angular radius, default 0.02 rad;
    `OPENW3D_RT_SHADOW_SAMPLES`, default 1).
  - Known approximations: the sun's real share of a pixel's colour is unknown, so emissive parts of
    sunlit dynamic objects (terminal screens) darken too. A later step could output the sun's
    contribution from the FFP shader and remove exactly that.
- **Local light shadows** (Phase 6, part of the sun shadow option; `OPENW3D_RT_LOCAL_SHADOWS` sets the
  strength, default 0.6, 0 = off):
  - **Where the lights come from:** the engine lights each dynamic object with up to four directional
    stand-ins for the point and spot lights near it (`LightEnvironmentClass`), so `SetLight` never
    carries positions. `DX8Wrapper::Set_Light_Environment` now also reports each slot's source with
    `SetLightSources`: position, unattenuated colour, linear fall-off range, spot cone.
    `LightEnvironmentClass::Get_Light_Source` keeps these alongside the directions.
  - `SetLight` reaches the device lazily, at draw time (`Apply_Render_State_Changes`), after
    `SetLightSources`. So a slot's source is only replaced by the next `SetLightSources`, never
    cleared by `SetLight`.
  - **Scene lights:** `Combat/combat.cpp` passes every enabled static light of the level
    (`PhysicsSceneClass::Get_Static_Light_Iterator`, skipping lights switched off by building power) to
    `DX8Wrapper::Set_Scene_Lights` → `RhiDevice::SetSceneLights`, next to the sun. Only when no scene list
    was given does the device fall back to `Rt_Gather_Lights` (the distinct sources of this frame's
    dynamically lit draws, at most 64).
  - **Light grid:** the lights (at most 2048) go into set 1, binding 2: a header (count, strength, cell
    size, temporal flag, grid origin and size, previous view-projection and eye) plus one `RtLight` each.
    `Rt_Build_Light_Grid` bins them into 4 m cells (coarser if the level would need more than 64³ cells)
    by sphere-box test, keeping the 32 strongest per cell; binding 3 holds the per-cell lists. The grid
    is rebuilt only when the light set changes (FNV hash).
  - **`rt_lighting.comp`, ReSTIR-style sampling:** each light's weight at a pixel is W3D's linear
    fall-off × spot cone × N·L × luminance. The pixel streams through its cell's lights and keeps one in
    proportion to its weight (a reservoir), then merges the previous frame's reservoir at the reprojected
    pixel (history capped at 20 samples, rejected when the view distance disagrees). One shadow ray goes
    towards the chosen light, stopping 0.3 m short of the lamp. The reservoirs (light, weight W, count M,
    view distance) live in two RGBA16F images that swap every frame (bindings 4 and 5).
  - **Prelit receivers:** the same rules as the sun. Only dynamic casters count, and only where static
    geometry does not already block the light (that shadow is baked in). The light's share of the
    pixel's lighting is `Σweights / (Σweights + 0.3)`, plus the sun's N·L for sunlit surfaces. The
    darkening adds to the sun shadow in the mask, capped at 0.95.
  - **Dynamically lit receivers get none** (mode 2 aside). Their lamps often sit against or inside them,
    and W3D objects are several meshes (one instance each) that would shadow each other. A wall
    terminal's backplate went dark from a light in its own frame.
  - **Result:** the player's body and soldiers now cast soft shadows from interior lights onto prelit
    floors. Closed doors darken the floor behind them where the bake let light through the doorway.
    The GPU cost was not measurable (~0.4 ms RT total at 720p, with and without).
  - Measured: a level has hundreds of static lights (425 in a logged run); a cell holds at most 32. GPU time for all
    RT work with shadows, AO and local lights at 720p: 0.36–0.47 ms.
  - `OPENW3D_RT_SHADOW_DEBUG=2` shows the exact result over the cell's lights: red = local light at the pixel,
    green = share removed by dynamic casters, blue = the part removed by the player's own body.
- **Ambient occlusion** (`OPENW3D_RT_AO=1` or a strength 0..1, default 0.6, or the Video option):
  cosine-weighted rays around the depth normal, `OPENW3D_RT_AO_SAMPLES` (default 4) per pixel, up to
  `OPENW3D_RT_AO_RADIUS` (default 2 m). A hit at distance t occludes by 1 - t / radius. Applied to every
  surface the primary ray finds, prelit or not: the baked lighting has no small-scale occlusion.
- **Passes** (`Rt_Lighting_Passes`, all at render resolution, before the upscaler):
  - `rt_lighting.comp` traces the rays and writes a mask: r = shadow darkening, g = AO factor,
    b = view distance, a = surface found.
  - `rt_denoise.comp`: `OPENW3D_RT_DENOISE` (default 3) a-trous passes, a 5x5 B3 kernel with steps
    1, 2, 4. Samples mix only when both were found and their view distances agree (relative tolerance
    growing with the step), so shadows and AO do not bleed across depth edges. Two passes are not enough even with a
    temporal upscaler: blotches stay visible on lit flat surfaces in motion (`docs/BENCHMARK.md`, VU-01).
  - `rt_composite.comp`: colour × (1 − shadow) × AO, written over the world image.
  - The noise pattern changes every frame only while a temporal upscaler runs (TAAU, DLSS, FSR):
    their accumulation averages what the spatial filter leaves. Without one it stays fixed, so a still
    image does not flicker.
  - Fixed settings (sample counts, sun angle) are specialization constants of the lighting pipeline;
    the per-frame values fit the 128-byte push-constant minimum.
- **What each pixel shows** (`rt_surface.comp`, `vk_surface.cpp`): one ray from the eye per pixel, before the other passes, writes
  instance, triangle, barycentrics and distance to `RtSurface` (RGBA32UI, render resolution; `rt_surface(p)` in `rt_common.glsl`). All
  passes read it instead of each tracing that ray. `RtMaterial` carries the instance's transform for the normals. A pixel is "not found"
  where nothing in the scene matches its depth (2% + 5 cm); grass pixels name the ground below them.
  - The ray only looks within that tolerance around the depth (`rt_primary_tolerance`), not from the eye: 1.15 -> 1.00 ms at 3440x1440,
    0.52 -> 0.45 ms at DLSS 67 % (`docs/BENCHMARK.md`). A scene object in front of the drawn surface that the picture does not show no
    longer leaves that pixel "not found": the floor at the bottom of the first-person view now gets its surface detail.
  - The same pass lists the 8 x 8 tiles with work for the shadow / AO mask (surfaces that are not relit, leaves), indirect light (people,
    vehicles, the held weapon), reflections and water (`RtTiles`, `rt_tiles.glsl`: indirect dispatch arguments, tile positions). Those
    passes, their filters and what applies them run for their tiles only (`TILE_LIST`, specialization constant 10). The mask, reservoir and
    indirect light images are cleared to "nothing here" first (0.02 ms), as the filters look beyond their tiles.
  - With HDR the world image has storage usage (`SceneStorage`): passes that change a pixel by itself (relighting, mask, indirect light, lights,
    cloud shadows without rain) write it in place (`IN_PLACE`, constant 11); reflections and water write `RtOutput` and `rt_copy_tiles.comp`
    copies their tiles back. Without HDR, and in the debug views, they fill `RtOutput` and copy the whole image as before.
  - Set 1 holds the tiles (binding 5) and the surface image (6 to read, 7 to write).
- **Alpha test in ray queries** (`rt_common.glsl`): alpha-tested BLASes are built without
  `GEOMETRY_OPAQUE` and keep their uint32 indices and float2 UVs in a buffer. Each frame, the alpha-tested
  instances get a material table (set 1, binding 0: buffer addresses, texture slot, `ALPHAFUNC`,
  `ALPHAREF`) and their textures go into the texture array (set 1, binding 1; see materials below). Every ray-query loop
  (`RT_PROCEED`) confirms a candidate hit only if the texel at the interpolated UV passes the draw's
  alpha test. Other instances are `FORCE_OPAQUE`, so they cost nothing extra. Alpha-tested instances are
  not kept in the scene after they stop being drawn, because their texture may be gone. Needs
  `shaderSampledImageArrayNonUniformIndexing`, which every ray-query GPU has. The depth-match check on
  Field went from 0.14% to 0.07% of pixels.
- **Options:** Video tab checkboxes "Ray traced sun shadows" and "Ray traced ambient occlusion"
  (`[Options] RayTracedShadows / RayTracedAO`, applied at start-up, through
  `Rhi_Set_Ray_Traced_Shadows/AO`). Command line: `--rt-shadows on|off`, `--rt-ao on|off`. The
  environment variables override both.
- **Cost:** GPU timestamps around all RT work (BLAS/TLAS builds and passes), logged with
  `OPENW3D_RT_LOG=1`. With shadows and AO on, at 1280×720 on an RTX 5080: 0.5–1.05 ms per frame over the
  capture runs.
- **Validation:** with the Khronos layer (`OPENW3D_VK_VALIDATION=1`, layer from vcpkg's
  `vulkan-validationlayers` via `VK_ADD_LAYER_PATH`), RT plus TAAU or DLSS runs report no errors. The
  run found three older device-feature gaps, now enabled: `shaderDemoteToHelperInvocation` (glslang
  compiles `discard` as demote for Vulkan 1.3), `independentBlend` (motion and reactive attachments) and
  `privateData` (Streamline). What remains is a performance warning about unused fragment outputs when
  no motion target is attached.
  With DLSS, the layer also reported `VUID-vkCmdClearColorImage-image-00002`. That was first taken for
  images NGX creates internally; it is in fact NGX clearing the DLSS output, which is our `History` image
  (handle matched against the `OPENW3D_VK_VALIDATION` image log, 2026-12-27). Fixed: the history pair
  has `TRANSFER_DST` (`UPSCALE_HISTORY_USAGE` in `vk_upscale_usage.h`, also declared in the Streamline
  tag), see "World-phase boundaries: by-eye and validation checks".
- **Materials for hit shading** (Phase 5): every BLAS keeps its positions, uint32 indices, stage 0 UVs
  (when the draw has plain texture coordinates) and diffuse vertex colours in one buffer. Every instance
  gets a 64-byte material (`RtMaterial`, mirrored in `rt_common.glsl`): those buffer addresses, a slot in a
  1024-entry texture array (slot 0 is white; textures beyond the limit fall back to it), alpha test, flags
  (UV, colour, dynamically lit) and its reflective kind. The custom index's bits 2-23 hold material + 1.
  Kept prelit instances now refer to textures. Images being destroyed post their view
  (`Destroy_Image_Deferred` → `RtDeadViews`), and the next frame clears it from the kept records before
  any descriptor is written.
- **Reflections** (`OPENW3D_RT_REFLECTIONS=1` or a strength 0..2, the Video option, `--rt-reflections`):
  - Reflective surfaces are found from the draws:
    - *Water*: an opaque prelit draw with animated texture coordinates whose world bounds are flat
      (height < 2% of the extent) and larger than 20 m (the Islands sea).
    - *Environment-mapped*: a blended, non-depth-writing pass with camera-space normal or reflection-vector
      texture coordinates on the same geometry and transform as an opaque draw earlier in the frame.
      With reflections on, that pass is not drawn: the traced reflection replaces it.
      The stock maps have no such pass: the one environment-mapped draw (C&C_Under) is an additive
      overlay with no opaque pass on its geometry, so it stays rasterised. The matching is there for
      multi-pass materials (mods).
  - `rt_reflect.comp` (after the lighting passes, before the upscaler) looks up the surface of each pixel in tiles with reflective ones,
    and on a reflective surface one mirror ray off the triangle's normal (water adds a light travelling
    ripple that fades with distance). The hit is shaded from the frame where it is visible on screen and
    its depth agrees (exact lighting and effects), else from its material (stage 0 texture at a
    distance-based mip × vertex colour for prelit surfaces, sun N·L for dynamically lit ones). Misses take
    the sky from the screen (the projected direction, or the nearest sky pixel above it), else the frame's
    fog colour.
  - Blend: water mixes towards the reflection by Schlick Fresnel (F0 0.02), between 15% and 85% of the
    strength, capped at 80% so the water keeps its colour. Environment-mapped surfaces add the reflection
    (30–60% by Fresnel), like the pass they replace.
  - `OPENW3D_RT_REFLECT_DEBUG=1`: blue = sky from the screen, cyan = fog colour, green = hit visible on
    screen, orange = material-shaded hit, red = nothing (pixel unchanged); non-reflective pixels are dimmed.
  - The pass only runs when the frame has a reflective instance. Islands at 1280×720: ~0.28 ms for all RT
    work with only reflections on.
- **Indirect lighting** (Phase 6, first step; `OPENW3D_RT_GI=1` or a strength 0..2, the Video option
  "Ray traced indirect lighting", `--rt-gi on|off`): replaces the fixed-function ambient term of
  dynamically lit surfaces (characters, vehicles, doors) with light gathered from the scene.
  - Found from the draws: lighting on, stage 0 texture × diffuse (MODULATE) or diffuse only, and no
    significant emissive (self-lit screens saturate, so their ambient share is unknown). The instance's
    material gets the FFP diffuse and ambient term (global ambient + lights' ambient, × material ambient;
    vertex-colour material sources are flagged). BLASes also keep vertex normals now.
  - Survey (`OPENW3D_RT_LOG=7/8` at the time): dynamic draws use global ambient ≈ (0.45, 0.45, 0.53) ×
    material ambient 1, no light ambient; prelit draws have lighting off and are texture × vertex colour.
  - `rt_gi.comp`: `OPENW3D_RT_GI_SAMPLES` (default 4; 1 with a temporal upscaler, `Rt_Gi_Samples`) cosine rays around the interpolated vertex normal,
    up to `OPENW3D_RT_GI_RANGE` (30 m). Hit radiance: the frame's colour where the hit is visible on screen;
    else texture × vertex colour for prelit hits (their baked light); else texture × (ambient + sun N·L) for
    dynamic hits. Misses return the engine's global ambient (the sky stand-in), so in the open nothing
    changes except bounce light from the ground and walls, and enclosed places get darker. Output,
    demodulated by the texture so it can be filtered: diffuse × L − ambient term, plus the texture colour.
  - `rt_denoise.comp` in GI mode (specialization constant), then `rt_gi_apply.comp`:
    colour + texture × term × strength. `OPENW3D_RT_GI_DEBUG=1` shows the term (grey = no change).
  - Dynamic instances whose bounds (+0.25 m) contain the camera are flagged (`RT_MATERIAL_CONTAINS_EYE`) and
    never count as the surface a pixel shows, in this pass and in `rt_lighting.comp`: in first person the
    player's own body and held weapon sit there, and the first-person weapon's pixels can line up with them.
    (Until 2026-12-10 the margin was 1 m: in cutscene close-ups the camera came that near an actor, whose
    body and head then lost indirect light and shadows and flipped bright while the camera moved.)
  - Cost at 1280×720 (RTX 5080): about 0.4–0.45 ms per frame for all RT work with only indirect light on.
  - Known approximations: the FFP clamps lit colour before the texture, so where sun + ambient already
    saturate, the real ambient share is smaller than the term; AO also darkens these pixels.
  - Floor (2026-12-15): the result keeps at least 60% of the ambient term. Interiors pair dark textures
    with bright baked light, so the bounce (texture x baked light) is a small part of the old ambient:
    Captain Duncan in the M01 shed went almost black while the walls around him stayed lit.
- **Glossy materials** (Phase 6, part of the reflections option; `OPENW3D_RT_GLOSSY=0` turns it off):
  - The W3D files have no material roughness, so the surface class comes from the texture's file name
    (`RhiDevice::SetTextureName`, called from `TextureClass::Apply_New_Surface`). Rough words win first
    (rust, dirt, concrete, wood, grass, rock, decal, damage, brick, …); then glass (glass, window),
    metal (metal, metl, steel, chrome, plate), polished (tile, floor, flor, marble).
  - Opaque, non-alpha-tested draws with such a texture become `RT_REFLECT_GLOSSY` instances; the class goes
    into the material's `surface` field.
  - `rt_reflect.comp` jitters the mirror ray by a per-class roughness (metal 0.08, polished 0.03, glass 0,
    seeded per pixel and frame, so a temporal upscaler averages it) and blends by Schlick Fresnel:
    F0 metal 0.35 / glass 0.06 / polished 0.04, capped at 0.45 / 0.6 / 0.3, fading with distance.
    Metal tints the reflection by its own colour.
  - Result: faint reflections of walls and terminals on the tiled floors of the Field and City base
    interiors (2.5–6% of the pixels change in the spawn views). Cost: ~0.2–0.27 ms for all RT work with
    reflections on at 720p.
- **Level relighting** (Phase 6; Video option "Ray traced level lighting", `--rt-relight on|off`,
  registry `RayTracedRelight`, default on since 2026-12-26 ("RT indirect light by default"); `OPENW3D_RT_RELIGHT=0..1` sets the strength):
  - Receivers: prelit draws (lighting off, vertex colour) whose stage 0 is texture × diffuse or diffuse
    alone (`RT_MATERIAL_RELIGHT`). Their vertex colour is the baked light, in the units the engine lights
    dynamic objects with.
  - `rt_relight.comp` recomputes that light per pixel: the sun (`SetSunColor`, the scene sun's diffuse,
    from `Combat`) with one ray to the sun disc; one of the cell's level lights picked in proportion to
    what it sends, one shadow ray, weighted by 1 / its probability (stops 0.3 m short of the lamp); and
    `OPENW3D_RT_RELIGHT_SAMPLES` (4; 1 with a temporal upscaler, `Rt_Relight_Samples`) cosine bounce rays (hit = screen colour where visible, else
    texture × vertex colour or texture × (ambient + sun); miss = the global ambient). The GI denoiser
    filters it.
  - `rt_relight_apply.comp` scales the pixel by luminance(new × exposure) / luminance(baked), limited to
    0..4. Luminance only, so the bake's tints (green interiors) stay. The exposure is the screen's
    log-average baked / new light, summed with atomics (every 4th pixel) into a per-frame-slot buffer in GPU memory
    (set 1, binding 4; atomics on system memory cost 5 to 8 ms), copied and read back when the slot comes round and smoothed: the level keeps its overall
    brightness, and the ray traced light redistributes it (contact shadows under terminals, light pools
    under lamps, sun shadows from every caster).
  - **Exposure after a camera cut** (`vk_rt_exposure.h`, tests in `tests/ww3d2/RtRelightExposureTests.cpp`): the smoothing eases 15% a frame towards the measured target, and the sums come back `FRAME_COUNT` frames late. After a cut (more than 10 m or 60 degrees in one frame, the same `Camera_Cut` rule as the temporal upscaler's history reset; the first camera after a level start counts as one) the old place's exposure was used for about 20 frames. Render captures show each view after the first after about 5 frames, so they were lit with the previous view's exposure: on Islands the Nod refinery view got 0.82 instead of its 0.515, lit and shadowed grass both reached the ratio limit and the sun shadow on the grass was gone. Each frame slot now records the cut count when its sums were measured (`StatsCut`), and the first sums from after a newer cut set the exposure at once; later sums ease as before. Moving play has no cuts, so nothing changes there. The dark GDI wall in the 2026-12-24 `islands_shadow_wall` capture was the same effect the other way round (exposure still too low); the release held on that view for 9 frames looks like the fixed build.
  - With relighting on, `rt_lighting.comp` leaves relit pixels alone (the shadows are part of the new light).
  - The cell's lights are gone through once per pixel (`cell_lights`): the pick, and the unshadowed light with the smooth and the bumped normal.
  - **Generated material maps** (`OPENW3D_RT_RELIGHT_BUMP`, default 8, 0 off): the texture's luminance as
    a height map. Central differences at the pixel's mip level, tangents from the triangle's UVs, give a
    bumped normal; the factor (unshadowed direct light with the bumped normal over the smooth one, ambient
    included) is applied per pixel after the denoiser. Panel seams and floor markings get relief; above
    ~15 distant floors turn grainy.
  - Debug views (`OPENW3D_RT_RELIGHT_DEBUG`): 1 new light, 2 ratio, 3 baked light, 4 detail factor.
  - Relighting off, bump maps on: one in-place pass instead (see "Surface detail without relighting" below).
  - Cost: below the noise of the RT timer at 720p (RT total 0.4–1.9 ms per view either way). Regressions
    with it off are unchanged; the validation layer reports nothing new with it on.
  - Not done: converting Lightscape light data (the level's W3D lights are used as they are) and real
    roughness / albedo maps (the bake cannot be separated from the textures without new art).
- **Not done:** DLSS Ray Reconstruction. It wants albedo, normals and specular inputs that the
  fixed-function pipeline does not produce. The spatial filter plus the upscaler's accumulation is used
  instead.

## Rendering enhancements (2026-12-09)

Four Vulkan-only options, all off by default. Each has a checkbox on the Enhancements tab of the
configuration screen (see below), a registry value, and a command-line switch (`on|off`). They are read
when the device is created, so a change applies after a restart.

| Option | Registry | Command line | Environment |
|---|---|---|---|
| Bump maps | `BumpMaps` | `--bump-maps` | `OPENW3D_BUMP` (strength 0..4) |
| Smooth silhouettes | `SmoothSilhouettes` | `--smooth-silhouettes` | `OPENW3D_PN` (0/1) |
| Soft, lit particles | `SoftParticles` | `--soft-particles` | `OPENW3D_SOFT_PARTICLES`, `OPENW3D_PARTICLE_LIGHT=0`, `OPENW3D_PARTICLE_GLOW` (RT, 0..3), `OPENW3D_SOFT_FADE` (m) |
| Volumetric fog | `VolumetricFog` | `--volumetric-fog` | `OPENW3D_VOLUMETRIC`, `_STRENGTH` (2), `_SCALE` (2), `_DENSITY`, `_STEPS`, `_NEAR_RAMP` (40), `_HAZE_SHARE` (0.6), `_LAMP_HALO` (0.3), `_HALO_RADIUS` (8), `_SHAFT_BOOST` (20), `_SHAFT_RANGE` (60), `_SHAFT_COVER` (0.75), `_SHAFT_LIT` (0.75), `_SHAFT_CLEAR` (10), `_SHAFT_G` (0.2), `_SHAFT_GAIN` (3), `_SHAFT_ENCLOSURE` (3), `_TEMPORAL` (1), `_HISTORY_ALPHA` (0.04), `_HISTORY_CLIP` (2); `OPENW3D_RT_LIGHTS_DUMP=1` logs the level lights and the medium |
| Volumetric smoke | `VolumetricSmoke` (on) | `--volumetric-smoke` | `OPENW3D_SMOKE`, `_DENSITY` (3.5), `_STEPS` (32), see below |
| Grass | `Grass` (on) | `--grass` | `OPENW3D_GRASS`, `_DENSITY` (30 tufts per m²), `_DISTANCE` (110 m), `_HEIGHT` (1), `_LOG` |

- **Bump maps (generated normal maps):**
  - `Texture::Get_Normal_Map` builds a normal map from a texture the first time a lit, opaque draw
    uses it. It treats luminance as height on the first mip level at most 1024 wide and takes Sobel
    gradients. Gradients below 0.02–0.08 per texel fade out: compression noise, and the low-contrast
    mottling of paint, dirt and camouflage, which is colour, not shape. Seams, rivets and edges keep
    their relief. The slope scales with the width of the level used, so every resolution gets the same
    relief. (Until 2026-12-09 it scaled with the full width while measuring on the ≤1024 level, which
    doubled the relief of 2048 HD textures; with a coarse second scale mixed in, vehicles looked lumpy.
    Disk cache version 3.)
    Box-filtered mips follow; the result is stored as B8G8R8A8.
  - Skipped: glass (texture-name class), flat colours, textures under 16 texels, and render targets.
  - **Lit draws** (`ffp.frag`, binding 3): tangents come from screen derivatives (cotangent frame), so no
    tangent data is needed. The draw's lights are evaluated per pixel with the smooth and the bumped
    normal, and the colour is scaled by their ratio (0.5..1.6).
  - **Prelit level geometry:** handled by the relighting pass in a "detail only" mode. With relighting
    off, it casts no rays: the surface-detail factor comes from the sun and the cell's level lights,
    with texture-luminance bumps (`OPENW3D_RT_RELIGHT_BUMP`, 8 × strength). Bump maps on therefore
    turns on ray tracing.
  - **Result:** relief on panel seams, floor emblems, weapon scratches. In interiors 5–18% of pixels change.
- **Smooth silhouettes (PN triangles):**
  - **Which draws:** indexed triangle lists of dynamically lit meshes (`SetDrawLighting` DYNAMIC) with an
    XYZ + normal vertex format. These are soldiers, weapons and the parts of vehicles and defences.
  - **Hardware:** needs `tessellationShader`, which is optional (docs/specs/visual-geometry.md, decision 4; `vk_tessellation.h`). Device creation requests it only when the GPU has it and `OPENW3D_NO_TESSELLATION=1` does not turn it off (that variable simulates a GPU without it). Without it `TessellationOn` is false: the PN shader modules are not made, `Build_Ffp_Pipeline` refuses `FFP_PN` keys (also stale ones from a pipeline manifest), `SmoothSilhouettes` stays off, and the game draws today's look. An INI or `OPENW3D_PN` asking for it at start is switched off with a log line; turning it on in the options reports it like other failed enhancements ("Could not turn on: Smooth silhouettes. It stays off.", `failed_enhancement`).
  - **Tessellation:** `ffp_pn.tesc` sets per-edge levels from each edge's on-screen length (one segment
    per ~10 pixels, at most 8). Each level depends only on the edge's two end points, so neighbouring
    patches agree.
  - **Shape:** `ffp_pn.tese` evaluates the cubic patch in view space. All other outputs interpolate
    linearly; the lighting stays per vertex.
  - **Limited bow:** an edge's middle moves at most 2 cm. Without the limit the bow grows with the edge
    length: the metres-long barrel edges of a high-detail Mammoth model swelled into egg shapes (2026-12-16).
  - **Crack-free edges:** control points use a *welded* normal: the average of all normals at the same
    position in the vertex buffer (`Device::Get_Welded_Normals`, an open-addressing table, cached per
    buffer and version; skins are re-welded once per frame). Each normal is weighted by smoothness: 1
    when the members agree within 20°, 0 beyond 50°. Both sides of an edge share positions, welded
    normals and weights, so the curved edges meet without cracks. Hard corners keep straight edges, so
    boxy turrets and weapons keep their shape while arms, legs, boots and helmets round off.
  - **Notes:** the generated triangles keep D3D's winding with `cw` in the evaluation shader (with `ccw`
    the meshes were culled inside out). The ray-traced geometry stays the original mesh: the difference
    is centimetres and within the primary-hit tolerances.
- **Soft, lit particles:**
  - **Soft edges:** applies to blended world-pass draws that are depth tested, write no depth and have
    no depth bias (so decals are excluded). At the first such draw of a frame, the world depth is copied
    (`ParticleDepth`); rendering pauses for the copy. `ffp.frag` turns that depth into view distance with
    the projection (d = p22 + p32 / z) and fades over `OPENW3D_SOFT_FADE` metres (0.75): alpha for
    alpha-blended draws, colour for additive ones.
  - **Lighting** (alpha-blended, unlit, normal-less draws: smoke, dust): the `ffp_particle.vert` variant
    scales the colour by the light at the vertex, relative to an unshadowed sunlit spot, clamped
    0.25..1.5. The sun has a fixed share of that spot's light (`PARTICLE_SUN_SHARE` 0.7, smaller for a
    dim sun) and loses it where one ray query towards it hits; the rest (sky) always stays. The level's
    lights from the light grid add their luma relative to a reference of `max(sun luma, 0.45) / 0.7`
    (`Particle_Rt_Base`, `Particle_Rt_Reference_Luma` in `vk_particle_light.h`). The global ambient is no
    sky estimate: W3D keeps `D3DRS_AMBIENT` white, so as sky it made the sun's ray change little (shadowed
    smoke 0.66 instead of 0.3 on C&C_Field). The ray tests against this frame slot's TLAS from `FRAME_COUNT` frames ago; it is
    rebuilt only after the world pass, so particles after `Rt_End_World` are not lit. The descriptors
    are set 1 of `ParticlePipelineLayout`, written in `Rt_Begin_Frame`. Additive effects (fire, muzzle
    flashes) are emissive and stay as they are.
  - **Testing:** `OPENW3D_CAPTURE_EFFECTS=<explosion name>` (with `OPENW3D_CAPTURE_EFFECTS_FRAMES`, default
    45) sets off two explosions in front of the spawn views before time freezes
    (`OPENW3D_CAPTURE_EFFECTS_AT="x y"`: one on the ground there instead, with the player moved 10 m
    south of it, since particles are simulated where the camera is; use with `--capture-views`); the manifest lists all
    explosion names. `Explosion_Barrel_Toxic` at 30 frames leaves a green cloud. The particles are random
    per run, so comparisons are visual. With soft particles the hard line where the cloud cuts into the
    floor and wall is gone. `OPENW3D_PARTICLE_LOG=1` logs blended-draw counts by state.
- **Cost of the passes**: `OPENW3D_RT_PROFILE=1` logs the GPU time of each ray traced pass every 60 frames
  (`vk_profile.cpp`, "RT profile" in `_vulkan.log`); `=2` also the steps of the larger ones (rays, filter). To compare two builds,
  use captures (`OPENW3D_CAPTURE_SEQUENCE`, or views with a long preroll): the n-th line is then the same scene in both.
  Everything on, 3440x1440 with DLSS at 67 %, RTX 5080 (lowest of two alternating runs, 2026-12-24, before and after the shared surface, tiles and geometry keys above): M01 intro 14.8 -> 1.9 ms,
  C&C_Field 2.9 -> 1.8 ms, C&C_Under 3.1 -> 2.1 ms.
- **Fog quality** (`VolumetricFogQuality` 1 low, 2 medium (default), 3 high; `OPENW3D_VOLUMETRIC_QUALITY`): shadow rays are
  nearly all of the cost, so the march's samples share them (`OPENW3D_VOLUMETRIC_RAYS`): 2, 3 or 6 stretches with one ray to
  the sun and one to a lamp each, from a sample picked in proportion to what it scatters (table in `vk_volumetric_quality.h`).
  High had 12 (one per sample) until 2026-12-25; 6 halve its march with the same picture (BENCHMARK.md, "Volumetric fog
  per quality level"). With `OPENW3D_RT_PROFILE=2` the profile splits `fog march` (half resolution) from `fog` (upsample, copy).
- **Volumetric fog** (`rt_volumetric.comp`, `vk_volumetric.cpp`; after reflections, at render resolution):
  - **March:** up to 16 jittered steps (spaced quadratically) to the surface, or the march distance for
    sky. Each step: one sun shadow ray (light shafts), and one light from the grid picked in proportion
    to its contribution with a shadow ray (lamp halos). Henyey-Greenstein phase (sun g 0.4, lights 0.2),
    mild height fall-off. The march stops when transmittance is below 0.03.
  - **Medium:** from the level's linear fog (`D3DRS_FOGSTART/END/COLOR` seen in the world pass):
    0.3 × scale (default 2) / fog end per metre, so the FFP fog still does most of the fading. Without
    fog, a faint 0.003/m haze.
  - **In-scatter:** ambient = the level's fog colour (what its FFP fog fades to; for levels without fog
    the pixel's own colour, so the haze only adds light), plus (sun + lamp) × strength (default 2) ×
    tint (halfway between white and the fog colour). Without the ambient term the first version only
    darkened night levels.
  - **Resolve:** the half-resolution march is blended into a reprojected history before the upsample
    (lamp halos and temporal accumulation, 2026-12-26, below).
  - **Composite:** scene × transmittance + in-scatter.
  - **Result:** aerial perspective on Islands with forward-scattered light toward the sun, a night mist
    on Field. Indoors, little changes (short distances).

## More enhancements (2026-12-09, second set)

All off (or at the original value) by default, so the D3D9 baselines stay pixel-exact and the Vulkan
ones within tolerance. Exception since 2026-12-25: HDR is on by default for new installs (an existing
INI keeps its `HDR` value); it is internal RGBA16F rendering plus tone mapping, not HDR display
output, so the menu calls it "Internal HDR, bloom". RT water is on by default too since 2026-12-26
(VU-09, "RT water by default"); it does nothing without ray queries. Weapon lights too since 2026-12-26 (VU-13,
"Stronger lights for heavy explosions"); they need ray queries.

| Option | Registry | Command line | Environment |
|---|---|---|---|
| Weapon lights (default on, RT only) | `DynamicLights` | `--dynamic-lights` | `OPENW3D_DYNAMIC_LIGHTS`, `_STRENGTH`, `OPENW3D_FLASH_SCALE` |
| Glowing surfaces | `EmissiveLights` | `--emissive-lights` | `OPENW3D_EMISSIVE_LIGHTS`, `OPENW3D_EMISSIVE_STRENGTH` |
| RT water (default on, RT only) | `Water` | `--water` | `OPENW3D_WATER`, `_WAVES` (1), `_CLARITY` (4 m) |
| Internal HDR, bloom (default on) | `HDR` | `--hdr` | `OPENW3D_HDR`, `OPENW3D_BLOOM` (0.5), `_THRESHOLD` (1), `_GLOW_THRESHOLD` (0.3), `_GLOW_GAIN` (6), `OPENW3D_HDR_SHOULDER` (0.9), `_EXPOSURE` |
| Lit decals | `LitDecals` | `--lit-decals` | (both renderers) |
| Field of view | `FieldOfView` (0) | `--fov DEG` | (both renderers) |
| HUD scale | `HudScale` (0 = automatic) | `--hud-scale PCT\|auto` | (both renderers) |
| Frame limit | `MaxFps` (0) | `--max-fps FPS` | (both renderers) |

- **Configuration screen:** the Video tab no longer fit at 720p (the checkboxes added earlier were below
  the screen). It is back to its original layout; a fourth tab, **Enhancements**
  (`DlgConfigEnhancementsTabClass`, `IDD_CONFIG_ENHANCEMENTS`), holds the upscaler, render scale, FOV /
  HUD / max-FPS choices and 15 checkboxes in three columns (ray tracing, lighting, materials and
  effects). FOV, HUD scale and the frame limit apply at once; the rest after a restart. Menu shots:
  `--capture-menu-shot` with `OPENW3D_OPTIONS_TAB=<index>` opens the configuration screen on that tab.
- **Weapon lights** (`Combat/transientlights.cpp`, `rt_dynlight.comp`, `vk_dynlight.cpp`):
  - The game reports muzzle flashes (`WeaponClass::Do_Firing_Effects`, when the weapon has a flash
    model) and explosions (`ExplosionManager::Create_Explosion_At`). `TransientLights` keeps up to 48
    (`RT_MAX_DYNAMIC_LIGHTS`),
    with game-time lifetimes: muzzle flashes warm orange, 7 m, 0.07 s; explosions radius
    clamp(3 × damage radius, 8, 30) m up to 10 m damage radius, larger and brighter beyond (up to 45 m,
    2.5x, 4 m above the ground; "Stronger lights for heavy explosions"), 0.35 s + 0.04 s per metre. Full
    strength for the first 20% of the life, then a quadratic fade.
  - **Explosion colour from the effect:** the explosion's model is searched for glowing (additive or
    screen) particle emitters; each adds its mean colour key times the mean colour of the texture cells
    its frame keys run through (`effectcolors.inc`, made by `hdtex/build_fx_colors.py`: brightness-weighted
    per cell, for 1-16 cells per side), weighted by brightness. The light takes that hue (15% warm white
    mixed in) at the default flash's brightness; cached per model. Examples: toxic barrel green, tank
    explosion warm white, ion strike cyan, grenade orange. Explosions with no glowing emitter keep the
    name rule (Tiberium / toxic green, ion cannon blue, else warm orange). `OPENW3D_FLASH_LOG=1` writes
    the colours to `_flashlights.log`.
  - **Beams** (`TransientLights::Add_Beam`, from `BeamEffectManagerClass::Create_Beam_Effect`): up to five
    lights every ~7 m along the beam (7 m, 1.4x the beam colour) and one at the hit (10 m, 3x), for the
    beam's lifetime (0.1-1.5 s). The Obelisk lights the ground red where it strikes.
  - **Storm lightning** (`LightningClass::Update`, `TransientLights::Add_Frame`): while a bolt flashes, a
    bluish light 250 m out where it comes from, reaching 600 m, following the sky's own flash phases
    (fainter for farther bolts). Its shadow rays give the level shadows from the bolt's side. Frame
    lights go first in the list, so a full list drops weapon lights before them.
  - They reach the renderer through `RhiDevice::SetDynamicLights` and are appended to the RT light
    buffer after the level's lights ("extra" lights: first index in the header, count in
    `previous_eye.w`; not in the light grid).
  - The pass (after reflections, before fog) reconstructs the primary surface (texture albedo, vertex
    normal; depth normal and colour as fallback), adds linear-fall-off N·L light with a shadow ray that
    stops short of the light. Particles (`ffp_particle.vert`) and the fog add the extra lights
    unshadowed.
- **Glowing surfaces** (emissive lights): candidates while recording draws: lit draws with emissive
  vertex colour or material emissive > 0.2, and unlit opaque draws of textures named like lamps or
  screens (`glow`, `neon`, `lamp`, `light`, `screen`, `monitor`, ...; not `lightning`, `highlight`,
  `dmg`, `off`, ...). The colour is the average of the texture's brightest quarter (a ~32 px mip). A
  light at the draw's bounds centre, radius 2.5–8 m by size. Per frame the 24 strongest within reach of
  the camera (luma × r² / d²) are kept, merged within 0.5 m, and added to the extra lights.
- **RT water** (`rt_water.comp`, `vk_water.cpp`; before reflections): water surfaces (texture class)
  get six dispersion waves (fading with distance), a reflection ray, a refraction ray (1/1.33) with
  Beer-Lambert absorption over `CLARITY` metres, foam where the bottom is within 0.6 m, and a shadowed
  sun glint. The reflection pass then skips water (`params.y = -1`).
- **Waterfalls** (part of `Water`; `vk_water.cpp` `Fall_*`, `ffp.frag` `Fall_Sheet`/`Fall_Mist`/`Fall_Foam`): blended, scrolling
  draws with a `wtrfall`/`waterfall` texture, and the steep parts (by vertex normal) of `creek` ones. The sorting renderer
  hands them over in changing pieces, so the triangles are collected by place and measured (flow axis, width, where the lines
  down the sheet meet the pool or ground). The sheet is streaks and clots at several sizes and speeds plus the game's picture
  drawn out along the fall; mist and pool foam are drawn after its last piece. `OPENW3D_FALLS=0` off, `OPENW3D_FALL_LOG=1`.
- **HDR and bloom** (`vk_hdr.cpp`, `hdr_bloom_down/up.comp`, `hdr_tonemap.comp`): the scene colour
  target becomes RGBA16F (the pipelines are keyed by colour format), so lighting passes can exceed 1.
  After `Rt_End_World`, before the upscaler: bloom (Karis-weighted 13-tap downsample over 6 levels,
  tent upsample) above the threshold, then a tone curve that is the identity below the shoulder and
  rolls off exponentially above it, so unlit content looks as before.
- **Lit decals** (`DecalMeshClass::Set_Lit_Decals`): decals were drawn with an emissive-1 material, so
  scorch marks and bullet holes were full-bright in dark rooms. Each decal vertex now carries the
  parent mesh's baked lighting at that point (barycentric blend of the DIG array of pass 0, else
  DCG), and the decal material takes its emissive colour from the vertex colour. Meshes without vertex
  lighting (lightmapped or dynamically lit) keep white, i.e. the original look.
- **Field of view** (`CCameraClass::Apply_Field_Of_View`): the original view is 4:3 stretched to the
  screen. With a FOV set (horizontal degrees at 4:3, 50–130), the vertical extent stays the 4:3 one
  and the horizontal one follows the screen's aspect (Hor+); zoom profiles scale along.
- **HUD scale** (`Render2DClass::Set_UI_Scale`, `Begin/End_UI_Scale`): the HUD lays itself out in
  pixels from `Get_Screen_Resolution`. While the HUD (and the radar's renderer setup) runs, that
  function returns the resolution divided by the scale, so the HUD draws larger; menus keep real
  pixels, so mouse hit-testing is unchanged. `auto` = screen height / 720 in quarter steps.
- **Frame pacing** (`TimeManager::Update_Frame_Time`): frame time came from the millisecond clock, so at
  high refresh rates it alternated between neighbouring values (6/7 ms at 144 Hz, ~8% judder). It now
  comes from `steady_clock`; the fraction of a millisecond carries over so the integer tick totals still
  follow real time. Fixed steps (captures), pause and single-step keep their exact values. The frame
  limiter sleeps, then yields until the deadline. Measured (vsync off, `--capture-play`): at a 45 fps
  cap the frame time is 22.2 ms with 0.02 ms deviation.
- **Validation:** with every option on and TAAU, no validation errors (one existing warning about
  unused fragment outputs). With DLSS, `VUID-vkCmdClearColorImage-image-00002` is reported for images
  the DLSS runtime creates itself; it appears with all new options off too.

## Third set (2026-12-09)

| Option | Registry | Command line | Environment |
|---|---|---|---|
| Motion blur | `MotionBlur` (0) | `--motion-blur` | `OPENW3D_MOTION_BLUR` (strength 0..2), `OPENW3D_MOTION_BLUR_CAMERA` (camera share 0..1, default 0), `OPENW3D_MOTION_BLUR_DEBUG` |
| Depth of field | `DepthOfField` (0) | `--depth-of-field` | `OPENW3D_DOF` (strength 0..2), `OPENW3D_DOF_CONTEXT` (`play`/`scoped`/`cinematic` forces the mode, `always` = far blur in play too), `OPENW3D_DOF_DEBUG` |
| Pipeline cache on disk | always on | | `OPENW3D_PIPELINE_CACHE=0` disables |
| Pipeline prebuild at level load | always on | | `OPENW3D_PIPELINE_PREBUILD=0` disables (manifest still recorded); `OPENW3D_PIPELINE_PREBUILD_WAIT=0`: a draw compiles a pipeline itself even if a worker is compiling it |
| Session pipeline manifest (test) | | | `OPENW3D_PIPELINE_MANIFEST_OUT=<file>` writes the pipelines this session built (`rrtest.py default-manifest`) |
| Own pipeline manifest (test) | on | | `OPENW3D_PIPELINE_MANIFEST_OWN=0` neither reads nor writes the player's manifest (first-session runs without touching it) |
| Shipped pipeline manifest file (test) | game folder | | `OPENW3D_PIPELINE_MANIFEST_SHIPPED=<file>` reads another file instead of `vk_pipeline_manifest_default.txt` |
| Draw distance | `DrawDistance` (100) | `--draw-distance PCT` | `OPENW3D_DRAW_DISTANCE` (scale 1..3) |
| Max detail LOD | `MaxLodDetail` (0) | `--max-lod` | `OPENW3D_MAX_LOD` |
| NVIDIA Reflex | `Reflex` (0) | `--reflex off\|on\|boost` | `OPENW3D_REFLEX` (0/1/2) |
| Raw mouse input | `RawMouse` (0) | `--raw-mouse` | `OPENW3D_RAW_MOUSE` |
| Headphone 3D audio | `HeadphoneAudio` (0) | `--headphone-audio` | `OPENW3D_HRTF` |
| Room reverb | `Reverb` (0) | `--reverb` | `OPENW3D_REVERB`, `OPENW3D_REVERB_DEBUG` |
| Explosion debris | `Debris` (1, was 0 before VU-15) | `--debris` | `OPENW3D_DEBRIS` (2 = from every explosion) |
| Generated materials | (test only) | | `OPENW3D_RT_MATERIALS=1` |
| Texture loader threads | 1 (original) | | `OPENW3D_TEXTURE_THREADS=n` (0 = auto, 2..4) |
| Normal-map cache | always on | | `OPENW3D_NORMAL_CACHE=0` disables |

- **Pipeline cache** (`vk_draw.cpp`): graphics pipelines are built the first time each state
  combination is drawn. The driver's pipeline cache is now saved to
  `%LOCALAPPDATA%\OpenW3D\vk_pipeline_cache.bin` and loaded at start; the header (vendor, device,
  cache UUID) is checked so a GPU or driver change starts empty. The game can exit without destroying
  the device, so the cache is saved ~180 frames after the last new pipeline (and at shutdown), via a
  temporary file and an atomic rename. Measured: 18 pipelines took 12.9 ms the first run, 0.9 ms the
  second.
- **Motion blur and depth of field** (`vk_post.cpp`, `post_focus.comp`, `post_dof.comp`,
  `post_mblur.comp`, `post_common.glsl`): both off by default, read every frame (the options apply at
  once). They run on the finished world image at the output resolution: after the HDR resolve and the
  upscaler (whose history stays unblurred), before the HUD, which stays sharp.
  - Distance from depth uses the world projection (`_33 / _34`, `_43`): the game's projection is
    right-handed (`_34 = -1`). Pixels closer than 1.5 m (first-person weapon, own model) are never
    blurred or smeared, since they move with the camera.
  - Depth of field: only through a scope (sniper, also a scripted one) and in in-engine cutscenes (camera on a host
    model); in plain play nothing blurs, so far targets stay readable. The game sets the view mode every frame
    (`Rhi_Set_View_Mode`, `rhi_view_mode.h`, from `CCameraClass::Draw_Sniper` / `Is_In_Cinematic` in
    `CombatManager::Render`); `vk_post.h` has the shapes and their tests. Autofocus on the screen centre (nine taps,
    weighted to the centre, eased with a 0.25 s time constant, reset on camera cuts and whenever depth of field was
    off, so entering the scope focuses at once). Scope: a tight band, blur in front from 0.75 × focus (full at 0.35 ×)
    and behind from 1.1 × focus + 1 m (full 0.5 × focus + 5 m further), radius up to 1.4% of the screen height.
    Cutscene: in front from 0.6 × (full 0.25 ×), behind from 1.25 × + 1 m (full 1 × + 10 m further), 1.1%. A 24-tap
    disk where a sample counts only if its own blur reaches the pixel, a sample behind the pixel only as far as the
    pixel's own blur; with near blur a sharp pixel gathers too, so a blurred object in front spreads over its outline.
    `OPENW3D_DOF_CONTEXT=always` keeps the earlier play look (far field only, from 1.2 × focus + 1 m, full 1.5 ×
    focus + 10 m further, 0.8%).
  - Motion blur, per object: a 1/60 s shutter (half a frame of motion at 30 fps and below, up to 3 frames at high
    frame rates, so the blur does not vanish at 144 fps), capped at 5% of the screen. A pixel whose motion vector (TAAU, DLSS,
    FSR) differs from the camera-only motion (from depth and the previous camera) by more than 2 render pixels belongs
    to a moving object and blurs by its full screen motion (a vehicle the camera follows stays sharp); the still world
    blurs by `OPENW3D_MOTION_BLUR_CAMERA` (0..1, default 0) of the camera motion, so turning does not smear the view.
    Reconstruction after McGuire et al. 2012: the longest velocity in the neighbourhood whose blur reaches the pixel
    (8 directions × 3 distances), then 15 jittered taps along it weighted by depth order, cone and cylinder, so a
    moving object also smears over the background beside it. Without a temporal upscaler there are no object vectors:
    only the camera share blurs. Camera cuts (> 10 m or 60° in a frame) are not blurred.
  - Cost (td-97cb27, RTX 5060 Ti, 3440x1440 output, TAAU at 67 %, capture-play bench on C&C_Field): motion blur plus
    depth of field forced on (`OPENW3D_DOF_CONTEXT=scoped`) 8.38 ms against 6.95 ms with both off, +1.4 ms; the earlier
    camera blur and far-only depth of field cost 0.12 + 0.16 ms. Most of it is the motion blur's neighbourhood search
    (24 velocity taps per pixel). Depth of field costs nothing in play, since it runs only through a scope and in cutscenes.
  - Test hook: `OPENW3D_POST_FAKE_TURN=<degrees>` pretends the camera turned that far since the last
    frame (motion blur in still captures).

- **Draw distance** (`PhysicsSceneClass::Set_Draw_Distance_Scale`, `Set_Max_LOD_Detail`): the far clip
  was a fixed 300 m (`CCAMERA_FARZ`); the weather fog distances scale along so the fog still hides the
  clip. Pop-in came mostly from the LOD polygon budget (`Optimize_LODs`), which scales by the square of
  the distance scale; "Max detail LOD" lifts it entirely. Not changed: the precomputed vis data, baked
  for 300 m, so objects only ever visible from further away can still be culled on levels with vis.
- **NVIDIA Reflex** (`vk_reflex.cpp`, Streamline `sl.reflex` + `sl.pcl`, no frame generation):
  Streamline is loaded when DLSS or Reflex is wanted. The game loop calls `Rhi_Reflex_Simulation_Start`
  (Reflex sleeps here, before input is read) and `_End`; Present adds the submit / present markers.
  Turning it on needs a restart; on / boost / off switch live after that. `sl.reflex.dll` and
  `sl.pcl.dll` are copied into the game folder like the DLSS ones.
- **Mouse**: aim was already frame-rate independent (counts / frame time × frame time). Two real losses
  were fixed for everyone: the DirectInput buffer held 20 events, so a 1000 Hz mouse overflowed it
  (now 1024, overflow logged), and movement read on a zero-length frame was dropped (now carried to the
  next frame). Raw input (`WM_INPUT`, foreground only) is optional; it replaces the DirectInput mouse
  and needs a restart. Passive (capture) mode never uses it.
- **Headphone 3D audio and reverb** (OpenAL backend, `WWAudio/openal`): HRTF through `ALC_SOFT_HRTF`;
  reverb through EFX (EAX reverb, one effect slot, presets for outdoor / small room / large room /
  tunnel, 0.5 s cross-fades), sent from 3D sounds only (not UI, music or dialogue). The environment
  comes from `Update_Audio_Environment` in `Combat/combat.cpp` (4 Hz, camera position): an upward
  40 m ray (no hit: outdoor), then eight 30 m horizontal rays, with two agreeing samples before a
  change.
- **Generated materials** (`hdtex/build_materials.py`, `HDTextures::Find_Material`): roughness,
  metalness and cavity per texture (1333 textures) from name categories and image statistics, written
  to `Data/HD/materials`. With `OPENW3D_RT_MATERIALS=1` the RT reflection class and strength come from
  these values instead of the name guess. It is conservative (most floors become too rough to
  reflect), so it has no menu option yet; the per-pixel maps are not sampled yet.
- **Faster loading**: textures can decode on 2–4 threads (`TextureLoader`; the lock only covers the
  queues, device work stays on the main thread). Opt-in: with 4 threads, explosion test captures were
  no longer reproducible run to run (cause not found; the regression captures stay exact), and the
  gain could not be measured on a loaded CPU. Generated normal maps are cached on disk
  (`%LOCALAPPDATA%\OpenW3D\nrm`, keyed by a hash of the source pixels and settings) and
  computed on up to 4 threads; captures with the cache off, cold and warm are pixel-identical.
- **Explosion debris** (`Combat/debrismgr.cpp`): when a vehicle is destroyed, 4–8 metal pieces from
  the game's own vehicle-explosion models are thrown as client-side rigid bodies (never network
  objects, not saved), live 6–10 s and sink away; at most 32 at a time. The chunks skip the LOD budget (otherwise
  particle effects lost detail), and the hook runs after the explosion is fully built. With debris
  off nothing runs, so the game is unchanged.
  **Debris by default (2026-12-26, VU-15):** on for new installs (`DEFAULT_DEBRIS` 1 in `useroptions.cpp`; a saved
  `Debris` 0 stays off, `--visual-defaults` takes the code default). Heavy explosions that kill no vehicle throw
  chunks too: none below a damage radius of 4 m (bullets, grenades, light rockets keep the view clean), 4 from 4 m, one
  more every 1.5 m, 8 from 10 m on (`Debris_Count`, `Combat/debris_rules.h`, tests in `tests/Combat/DebrisRulesTests.cpp`).
  These pieces are drawn 2.5 times larger (`DEBRIS_HEAVY_CHUNK_SCALE`; each piece is scaled once, the copy is cached
  and cloned per chunk, so chunks share one model) and launched 1.5 to 2 times as fast (`Debris_Heavy_Launch`), so
  they leave the fireball, rise above it and land outside it. A first try with 2 to 4 pieces at the modelled size and
  speed did not read in a still: at 30 m they were 10-20 pixel specks inside the fireball (review, 2026-12-26).
  Vehicle deaths are unchanged (4 + random 0-4, big tanks 2 more, at most 8). The live cap stays 32
  (`DEBRIS_MAX_LIVE`); at the cap the oldest chunk sinks away first. The chunk models come from the vehicle-explosion
  containers in always.dat; an explosion that loaded none of them loads the missing container once (a short hitch the
  first time in a session, as with `OPENW3D_DEBRIS=2`, which keeps its plain 4-8 pieces at the old size and speed).
  In the `effects` capture the pieces show in full frames, above and beside the fireball. Still client-side
  only, rand() stream guarded, never networked or saved. Captures `~/renegade-captures/td-7445aa/`.
  **Rock pieces from other explosions (2026-12-27):** heavy explosions that kill no vehicle threw the vehicle pieces too,
  so every rocket, shell or C4 blast flung tank panels around (user report). Each kind of explosion now has its own
  piece set (`Debris_Pieces`, `Combat/debris_rules.h`): vehicle deaths keep the vehicle pieces (and the dying vehicle's
  own small meshes); other explosions throw the three rocks of always.dat's level 0 blockage (`AG_L0_BLOCKAGE1.LEV_0_ROCK01`
  to `03`, 0.5-1.2 m and chunky, 24 triangles each) drawn 1.5 times larger (`DEBRIS_GROUND_CHUNK_SCALE`), which read as
  rock or concrete on any surface. The tank shell explosions' own pieces (`AG_TSHELL_EX*.TSHELL_DEBRIS*`) were looked at
  and left out: flat flakes 2-7 cm thick that vanish edge on. Counts, launch speeds and the live cap are unchanged, so
  the cost is the same (the rock container loads once per session on the first heavy blast, as the vehicle containers
  did before). `DEBRIS_HEAVY_CHUNK_SCALE` (2.5) is gone. New capture hook `OPENW3D_CAPTURE_VEHICLE_KILL="frame"`: lethal
  damage to the `OPENW3D_CAPTURE_VEHICLE` test vehicle, for the vehicle-death case. Captures
  `~/renegade-captures/td-31ec1f/` (effects set before/after, vehicle kill after).
  **Surface-matched pieces (2026-12-27):** the rock pieces of explosions that kill no vehicle now look like the ground
  the blast tore up. `Ground_At` (`debrismgr.cpp`) casts the blast's ground-dust ray (0.6 m up to 2.5 m down, terrain
  only), and if that finds nothing, four 1.5 m rays sideways and takes the nearest wall (a rocket against a building).
  `Debris_Ground` (`debris_rules.h`) maps the surface: dirt, grass, sand, mud, Tiberium field and foliage throw brown
  earth clods, concrete and metal (buildings) grey concrete slabs, rock, snow, ice, the default surface and nothing found
  keep the rock look. Same three rock meshes, retextured with always.dat's `lv8_dirt2` / `lv8_conc` (the rocks' own
  `lv8_rock` family, so their mapping fits); no dirt or concrete chunk mesh in always.dat reads better (the `DSP_*RUBBLE*`
  heaps are 1-3 m piles with rebar). `MeshModelClass::Replace_Texture` is compiled out, so `Retexture` sets the material
  description of the cached scaled copy, which is never drawn itself: a model with no renderer state needs nothing else.
  One cached copy per ground (three per piece, made on first use), counts, launch and live cap unchanged; the extra cost
  is up to five ray casts per heavy blast. Vehicle deaths are unchanged. `OPENW3D_DEBRIS_SURFACE=0` throws the plain
  rocks everywhere (comparisons). Captures `~/renegade-captures/td-a94769/` (effects set: concrete at the road, earth with
  the blasts moved to 57 -36).
- **Ragdolls**: studied, not built. A full ragdoll needs a physics library (e.g. Jolt) and bone
  control through `HTreeClass::Capture_Bone`; estimated weeks of work and high risk.

## In-game resolution, no movies CD (2026-12-09)

- **Resolution on the Video tab.** The read-only "Current Resolution" text is now a dropdown with every
  size the display reports (640x480 up to the desktop size, plus the current one). The choice is
  applied when the configuration screen closes, by `DlgConfigVideoTabClass::Apply_Pending_Resolution`
  at the top of the main loop (never inside dialog code), and saved to the `RenderDevice` settings.
  A selection is only applied if the player changed it on the tab.
  - The list (largest first, about 18 rows visible): the display's reported modes of standard shapes
    from 1280x720 up, plus common modern sizes (16:9 up to
    3840x2160, 16:10 up to 3840x2400, 21:9 2560x1080 to 5120x2160, 32:9 3840x1080 and 5120x1440),
    labelled with their aspect ratio and "native" for the monitor's size. Windowed: no larger than the
    monitor the game is on. Vulkan fullscreen: modern sizes above the monitor too (rendered larger and
    scaled down, i.e. supersampling). D3D9 fullscreen switches the real display mode, so only reported
    modes.
  - Display mode (Video tab, applied with the resolution when the screen closes; `DX8Wrapper::Set_Display_Mode`):
    Windowed (framed window, client area = resolution, centred), Borderless window (frameless, covers the
    monitor, desktop mode unchanged, back buffer scaled; D3D9 presents it as a window) and Fullscreen
    (D3D9 exclusive; Vulkan switches the monitor with `ChangeDisplaySettingsEx(CDS_FULLSCREEN)`, gives the
    desktop mode back and minimises on alt-tab, restores it at exit). Stored as `[RenderDevice]
    Windowed` + `Borderless` (default 1, so `Windowed=0` alone means borderless). The resolution list
    follows the selected mode: windowed up to the monitor, Vulkan borderless any size, D3D9 borderless
    only the monitor's shape, fullscreen only the display's own modes. Test hook:
    `OPENW3D_TEST_RESOLUTION=WxH:f|w|b[@level|@options]`.
  - "Lock mouse to window in menus" (`[Options] LockMouse`, default 1): off lets the cursor leave the
    window while a menu is open (the menu cursor follows the OS cursor; DirectInput switches to
    non-exclusive, raw input drops its clip). Gameplay always keeps the mouse captured.
  - Settings file: without `--ini` the game uses `openw3d.conf`, then `openw3d.ini`, next to the exe,
    so no start script is needed.
  - Vulkan present keeps the aspect ratio: a resolution of another shape than the monitor is
    letterboxed / pillarboxed with black instead of stretched.
  - `DX8Wrapper::Set_Device_Resolution` now resizes the window's client area in windowed mode. Fullscreen
    (borderless with Vulkan) keeps covering the monitor and scales the back buffer.
  - `Commando/resolutionchange.cpp`: `Screen_Resolution_Changed()` refreshes what caches the screen size
    at init (UI fonts and scale in `StyleMgrClass`, HUD weapon/info/target/powerup/objective boxes,
    sniper scope, radar, message and text windows, objectives viewer, radio commands, text display,
    MP HUD, score lists, game data text, bandwidth/diagnostic graphs, cursor). Gameplay state (messages,
    blips, objectives) is kept. `Screen_Resolution_Reopen_Menus()` re-creates the open menu chain (main
    menu, EVA encyclopedia or C&C reference, then Options, then Tech options), since dialogs are laid out
    in pixels; other open menus keep the old layout until they are closed. The console command
    `resolution +/-` uses the same refresh.
  - D3D9: `Reset_Device` now unbinds the render target and all texture stages first. The stage cache
    holds a reference, so a bound default-pool texture (text in a level) made `Reset` fail and the
    game then crashed on a null surface. The D3D9 backend logs the D3DPOOL_DEFAULT objects still alive
    if `Reset` ever fails again.
  - Test hook: `OPENW3D_TEST_RESOLUTION=WxH` (in the menu), `WxH@level` (once the level is loaded) or
    `WxH@options` (while the options screen of `OPENW3D_OPTIONS_TAB` is open).
- **No movies CD.** The campaign names its cutscenes `Data\Movies\R_Lxx.bik`, but the file factory
  already searches `Data\`, so it looked for `Data\Data\Movies\...`, never found the installed movies
  and asked for the "movies" CD between missions. `MovieGameModeClass::Find_Movie_File` tries the name
  as given, without `Data\` and in `Movies\`; a movie that is not installed (`R_L00.bik`, the
  tutorial's, is not part of the installed set) is skipped. The CD check (`cdverify.*`) is removed, also
  from the Movies menu, whose local-file check was inverted. Test hook: `OPENW3D_PLAY_MOVIE=<name>`
  plays that movie at startup, then goes to the main menu.

## Wide screens, language and options (2026-12-24)

- Menus are laid out in a centred 4:3 area (`StyleMgrClass::Get_Menu_Rect`): controls, texts, art and mouse
  share it. The backdrop's sides are the same art, mirrored at the edge and darker
  (`MenuBackDropClass::Render_Sides`).
- HUD: `Render2DClass::Get_HUD_Rect` is the whole screen up to 16:9 and its middle 16:9 on wider ones. Reticle,
  scope and damage arcs keep their shape. `HudScale` 0 (default) follows the screen height, 100% up to 720 rows.
- `FieldOfView` 0 (Auto) keeps the original vertical angle on every screen wider than 4:3 and shows more at the sides; 1
  ("Original") is the 4:3 picture stretched to the screen, as the 2002 game did. `OPENW3D_WIDE_FOV=0` forces that for the
  regression pictures.
- Movies keep their shape; mission movies with black bars in the file fill up to 16:9.
- Language (`Commando/language.cpp`): `--language` / `OPENW3D_LANGUAGE`, `[Options] Language=en|de|fr`, the language
  named in strings.tdb, the installed one, English. Only languages with at least 95% of the shown texts are offered;
  a missing or unusable translation shows the English text (`TDBObjClass::Has_Usable_Translation`). Texts OpenW3D
  added are translated in `wwtranslatedb/localtext.cpp`.
- Options marked `*` need a restart (since 2026-12-26 only Reflex, raw mouse and DLSS without Streamline; the graphics options apply live, see "Live graphics options: the options screen"); leaving the options says so if one was changed (`Commando/optionnotes.cpp`).
  A new resolution or display mode returns to the old one after 15 seconds without an answer.
- `VolumetricFogQuality` 1-3 reaches the device with `Rhi_Set_Volumetric_Fog_Quality`.
- Test hook: `OPENW3D_CAPTURE_TOUR` (`Commando/menutour.cpp`) opens menus, clicks, changes resolution, HUD scale
  and language, and takes a picture after each step.

## Volumetric smoke (2026-12-09)

Smoke and dust drawn as a lit, ray-marched medium instead of flat sprites (Vulkan with ray tracing;
D3D9 keeps the sprites). Option "Volumetric smoke" on the Enhancements tab (`[Options] VolumetricSmoke`,
default on, applies after a restart), `--volumetric-smoke on|off`, `OPENW3D_SMOKE=0|1`.

- **Which particles.** `ParticleBufferClass::Render_Particles` decides once per buffer from its emitter's
  name (`Is_Smoke_Emitter_Name`: smoke, smk, damage, gas, puff, trail, dust, steam, smolder, ...;
  not rock, wood, glass, foliage, debris, mud, fire, ...), because chunks and leaves share the blend
  modes. `PointGroupClass::Submit_Volume_Particles` then takes alpha-blended (SRC_ALPHA / 1-SRC_ALPHA)
  and "screen" (ONE / 1-SRC_COLOR, colour = opacity) tri / quad points of the world camera, when
  `RhiDevice::WantsVolumeParticles(view)` says the backend renders them (smoke on, RT scene on, world
  pass, the view is the world camera's: the first-person weapon scene keeps sprites). Each particle
  goes to `RhiDevice::AddVolumeParticles` as a world-space sphere (radius 1.2 x size for triangles,
  0.55 x for quads), colour and opacity; its sprite is not drawn. The screen blend is, per channel,
  opacity c over white: such smoke becomes near-white (1 - (max(c) - c)) with opacity 0.55 x max(c) (the
  texels average about half), flagged `Glow` so the march keeps it at least as bright as unlit white
  (it only ever brightened the scene; lit like dark smoke, Volcano's steam vents went grey). Additive effects (fire, sparks,
  muzzle flashes) stay sprites.
- **Rendering** (`vk_smoke.cpp`, `rt_smoke.comp`; in `Rt_End_World` before the volumetric fog, at render
  resolution, at most 1024 particles a frame in a per-slot host buffer read by device address):
  - Prepass, one thread per particle: sun visibility (3 shadow rays around its centre), the other
    particles' optical depth towards the sun and above it (plume self-shadowing, softened), sky
    (global ambient), the level's lights from the light grid and dynamic lights. Light is relative to
    an unshadowed sunlit spot and its brightness only, as for the lit particles, so the authored colours
    stay; dynamic lights (blasts) add their colour.
  - March, per pixel: the view ray is tested against all particles (64-particle chunks in shared
    memory), the nearest 16 are kept, their union (cut at the scene depth) is marched in 32 jittered
    steps. Coverage = sum of opacity x (1-r^2)^2; extinction = sum of the particles' peak extinction
    (a ray through the centre as opaque as the sprite, x `OPENW3D_SMOKE_DENSITY`, 3.5) x a shape eroded
    by a rising world-space value-noise field (3 octaves, drifting with game time like the fire, so it stands still in a pause and the same frame of two capture runs matches, `vk_smoke_time.h`; `_NOISE_SCALE` 1.1/m, `_COVERAGE` 1.5,
    `_EROSION` 1.0, `_CONTRAST` 0.9). Light per sample: the particles' prepass light, sun side of
    the puffs brighter, sky from above, a second density sample 1.5 m towards the sun for
    self-shadowed detail (softened for light-coloured smoke, a cheap multiple-scattering term),
    forward scattering (`_SUN_G` 0.35). Dark smoke colours are lifted a little
    (colour^0.6 x `_ALBEDO` 0.85) so the shading shows. Composite: scene x transmittance + in-scatter.
  - `OPENW3D_SMOKE_STEPS` (32), `OPENW3D_SMOKE_DEBUG` = 1 sun light, 2 sky + lamps, 3 noise, `OPENW3D_SMOKE_TILE_CULL=0` no culling per workgroup (see "Volumetric smoke: particles culled per workgroup"), `OPENW3D_SMOKE_HALF_COVERAGE` (0.35; 0 = only fire halves the march, see "Volumetric smoke: half-resolution march when smoke covers the view").
    `OPENW3D_RT_LOG` logs the particle count, mean opacity, radius and colour every 30 frames.
  - Cost at 1280x720 with a wreck plume in view: about 0.1 ms GPU.
- **Test hook.** `OPENW3D_CAPTURE_EMITTER=<emitter>` (with `OPENW3D_CAPTURE_EFFECTS`) also places that
  emitter (e.g. `e_dsp_smokebig`, the burning wreck smoke of M01) where the effects go, started.
  `OPENW3D_CAPTURE_EMITTER_COUNT=<n>` (up to 64) places n of them 4 m apart in a row along x, and
  `OPENW3D_SMOKE_MAX_PARTICLES=<n>` caps the smoke particles per frame below 1024: measuring the pass
  against the particle count.

- **HD effects atlas** (both renderers, through the HD texture pack). All particle effects share
  `e_master01` (512x512). `hdtex/build_fx.py` writes a 2048x2048 `Data/HD/e_master01.dds`: Lanczos +
  unsharp upscale of every cell (no GAN noise on flares, sparks, arcs), and for the fire animation
  (4x4 frames 8-15), the explosion fireballs (8x8 frames 10, 11, 14, 15) and the smoke puffs (6, 7, 17,
  18) new fine structure: band-passed, domain-warped noise modulating brightness and breaking up the
  thin edges (flames stretched upward and scrolling across the animation frames), each cell's mean
  colour and opacity kept. Cell usage by blend mode came from the emitter definitions.

- **Electric arcs** (atlas cells 24-29, `e_electric*`, `e_v-arc*`): skeleton of each original bolt (Zhang-Suen
  thinning of its bright path), redrawn at 4x as a crisp jagged core with two glow layers in the
  original's core and halo colours, the cell's total light kept.
- **All other effect textures** (`build_fx.py` `FX_METHODS`, 71 textures found by `fx_inventory.py`: emitter
  textures and meshes drawn only additive or screen-blended, plus beams and lens flares): flares and
  star-shaped muzzle flashes rebuilt as starbursts; fireballs and flashes upscaled with fine flame
  structure in the mid-tones only (white core and soft halo kept, channel means kept); muzzle smoke by
  detail transfer; electric line textures redrawn; beams, glows, lens flares and running lights by a
  clean upscale. All BC3 with full mips. `build_pack.py` skips these so the GAN upscale doesn't overwrite them.
- **Energy effects stay sprites**: a particle buffer whose mean colour saturation is above 0.6 (the ion
  cannon's cyan glow, Tiberium mists) is not volumetric smoke: it is emissive, lit smoke turned it dark.

## Fire and explosions (2026-12-17)

The additive fireballs and flames of all warm-coloured emitters are volumes instead of flat pictures, explosions throw
sparks, chunks and a low ring of dust, and the air above fire shimmers. Follows HDR (and needs the ray traced scene of
the other passes); `OPENW3D_FIRE=0` turns all of it off, `OPENW3D_FIRE_SHIMMER` (1) scales the shimmer.

- **Which particles** (`ww3d2/fireparticles.cpp`): by emitter name (`Fire_Emitter_Kind`: Tiberium, ion cannon, lasers,
  electricity, sparks, water are never fire) and by the picture: cells of `e_master01`, 8x8 frames 9 to 11 and 13 to 15
  (fireballs), 4x4 frames 8 to 15 (flames). Only the world camera's; the first-person weapon's flash stays a sprite. Each particle group's noise seed (the fireball pattern) is handed out in the order the groups first draw fire (`fire_group_seed.h`), not from the group's address, and the capture harness restarts it when the level is up, so two runs show the same fireballs. The
  emitter keeps its timing, place and size; the particle's colour (white, yellow, brown, black) is its heat. Flame
  throwers are a "jet" (blue at the nozzle), muzzle flashes and exhausts fireballs without soot (`Clean`).
- **Rendering** (`fire.glsl` in `rt_smoke.comp`, specialization constant `FIRE`): marched together with the smoke, so each
  hides the other. Fireball: billowing noise that grows with the ball, hot creases between sooty billows, soot lit by the
  scene. Flames: rising noise in world space shared by one emitter's particles. A fresh ball has a yellow-white core that
  shrinks as it cools; soot comes first outside and on top. `fire_color` exceeds 1 only there, keeping red, green and blue in
  step: too much red alone is bleached to pink by the tone mapping. Close to the eye fire is thin and loses the white core, so
  an explosion in the face is not brighter than the sprites were. With `FIRE` the noise comes from a 32^3 table (`FireNoise`).
- **Cost:** when the fire covers more than 30 % of the picture (`OPENW3D_FIRE_HALF` = 0 never, 1 always), or smoke much
  of the view (see "Volumetric smoke: half-resolution march when smoke covers the view"), one ray in four is marched into
  `RtFogHalf` and spread by depth. `OPENW3D_RT_LOG` logs "smoke and fire" times.
- **Smoke** next to it is lit by the fire; explosion smoke drawn with the screen blend is no longer held at full white;
  with `FIRE` lamps light smoke no brighter than lit particles (a white blot near lamps at night).
- **Blasts** (`Combat/blasteffects.cpp` -> `RhiDevice::AddBlast`, `vk_fire.cpp`): up to 1024 sparks and chunks simulated
  on the GPU (`rt_sparks.comp`, one short ray each, they bounce), drawn by `spark.vert` / `.frag`, which also mark the
  fire in the reactive mask. The dust is a low cloud of
  flat puffs under one noise field (kind 4 in `fire.glsl`), in the colour of the ground's surface type and lit like it.
- **Test hook:** `OPENW3D_CAPTURE_BLASTS="first period name,@model,..."` with `OPENW3D_CAPTURE_SEQUENCE`,
  `OPENW3D_CAPTURE_EFFECTS_AT` and `--capture-views` (the first view is the camera): one explosion (or placed emitter)
  after the other. With `--capture-play` instead of the sequence the blasts go on for the whole timed run (the list starts
  over, steps are 1/30 s of wall time, so the same number of blasts at any frame rate), see BENCHMARK.md.

## Lightning, beams, ion cannon (2026-12-09)

- **Storm lightning** (`backgroundmgr.cpp`, both renderers): the bolt's random walk (a point per 2 m)
  gets three levels of midpoint displacement across it (fixed per bolt), and the main bolt is drawn a
  second time under itself, 5x wider, dimmer and bluish, along the coarse path (a wide line along the
  fine zig-zag fans out into spikes; no glow on the thin branches, where it shows as ribbons). HD
  `lightningbolt.dds` (`build_fx.py`): a white-hot core and a soft bluish falloff, 256x32. The
  previous pack's 256x4 upscale was never visible: the loader reshapes textures beyond 8:1 aspect (and
  an uncompressed HD DDS breaks the lightning too), so HD textures used to hide the sky lightning.
  Test hook: `OPENW3D_CAPTURE_LIGHTNING=<heading degrees>` holds a bolt that way and one opposite at
  their brightest.
- **Capture test hooks for menus and audio:** `OPENW3D_CAPTURE_SAVE=<file in Data/save>` loads a savegame as the
  Load Game menu does; `OPENW3D_CAPTURE_OPEN_MENU="frame enc|obj|map|veh|bld|chr"` opens an in-game menu (`veh`/`bld`/`chr`: that EVA Data Link tab, all entries revealed; `OPENW3D_CAPTURE_EVA_ENTRY=n` shows entry n);
  `OPENW3D_CAPTURE_MENU_KEY="frame vk"` posts WM_KEYDOWN/UP to the window; `OPENW3D_CAPTURE_KILL="frame [warhead]"` kills the player (death camera, default warhead `Death`). `OPENW3D_CAPTURE_VEHICLE_KILL="frame"` destroys the `OPENW3D_CAPTURE_VEHICLE` test vehicle (vehicle debris). Sequence lines in capture.txt
  also report dialogs, the sound page, used 2D/3D handles and the OpenAL sources (`WWAudioClass::Debug_Describe`).
- **Menu diagnostics:** `_menu.log` next to the game (at most 4000 lines per run): menus opened and closed,
  Escape key messages (with the auto-repeat flag), mouse button changes while a menu is open, focus changes.
- **Layers, panels, glowing surfaces** (2026-12-16): `SurfaceLayerDraw` recognises a painted second pass by its vertex
  range (each pass has its own indices), so cliffs and ground with blended layers are relit like their neighbours. A small
  mesh with a self-lit panel keeps its painted light as a whole (`RtInstanceRecord::Object`). Emissive surfaces are
  tested with four jittered rays over their area (`surface_visible` in `rt_dynlight.comp`, half axes packed in
  `RtLight::spot`, `spot_cos` -3). The Hourglass power plant's light edge is only slightly softer with it: open.
- **Second round of play testing** (2026-12-16): volumetric fog marches at half resolution (`RtFogHalf`, depth-aware
  upsample), 12 steps, its rays ignore alpha-tested foliage (the M01 intro between pines cost 30 ms a frame).
  Ground detail (`Texture::Detail`, `OPENW3D_GROUND_DETAIL`, part of "Bump maps"): soil and rock repeat their own
  picture finer, concrete, brick and metal get procedural grain, and the world is filtered 16x anisotropic. Grass pixels
  find their ground with a ray straight down (`RT_PRIMARY`). The held weapon takes the hue of the light around it
  (`rt_gi.comp`). The ion cannon strike lights the area (`Add_Strike_Light`), its cyan clouds are drawn twice. Control
  panels aren't relit (`SelfLit`); Small huts have no reverb.
  NaN pixels are dropped in the denoiser, bloom and tone mapping. `hdtex/extra.py` makes the HD textures that
  `build_pack.py` skips by rule (odd sizes, names that sound like effects).
- **Rocks and cliffs** (2026-12-17, `vk_rocks.cpp`, `vk_rockmap.cpp`, `rock.glsl`, `ffp.frag` compiled with `ROCK`; part of "Bump
  maps", `OPENW3D_ROCKS=0` off, `OPENW3D_ROCK_DEPTH` scales it): pictures that show rock by their name (`Rock_Kind`) keep colour and large
  shapes, their smeared parts are sampled coarser, and the same picture plus a computed relief (2048 x 2048, R bedded, G massive, 11 m) is
  laid on in world space from the two best sides, with parallax within 30 m. Smooth normals welded over all rock meshes choose the
  sides (the level meshes come without any). The relief's normal goes out in `ObjectMotion` (rgb, a = 2 + sunlit; `motion.comp` treats
  a > 1.5 as static) for `rt_relight.comp` and `rt_dynlight.comp`. Where soil is blended over rock, the edge follows the relief.
  Rays see the flat triangles and the old picture.
- **First-person shadow** (2026-12-16): the player's hidden body is drawn once more with `RhiTraceMode::SHADOW_ONLY`
  (traced, not rasterised; instance mask 4), the weapon in hand is `VIEW_MODEL` (mask 8) and casts nothing. Rays from
  the eye use `RT_SEEN`, shadow and reflection rays `RT_CASTS` (`rt_common.glsl`).
- **Headlights by day:** `TransientLights::Get_Headlight_Need` (sun + ambient: full below 0.95, none above 1.2) scales
  the beams; the glow keeps 22 % (`VehicleDazzleClass::Set_Lamp_Brightness`).
- **Fixes after play testing** (2026-12-16): textures named water are never tessellated (Smooth silhouettes pulled the
  sea's open edge off the beach); pictures of rock and soil get 0.3 of the bump strength, sand and snow none
  (`Texture::BumpScale`); relighting rolls off below white; with it on, violet baked light on concrete is neutralised
  (`motion_misc.z`); glossy and environment reflections are weaker, blurred on metal and fade with distance;
  `BuildingGameObj::Add_Missing_Terminal_Screen` adds the Nod Refinery terminal's screen that ten shipped maps lack
  (not saved, not networked). Blended things in front (reactive mask, binding 7) and glowing textures are not relit;
  level layers over opaque ground (`OpaqueShapes`) don't count as transparent. The indirect bounce takes at most 35 %
  of a surface's light. Soft particles fade particles only: sorted meshes keep their lighting class
  (`SortingRendererClass::Set_Insert_Lighting`), halo textures are exempt. `hdtex/repair.py` finds and redoes HD textures the upscaler damaged.
  `OPENW3D_SECOND_INSTANCE=1` lets a test run start beside an open game.
- **Grass** (2026-12-16, `vk_grass.cpp`, `grass.vert/.frag`): blades on the prelit level geometry whose texture is in
  `GRASS_TYPES` (by file name; a new grass texture needs a line there). Tufts are planted once per draw, the first time
  it is drawn, thinned by the painted layer weights (vertex alpha), steepness and the texture's greenness, and not under
  floors or slabs (other level geometry up to 0.9 m above). `RhiDevice::OpaqueWorldDone` draws them between the opaque
  meshes and the transparent ones: one instance per tuft of 8 blades, three levels of detail, fewer and wider tufts with
  distance, wind in the vertex shader with motion vectors for the upscalers. Blades are not in the ray tracing scene
  and cast no shadows: their pixels store their height above the ground (`GrassHeight`), and the ray traced passes light
  them like the ground point below (`rt_grass_to_ground`). `RhiDevice::LevelChanged` (level unload) forgets everything. Purely visual: no effect on collision, visibility checks or the network.
- **Trees** (2026-12-17, with the `Grass` option; `OPENW3D_TREES=0` off, `OPENW3D_TREES_LOG`; `vk_trees.cpp`, `tree.vert/.frag`):
  alpha-tested leaf cards, found by texture name (`TREE_TYPES`), are drawn by `Tree_Draw_All` from a fuller mesh made once per draw
  (bent cards, turned and smaller copies inside the old outline; on tall bushes only above a soldier's head). The tree's sway is a shear matrix shared
  by leaves, trunk (`TreeSway`) and the ray traced scene; branch and leaf movement is in the vertex shader only. Leaf pixels store
  minus the sun's share of their light in `GrassHeight` (`rt_leaf`); `rt_lighting.comp` takes it away where the sun is blocked. Visual only.
- **Traces** (2026-12-24, with the `Bump maps` option; `OPENW3D_TRACES=0` off; `Combat/traces.cpp`, `vk_traces.cpp`,
  `vk_tracetextures.cpp`, `trace.vert/.frag`): tyre and tank tracks on soft ground (sand, dirt, mud, grass, snow; faint on flat "rock"
  gravel and "ice"; on hard ground only rubber when a wheel slides), footprints of soldiers on soft ground, scorch marks of explosions
  (with embers for 16 s), bullet holes by material (stone, metal, wood, soil; glass, tiberium, doors and lifts keep the old decals).
  `RhiDevice::AddTrace` takes a piece between two cross-sections (a track's last piece grows with the wheel); after the opaque world
  and the grass, `trace.vert` draws a thin box per mark and `trace.frag` finds the surface in it from the depth buffer and multiplies
  the picture (2 x source x destination) before the relighting, so marks take the light, shadow and fog of what is under them and
  cross mesh borders. Not on things that move: draws of dynamic objects that have moved (and skins) write 0.75 into the object
  motion's alpha (`vs_flags.w`). Pictures made at start (4 x 4 tiles of 256: normal, colour factor, cover). Rings of 1024 track
  pieces, 256 footprints, 96 scorch marks and craters, 384 holes: the oldest fades and makes room. Grass is pressed flat under tracks
  (`grass.vert` binding 2: 512 x 512 texels of 0.5 m repeating every 256 m; rises again over two minutes). Test hook
  `OPENW3D_TRACE_TEST` (see `traces.cpp`). Visual only: nothing saved or sent.
- **Impact craters** (2026-12-28, `ImpactCraters`, `--impact-craters`, `OPENW3D_IMPACT_CRATERS`, on by default; rides on Traces, so
  only with `Bump maps`; `rhi_crater.h`, `traces.cpp` `Traces::Scorch`, `trace.frag` kind 16): a blast with a decal radius of at
  least 2 m on ground that faces up and can be dug (sand, dirt, mud, grass, the maps' gravel "rock", snow, tiberium field; not
  concrete, metal or wood) (tank shells, rockets, barrels; grenades have 0) leaves a round `RhiTraceKind::CRATER` under its
  scorch marks, 1.15 x the radius in half size (at most 4.5 m), 300 s life, in the scorch ring. No atlas picture: `trace.frag`
  shades the ground as if it had the profile of `Crater_Height` (bowl 0.15, rim 0.055 half sizes, uneven outline and thrown-out
  lumps from noise), with the relief light drawn out 2.2 x, the rim's shadow in the bowl (six steps toward the light) and churned
  earth (dark in the bowl, mottled clods and a light crest on the rim). It stays on the ground it was made on: `Crater_Facing_Fade`
  (surface within about 10 degrees of the mark's plane full, past about 26 nothing; other marks take 0.25 to 0.6) and
  `Crater_Plane_Fade` (full up to the rim's height + 4 cm above the mark's plane, gone 12 cm higher), so a ramp or building base
  next to the blast keeps its look (the first version left a dark half-disc on the Field refinery's sloped base). The game reads the switch at each blast; craters already made stay. Captures:
  `~/renegade-captures/td-d2285d/` (`OPENW3D_TRACE_TEST` booms on Field and Islands, the effects view after the smoke at frame 777).
- **Tiberium** (2026-12-16, with the `Grass` option; `vk_grass.cpp` `Tib_*`, `tiberium.vert/.frag`, `tibmist.vert/.frag`,
  `crystal.glsl`, `cracks.glsl`, `ffp.frag` `Cracked_Soil` / `Crystal_Mesh`): ground whose texture is `l03_tibgrnd` becomes dry,
  cracked soil made of the picture around the field (`Tib_Find_Soils`: the layer under its blended rim or the level ground beside its
  open edges; fallback neutral brown), a little darker, with crystal rosettes of up to 1 m (`Tib_Rebuild`: a jittered 1.9 m grid,
  none under roads and floors, thinner towards the edge), pools of light round their feet, the cracks there wide, deep and lit from inside, thin mist and sparkles.
  All pieces of ground seen are kept; a new one rebuilds the clusters and `TibMap` (256 x 256 cells, wrapping: each cell's cluster
  and how much the ground there belongs to the field), which the ground shader reads, so light and crystals always agree. The nearest
  64 clusters are emissive lights. `ShardDistance` shrinks above 160000 triangles. The level's own crystal meshes (`l03_tibcrys`,
  `tiber_02`, `tiber_03`) get the same faceted shading. `l01-tibgrnd` (the meteorite on Complex) grows crystals but stays rock; liquid
  tiberium (`l01-tib-water1`, `shp_tib-spill`) is untouched. Visual only.
- **Headlights** (2026-12-16): the shipped `dazzle.ini` has `REN_HEADLIGHT` / `REN_BRAKELIGHT` black, i.e. off;
  `dazzle.cpp` gives them colours. Vehicles with the engine on also cast one ray traced beam from between their
  HEADLIGHT bones (`VehicleGameObj::Update_Headlight_Beam`, `TransientLights::Add_Headlight`; needs the "Weapon
  lights" option), strong at night, faint by day; at most the 10 nearest. Dazzles shine along their bone's z axis.
  The lamp is moved forward out of every visible mesh box of the vehicle it is in (`headlight_place.h`,
  td-7d4b56, 2026-12-27): the GDI harvester's HEADLIGHT bones sit at the back of its cab roof, 3.8 m behind the cab
  front, so every shadow ray of its beam left through its own cab. Units are in the ray traced scene only in frames
  that draw them, so the beam came and went with the camera (lit while the harvester was behind the camera, gone once
  its cab was on screen). Diagnostics: `OPENW3D_RT_LIGHTS_DUMP=<n>` (n > 1) dumps every n frames and lists, per dynamic
  light, the ray traced instances whose bounds come within 3 m of it; `OPENW3D_RT_DYNLIGHT_SHADOWS=0` turns off the
  dynamic lights' shadow rays (a light that comes back is lost to an occluder).
- **Headlights as spot lights in every mode** (2026-12-28, `vk_headlights.h`, `vk_headlights.cpp`, `headlights.comp`; option `Headlights`, `--headlights`, `OPENW3D_HEADLIGHTS`, on by default, checkbox "Vehicle headlights" in Options > Visual upgrade, live): the beams no longer need the "Weapon lights" option or ray tracing. Off drops the SPOT dynamic lights in `SetDynamicLights` (`Headlight_Keep`); the glow sprites stay. Who lights what: with the RT dynamic light pass (Weapon lights or Glowing surfaces on) `rt_dynlight.comp` lights the surfaces with a shadow ray per beam as before (with only Glowing surfaces on, the beams are still put in its list); otherwise one compute pass after the contact shadows (with HDR, in place on SceneColor) lights them from the depth buffer: view position from the depth, normal from the depth neighbours (grass: world up), albedo = colour / the scene's light level (global ambient + half the sun, clamped 0.25..1; RT's `RtGlobalAmbient`, else the `D3DRS_AMBIENT` the last world draw left), emissive share spared, W3D linear fall-off x the cone of `rt_dynlight.comp` x N.L x a 12-tap screen-space shadow march toward the lamp (stops 0.6 m short of it, an occluder counts 1.2 m thick plus 2 % of the distance, at least 10 % of the light stays), strength 0.8. The beam in the air (the light cone) is the same pass's in every mode: the view ray's stretch inside the light's range and cone (`Headlight_Ray_Sphere`, `Headlight_Ray_Cone`), 10 dithered samples of fall-off x cone x Henyey-Greenstein (g 0.35) x 0.06 per metre, not nearer than 2 m to the eye, no shadow. The RT volumetric fog leaves the SPOT lights out (as points they lit a ball of fog round the vehicle and its thin medium hardly showed a cone); its composite after the pass dims the beam by the fog's transmittance. At most 16 beams in the pass's uniform block (the game sends the 10 nearest). Overrides: `OPENW3D_HEADLIGHT_STRENGTH`, `OPENW3D_HEADLIGHT_BEAM` (0: no beam), `OPENW3D_HEADLIGHT_SHADOWS=0`, `OPENW3D_HEADLIGHT_DEBUG=1` (the added light alone). Test hook `OPENW3D_CAPTURE_VEHICLES="<preset> x y facing; ..."` places vehicle game objects with the engine on (`rendercapture.cpp`). Captures (C&C_Field at dusk, Humvee, medium tank, buggy and mammoth tank in front of the GDI refinery, views `headlights.views`; before = `--headlights off`, after = on; non-RT `OPENW3D_RT=0` and RT): `~/renegade-captures/td-8ae321/` (`sidebyside/`, `rendiff/`, `debug/nort_added_light`). Without RT the lit ground, the refinery door and the vehicles in the beams match the RT look closely; the vehicles in front throw their shadows onto the wall. Cost (bench, 40 s at the views, 2293 x 960): without RT 5.44 -> 5.65 ms (+0.21), with RT 7.50 -> 7.90 ms (+0.41, includes the RT shadow rays of the beams, which `--headlights off` now also removes; p99 7.9 -> 10.9 ms in that run).
- **Soft particles and dazzles:** soft particles used to fade out every light glow (dazzle, lens flare, sun glare),
  because those draws look like particles. Draws with depth function ALWAYS are now left alone.
- **Dazzle halos without a disc edge** (2026-12-28): a dazzle's halo is a picture drawn additively at a fixed size on screen. `L05_halo.tga` (street, vehicle, blink and red lamps) is a bright core with rays inside a faint flat ring (about 7 of 255) that ends at 90 % of its radius; drawn as one quad that ring showed as a round disc with a visible edge around those lights, the more so where the scene around them was dark and lifted by exposure (the GDI transport helicopter's lights in M01, the M02 cave lamps). The halo is now a round fan (`dazzle_halo.h`, 8 rings of 32 points, test `ww3d2_dazzle_halo_tests`) whose vertex colours carry a window: full light out to 15 % of the radius, then a smoothstep to 0 at 95 %. The core and its rays keep their light, the ring fades out, no halo picture ends in an edge. Every dazzle type and renderer gets it; the halo's size and colour are those of `dazzle.ini`. An option bisect (HDR, volumetric fog, filmic, sharpening, ray tracing each off) left the halo's own contribution unchanged: the disc was the halo draw itself, not a later pass.
- **Cabin drivers** (2026-12-16): a model with a `V_DRIVERSEAT` mesh has see-through windows. Its occupants are shown,
  and a cosmetic soldier sits at the wheel while it drives with nobody inside (missions, cutscenes):
  `PhysicalGameObj::Update_Cabin_Driver`. The pose `S_A_HUMAN.H_A_V10A` never shipped; `drivepose.py` writes it.
- **Loading textures** without a thumbnail show plain grey instead of the "missing texture" image.
- Test hook `OPENW3D_CAPTURE_VEHICLE_ENTER=1`: the player gets into the test vehicle at frame 60.
- **32-bit indices** (2026-12-16): triangle indices (`TriIndex`), index and vertex buffer counts, draw
  parameters and the transparency sorter are 32 bit; index buffers are `D3DFMT_INDEX32`. Before, a mesh with
  more than 65535 indices or vertices overran its buffer and crashed. Tested with a 72123-vertex mesh on
  Vulkan. Bone links stay 16 bit (file format).
- **Find hook:** `OPENW3D_CAPTURE_FIND=<part of a preset name>` logs the matching game objects
  (`found <preset> at x y z`) and adds close-ups of the first four (`find<N>_a/_b`), with generated
  views or a views file. `OPENW3D_CAPTURE_FIND_MOVE="x y z"` moves the first one found there first
  (e.g. a mission character into a building it only walks into later).
- **Test vehicle hook:** `OPENW3D_CAPTURE_VEHICLE="<preset> [metres per frame] [turret degrees per frame]"` spawns a
  real vehicle game object in front of the camera (same placement as `OPENW3D_CAPTURE_MODELS`, which may be unset).
  In sequence mode it slides forward and aims its turret round with `Set_Targeting`, for checking tread scrolling
  and turret/barrel bones of replaced vehicle models. The manifest lists its tread meshes and whether they scroll. `OPENW3D_CAPTURE_VEHICLE_TEAM=<player type>` (0 Nod, 1 GDI) sets its team, so a play check can shoot at it as an enemy.
- **Audio file log:** `OPENW3D_AUDIO_LOG=1` appends each sound file to `_audio.log` the first time it
  loads, with the file or archive it came from.
- **Capture test hook** `OPENW3D_CAPTURE_MODELS=<model>[,...]`: bare models in a row in front of the
  camera (`_DIST`, `_SPACING`, `_YAW`); `OPENW3D_CAPTURE_MODELS_AT="x y deg"` moves the player there first.
  Each model stands with the lowest point of its visible meshes on the ground (helper boxes, blob shadows and
  muzzle flashes left out), its muzzle flash meshes hidden as on a game object, and the manifest gives its
  position (`model <name> at x y z`). `OPENW3D_CAPTURE_MODELS_ANIM=1` makes each model loop its own animation
  `<model>.<model>` (flags, windsocks, chains: skins in motion; manifest `model anim <name> <frames> frames`). Since 2026-12-27 `_AT` also works with a views file outside sequence mode
  (an extra first call 20 frames before the models; before, the player moved and no model came). The camera keeps
  the spawn heading, so the `deg` of `_AT` does not turn the row; the row of the `geo_vehicles` set entry is placed
  with the heading the camera has there (west).
- **Sounds after a menu** (2026-12-10): a menu pauses the level's sounds (handles freed) and resumes them;
  resume now allocates a handle only for sounds that had one when paused. Before, every inaudible
  (distance-culled) sound got one, all 16 2D and 3D OpenAL sources were taken by silent sounds, and no
  new sound played until one freed up.
- **Capture test hooks** `OPENW3D_CAPTURE_CAMPAIGN=<difficulty>` starts the campaign as the difficulty menu does
  (movies skipped; the first mission's intro cutscene runs), and `OPENW3D_CAPTURE_SEQUENCE="start count step"`
  captures seq_000.tga… with the game's own camera while game time runs.
- **Capture test hook** `OPENW3D_CAPTURE_DOLLY="dx dy dz"`: the camera moves that many metres per frame
  through the preroll and the captured frame (arriving at the view), for testing a moving camera.
- **Capture test hook** `OPENW3D_CAPTURE_OBJECT=<preset>[,<preset>…]`: game objects (e.g. `GDI_Medium_Tank`,
  `GDI_Humm-vee_destroyed`, with their own lighting) 9 m apart along x from the effects spot.
- **Weapon beams** (Obelisk of Light, laser rifles, PIC, railgun; `bullet.cpp` `BeamLineClass`): three
  passes, a 3x wide soft glow in the beam colour, the authored strands, a 0.3x white-hot core
  (straight beams only). The glow and core use a 64x8 cross-section made at run time, so they are the
  same with or without HD textures. Test hook: `OPENW3D_CAPTURE_BEAM=<ammo>` (e.g. `Ammo_Obelisk`) fires
  that ammo's beam from 20 m west and 15 m up to the effects spot.
- **Ion cannon strike** (`xg_ionc_part1`, `XG_AG_IonC_P1`): HD `19_bmflare1/2` (starbursts: resampled
  in polar coordinates, rays sharpened along the angle, thin rays added) and `19_bmflare3` (the beam
  streak: the source's profiles with a crisp core), colour by luminance from the originals. Test hook:
  `OPENW3D_CAPTURE_EMITTER_ANIM=<anim>@<frame>` holds the test emitter's model at that animation frame
  (e.g. `XG_AG_IonC_P1` with `XG_IONC_PART1.XG_IONC_PART1@250`).

## Sky and weather

`vk_weather.cpp` (backend), `Combat/skyweather.cpp` (the game's side: `RhiDevice::SetWeather` once per frame). Only looks:
nothing is saved, sent or used by the game.

- **Clouds** (Clouds option, `OPENW3D_CLOUDS=0/1`; with or without ray tracing, see "Clouds lit by the sun, own option"): of
  the engine's two scrolling "CloudLayer.tga" draws the first is left out, the second shaded by `sky_clouds.glsl`
  (`fall[0].x` = 7): twelve steps through a layer 420 m up, each with a look towards the sun, lit by the sun's colour
  (`vk_clouds.h`), with the level's cover and gloominess; the gaps get the level's clear-sky tint by day. Gloomy levels are
  drawn fully overcast, with banks, dark bellies and lighter gaps. The sun's disc (`fall[0].x` = 8) and its dazzle dim
  behind clouds (`GetSunThroughClouds`).
- **One cloud field** (`clouds.glsl`, over a 512 x 512 noise picture made at start) serves the sky, the shadows and that CPU
  test: change all three together. It drifts with the level's wind.
- **`rt_weather.comp`** runs after the lighting passes and before water and reflections, so it does not depend on which of them
  are on. Cloud shadows take away the sun's share of a pixel's light where a ray reaches the sun (`OPENW3D_CLOUD_SHADOWS`, 0.62).
- **Wet ground** (Water option, `OPENW3D_WET=0`): follows the rain's density; soaks in seconds, puddles need about half a
  minute, both dry in a minute or two. Puddles are hollows of a noise on level ground, not in grass: the ground below is
  smoothed, they mirror by viewing angle (at most 60 %) and show rings. Snow and ash wet nothing.
- **Shelter**: a 128 x 128 map of 0.75 m cells around the camera holds what rain hits, from the game's own collision rays (up
  to about 230 a frame). The ray tracing scene forgets roofs that were not drawn for a while; it is only asked further away.
- Its own pipeline layout: set 0 bindings 0-4, 6, 7 as the other passes (4: cloud noise) and 8 (storage buffer); set 1 shared.
- Tests: `OPENW3D_CAPTURE_RAIN=<density>`, `OPENW3D_CAPTURE_CLOUDS="cover gloom"`, `OPENW3D_WEATHER_LOG=1` (`_weather.log`),
  `OPENW3D_WEATHER_DEBUG=1` (red cloud shadow, green wet, blue puddle).

## Cheaper glowing-surface lights (2026-12-24)

The dynamic and emissive lights pass (`rt_dynlight.comp`, profile mark "lights") was the largest ray traced pass even
without fighting: on C&C_Field's spawn point at 3440x1440 (RTX 5060 Ti) it took 4.0 ms of a 10 ms GPU frame, 1.8 ms at
DLSS's 2293x960. Measured with the recipe in `docs/BENCHMARK.md`.

- **Where the time went:** every pixel already skips lights out of its reach, so culling lights per tile would save
  little. The cost is `surface_visible`: four jittered shadow rays per glowing surface (one per quarter, so a screen set
  back in its frame gets a soft edge), for up to 24 surfaces (`RT_MAX_EMISSIVE_LIGHTS`).
- **Change:** the two diagonal quarters (0 and 3) are traced first. When they agree, the pixel counts as fully lit or fully
  shadowed by that surface and the other two rays are skipped; only penumbra pixels trace all four. Push constant
  `params.y` selects it; `OPENW3D_RT_LIGHT_RAYS=4` always traces four (the old behaviour, for comparison).
- **Result:** "lights" 4.00 -> 2.26 ms, frame 10.0 -> 8.3 ms (native, no upscaler, other RT features off; same build with
  and without `OPENW3D_RT_LIGHT_RAYS=4`).
- **Image:** captures of C&C_Field (8 views) against four rays: about 1.4 % of the pixels change, by at most 5 of 255
  (penumbra pixels whose diagonal quarters agree but the others did not). Mean error at most 0.012, the same as between two
  runs of the same build (animated objects).
- Built and measured with the Linux cross build (`docs/LINUX_CROSS_BUILD.md`); with four rays it matches the MSVC release
  (10.0 vs 10.2 ms, "lights" 4.00 vs 4.06 ms).

## Surface detail without relighting (2026-12-25)

With relighting off but bump maps on (`OPENW3D_RT_RELIGHT_BUMP` > 0), `Rt_Relight_On()` is still true for the surface detail of prelit geometry. Before, that ran the full relight chain at strength 0: `rt_relight.comp` returned before any ray but still wrote the light image and the baked light / detail image for every pixel, and `rt_relight_apply.comp` read three images over the whole screen to multiply by the detail factor (profile marks "relight rays" 0.38 ms and "relight" 0.10 ms at 3440x1440).

- **Change:** with an HDR world image (`Rt_In_Place()`) and no debug view, a second specialization of `rt_relight.comp` (`DETAIL_ONLY`, constant id 4, pipeline `RtRelightDetailInPlace`) does it in one pass: it scales the world image in place for bumped and rock pixels only; every other pixel returns without a write and without walking the light grid. The light pick (one hash per light) is skipped. No denoiser, no apply pass, no light images written. The end of the apply (reactive share kept, highlight roll-off) moved to `rt_relight_finish.glsl`, shared by both shaders.
- **Switch:** `OPENW3D_RT_RELIGHT_DETAIL_ONLY=0` goes through the full passes as before. Without HDR (no storage world image) or with `OPENW3D_RT_RELIGHT_DEBUG` the old path runs.
- **Result:** relight passes 0.48 -> 0.39 ms native, 0.30 -> 0.20 ms with TAAU at 67 %; frame 6.30 -> 6.18 ms native (numbers in `docs/BENCHMARK.md`). The remaining 0.39 ms is the detail itself (surface, material and triangle fetches, four texture taps, the cell's lights), now mostly on bumped terrain.
- **Image:** captures of C&C_Field match the old path within run-to-run noise (single pixels by 1/255 where nothing animates).
- **Trim (td-d4f14f):** the pixels that get no detail (no bump, no rock relief, grass) now leave before their triangle is fetched; the triangle's world corners are fetched once and give both the geometric normal (`cross(M e1, M e2)` points along `M^-T cross(e1, e2)`, oriented to the viewer anyway) and the bump's tangents, so one normal matrix is inverted instead of two; the vertex colours are read only for rock. "relight rays" 0.40 -> 0.35 ms native, 0.20 -> 0.18 ms at DLSS 67 %, image unchanged (`docs/BENCHMARK.md`). Skipping the write of factors near 1 was tried and dropped: no gain, and a 1/255 shift that DLSS amplifies.

## One shadow ray per glowing surface with a temporal upscaler (2026-12-25)

After the adaptive rays the lights pass still took 1.0 ms at TAAU or DLSS 67 % on C&C_Field's spawn point, almost all of it shadow rays to glowing surfaces.

- **Idea:** with a temporal upscaler (TAAU, DLSS, FSR) `vk_dynlight.cpp` already sets the noise seed (`eye.w`) to the frame counter, so the jittered points change every frame and the upscaler averages them. One ray per glowing surface per pixel and frame is then enough.
- **Change:** `params.y` of `rt_dynlight.comp` now names the mode: 0 four rays, 1 adaptive, 2 one ray (`LightRayMode` in `vk_light_rays.h`, tested by `tests/ww3d2/LightRayModeTests.cpp`). In the one-ray mode the quarter cycles with the frame from a per-pixel start (a hash of the pixel and light, not of the frame), and the point is jittered inside it. So every pixel hits the same four quarters as the four-ray mode within four frames, and neighbours start on different quarters; this converges faster than one uniformly random point over the whole surface, which is what the issue proposed.
- **Default:** one ray while a temporal upscaler is active, adaptive otherwise (unchanged, `params.y` = 1 as before). `OPENW3D_RT_LIGHT_RAYS=1|2|4` forces one, adaptive or four for comparison. Forcing one without a temporal upscaler keeps the same points every frame (seed 0): a fixed noise pattern, for comparison only.
- **Result:** "lights" 1.00 -> 0.50 ms at TAAU 67 % (frame 3.63 -> 3.15 ms) and 0.99 -> 0.50 ms at DLSS 67 % (frame 5.08 -> 4.60 ms), see `docs/BENCHMARK.md`.
- **Image:** converged captures (`--capture-preroll 30`) against adaptive, with two adaptive captures as noise reference: at most 0.001 % of the pixels above 8/255. The static spawn views shift by 1-4/255 under TAAU (mean error 0.010 vs 0.000 noise), up to 20/255 under DLSS on the edges of the glowing panels and ceiling lights: the residual noise of the averaged single rays. With a moving camera (`OPENW3D_CAPTURE_DOLLY="0.1 0.05 0"`) the same places differ by up to 46/255 (DLSS), mean error at most 0.018, at most 0.004 % of the pixels above 8/255; no ghosting trail was visible in the heatmaps, only faint noise on lit walls near glowing surfaces. Small enough to keep it on by default; `OPENW3D_RT_LIGHT_RAYS=2` brings the old image back.
- Not measured: FSR (no FidelityFX SDK in the cross build), and fights (muzzle flashes are point lights with one ray each, not affected).

## RT scene only on frames that trace (2026-12-25)

`RtEnabled` is true as soon as volumetric smoke is on, and smoke is on by default while every other ray traced feature is off. So with the default settings the whole RT scene was built every frame (per-draw recording, BLASes of every skinned mesh with fresh buffers, material table, TLAS: profile mark "scene" 0.21 ms GPU) although the smoke pass, its only reader, returns at once on the many frames without smoke.

- **Change:** `Rt_End_World` asks `Rt_Scene_Wanted()` after `Tree_Trace`. It is true when any pass that traces every frame is on (water, emissive or dynamic lights, soft/lit particles, volumetric fog, debug view, shadows/AO, reflections, GI, relight or surface detail), when this frame has smoke or fire particles (`RtSmokeParticles`, filled during the world pass; the dust of recent blasts is now added there too, `Fire_Add_Dust` moved out of `Rt_Smoke_Pass`), or while fire sparks are alive. Otherwise the frame drops the pending builds of skinned meshes and their BLAS entries, skips the instance list, `Rt_Write_Materials` and the TLAS build, leaves `RtTlasValid` false (so no pass runs), and calls `Fire_Sparks_Pass` only for its bookkeeping (it returns before any work). `RtPersistent` is pruned with the eviction every 64 frames instead.
- **Kept on idle frames:** `Rt_Record_Draw` still records every draw (persistent prelit instances, BLAS `LastFrame`), `Tree_Trace` keeps the trees' shadow bookkeeping, and BLASes of new static geometry are still built once. So the first frame with smoke has no backlog: it does what every frame did before.
- **Stale TLAS:** every reader of the TLAS descriptor is a pass in step 5 of `Rt_End_World`, gated by `RtTlasValid`, except lit particles (previous TLAS of the slot through `frame.TlasBuilt`), and soft particles force the scene on. The relit rocks check (`vk_rocks.cpp`) also needs relighting, which forces it on.
- **Switch:** `OPENW3D_RT_IDLE_SKIP=0` builds the scene every frame as before.
- **Result** (`docs/BENCHMARK.md`): with default settings at the C&C_Field spawn the frame is CPU-bound on the reference machine; 1.63 -> 1.54 ms at 1920x1080, 1.86 -> 1.72 ms at 3440x1440, now within 0.05 ms of volumetric smoke off. With smoke on screen unchanged. The first traced frame of a session costs about 0.8 ms once (the TLAS, instance and scratch buffers of the frame slots are created then, not at level load).
- **Image:** captures match the old path within run-to-run noise; smoke is still traced when it appears.
- **Validation (2026-12-27):** Khronos layer 1.4.370 under Proton (setup as in "Validation layer under Proton" below, `report_flags = error,warn,perf`, plus `OPENW3D_VK_VALIDATION=1`), `rrtest.py bench` 45 s at the C&C_Field spawn, 3440x1440, `--upscaler none --render-scale 1`. Since 5446fa25 the code defaults turn RT shadows, AO, GI and relighting on, so the scene is built every frame with defaults and the skip never triggers; the runs therefore cover both the current defaults (temp INI with only window, language and sound device) and the smoke-only configuration the skip is for (the td-f5ed7f INI: every RT feature off, volumetric smoke on). Runs: smoke-only idle (no "scene" mark: skipped), the same with `OPENW3D_RT_IDLE_SKIP=0`, smoke in view (`OPENW3D_CAPTURE_EFFECTS=Explosion_Barrel_Toxic OPENW3D_CAPTURE_EMITTER=e_dsp_smokebig`), the idle-to-smoke transition (`OPENW3D_CAPTURE_EFFECTS_FRAMES=1`), and current defaults without smoke, with smoke and with the transition. Every run has the same 10 known `Undefined-Value-ShaderOutputNotConsumed-DynamicRendering` warnings and no error. Found along the way: the weather pass (cloud shadows, wet ground) sits behind `RtTlasValid`, so in the smoke-only configuration it is skipped on idle frames (td follow-up). Logs and run dirs: `~/renegade-captures/td-1d2c9f/`.

## World-phase boundaries without copies (2026-12-25)

Entering the world phase copied the back buffer and depth buffer into `SceneColor`/`SceneDepth` (with DLSS 67 % a linear blit 3440x1440 BGRA8 -> 2293x960 RGBA16F and a nearest depth blit), leaving it blitted `SceneDepth` back into the native depth buffer. GPU timestamps (temporary build) at user settings: 0.092 ms for the two entry copies, 0.108 ms for the depth copy back, 0.20 ms per frame together; clears of the same images take 0.011 ms.

- **What the copies moved:** at `Set_Render_Phase(WORLD)` (`combat.cpp`) the back buffer and depth buffer hold only `WW3D::Begin_Render`'s clear, every frame of the bench. Nothing after the world phase (HUD, screen fade, dialogs) depth-tests against the world depth: the HUD's 2D draws keep `ZENABLE` on but with `ZFUNC ALWAYS` and no depth writes.
- **Entering** (`vk_scene.cpp`): the device remembers whether the back buffer and the depth buffer hold only a full clear (`BackCleared`/`DepthCleared` with the clear values). `Clear` outside the world redirect sets them when the clear covers the whole image (viewport and rects, `Clear_Covers_Image`; for depth with stencil only a depth+stencil clear counts). Anything else that writes the image resets them through `Native_Access`: a draw into the back buffer, a draw that uses depth (`Draw_Uses_Depth`: depth test other than ALWAYS, depth writes or stencil), a partial clear, `StretchRect`, an upload, leaving the world phase. If the flag is set, entering clears the scene target with the same value (`vkCmdClearColorImage`/`vkCmdClearDepthStencilImage`) instead of copying; otherwise it copies as before. So a menu, loading screen or anything else drawn before the world falls back to the copy by construction.
- **Leaving:** the `SceneDepth` -> depth buffer copy is deferred (`NativeDepthPending`). The first use of the native depth buffer outside the world redirect does it (`Restore_Native_Depth`): a draw that uses depth, a partial depth clear, `StretchRect`/readback/upload of it, or the next world phase if nothing cleared the depth in between (`Ensure_Scene_Targets` may replace `SceneDepth`). A full depth clear drops it. On the bench it never runs: the next frame's clear comes first. Device reset clears all three flags.
- **Switch:** `OPENW3D_VK_BOUNDARY_CLEARS=0` copies at both boundaries as before. The decisions are header-only (`vk_boundary.h`, tested by `tests/ww3d2/BoundaryClearTests.cpp`).
- **Result** (`docs/BENCHMARK.md`): frame 4.62 -> 4.42 ms at DLSS 67 % (user settings), 6.18 -> 5.88 ms native 3440x1440.
- **Image:** 8-view captures match the old path within run-to-run noise.
- **Not checked at first:** the Khronos validation layer and the by-eye checks of menus, loading screen, death camera and cinematics; done afterwards, see the next section.

## World-phase boundaries: by-eye and validation checks (2026-12-26)

Follow-up checks of the boundary clears above, cross build at commit 92a2b7b plus the kill hook, `--upscaler dlss --render-scale 0.67` unless noted, every scene captured once with `OPENW3D_VK_BOUNDARY_CLEARS=0` (old copies) and once with the default (clears). Captures, side-by-sides and rendiff reports in `~/renegade-captures/td-2983d7/`, runs `td-2983d7_*` under `build/rrtest/`.

- **Pause menu over the game:** `OPENW3D_CAPTURE_OPEN_MENU="40 enc"` (what Escape opens in a game: the EVA terminal over the suspended combat), frames before and after. **Loading screen:** `OPENW3D_CAPTURE_LOADING=3`. **Death camera:** new hook `OPENW3D_CAPTURE_KILL="frame [warhead]"` (lethal damage to the player, warhead `Death` by default), 8 frames from 10 frames before the kill to 130 after (the body on the floor from the death camera, then the respawn). **Cinematic:** `OPENW3D_CAPTURE_CAMPAIGN=1`, the scripted intro of the first mission with its letterbox bars, 8 frames over 7 s.
- **Result:** old against new bit-identical in all 25 frames (max diff 0/255), nothing wrong by eye (no black or stale background, letterbox bars clean). Clearing with the clear value gives exactly what blitting a cleared image gave, and where something was drawn before the world the tracking falls back to the copy.
- **Bench of the committed build:** 6.46 -> 6.28 ms (p99 6.60 -> 6.50) at DLSS 67 %, the same 0.2 ms gain as the temporary build (the absolute times are higher than in the first table because of features merged since).
- **Validation layer under Proton:** winevulkan does not pass host layers to the game, so `OPENW3D_VK_VALIDATION=1` finds no layer. The host loader can force it: a manifest `VkLayer_khronos_validation.json` pointing at `~/.local/share/Steam/steamrt64/libVkLayer_khronos_validation.so` in a folder given by `VK_ADD_LAYER_PATH`, `VK_LOADER_LAYERS_ENABLE=*khronos_validation`, and since that layer is old (Vulkan header 1.3.284, configured through `vk_layer_settings.txt`, not `VK_KHRONOS_VALIDATION_*` variables) `VK_LAYER_SETTINGS_PATH=<folder>` with `khronos_validation.debug_action = VK_DBG_LAYER_ACTION_LOG_MSG`, `khronos_validation.log_filename = <file>`, `khronos_validation.report_flags = error,warn,perf`. Messages then go to that file, not to `_vulkan.log`.
- **Validation result** (native, `--upscaler none`, capture with the pause menu): no message on the boundary clears or copies (`vkCmdClearColorImage`/`vkCmdClearDepthStencilImage`/`vkCmdBlitImage`/`vkCmdCopyImage`), and the same two message types on both paths, in the same numbers: `VUID-vkCmdDrawIndexed-None-07848` (stencil op dynamic state never set while the stencil test is off; fixed 2026-12-26: `Set_Stencil_State` records the op, compare and write masks and reference through the draw shadow whether the test is on or not, `Stencil_Updates` in `vk_draw_state.h`; the 8-view capture under the layer went from 58143 such messages to 0) and `InvalidImageLayout` at submit for the sun shadow-map array left in `UNDEFINED` when shadow maps are off (td-d2269b). With DLSS the game exits (code 3) at world start on both paths under this old layer; see the next point.
- **DLSS under the validation layer (2026-12-27):** a current layer (1.4.370, the Arch `vulkan-validation-layers` package extracted into a folder, no install needed: point the manifest's `library_path` at its `usr/lib/libVkLayer_khronos_validation.so`, the rest of the setup as above; it also takes the `vk_layer_settings.txt` keys) runs `--upscaler dlss` without a crash, all 8 views captured. It still showed `VUID-vkCmdClearColorImage-image-00002` (10 per run) on an image with `TRANSFER_SRC|SAMPLED|STORAGE`: with `OPENW3D_VK_VALIDATION=1` as well (storage images are then logged in `vulkan.log`), the handles are the two `History` images, the DLSS output, so NGX clears our output image. Fix: the history pair is created with `TRANSFER_DST` and Streamline is told so (`UPSCALE_HISTORY_USAGE`, `vk_upscale_usage.h`, test `ww3d2_upscale_usage_tests`); then the run has no error, only the known `Undefined-Value-ShaderOutputNotConsumed-DynamicRendering` warning (10), and the 8 DLSS views are pixel-identical to before the fix. The CuModuleNVX and `pMultisampleState-09026` messages do not appear under the current layer. The old Steam layer still exits with code 3; its last message was then `vkCmdBeginDebugUtilsLabelEXT` without `VK_EXT_debug_utils` enabled (Streamline's labels; the renderer enabled that extension only when it found the layer itself, which under Proton it does not). Fixed (td-84a595): `VK_EXT_debug_utils` is enabled whenever the instance offers it (`Instance_Extensions_To_Enable`, `vk_instance_extensions.h`, test `ww3d2_instance_extensions_tests`; `_vulkan.log` says `VK_EXT_debug_utils: enabled`). The old layer then reports no `ExtensionNotEnabled` but still exits with code 3 at world start; its last messages are NGX's `VUID-VkCuModuleCreateInfoNVX-pNext-pNext` (the struct it does not know, see below), so the crash is most likely the old layer on NGX's binary-import calls, not the renderer (guess, not verified). Use the current layer for validation runs with DLSS: with the change it shows the same messages as before (10 `ShaderOutputNotConsumed`), and a DLSS run without a layer captures all 8 views. Logs and captures: `~/renegade-captures/td-6bccaf/`, `~/renegade-captures/td-84a595/`.
- **External / layer messages in the 8-view capture (2026-12-26):** the 8-view capture (`--upscaler none`) under this layer also shows two message types that the pause-menu run did not; neither is a bug in the renderer, so both stay unfixed. Logs and the runs below in `~/renegade-captures/td-88d29e/`.
  - `VUID-VkCuModuleCreateInfoNVX-pNext-pNext` (84 per run): `vkCreateCuModuleNVX` is never called by the renderer; NVIDIA's NGX does it when Streamline loads the DLSS plugin at start (Streamline is loaded whenever its DLLs are there, so DLSS can be chosen live). With `OPENW3D_STREAMLINE=0` the run has none. The layer's own text says its check is from the 1.3.284 header and a newer struct in `pNext` is undefined to it; most likely a struct added to `VK_NVX_binary_import` after 1.3.284; the 1.4.370 layer reports none (2026-12-27, DLSS runs).
  - `VUID-VkGraphicsPipelineCreateInfo-pMultisampleState-09026` (7 per run): only from the pipeline prebuild (none with `OPENW3D_PIPELINE_PREBUILD=0`), and with the shipped manifest cut down to one kind (`OPENW3D_PIPELINE_MANIFEST_OWN=0`, `OPENW3D_PIPELINE_MANIFEST_SHIPPED=<file>`) only from the `shadow` entries: exactly the 7 with uv offset 0, the opaque casters built with the vertex stage only (`Build_Shadow_Pipeline`, `stageCount = 1`). That builder sets `pMultisampleState` for every pipeline, so the layer reports the NULL of its own copy of the create info: a false positive of this old layer for a complete pipeline without a fragment shader. The live draws of these runs built no shadow pipeline (shadow maps off with RT shadows), so only the prebuild made them; with shadow maps on the live build of an opaque caster should give the same message. Recheck both with a current layer (the Steam runtime copy is the only one on the test machine).
- **Shadow-map array layout, fixed (2026-12-26):** the sun shadow map and its 1 x 1 dummy (7 layers) are named in `GENERAL` by the descriptors of every draw, also outside the world phase (menus, the options screen after a live toggle). Moving the `UNDEFINED -> GENERAL` barrier to the start of the world pass still left 308 `InvalidImageLayout` at submit (RT on, shadow maps off, `--upscaler none`); `Shadow_Ensure_Map` now records it on the open frame's main command buffer as soon as it makes an image (no rendering is open at any caller). Same run after the change: 0, images bit-identical; shadow maps on (`--rt-shadows off`): 0. Logs in `~/renegade-captures/td-d2269b/`.

## Volumetric smoke: particles culled per workgroup (2026-12-25)

The main pass of `rt_smoke.comp` tested every pixel's view ray against every smoke particle of the frame (up to 1024, staged in 64-particle chunks through shared memory) before marching the nearest 16. Measured in `docs/BENCHMARK.md` ("Volumetric smoke against particle count"): 4.15 ms at 277 particles natively at 3440x1440, growing linearly with the count, and still 3.56 ms with the march cut to 4 steps.

- **Change:** before the chunk loop each 8x8 workgroup finds the particles its rays can meet. Its 64 threads put their view rays into a cone around the ray through the workgroup's centre (shared `atomicMin` of the cosine, as an order-preserving uint) and their scene distances into the farthest one (`atomicMax`). Then they share the particles (one in 64 each): a particle is kept when its sphere can meet the cone (angle to the axis at most the cone's half angle + `asin(r / d)` + 2 mrad for rounding; the eye inside the sphere always) and its near side lies before the farthest distance. Fire particles (kinds 1-3) are tested with 2.8 radii, which holds the heat-shimmer sphere (1.9 radii, 0.9 radii up). Kept particles set a bit in a shared 32-word mask; a 33-entry prefix count of the words gives the listed count, and each thread finds its chunk entry as the n-th set bit. The chunk loop then runs over the listed particles only, in index order (`s_index` keeps the real index for the march).
- **Same image:** the test is conservative and the order is the same, so every ray meets the same particles in the same order as before; the result is unchanged (captures within run-to-run noise).
- **Shared memory matters:** a first version kept a 1024-entry index list in shared memory (4 KB more per workgroup). It cost 1 ms at 3440x1440 with 64 plumes even with the culling switched off (fewer workgroups resident); the mask plus prefix count need 260 bytes.
- **Switch:** `OPENW3D_SMOKE_TILE_CULL=0` (specialization constant 3) tests every particle per pixel as before.
- **Result:** 64 plumes (277 particles) 4.15 -> 1.25 ms natively at 3440x1440, 1.54 -> 0.37 ms at 1080p, 2.10 -> 0.74 ms with DLSS 67 %; one plume unchanged.
- **Left out** (td follow-ups): composite in place instead of the full-image `Copy_Image` + `Barrier_All`, and the half-resolution march when smoke (not only fire) fills the view; with a plume over the camera the march is now the cost. Not checked: the Khronos validation layer, AMD/Intel GPUs.

## Volumetric smoke: half-resolution march when smoke covers the view (2026-12-26)

With the particles culled per workgroup the smoke pass's cost is the march (32 lit samples per pixel that meets a particle): one wreck plume (12 particles) took 0.2-2.4 ms per 60-frame profile natively at 3440x1440 as it drifted past the camera. The half-resolution path of `rt_smoke.comp` (mode 1 marches one ray in four into `RtFogHalf` with 1.5x the steps, mode 2 tests every full-resolution ray for a hit and spreads the half-resolution result by depth) only ran when fire filled the view.

- **Trigger** (`vk_smoke_half.h`, `Device::Smoke_Half_Resolution` in `vk_smoke.cpp`): the share of the view the particles cover. Per particle the exact bounds of its sphere on each screen axis (the two rays from the eye that touch it in the plane of that axis and the view direction, in view space, clipped to the view) give a rectangle, times pi/4 for the disc; particles behind or beside the camera count nothing, one around the eye the whole view. Shares are combined as a union (`1 - prod(1 - share)`), since the particles of one plume overlap. Half resolution above 0.35, back to full below 0.25 (hysteresis, so the mode does not flip every frame). Fire keeps its trigger (summed share of the fire particles above 0.30).
- **Why not simpler:** the projected-area sum of the fire trigger counted particles behind and beside the camera (5x the picture with one plume next to it, so always half, which raised the floor from 0.21 to 0.28 ms when the plume was out of view); projecting only the sphere's centre missed a big sphere close beside the camera that reaches into the view.
- **Shader:** the mode no longer needs the `FIRE` specialization constant; mode 2 reads the fire table only with `FIRE`.
- **Switches:** `OPENW3D_SMOKE_HALF_COVERAGE` (default 0.35, off threshold 0.7 x that; 0 = only the fire trigger, the old behaviour), `OPENW3D_FIRE_HALF` = 0 never / 1 always as before. `OPENW3D_RT_LOG` adds the share and the mode to the "volumetric smoke" line. Volumetric smoke as a whole stays switchable as before.
- **Result** (`docs/BENCHMARK.md`, "Volumetric smoke: half-resolution march for smoke coverage"): native 3440x1440 one plume march 0.68 -> 0.49 ms (worst profile 2.43 -> 1.26 ms, frame p99 5.6 -> 4.5 ms), 64 plumes 1.07 -> 0.83 ms; DLSS / TAAU 67 % one plume 0.33 -> 0.25 ms; at 1920x1080 within 0.03 ms (the extra dispatch about equals the saved march there, the worst profile still drops).
- **Image:** see the benchmark section. Not checked: AMD/Intel, the Khronos validation layer.

## Volumetric smoke: copy back only the changed tiles (2026-12-27)

The smoke march wrote every pixel of `RtOutput` (reading `SceneColor`) and `Rt_Smoke_Pass` then copied the whole image back with `Copy_Image` + `Barrier_All`, also where no particle and no heat haze was on the pixel.

- **Not in place:** the heat shimmer reads the world image up to about 0.8 % of the picture height (11 px at 1440 lines) around the pixel, so the march cannot write `SceneColor` directly without racing neighbouring workgroups. Same pattern as reflections and water (`Rt_Dispatch_And_Copy`): into `RtOutput`, then back, for a tile list.
- **Change:** a fifth tile list `RT_TILES_SMOKE` in `RtTiles` (`rt_tiles.glsl`, `TilesHeader` now 5 lists, its size checked against `vk_smoke_tiles.h`). The march (modes 0 and 2, marked by params.y + 4) ORs into a shared flag whether any pixel of its 8x8 workgroup changes (a ray meets a particle, or the shimmer runs: the same conditions as the writes), and thread 0 appends the tile; workgroups with no change return without writing. `rt_copy_tiles.comp` (`RtCopySmokeTiles`) then copies only the listed tiles into `SceneColor`, dispatched indirectly. `Rt_Smoke_Pass` resets the list's indirect arguments and the room per list itself (`vkCmdUpdateBuffer`), since the surface pass that writes the header does not run when smoke is the only RT feature. Mode 1 (the quarter-size march into `RtFogHalf`) is unchanged.
- **When:** only with the RGBA16F storage world image (`Rt_In_Place`, i.e. HDR on, the default) and the tile buffer; else the old full copy.
- **Switch:** `OPENW3D_SMOKE_TILE_COPY=0` gives the old full-image copy. The RT profile has a new row `smoke copy` (the copy back, either way).
- **Result** (`docs/BENCHMARK.md`, "Volumetric smoke: copy back only the changed tiles"): native 3440x1440 RT time -0.18 ms (copy 0.08 -> 0.01 ms, march -0.09 ms), 1080p -0.07 ms. Image identical (fire, half-resolution path) or within noise.
- Not checked: AMD/Intel, the Khronos validation layer.

## Volumetric smoke: blue noise march offset, no stripes (2026-12-27)

User report: the clouds showed stripes, like the beach sand's grid before its detail tile was fixed. The user's screenshots (M01 intro, DLSS 67 %, sharpening 45 %, volumetric smoke on) show it in the blast smoke and fireballs, not the sky: a fine diagonal hatch over the ray marched smoke. Reproduced on the C&C_Field `effects` set.

- **Cause:** the march start within a step was interleaved gradient noise (`march_offset`). The 32 steps undersample the billow noise (its finest octave is about 0.2 m, a step through a blast often 0.3 to 0.6 m, and the erosion is a sharp threshold), so each pixel's result is off by an amount that follows its offset, and interleaved gradient noise has a regular diagonal structure (one frequency holds 17 % of its power, `SmokeBlueNoiseTests.cpp`). The upscaler cannot average it: the fast changing smoke keeps little history, and sharpening lifts it. Strongest when the march runs at full resolution (`OPENW3D_FIRE_HALF=0`); the half-resolution path blurs it somewhat.
- **Ruled out:** white noise offsets (no stripes, but a coarse grain, worse than the stripes); filtering the billow octaves by the step length (replacing them by their mean erodes thin smoke away: the smoke over the bunker vanished); 64 or 96 steps (clean, but the march costs about 5 ms in the heavy fight and scales with the steps).
- **Fix:** a 64 x 64 blue noise tile (`vk_blue_noise.h`: void and cluster on the torus, Gaussian sigma 1.5, fixed seed, each value 16 times), packed four texels to a uint after the smoke header (`SmokeRef blue[]`, `SMOKE_HEADER` 64 + 4096 bytes, written once when a frame's smoke buffer is made; `spark.vert` reads the same buffer and skips it too). `march_offset` reads the pixel's texel and, with a temporal upscaler, moves it on by the golden ratio every frame (`eye.w`). Same error size, but without a pattern: a fine, even grain. `OPENW3D_SMOKE_JITTER=0` gives the old offset (specialization constant 4).
- **Result** (`--upscaler dlss --render-scale 0.67`, own INI, C&C_Field `effects`): at full resolution the hatch is gone (strongest frequency in the grey smoke over the bunker 0.53 % -> 0.05 % of the band above 1/8 per pixel, fireball 0.33 % -> 0.02 % in `seq_006`), the same smoke shape and brightness; at the default (half resolution while fire fills the view) the dotted diagonal hatch in the fireball goes, the half-resolution blur stays. M01 intro (`OPENW3D_CAPTURE_CAMPAIGN=1`): the hatch at the edge of the black smoke over the canyon is gone. Captures, rendiff and side-by-sides (with the rejected variants): `~/renegade-captures/td-7fdc8f/`.
- **Cost** (`docs/BENCHMARK.md`, "Volumetric smoke: blue noise march offset"): heavy fight `smoke march` +0.17 ms (4.88 -> 5.05), frame unchanged within noise.
- Not checked: AMD/Intel, the Khronos validation layer, FSR and TAAU (only DLSS). The volumetric fog (`rt_volumetric.comp`) still uses interleaved gradient noise; its temporal history averages it.

## Lean FFP fragment shader for plain draws (2026-12-25)

`ffp.frag` chose its special materials (sky clouds, waterfall sheet/mist/foam, crystal mesh, cracked soil, tiberium ground, sun behind clouds) and soft particles with uniform branches in one module. The NVIDIA driver allocates 64 registers per thread for it and spills 32 bytes; an ordinary textured wall paid for that occupancy. Measured in `docs/BENCHMARK.md` ("FFP fragment shader: register count and a lean variant").

- **Change:** `ffp.frag` is compiled a third time with `-DLEAN` (`ffp_lean_frag`), which sets the material kind and the soft fade distance to 0, so the compiler drops those paths: 36 registers, no spill. Bump maps and ground detail/grain stay in it (common on ordinary surfaces). `Device::DrawIndexedPrimitive` marks a draw lean when its constants have `fall[0].x == 0` and `particle_params.x <= 0`; `Get_Pipeline` keys on that (bit 512) and takes the lean module unless the draw is a rock. For a lean draw both modules run the same code path, so the image is the same.
- **Switch:** `OPENW3D_FFP_LEAN=0`: every draw uses the full module.
- **Measurement switches:** `OPENW3D_RT_PROFILE` also logs `world raster` after the total (timestamp after the scene targets are cleared at the start of the world phase, to the first RT mark in `Rt_End_World`; only with RT on). `OPENW3D_PIPELINE_STATS=1` enables `VK_KHR_pipeline_executable_properties`, builds FFP pipelines with `CAPTURE_STATISTICS` and without the pipeline cache, and logs the fragment stage's statistics of each new one (up to 200 lines).
- **Result:** frame -0.25 ms with DLSS 67 % (world raster 0.82 -> 0.58 ms), -0.27 ms natively at 3440x1440.
- **Not checked:** crystals, tiberium ground and waterfalls by eye (not in the capture views; they keep the full module by construction), AMD/Intel GPUs, the Khronos validation layer. More pipelines: one lean copy per FFP pipeline key (31 at the Field spawn); the pipeline cache keeps that to first-use builds.

## Frame ring and staging counters in the perf log (2026-12-25)

`Allocate_Ring` and `Allocate_Staging` fall back to `Flush_And_Wait` (submit, wait for the GPU, reopen the frame) when the per-frame ring or staging buffer is full; nothing showed whether that ever happens.

- **Change:** `Device` keeps the peak `RingUsed` / `StagingUsed` and counts the flushes each allocator forces (`PerfRingPeak`, `PerfStagingPeak`, `PerfRingFlushes`, `PerfStagingFlushes`). With `OPENW3D_PERF_LOG` the `perf:` line appends `ring peak <MB> flushes <n>, staging peak <MB> flushes <n>` and resets them; `rrtest.py bench` reports the maximum and the sum.
- **Result:** no flush on Field, Islands or City from start to end of play; ring peak 1.0 MB of 64 MB, staging 29.5 MB at the Field level start and about 0.1 MB per frame in play (`docs/BENCHMARK.md`, "Frame ring and staging buffer use"). Buffer sizes unchanged.
- **Switch:** none needed; the image is unchanged and the counters cost one compare per allocation.

## Draw path counters and ring memory placement (2026-12-25)

The Phase 3 note kept the per-draw vertex/index copy into the frame ring ("no static vertex-buffer caching"), judged on a fast desktop at 720p. Nothing showed what the copy costs, or where VMA put the rings on a PC without Resizable BAR.

- **Change:** with `OPENW3D_PERF_LOG` the `perf:` line appends `draws <n> copied <MB> MB cpu <ms> ms copy <ms> ms` per frame (`DrawPerf` in `vk_draw_perf.h`, filled in `DrawIndexedPrimitive`). At startup a `Memory:` line per frame ring and staging buffer gives the memory type, heap, heap budget and whether that is ReBAR/BAR or host memory (`Log_Memory_Placement`). `OPENW3D_RING_MEMORY=host` creates the rings with `VMA_MEMORY_USAGE_AUTO_PREFER_HOST`, a no-ReBAR proxy; default unchanged. `rrtest.py bench` reports the new columns.
- **Result:** the copy is 0.2-0.8 MB and 0.02-0.03 ms of CPU per frame; rings in host memory cost 0.04 ms of GPU raster at most (`docs/BENCHMARK.md`, "Draw path: per-draw copy, CPU time and ring memory"). No static geometry cache: it would remove almost nothing. The real cost is elsewhere in `DrawIndexedPrimitive`: 2 ms per frame at Field for about 250 draws, half of it in the dynamic state, descriptor and bind commands recorded for every draw.
- **Switch:** the counters cost nothing without `OPENW3D_PERF_LOG`; `OPENW3D_RING_MEMORY` is a test switch.

## Redundant dynamic state skipped per draw (2026-12-25)

Every `DrawIndexedPrimitive` recorded the full dynamic state (viewport, scissor, cull, front face, depth test/write/compare, depth bias enable and value, stencil enable, blend constants, plus the stencil state when stencil is on) and the index buffer bind, each a call through winevulkan under Proton, whether or not anything had changed since the previous draw.

- **Change:** `DrawStateShadow` (`vk_draw_state.h`) keeps the values the draw path recorded last; `Set_Viewport_Scissor`, `Set_Raster_State`, `Set_Depth_State`, `Set_Stencil_State`, `Set_Blend_Constants` and the stencil block of `DrawIndexedPrimitive` record a `vkCmdSet*` only when its value differs. The ring stays bound as the index buffer at offset 0 (one bind per ring and index type) and the draw passes `firstIndex = index_offset / index_size` (ring allocations are 16-byte aligned). All draw-path pipelines share one dynamic-state list, so binding another of them keeps the shadow valid. `Invalidate_Bound_State()` replaces every `BoundPipeline = VK_NULL_HANDLE` (new command buffer in `Begin_Frame`, ring flush, and the end of each pass that records its own pipeline and state: grass, trees, fire, traces, post, HDR, weather, RT, upscale, the DLSS/FSR SDK call). `Fall_Draw_Spray` goes through the same setters. The descriptor push and the vertex binds stay per draw: the constants offset and the vertex offsets change with every draw.
- **Result:** CPU in `DrawIndexedPrimitive` at the Field spawn 2.351 -> 2.278 / 2.277 ms per frame (two runs), -3 %; frame time unchanged at 4.21 ms (`docs/BENCHMARK.md`, "Draw path: redundant state skip"). Below the issue's 10 % close rule, so the descriptor rework (dynamic-offset constants) and the `Get_Pipeline` profiling were not done. Kept anyway: correct, small, and it reduces the command count for weaker CPUs. Images within run-to-run noise on the full visual test set.
- **Not checked:** the Khronos validation layer (not installed for Proton on the test machine), AMD/Intel GPUs.
- **Switch:** none; the recorded command stream is equivalent, only shorter.

## Enhancement options table (2026-12-25)

Each Vulkan enhancement used to be wired in four places by hand: the enum, a `cRegistryInt` with its INI key and default, a line in the start-up block of `cUserOptions::Parse_Command_Line` and an arm of a long `strcmp ? :` chain for its command-line flag. The visual upgrade (`docs/plans/2026-12-25-visual-upgrade-phase2.md`) adds eight more toggles, and its captures must show the code defaults whatever the player saved.

- **Change:** `Code/ww3d2/rhi/rhi_enhancements.h` (portable, no Vulkan) holds `RhiEnhancement` and one `RhiEnhancementInfo` row per value: INI key, flag, code default, `needs_ray_query`, `restart`. `static_assert`s keep one row per value in enum order. `Rhi_Enhancement_By_Flag` replaces the flag chain, the start-up block loads every row in one loop through `cUserOptions::Enhancement_Option`, and the registry options take their key and default from the row (`ENHANCEMENT_OPTION`). Existing keys, flags and defaults are unchanged (VolumetricSmoke and Grass on, the rest off). `Enhancement_Effective(option, needs_ray_query, has_ray_query)` is the gate for items that need ray queries. New rows, values only: `FILMIC`, `CLOUDS`, `AERIAL_HAZE`, `SHADOW_MAPS`, `SCREEN_SPACE_AO`, `MATERIALS`, `DETAIL_TEXTURES` (default on) and `LENS` (default off); each later task wires its own behaviour.
- **`--visual-defaults`:** read before the INI is applied: every table row, the five RT options (`DEFAULT_RT_*`), `Debris` and `VolumetricFogQuality` take their code defaults instead of the saved values. Flags after it still override. Every capture of the visual upgrade uses it.
- **Dialog:** a fifth options tab, "Visual upgrade" (`DlgConfigVisualUpgradeTabClass`, `IDD_CONFIG_VISUAL_UPGRADE`), holds eight checkboxes `IDC_FILMIC_CHECK` .. `IDC_LENS_CHECK` in three columns and its own restart note. The Enhancements tab stays as it was: the options screen is 400x300 and its tab control starts at y=59, so a page taller than 241 units draws below the screen (`TabCtrlClass::Add_Tab` offsets the page, it does not scale it). The new page is 63 units tall with all eight boxes visible (rows at 0, 12, 24, note at 52..62, i.e. screen y 121). Every checkbox is created without `WS_VISIBLE`; wwui ignores that style on checkboxes, so `On_Init_Dialog` hides those controls itself and `On_Destroy` saves only visible ones: a hidden option writes nothing to the INI and keeps following its code default. `TechOptionsMenuClass` adds the tab only when `Has_Visible_Options()` finds a checkbox with `WS_VISIBLE` in the resource, so there is no empty tab until the first effect exists (its index is then 4 for `OPENW3D_OPTIONS_TAB`). The task that builds an effect adds `WS_VISIBLE` to its checkbox.
- **Result:** no image change without `--visual-defaults`: a capture of the Islands entry is within run-to-run noise of the branch base (`diff-set` against a capture of the base build, noise from a second base capture). With `--visual-defaults` the INI's HDR, bump maps, lights etc. are off, as the code defaults say. Test: `tests/ww3d2/EnhancementTableTests.cpp`.
- **Adding a toggle:** one enum value before `COUNT`, one table row, one `cRegistryInt` in `cUserOptions` and its slot in `Enhancement_Option`; for the menu one checkbox resource and one `VisualUpgradeChecks` entry.

## Filmic tone mapping and colour grading (2026-12-25)

VU-18 of the visual upgrade (`docs/visual-audit.md` finding 19): the HDR tone map was the identity up to the shoulder (0.9), so the mid-tones kept their 2002 contrast and saturation (lime grass against an orange sky on Islands, one strong green in the interiors, a milky blue-grey night on Field).

- **Change:** `hdr_tonemap.comp` gets two more push-constant vec4s (`grade`: contrast, saturation, black floor, curve on/off; `balance`: white balance rgb), `HdrConstants` grows to 64 bytes (the shared compute layout has 224). With the curve on, the brightest channel goes through `f(x) = u / (u + E)`, `u = x (x + D)` instead of `shoulder()` (colour scaled along, no hue shift; the overexposure and white-is-white blends are unchanged), then saturation (towards Rec.709 luma), contrast as `0.18 * (c / 0.18)^contrast`, white balance, clamp, and `floor + (1 - floor) * c`. With it off (`grade.w = 0`) the shader takes the old path, bit for bit. The CPU reference and the numbers live in `Code/ww3d2/rhi/vulkan/vk_filmic.h` (`Filmic_Curve`, `Filmic_Active`, `Level_Grade`), tested by `tests/ww3d2/FilmicTests.cpp`.
- **Curve constants:** `D = 0.179649`, `E = 0.294912`, solved so `f(0.18) = 0.18` (mid-grey keeps its brightness, the old content is not darkened) and `f(1) = 0.8` (head room for light above 1, asymptote 1, `f(16) = 0.9989`). With the default contrast 1.1 and black floor 0.02 the whole chain maps 0.05 -> 0.051, 0.18 -> 0.196, 0.5 -> 0.605, 1.0 -> 0.93: darks stay where they were, mid-tones get a filmic lift, the top rolls off. A steeper fit (`f(1) = 0.85`) lifted 0.5 to 0.68 and was rejected as too bright for the 2002 textures.
- **Grades (`LevelGrades`)** (retuned by VU-18b, "Grading strength pass" below)**:** default saturation 0.85, contrast 1.10, neutral balance, black floor 0.02; `C&C_Islands` warm balance 1.04/1.0/0.94 (sunset); `C&C_Field`, `C&C_City`, `C&C_City_Flying` night: saturation 0.80, contrast 1.15, cool balance 0.96/1.0/1.05, black floor 0.03 (deep, not crushed); `C&C_Glacier_Flying` neutral-cool 0.98/1.0/1.02. Readability floor, asserted for every grade: black floor >= 0.02, saturation >= 0.75. The map file name matches case-insensitively, without its directory; unknown maps (single player, mods) get the default grade.
- **Level name:** `Rhi_Set_Level_Name` (rhi.h), set by `CombatManager::Load_Level_Threaded` with the map file; `Device::Update_Filmic_Grade` picks the grade again when the name changes and logs it (`Filmic: grade for 'C&C_Islands.mix': ...` in `vulkan.log`).
- **Toggle and default:** `RhiEnhancement::FILMIC`, `--filmic on|off`, INI `Filmic`, default on; checkbox "Filmic look" on the "Visual upgrade" options tab (the tab now appears). It is part of the HDR resolve: `Filmic_Active(hdr, filmic)` is false without HDR, and the LDR path is untouched. HDR itself still defaults to off in code, so a fresh install sees no change until HDR is on; the captures use `--visual-defaults --hdr on`. Env for tuning: `OPENW3D_FILMIC=0/1`, `OPENW3D_GRADE_SATURATION`, `OPENW3D_GRADE_CONTRAST` (replace the level's value).
- **RT / non-RT:** the same; the tone map is a plain compute pass (verified with `OPENW3D_RT=0`).
- **Result:** every view of the visual set changes over noise (`diff-set vu18_before vu18_after`); by eye the Islands grass is less lime and the sky less orange, the interior green is tamed, Field is cooler with slightly deeper darks, units on `field_shadow_wall` and `int_barracks_e` stay as visible as before. Cost: see `docs/BENCHMARK.md` "Visual upgrade budget". Captures: `~/renegade-captures/td-170d18/`.

## RT ambient occlusion by default (2026-12-25)

VU-01 of the visual upgrade (`docs/visual-audit.md`): ray traced AO existed but defaulted to off, so the interiors kept the flat 2002 look with no contact shadow where walls meet floor and ceiling.

- **Change:** `DEFAULT_RT_AO` = 1 (`useroptions.cpp`, INI `RayTracedAO`). The AO strength and radius come from `Code/ww3d2/rhi/vulkan/vk_rt_defaults.h` (`RT_AO_STRENGTH` 0.6, `RT_AO_RADIUS` 2 m) instead of literals in `vk_raytrace.cpp` / `vk_device.h`. `rt_lighting.comp` clamps the AO factor to a readability floor, `ao = max(1 - strength * occlusion, AO_FLOOR)`; the floor is specialization constant 3 of the lighting pipeline (the push constants are full at 128 bytes), set from `RT_AO_FLOOR` = 0.35. The CPU reference is `Ao_Apply` in the same header, tested by `tests/ww3d2/RtDefaultsTests.cpp`.
- **Constants** (retuned by VU-01b, "RT ambient occlusion clearly visible" below)**:** strength 0.6 and radius 2 m kept from before: judged by eye on `int_ref_corridor`, `int_barracks_e`, `int_barracks_n`, `int_wf_mct`, `islands_shadow_wall`, `snow_overhang_light`, they give visible contact shadows at wall bases, ceiling corners and under overhangs without darkening open ground or crushing a corridor. The floor (35 % of the light kept in a fully occluded spot, so a soldier in a doorway stays visible) only bites above strength 0.65, i.e. for `OPENW3D_RT_AO` overrides up to 1.
- **Ray count:** each AO ray costs the same whatever the radius (Field, DLSS 67 %: about 0.33 ms per ray per pixel; radius 1 m saves 10 %, rays without alpha tests save nothing), so the count is the cost. `Rt_Ao_Samples` (`vk_rt_defaults.h`): one ray per pixel when a temporal upscaler (TAAU, DLSS, FSR) runs, four without. With an upscaler the noise seed changes every frame and the upscaler's accumulation averages it; in still captures one ray looks like four (PSNR 54-76 dB). Without one the noise pattern is fixed and nothing averages it, so it keeps four. The ray count is specialization constant 1, so there are two lighting pipelines (`RtLightingPipeline`, `RtLightingPipelineTemporal`) and `Rt_Lighting_Passes` picks by `Temporal_Active()`, the same test that turns the per-frame seed on; switching the upscaler needs no rebuild. The denoise filter keeps 3 passes (shared with the RT sun shadows; fewer passes could not be judged in motion).
- **Toggle and default:** `--rt-ao on|off`, INI `RayTracedAO`, checkbox on the ray tracing options; default on. Env for tuning: `OPENW3D_RT_AO` (1 = default strength, or the strength 0..1), `OPENW3D_RT_AO_RADIUS`, `OPENW3D_RT_AO_SAMPLES` (overrides both ray counts).
- **RT / non-RT:** the option only acts with ray queries; without them `RtEnabled` stays false, no RT scene is built and the frame is unchanged (`--env OPENW3D_RT=0`: interior views bit for bit identical with the option on and off, `Ray tracing: off (OPENW3D_RT=0)` in `vulkan.log`).
- **Result:** every RT view changes over noise except `islands_beach_n` (open beach, nothing within 2 m); biggest on `int_wf_mct`, `int_ref_corridor`, `field_shadow_wall`, `islands_shadow_wall`. Cost: AO on alone runs the whole RT lighting pipeline (scene, surface, rays, denoise), +0.60 ms Islands, +1.46 ms Field with DLSS (first attempt with 4 rays: +0.80 / +2.43); Field costs more mostly because its view is covered with lit surfaces, see `docs/BENCHMARK.md` "Visual upgrade budget". Captures: `~/renegade-captures/td-59efc6/`.

## RT ambient occlusion clearly visible (2026-12-25)

VU-01b: with the VU-01 constants (strength 0.6, radius 2 m, floor 0.35) the AO was not visible by eye: rendiff mean error 0.2-0.8 against AO off on Islands/Field, while the user pays for it. The AO debug view showed why: a hit at distance t occluded by only `1 - t / radius`, so with 2 m rays the mean occlusion of a corner pixel was about 0.1 and the factor stayed above 0.9. Even strength 4 with no floor only reached a median ratio of 0.9 against AO off in `int_ref_corridor` (`~/renegade-captures/td-f7a442/experiments/`).

- **Change:** a hit now occludes by `1 - (t / radius)^AO_FALLOFF` (specialization constant 5 of the lighting pipeline, `RT_AO_FALLOFF` = 3; CPU reference `Ao_Hit` in `vk_rt_defaults.h`). Cubic keeps hits across a corridor counting (halfway to the radius 7/8 of a near hit) and still fades to nothing at the radius. `RT_AO_STRENGTH` 0.6 -> 2.5: the strength now amplifies the mean occlusion on purpose; the floor, not the strength, bounds the darkening. `RT_AO_RADIUS` 2 -> 4 m: reaches the opposite wall and the ceiling of a Renegade corridor and the wall bases of the barracks hall; open ground has nothing within reach and stays as it was. `RT_AO_FLOOR` 0.35 -> 0.25: a fully occluded spot keeps a quarter of its light. It rarely bites (5th percentile of the AO ratio in `int_ref_corridor` about 0.55); deep corners under consoles reach it.
- **Readability setting:** INI `RayTracedAOStrength` (percent of the code strength, 0..100, default 100; `--visual-defaults` uses 100), `Rhi_Set_Ray_Traced_AO_Strength`, `Rt_Ao_Strength` clamps it. It only lightens: a player who finds the corners too dark lowers it instead of the code default being damped for everybody. Options dialog: the "Enhancements" tab has a slider (0..100 %) right under the RT AO checkbox; it applies live like the switch (the RT lighting rebuilds). Forced by `OPENW3D_RT_AO`, `OPENW3D_RT_AO_STRENGTH` or `--rt-ao` it is greyed out and shows the strength this run uses (`Rt_Ao_Effective_Strength`, shared with the device), which can read above 100 % for an environment strength.
- **Tuning env:** `OPENW3D_RT_AO_STRENGTH` (0..4, any strength, unlike `OPENW3D_RT_AO` which caps at 1), `OPENW3D_RT_AO_FALLOFF` (1..8), `OPENW3D_RT_AO_FLOOR` (the spec constant; tuning only), `OPENW3D_RT_AO_RADIUS`. `vulkan.log` prints falloff and floor in the `RT: scene` line. AO debug view: `OPENW3D_RT_SHADOW_DEBUG=3` shows the raw AO factor in grey (black: no mask), before the denoiser.
- **Constants chosen** from a sweep on the interior set (strength 1-2.5, floor 0.2-0.25, falloff 3-4, radius 2-4 m) and checked on `islands_shadow_wall`, `field_shadow_wall`, `snow_overhang_light`: 2.5 / cubic / 4 m gives clearly darker corners, wall bases, ceiling edges and the space under wall consoles in every interior view, contact shadow at the base of the Islands and Field walls, and leaves open grass, beach and snow untouched.
- **RT / non-RT:** unchanged: without ray queries no RT scene is built (`--env OPENW3D_RT=0`, interior views with AO on and off identical, max 23/255 on a handful of pixels).
- **Result:** `diff-set vu01b_before vu01b_after --noise vu01b_after vu01b_after2`: interior mean error 3.5-20 (was 0.2-0.8), `field_shadow_wall` 7.0, `islands_shadow_wall` 5.2, open views (`islands_beach_n`, `field_distance_haze`) below 0.06. Cost of the retune against the old constants: Islands -0.01 ms (noise), Field +0.08 ms (AO rays 0.64 -> 0.74 ms, the longer radius); AO on against off now +0.05 / +0.36 ms, because the RT lighting pipeline already runs for the VU-02 sun shadows. See `docs/BENCHMARK.md` "Visual upgrade budget". Captures, side-by-sides (before | old tuning | after) and crops: `~/renegade-captures/td-f7a442/`.

## RT sun shadows by default (2026-12-25)

VU-02 of the visual upgrade (`docs/visual-audit.md`): ray traced sun shadows existed but defaulted to off, so nothing moving cast a shadow into the prelit levels (palms, grass blades, units and vehicles stood on the ground without contact) and the strength of 0.5 left the shadows that did exist washed out.

- **Change:** `DEFAULT_RT_SHADOWS` = 1 (`useroptions.cpp`, INI `RayTracedShadows`). The strength comes from `RT_SHADOW_STRENGTH` = 0.7 in `Code/ww3d2/rhi/vulkan/vk_rt_defaults.h` instead of the 0.5 literal in `vk_device.h`. `rt_lighting.comp` caps the mask's shadow term (sun plus local light shadows) at `1 - SHADOW_FLOOR` instead of the old 0.95; the floor is specialization constant 4 of the lighting pipeline, set from `RT_SHADOW_FLOOR` = 0.3. CPU reference: `Shadow_Apply` and `Rt_Shadow_Max` in the same header, tested by `tests/ww3d2/RtDefaultsTests.cpp`.
- **Constants:** the strength only acts on prelit receivers and on dynamically lit ones without known lights; dynamically lit surfaces with known lights lose the sun's exact share (`min(2 * strength, 1)`, which is 1 for any strength from 0.5 up, so they do not change). 0.7 judged on `islands_nod_ref`, `islands_wf_exterior`, `islands_foliage`, `islands_shadow_wall` and `field_shadow_wall`: palm and building shadows on the grass read clearly, grass blades shade each other and the ground between them, nothing turns black. With strength 0.7 the floor of 0.3 is exactly what a fully blocked prelit pixel reaches; it bites when local light shadows add up or for `OPENW3D_RT_SHADOW_STRENGTH` overrides up to 1, so deep shade always keeps 30 % of the colour (an enemy in a building's shadow stays visible). AO multiplies on top (its own floor, 0.25 since VU-01b).
- **Toggle and default:** `--rt-shadows on|off`, INI `RayTracedShadows`, checkbox on the ray tracing options; default on. Env for tuning: `OPENW3D_RT_SHADOWS` (0/1/2), `OPENW3D_RT_SHADOW_STRENGTH`, `OPENW3D_RT_SHADOW_SAMPLES` (1), `OPENW3D_RT_SUN_ANGLE`.
- **Side effects of the option, now on by default:** projected shadows of dynamic objects are off while RT shadows run (`pscene_projectors.cpp`), and objects keep the engine sun while any corner of their box sees it (`phys.cpp`). The first-person weapon is not in the RT mask, so the corner test kept it sunlit in a wall's shade (`field_shadow_wall`); it now uses the centre test alone (`Enable_Sun_Centre_Only` in `weaponview.cpp`).
- **RT / non-RT:** the option only acts with ray queries; without them no RT scene is built (`Ray tracing: off (OPENW3D_RT=0)` in `vulkan.log`) and the Islands views differ from the option-off run only in the swaying grass, at the level of a repeat run (`diff-set vu02_nort_before vu02_nort_after --noise vu02_nort_after vu02_nort_after2`; walls, sky and weapon identical).
- **Result:** changes over noise in every Islands and Field view and most interior views, small changes on Snow and none over noise in `int_ref_corridor`, `int_ref_mct`, `snow_distance`, `snow_ground_closeup`, `snow_overhang_light`. Cost +0.09 ms Islands, +0.29 ms Field (only the shadow rays), see `docs/BENCHMARK.md` "Visual upgrade budget". Captures: `~/renegade-captures/td-74dcb8/`.

## Clouds lit by the sun, own option (2026-12-25)

VU-03 of the visual upgrade (`docs/visual-audit.md` finding 5): the generated cloud layer rode on the volumetric fog option (default off, RT only) and, when on, looked worse than the painted dome: dark grey-blue blotches with hard, noisy edges on the orange Islands sunset, a bright busy pattern on the Field night sky.

- **Own option, with or without RT:** `CloudsOn` comes from `RhiEnhancement::CLOUDS` (`Clouds_On` in `Code/ww3d2/rhi/vulkan/vk_clouds.h`), set by `Create_Clouds` in `vk_weather.cpp` before the RT resources, with its own sampler (`CloudSampler`; `RtTextureSampler` exists only with RT). `OPENW3D_CLOUDS=0/1` overrides the option both ways. The noise picture and the sky shader need no RT scene. Cloud shadows on the ground stay in `rt_weather.comp` and so need ray queries (`Cloud_Shadows_On`); if that pass fails to build only the shadows and wet ground go, the sky keeps its clouds. Volumetric fog no longer brings clouds; fog on with clouds off shows the painted dome.
- **Lit by the sun:** `Cloud_Light` (CPU, once per sky draw) gives the colour of cloud the sun reaches and of cloud in its own shade from the level's sun colour (`SetSunColor`), the sun's elevation and the horizon colour: lit = sky * (1 - 0.75 d) + sun * 0.75 d, shade = sky * (1 - 0.30 d) + sun * 0.08 d, with d = 0 below the horizon rising to 1 at elevation 0.12. By moonlight the elevation is taken as below the horizon, so both sides are the sky colour and the clouds stay dim. `sky_clouds.glsl` shades the steps with these two colours (`tfactor`, `particle_ambient`) instead of the old cloud picture tints.
- **The grey-blue blotches** were the gaps: of the two old cloud pictures the first is left out, and the bare dome behind it is a flat grey-blue that the pictures tinted orange. By day the gaps now get the old pictures' tints (`cloud_warm` towards the sun, `cloud_cold` away, passed in `bump_matrix[0..1]`, which the sky draw does not use otherwise) over 90 % of the dome (`CLOUD_GAP_FILL`). At night the gaps stay open, so the stars show.
- **Softer, finer:** density rises over a wider band of the field with a smoothstep (0.42 instead of a linear 0.26), one finer noise octave (57 m tile) adds wisps at the edges and fades by mip level where a pixel is larger. The per-pixel start of the nine steps moves by at most half a step instead of a full one: the full step showed as a diagonal hatch the upscaler did not average away. Twelve steps looked almost the same and cost 0.14 ms more.
- **Night sparser:** `Cloud_Cover` multiplies the level's cover by 0.6 under moonlight (in `SetWeather`, so the sky, the cloud shadows and the sun's glare agree).
- **Toggle and default:** `--clouds on|off`, INI `Clouds`, checkbox "Sunlit clouds" on the Visual upgrade tab (restart); default on.
- **Result:** changes over noise in every Islands and Field view and in the Snow views with sky; none in the closed interiors. Non-RT: the clouds now appear without ray tracing (`Clouds: on (shadows on the ground off)` in `vulkan.log`), the same sky as with RT minus the cloud shadows. Cost +0.50 ms Islands, +0.51 ms Field: `weather` 0.11 ms (cloud shadows), the rest the cloud shader on the sky pixels (`world raster` 0.56 vs 0.19 / 0.72 vs 0.33), well above the audit's 0.15 ms estimate, which left out the sky shading. Skipping the three sunward looks per step by moonlight saved nothing measurable on Field (kept: it costs nothing either). Captures: `~/renegade-captures/td-14b41c/`.

## Clouds: defined against the sunset, no streaks (2026-12-26)

Compared with the 2026-12-24 release (`showcase_orig` vs `showcase_new`), the Islands sky looked pale, low in contrast and streaky. Not a regression of old code but the changed default above: the release drew the painted cloud pictures (the generated clouds came only with volumetric fog, default off), main draws the generated clouds by default. Their look is fixed, the default stays on.

- **Streaks:** the nine steps through the layer sampled noise finer than a step's length along the view, so the same grain showed again in every step, shifted: horizontal echoes and a hatch at the edges. The noise is now filtered over the whole step length (`CLOUD_STEP_FILTER` 1.0, was 0.15), and the per-pixel start jitter is 0.2 of a step (`CLOUD_JITTER`, was 0.5).
- **Washed out:** the clouds were mostly lit by the sun's colour, a pale cream barely apart from the orange sky. Now the shade side is darker and greyer (`CLOUD_SHADE_DIM` 0.55, was 0.30; `CLOUD_SHADE_GREY` 0.35 in `Cloud_Light`, both by day only), the sun dims faster through the cloud above a step (`CLOUD_SELF_SHADE` 2), and a thick base seen from below gets 0.3 of the sun (`CLOUD_BASE_LIT`): dark bellies, lit flanks and edges. The shade colour takes 8 % of the horizon colour instead of 20 %. Cloud edges rise over a band of 0.28 of the field (`CLOUD_EDGE`, was 0.42).
- **Sun's halo:** the clear sky between the clouds was filled in the cloud draw, which comes after the engine's sun halo (`SkyClass::Render`: cloud picture 0, sun halo, cloud picture 1, sun disc), so the fill covered the halo. By day the first cloud picture now draws the clear sky (`CloudSkyDraw::CLEAR`, `sky_clouds.glsl` mode `fall[1].z = 2`) and the halo glows over it; the cloud draw only adds the clouds. At night the first picture is still left out (stars). The mapping is `Cloud_Sky_Draw` in `vk_clouds.h` (tests in `CloudsTests.cpp`).
- **Result:** clouds read as grey, sun-rimmed shapes on the orange sky in every Islands and rain view; the rain view's streaky bands are gone. Field's night sky barely changes. Cost on the Islands bench (45 s, own settings, 2293x960): `world raster` 0.96 vs 1.02 ms, frame 8.15 vs 8.23 ms (the coarser mip levels are cheaper; within run-to-run noise). Captures and side-by-sides (release, main, fix): `~/renegade-captures/td-eb0c65/`.

## Clouds: blue noise steps and soft high streaks, no stripes (2026-12-27)

User report: the Islands sky showed stripes and horizontal streaks, like the beach sand before its tile was fixed. The installed release and main with `--clouds off` show a clean sky on the same views, so it is the generated cloud layer (`sky_clouds.glsl`), not the HD sky textures. Two causes, isolated by switching parts of the shader off:

- **Horizontal streaks under the clouds:** the nine steps through the layer started at most a fifth of a step apart per pixel (`CLOUD_JITTER` 0.2, from interleaved gradient noise; lowered from a full step because that noise's diagonal hatch showed). The steps undersample the layer, so each cloud edge showed nine times, stacked. **Fix:** the start moves over a whole step (`CLOUD_JITTER` 1.0, `vk_clouds.h` `CLOUD_MARCH_JITTER`) from the smoke's 64 x 64 blue noise tile (`vk_blue_noise.h`), moved on by the golden ratio every frame with a temporal upscaler (`fall[1].w`), the same as the smoke march ("Volumetric smoke: blue noise march offset, no stripes"). The tile is a 64 x 64 BGRA picture (`CloudBlue`, `Cloud_Blue_Texels`) made with the cloud noise and bound in place of the normal map (binding 3) for the cloud draw only (`sky_draw == 2`), read with `texelFetch`. With DLSS the stacked edges are gone with no visible grain; without an upscaler a fine, static grain at the cloud edges remains.
- **Diagonal rays in the clear gaps:** the high streaks (`veil`, blue channel of the noise, much finer across than along) were sampled at the pixel's mip level, so their finest lines stayed sharp; parallel in the world, they met in perspective as thin rays. **Fix:** blurred by 3.5 mip levels beyond the pixel (`CLOUD_VEIL_BLUR`; 2.0 still showed thin rays): soft, broad bands of high haze.
- **Result** (own INI, DLSS 67 %, `islands` entry and three extra sky views): the stacked edges and the thin rays are gone on every Islands view with sky, cloud shapes, colours and brightness unchanged; nothing else in the image changes. Cost not measured: one `texelFetch` per sky pixel and coarser mip levels for the streaks. Captures (release, main, the experiments, the fix; rendiff of the set against a noise pair): `~/renegade-captures/td-0d1e3e/`.

## Volumetric fog: near-player ramp and haze share (2026-12-26)

VU-04 of the visual upgrade (`docs/visual-audit.md` findings 4 and 6). The user kept volumetric fog an option, default off (`VolumetricFog` off, `VolumetricFogQuality` 2 in the INI, unchanged); only its look at quality 1 to 3 changes. The audit's risk for it: fog over distance lowers target contrast, so the density near the player is limited.

- **Near-player ramp:** `Fog_Density_Near` in `vk_volumetric_quality.h`, density x smoothstep from 0 at the eye to 1 at `FOG_NEAR_RAMP_M` (40 m); `rt_volumetric.comp` does the same with `smoothstep(0, NEAR_RAMP, t)` (specialization constant 6, `OPENW3D_VOLUMETRIC_NEAR_RAMP`). It thins only what veils: the extinction (transmittance of the scene) and so the ambient haze that replaces it. The light the medium scatters from the sun and the lamps uses the full density: a plain ramp also took away the glow at the snow cave opening and the little there is of shafts next to the player, which add light and do not hide a unit behind them.
- **Haze share:** `FOG_HAZE_SHARE` (0.6, specialization constant 7, `OPENW3D_VOLUMETRIC_HAZE_SHARE`). The level's FFP fog is already in the scene colour, so the full ambient in-scatter (fog colour x (1 - transmittance)) fogged the distance twice. Now only 0.6 of the veiled part is replaced by the fog colour; the rest keeps the scene colour (no darkening). Sun and lamp in-scatter are not scaled. Picked by eye against the Islands distance views, so the distance keeps a visible haze without the doubled fog; Task 7 (aerial haze) compares against it.
- **RT / non-RT:** RT only, as before (needs the RT scene for the shadow rays). Without ray queries nothing changes; VU-05 gives the haze there.
- **Result:** changes over noise in the outdoor views with distance (`islands_beach_n` 38 % of the pixels, `field_distance_haze` 36 %, `snow_agt` 23 %); the near ground is no longer veiled (sand in front of the player on `islands_beach_n`), the distance keeps its haze. Closed interiors and the Field lamp views unchanged (`field_obelisk` 0.03 %). What the audit hoped for from fog, distinct light shafts in the snow cave and halos around the Field street lamps, does not appear even at strength 6 and density x 3 (experiments in `~/renegade-captures/td-adc53b/experiments/`): the street lamps do not seem to reach the fog march at all, and in the cave the sun does not line up with the openings in these views. A follow-up issue covers both. Cost at quality 1: +0.29 ms Islands, +0.55 ms Field (`docs/BENCHMARK.md`, "Visual upgrade budget", not counted: default off). Captures: `~/renegade-captures/td-adc53b/`.

## Volumetric fog: lamp halos and temporal accumulation (2026-12-26)

Follow-up of VU-04: the Field street lamps showed no halo. Still an option, default off.

- **Why there was no halo:** the lamps are in `rt_lights` and the light grid (`OPENW3D_RT_LIGHTS_DUMP=1` logs them: lamp pairs at about 9 m height, range 2 to 8 m). The medium was the problem: 0.0013/m at C&C_Field scatters about 0.001 of an 8 m lamp.
- **Light medium:** what the sun and the lamps scatter towards the eye is integrated with a denser medium of its own, with its own transmittance (bounded light, the scene is not veiled by it): near a lamp up to `FOG_LAMP_HALO_DENSITY` (0.3/m) more, fading as (1 - (d/r)^2)^2 to none at r = min(lamp range, `FOG_LAMP_HALO_RADIUS_M` = 8 m); with the eye under cover (`Fog_Shaft_Cover`; until td-312051 a static-geometry ray straight up had to hit and the eye be in the sun's shadow, see "Volumetric fog: shafts with the eye in sunlight") the sun's medium is `FOG_SHAFT_BOOST` (20) x thicker near the eye, back to the thin one at `FOG_SHAFT_RANGE_M` (60 m). `vk_volumetric_quality.h` `Fog_Lamp_Halo_Radius`, `Fog_Lamp_Density`, `Fog_Shaft_Cover`, `Fog_Sun_Density`; specialization constants 8, 9, 12, 15. The first version (review rejected it) filled the whole range of every lamp with a flat 0.15/m: on C&C_Glacier_Flying next to the refineries the building lights' ranges cover the player, and the view got a flat grey veil (`snow_nod_ref` 99.8 % of the pixels above 8/255). Isolation runs: the lamp medium alone caused it, not the sun boost or the history. Capping the radius at 8 m (the Field street lamps reach 2 to 8 m, so they keep their whole sphere) brought that to 80 %, the fall-off from the lamp to 32 % with the contrast kept; the shaft condition on the sun's shadow is a guard for the same failure once cave roofs occlude.
- **Temporal accumulation (user decision 2026-12-26: like TAA, extra cost accepted):** one lamp is picked per march stretch, so with the denser medium halos turned into red and white fireflies wherever many lights overlap (behind the glass roofs). A third run of `rt_volumetric.comp`, the resolve, sits between the march and the upsample: per half-resolution cell it reprojects the cell's surface into last frame's view (this frame's clip -> last frame's clip in the push constants' matrix, view depth from column 4 of the inverse view-projection), reads `RtFogHistory` bilinearly with only the taps whose stored view depth matches (`Fog_History_Match`, 5 % + 0.1 m; sky with sky), clips that history to this frame's 3 x 3 neighbourhood mean +- `FOG_HISTORY_CLIP` (2) sigma (flashes, lights switched on) and blends with `Fog_History_Weight`: the plain average while it fills, then `FOG_HISTORY_ALPHA` (0.04, about 25 frames). History image: half-res cells on its left, view depth and frame count on its right (two images, ping-pong). It is reset when a frame is skipped or the render size changes. With the history the march noise changes every frame, also without a temporal upscaler. `OPENW3D_VOLUMETRIC_TEMPORAL=0` turns it off. Alpha 0.08 still left red speckle behind the glass roof after 30 frames; 0.04 removed most of it; a wider clip (4) changed nearly nothing.
- **Snow cave shafts:** not part of this change. The cave roof does not block the RT sun (forcing the boost lights the whole cave volume), so shafts cannot form until it occludes in the TLAS (own td issue).
- **Result:** halos around the Field street lamps and the lit glass roofs, clearly visible (`field_obelisk`, `field_wf_exterior`); snow views keep their contrast with a halo at their lamps (`snow_nod_ref` 32 %, `snow_gdi_ref` 13 % of the pixels above 8/255, mostly the glow next to lamps), effects change around the lamp next to the blast. `diff-set` before vs after (before = this build with the history, the light medium and the shaft boost off by environment, i.e. the parent commit's shader; both with `--capture-preroll 30` so the history fills): `field_wf_exterior` 44 % of the pixels above 8/255, `field_obelisk` 7.5 %. Cost +0.21 ms of fog at DLSS 67 % (`docs/BENCHMARK.md`, "Volumetric fog lamp halos and history"). Not checked: ghosting with a moving camera (all captures are still cameras). Captures: `~/renegade-captures/td-e3b8a4/` (final images and reports in `rework/`).

## Volumetric fog: shafts with the eye in sunlight (2026-12-26)

After the Glacier cave roof became a static occluder (td-9cfedc), `snow_obelisk` showed shafts with fog on, `snow_overhang_light` and `snow_agt` none.

- **Cause:** at both views the eye stands in sunlight under the big roof openings (the sun is nearly overhead, -0.06 0.42 0.91), so the old cover test (a static ray straight up hits and the eye is in the sun's shadow) said "not covered". The straight-up ray did hit; the guess that it passed through a roof hole was wrong. A diagnostic build (cover and sun tests painted per view) gave: share of the sky covered 0.87 to 0.97 in every snow view; sunlit share of the air around the eye 0.62 (`snow_overhang_light`), 0.50 (`snow_agt`), 0.25 (`snow_distance`), 0.19 (`snow_obelisk`), about 0 elsewhere.
- **Cover test now (`shaft_cover` in `rt_volumetric.comp`, `Fog_Shaft_Cover` in `vk_volumetric_quality.h`):** the 64 invocations of each march workgroup cast one cosine-weighted ray over the upper hemisphere (static instances, 120 m) and one sunlit test of a point in the air around the eye (Fibonacci sphere of directions, spread up to half `FOG_SHAFT_RANGE_M`, short of the first wall) each, summed in shared memory. The directions are fixed, so every workgroup and frame agrees (no seams, no flicker). Covered when at least `FOG_SHAFT_COVER_MIN` (0.75) of the sky rays hit and at most `FOG_SHAFT_LIT_MAX` (0.75) of the air is sunlit; the latter is the guard against the grey veil of a roof the sun gets past (td-e3b8a4: that air is nearly all sunlit). Workgroups outside the march's quarter of the image skip the rays.
- **Cosine weighting:** with uniform directions and 0.5 an open alley between tall walls on C&C_Field (`field_nod_shadow_corner`) counted as covered and got a haze (6 % of the pixels over 8/255). Cosine weighting makes the sky overhead count most: that alley lies between 0.5 and 0.7, `snow_overhang_light` between 0.7 and 0.85 (threshold sweeps), hence 0.75.
- **Eye in a shaft:** with the eye itself sunlit, the boost rises from x 1 at the eye to full at `FOG_SHAFT_EYE_CLEAR_M` (10 m) (`Fog_Sun_Density`): every view ray starts in the sunlit column the eye stands in. 0 and 4 m put more grey over the whole view and blur the column; 10 m gives the most defined column. With a shaded eye the medium is as before.
- **Result** (fog on, `--capture-preroll 30`; 3 preroll frames let the fog history of the previous view leak in): `snow_overhang_light` a bright column of light from the roof opening down into the cave, the lower view clear (85 % of the pixels over 8/255); `snow_agt` a light lift of the air (29 %, mean error 5.6) but no distinct shaft: the opening is straight above the eye and the view is horizontal; `snow_distance` the column under the overhang opening glows in the distance (1.5 %). The other snow views, Islands, Field and interiors: no change over noise. Cost +0.10 ms on the fog march (Field spawn 1.03 to 1.13 ms, snow cave 0.73 to 0.83 ms), only with fog on (default off). Captures: `~/renegade-captures/td-312051/`.

## Volumetric fog: shafts seen from the side (2026-12-27)

`snow_agt` showed only a light lift of the air, no shaft column.

- **Cause:** the sun is nearly overhead and `snow_agt` looks level and away from it. With the sun's Henyey-Greenstein phase (g 0.4) a shaft seen from the side (about 95 degrees) got a quarter of what one looked along towards the sun gets (`snow_overhang_light`), and a denser medium does not make up for it: an optically thick shaft is capped at sun x phase x strength (`SHAFT_BOOST` 200 only made the medium opaque within a few metres). A diagnostic build (sunlit share of points along each view ray) showed well defined sunlit columns in side views of the snow hall that rendered as a faint haze; in `snow_agt` itself the lit air in view is the column the eye stands in and the one under the opening above the AGT.
- **Phase of the shaft medium (`Fog_Sun_Phase`, spec constants 20 and 21, `OPENW3D_VOLUMETRIC_SHAFT_G` 0.2, `_SHAFT_GAIN` 3):** what `Fog_Sun_Density` adds above the veil under cover scatters `FOG_SHAFT_GAIN` x a flatter phase (`FOG_SHAFT_G`); the thin medium keeps g 0.4 (`FOG_SUN_G`), so the open air and the lamps are unchanged. Each march sample's sun share is weighted by the mix of its two media. A shaft seen from the side is about 4 x brighter, one looked along towards the sun about 1.9 x. g 0 (x 4.9 side, x 1.2 along) flattened the overhang's column into haze; a higher `_STRENGTH` alone brightened the lamp halos and blew out the overhang.
- **The boost stays in the enclosure (`Fog_Shaft_Span`, spec constant 22, `OPENW3D_VOLUMETRIC_SHAFT_ENCLOSURE` 3):** with the stronger shaft medium `field_wf_exterior` turned grey (mean error 18): the eye stands under a terrain bridge (its underside is back-face culled; cover 0.91, sunlit air 0.13), so it counts as covered, and the boost filled 60 m of moonlit open land. `shaft_cover` now also averages the distance of its sky rays' hits; the boost is full to `FOG_SHAFT_ENCLOSURE` x that distance (at most half `FOG_SHAFT_RANGE_M`) and fades to none at twice it. Measured: bridge 2.7 m (span 8 m), snow hall 38 to 48 m and Nod cave 11 m (both keep the full 30 m), interiors 5 to 14 m.
- **Result** (fog on, `--capture-preroll 30`, against the parent; before vs before2 is 0): `snow_agt` a column of light under the opening above the AGT and a lift of the air (mean error 16.6, 67 % of the pixels over 8/255); `snow_guard_tower` a vertical column it did not have (5.8); `snow_obelisk` a clear column from the opening down to the refinery (13.3); `snow_overhang_light` a brighter column with more haze in the lower view (35.2); side views of the hall a distinct diagonal shaft; `field_wf_exterior` 3.7 (3.3 % of the pixels, under the bridge); `int_barracks_e` 0.9 (sun through the door); Islands, the rest of Field and the interiors at noise. No extra rays: fog march 0.80 to 0.81 ms at the `snow_obelisk` camera (noise). Captures: `~/renegade-captures/td-70a487/`.

## Aerial perspective (2026-12-26)

VU-05 of the visual upgrade (`docs/visual-audit.md`): distance and height haze, so far rocks, hills and buildings fade into the sky's colour as in a modern military shooter, with and without ray tracing.

- **What it does:** one full-screen compute pass, `aerial_haze.comp` (`vk_haze.cpp`), on the HDR world image at render resolution, at the start of `Hdr_Resolve`: after the world raster and every ray traced pass, before bloom and tone mapping (so hazed distance blooms and is graded like the rest). Per pixel the world position comes from the depth buffer and the inverse world view-projection; haze = `1 - exp(-density * distance * exp(-falloff * mean height))` (`vk_haze.h` `Haze_Amount`), where the mean height is that of the view ray above a ground reference 2 m below the camera. The pixel is mixed toward the haze colour: the sky's horizon colour (`RhiWeather::horizon`; the device now asks for the weather while the haze is on, bit 4 of `WantsWeather`) plus sunlight scattered forward (`Haze_Forward`, a tight glow around the sun and a broad warm side), stronger and warmer toward a low sun, faded out below the horizon, 0.15 of it by moonlight (`Haze_Sun_Term`). Sky pixels (depth at the far plane) stay as they are: the sky already is the haze. The first-person weapon is too close to get any.
- **Toggle and default:** `RhiEnhancement::AERIAL_HAZE`, INI `AerialHaze`, `--aerial-haze`, on; Options > Visual upgrade "Distance haze" (restart). `OPENW3D_HAZE=0/1` overrides, `OPENW3D_HAZE_DENSITY` / `OPENW3D_HAZE_FALLOFF` tune, `OPENW3D_HAZE_DEBUG=1` shows the haze amount as grey.
- **RT / non-RT:** the same pass on both (it needs only depth and the HDR image). With HDR off there is no float image and no haze (the LDR path stays as it was). Frames in which the volumetric fog ran (`VolumetricInFrame`, set by `Rt_Volumetric_Pass`) skip it: the fog has its own haze share (`Aerial_Haze_Active(true, true) == false`).
- **Constants:** density 0.002 per metre (`HAZE_DENSITY`): 0.0015 read as barely there on `islands_beach_n`; 0.002 gives clearly hazed far rocks (0.33 at 200 m, 0.45 at 300 m, 0.86 at 1000 m) and keeps a soldier at 100 m readable (0.18, cap `HAZE_MAX_AT_100M` 0.25 in `HazeTests`). Height falloff 0.008 per metre (half density every 87 m: hill tops and high ground clearer). Sun scattering 0.6 at a low sun.
- **Result:** changes over noise in all outdoor views, strongest where there is distance (`islands_beach_n` 33 % of the pixels over 8/255, `islands_distance_haze` 27 %), the snow cave a little flatter and lighter (`snow_distance` 41 %, small per pixel: max 30/255), the Field night almost unchanged (the night horizon is about the colour of the far hills: `field_distance_haze` 1.3 %), interiors unchanged within a few levels (short distances). Non-RT gives the same differences. Cost 0.03 ms on Islands and Field (`docs/BENCHMARK.md`, "Visual upgrade budget"). Captures: `~/renegade-captures/td-9972a4/`.

## Forced options in the options screen (2026-12-26)

Task 2 of `docs/plans/2026-12-26-live-graphics-options.md`: an option set by a command-line flag or an environment variable can no longer be overwritten by the options screen.

- **Tracking:** `RhiForcedOptions` (`rhi_live_options.h`) holds the INI keys a flag set in `cUserOptions::Parse_Command_Line` (every enhancement flag, `--rt-*`, `--render-scale`, `--upscaler`, which also marks `RenderScalePercent` for `dlaa`, `--lit-decals`); `--hd-textures` is consumed earlier, so `HDTextures::Is_Set_By_Command_Line` answers for it. `cUserOptions::Is_Forced(ini_key)` adds the environment: the table's `env` column for enhancements, a small list for the RT options, fog quality, upscaler, render scale and HD textures (`Env_Forces`: set and not empty), and `OPENW3D_UPSCALER=dlaa` for the render scale. `--visual-defaults` marks nothing.
- **Dialog:** a forced control on the Enhancements and Visual upgrade tabs is disabled and shows the value of this run (`Rhi_Get_*`, or the environment value as the device reads it, `Env_Switch_On`); `On_Destroy` skips it, so the INI keeps the player's value and nothing is set (this also covers motion blur and depth of field, which used to be written over a flag). The volumetric fog combo is forced when either `VolumetricFog` or `VolumetricFogQuality` is.
- **Hint:** `IDC_FORCED_NOTE` "Greyed out: set by the command line or an environment variable." (German and French in `localtext.cpp`), visible only when the tab has a forced control. On the Enhancements tab it sits in the free rows right of Debris (x 92, y 190, two lines) instead of a new row: the page is 223 units tall and a page over 241 draws below the screen. On the Visual upgrade tab it is the row above the restart note (y 40). A static needs `WS_VISIBLE` in its resource style to render at all (`DialogTextClass::Render`), so the note has it and `On_Init_Dialog` hides it.
- **Checked:** menu shots with `--motion-blur on --hdr off`, `OPENW3D_RT_GI=0` (three greyed controls, forced values, hint), `OPENW3D_FILMIC=0` on the Visual upgrade tab, nothing forced (no hint); a run with `--ini` holding `MotionBlur=0` and `--motion-blur on` keeps `MotionBlur=0` after the screen closes while the other options are written. Captures: `~/renegade-captures/td-844eb8/`.

## RT indirect light by default (2026-12-26)

VU-06 of the visual upgrade (`docs/visual-audit.md`, finding 3): interiors lit by their doorways and lamps where ray tracing exists.

- **What it does:** two existing RT features now default on together. RT indirect light (`rt_gi.comp`, `RayTracedGI`) replaces the constant ambient term of dynamically lit surfaces (characters, vehicles, doors, the held weapon) with the light gathered from the scene. RT level relighting (`rt_relight.comp`, `RayTracedRelight`) replaces the baked vertex light of prelit level geometry with traced light (sun, the cell's level lights, one bounce), exposure-matched to the bake. GI alone was tried first and was not visible: only the held weapon changed (diff mean error at most 1.5 / 255), because walls and floors are prelit. User decision 2026-12-26: relighting on as well, GI at one ray under a temporal upscaler, the 3 ms budget may be exceeded if the look needs it (it was not, see the result).
- **Toggle and default:** INI `RayTracedGI` and `RayTracedRelight`, `--rt-gi` and `--rt-relight`, both on (were off); Options > Video "Ray traced indirect lighting" and "Ray traced level lighting" (restart). Without ray queries nothing changes (`RtEnabled` stays false). `OPENW3D_RT_GI`, `OPENW3D_RT_RELIGHT` override the strengths, `OPENW3D_RT_GI_SAMPLES`, `OPENW3D_RT_RELIGHT_SAMPLES` the ray counts, `OPENW3D_RT_GI_RANGE` the range.
- **RT / non-RT:** RT only. Non-RT is unchanged (VU-08 screen-space AO is the raster help there). With relighting on, `rt_lighting.comp` leaves relit pixels alone, so the sun shadow and AO rays shrink on interiors and part of the cost comes back (Field shadow rays 0.23 ms on vs 0.68 off).
- **Constants** (`vk_rt_defaults.h`): `RT_GI_STRENGTH` 1 and `RT_RELIGHT_STRENGTH` 1 (full replacement: the user rule is a clearly visible effect; the toggles protect readability); `RT_GI_RANGE` 30 m (crosses the barracks hall and refinery). Rays per pixel with a temporal upscaler: GI 1 (`RT_GI_SAMPLES_TEMPORAL`), relighting 1 (`RT_RELIGHT_SAMPLES_TEMPORAL`, was 2); without one 4 and 4. One relight ray against two measured 52-60 dB PSNR on the interior views under DLSS 67 % (mean error below 0.3 / 255) and saved 0.30 ms on Field.
- **Result:** changes over noise in every interior and Islands view. Doorway light lands on the barracks floor, the terminals light the wall behind them green, the refinery and War Factory rooms are much brighter (`int_wf_mct` mean error 74, texture detail kept), on Islands buildings cast soft shading on the sunlit grass. Cost Field +0.38 ms, Islands +0.20 ms RT time (`docs/BENCHMARK.md`, "Visual upgrade budget"); running total Field 2.98 ms. Captures: `~/renegade-captures/td-d10b34/vu06b/`.

## Sun shadow maps without ray tracing (2026-12-26)

VU-07 of the visual upgrade (`docs/visual-audit.md`): sun shadows for GPUs without ray queries, so the non-RT path gets the shadows of buildings, rocks, vehicles and soldiers that RT relighting and RT sun shadows give.

- **What it does** (`vk_shadowmap.cpp`, `vk_shadowmap.h`, `shadow.vert`, `shadow.frag`, `shadow_map.glsl`): the engine draws immediately, so there is no scene to render a shadow map from before the world. Every opaque, depth-writing world draw of the world camera (the RT scene's rule; shadow-only objects too, alpha-tested ones with their alpha test) is remembered as a caster; its vertices and indices are already in the frame's ring. When the world pass ends (`Shadow_End_World`, before `Rt_End_World`) the casters are drawn into a D16 2D array: three cascades over 150 m (practical split, lambda 0.7: 17 / 46 / 150 m; bounding spheres of the view slices, centres snapped to whole texels so edges do not shimmer), static casters in layers 0..2, dynamic casters (characters, vehicles, doors: CPU-skinned or dynamically lit and not level geometry, as `Rt_Instance_Class`) in 3..5, and a top-down layer of the static casters over the whole distance (layer 6). The next frame's world draws sample it in `ffp.frag` (3 x 3 taps of the hardware 2 x 2 comparison, normal offset 1.5 texels, slope-scaled raster bias, the last 10 % fading into the bake): the map is one frame old, the matrices take this frame's camera space to it, so only the casters lag by a frame, not the view.
- **Receivers, as the RT sun shadows** (same strength `RT_SHADOW_STRENGTH` 0.7 and floor `RT_SHADOW_FLOOR` 0.3): dynamically lit surfaces with the sun among their lights lose the sun's share of their light (`S N.L / (S N.L + 1)`, `S` from `Draw_Sun_Light`, now shared with `Rt_Record_Draw`). Prelit level geometry: the first version gave it only dynamic casters (the RT shadow rule, "the bake has the static shadows") and changed nothing visible: Islands' bake has no sun shadows of the buildings at all (the RT look gets them from relighting). So outdoors every caster shades it (`Shadow_Prelit_Blocked`). Under a roof the bake is the room's light and the roof would put the whole room into the sun's shadow (what `OPENW3D_RT_SHADOWS=2` did): there only dynamic casters count, where no static caster blocks the sun. "Outdoors" is up-facing (`Shadow_Outdoor_Facing`, world normal z 0.2..0.5) with nothing in the top-down layer more than 1 m above (`SHADOW_ROOF_MARGIN`); without the facing test the ceilings and the tops of the barracks walls, within a metre of the roof, went dark.
- **Kept static casters:** from inside a building the engine culls its roof, so the first interior captures had sunlit rooms with dark streaks from the doors. Opaque static casters are kept, as the RT scene keeps prelit instances: their positions and indices in buffers of their own (by content, `Geometry_Key`), their placements drawn every frame until 600 frames pass without them, culled per layer by bounding sphere. A geometry that gets a new placement on 8 frames in a row moves and is cast from the ring only (no trail of shadows). Cleared on level change; at most 256 MB.
- **Toggle and default:** `RhiEnhancement::SHADOW_MAPS`, INI `ShadowMaps`, `--shadow-maps`, on; Options > Visual upgrade "Shadow maps" (restart), now visible. `OPENW3D_SHADOW_MAPS=0/1` overrides (table env column), `OPENW3D_SHADOW_MAP_SIZE` sets the texels per side, `OPENW3D_SHADOW_DEBUG=1` logs casters once a second. While active, `HasRayTracedShadows` answers true, so the engine drops its projected shadows of dynamic objects and keeps the sun on objects across a shadow edge, as with RT shadows.
- **RT / non-RT:** only when RT sun shadows do not run (`Shadow_Maps_Active(option, RtEnabled && RtShadowMode != 0)`). With RT nothing changes: `ffp.frag` samples behind the specialization constant `SHADOW_MAPS` (pipeline key bit 1024), so the RT device builds the same pipelines as before; RT captures against a build of `main` differ by no more than two runs of `main` against each other (`islands_shadow_wall` 4.9 % vs 3.3 % of the pixels over 8/255, the grass sways). The descriptor set gained bindings 5 (map) and 6 (`ShadowState`), filled with a 1 x 1 dummy while off.
- **Constants and size:** 2048 per cascade up to a render height of 1080 rows, 4096 above (`Shadow_Map_Size`; at 2048 the seven layers take 56 MB, at 4096 224 MB). Caster reach 200 m toward the sun beyond each sphere.
- **Result:** non-RT, before against after: building shadows on the grass and the shaded sides of backlit buildings and cliffs on Islands (`islands_wf_exterior` 11.4 % of the pixels over 8/255, `islands_nod_ref` 7.2 %, `islands_sky_sun` 13.5 %), wall and tower shadows on Field (`field_shadow_wall` 9.1 %, moon shadows at night), interiors nearly unchanged (`int_ref_*` identical; barracks 0.8-2.6 %: the yard seen through the door and a thin line at the door frame). Cost +0.10 ms Islands, +0.21 ms Field without RT (`docs/BENCHMARK.md`, "Visual upgrade budget", not counted). Captures: `~/renegade-captures/td-3e0f86/`.
- **Trees:** the crowns of `vk_trees.cpp` (own pipeline, never through `DrawIndexedPrimitive`) cast as alpha-tested dynamic casters (`Tree_Shadow_Casters`, called from `Shadow_End_World`): `Tree_Draw` keeps each crown (mesh, placement, leaf picture, alpha reference) for 600 frames after its last draw, like its part of the RT scene, so a tree just out of view still throws its shadow into it; each frame it is drawn from its own buffer with this frame's lean (`Tree_Lean`, the same matrix as its trunk), culled per layer by bounding sphere (`Shadow_Sphere_Reaches`, shared with the kept static casters). The few centimetres branches and leaves move in `tree.vert` are left out. Dynamic, not static: static casters also fill the top-down roof layer, and a crown there would count the ground under it as indoors and take its own shadow away. Trunks already cast through `DrawIndexedPrimitive`, leaned by `TreeSway` while they are drawn. Views of destroyed images are dropped from the kept crowns (`ShadowDeadViews`, `Tree_Shadow_Forget_Dead`). `OPENW3D_TREE_SHADOWS=0` leaves the crowns out (A/B captures).
- **Grass and scatter (2026-12-27):** the grass pass (`vk_grass.cpp`, `grass.frag`) and the scatter rubble (`vk_scatter.cpp`, `scatter.frag`) draw over the ground after the world draws, so in a wall's shadow they stayed bright and covered the shaded ground (`islands_nod_ref`, `islands_wf_exterior` without RT: the building shadow was gone under the grass). Both now sample the map as up-facing prelit receivers, like the ground they carry the baked colour of: `shadow_map.glsl` with `SHADOW_CLUTTER` defined gives `Shadow_Clutter_Factor` (normal offset along world up, no derivatives, same strength, floor, roof layer and fade as the ground). The grass layout gained bindings 3 (map) and 4 (`ShadowState`), and `GrassFrame.shadow.x` is 1 only when `Shadow_Clutter_Receives` (pass active, last frame's map valid, this frame's state for the world camera written; `Device::Shadow_Clutter_Descriptors`), so with RT shadows nothing changes. The vertex shaders pass the camera-space position (location 5). Non-RT before against after: `islands_nod_ref` 15.4 % and `islands_wf_exterior` 16.4 % of the pixels over 8/255 (the building shadows now lie on the grass), sunlit grass unchanged apart from sway. Captures: `~/renegade-captures/td-47e154/`.

## Grass, water and rain on the game clock (2026-12-26)

`Device::Rt_Wave_Time` (grass sway, trees, water waves, rain and puddles, waterfalls, trace aging, the RT water constants) ran on a `steady_clock` started at the first call, so two capture runs of one build with the same fixed game time differed on every grass and water view by their load time (1 to 3.4 mean error, 4 to 19 % changed pixels on Islands).

- It now returns the game time the engine already hands the fire and the smoke (`SetEffectTime`, from `BlastEffects::Submit` each combat frame), wrapped every hour like before (`vk_wave_time.h`, `Wave_Time`, tested in `ww3d2_wave_time_tests`). The same game time gives the same picture in every run.
- Before any game time exists (`FireTime` 0, menus before the first level) the wall clock still drives it.
- Side effect: grass, water and rain stand still in a pause, like the fire and smoke already did. Trace aging only adds positive steps under a second, so the clock jumping at a level change does not break it.

## Live options: apply path and flag-only options (2026-12-26)

Task 3 of `docs/plans/2026-12-26-live-graphics-options.md`: the device entry point that applies changed graphics options between frames, the options that need no resources of their own made live, and a test hook plus `rrtest.py live-check` to verify each option.

- **Device:** `RhiDevice::ApplyOptions(RhiApplyResult &)` (no-op default) and `PendingOptionsRebuild()`; Vulkan `Device::Apply_Options` in `vk_options.cpp`. It computes `Live_Rebuild_Set(AppliedOptions, Rhi_Current_Option_State(), RayTracingSupported)`; 0 logs `options: apply skipped`. Otherwise `End_Rendering`, `Flush_And_Wait`, `vkDeviceWaitIdle`, then the group table in bit order (all entries empty in this task: `options: group 0x... not live yet`; Tasks 4-6 fill them, each returning `bool`), `Read_Option_Flags`, and for `REBUILD_HISTORY` `Invalidate_Histories` (as `Reset` does: scene targets, motion, histories destroyed deferred so their Ensure checks re-create them, which re-evaluates `SceneStorage`; `HistoryValid`, `HavePreviousCamera`, `RtReservoirValid` false). `AppliedOptions` is taken at the end of `Create_Draw_Resources` and after each apply. The log line `options: applied groups 0x.. failed 0x.. in <ms> ms, gpu bytes <VMA allocationBytes>, images <n>` uses a new `LiveImages` counter (`Create_Image` +1, every `vmaDestroyImage` now goes through `Destroy_Vma_Image` -1).
- **Flags:** `Read_Option_Flags` reads smooth silhouettes (`OPENW3D_PN`), filmic (`Read_Filmic_Flag`, `OPENW3D_FILMIC`) and, once the RT pipelines exist, `Read_Rt_Option_Flags` (shadows, AO and its strength, reflections, GI, relight, each with its environment override as before) and `RtEnabled = Rt_Enabled_Wanted()`. `Create_Rt_Resources` and `Create_Draw_Resources` call the same functions, so start and apply read identically. `FilmicOn` is now read before the HDR early return, so HDR turned on later finds it. Bump strength, ground detail and soft particles followed with their groups (Task 5, `Read_Surface_Flags`, section below).
- **Game side:** `Commando/liveoptions.h/.cpp`: `LiveOptions::Request_Apply`, `Apply_Pending` (main loop right after `Apply_Pending_Resolution`: if the device reports a non-empty rebuild set, one frame of "Applying graphics settings..." via `Draw_Wait_Message`, extracted from `CombatManager::Unload_Level`, then `DX8Wrapper::Apply_Options`, then `WW3D::_Invalidate_Textures` for `REBUILD_TEXTURES`), `Last_Result`, and `Set_Option(ini_key, value)` / `Get_Option` (cUserOptions value plus `Rhi_Set_*`, keys case-insensitive) for the hook and later for the options screen (Task 7).
- **Test hook:** with `OPENW3D_CAPTURE_SEQUENCE`, `OPENW3D_TEST_OPTION="<frame> Key=value[,...]"` sets and applies at that frame, `OPENW3D_TEST_OPTION_REPEAT="<count> <every>"` flips back and forth (leak runs); `OPENW3D_TEST_OPTION_INIT="Key=value,..."` sets start values in `Parse_Command_Line` after `--visual-defaults` and before the flags (an INI value would be ignored under `--visual-defaults`); `OPENW3D_CAPTURE_SEQUENCE_VIEW=1` fixes the camera at the first view from frame 2 and hides HUD, score lists, timer and messages (`RenderCaptureClass::Overlays_Hidden`), so frames of different game times differ only in the world.
- **live-check:** four runs per check (validation on, sequence `100 2 300`): toggle (before frame 100, change at 150, after frame 400), fresh and fresh2 with the new value, old with the old value, each with a private copy of `openw3d.ini` (`OPENW3D_CONFIG_INI`). `match` compares after with fresh against fresh/fresh2 noise; `visible` compares old with fresh (both frame 400): before/after also holds what moves between frames (mean 4.7, 22 % in a run that changes nothing). The leak run compares the third apply with the last of the same value (the first is logged before resources the new value creates on demand exist: GI +56 MB); growth there (GPU bytes over 1 % or any live image) is a leak only if GPU bytes or images also grew in more than half of the round trips (each apply against the one two before, same value), because a leak grows with every flip while the scene can step once and stay flat (`islands_shadow_wall` around flip 10, below).
- **Result** (`islands_beach_n`, `--upscaler dlss --render-scale 0.67 --visual-defaults`): every check `match`, 0 validation errors, applies 0.1-1.6 ms. Visible there: Filmic (9.3 mean, 75 % of the pixels), RT reflections (8.9, 29 %), RT relight (2.5, 16 %), render scale 67 <-> 100 (0.87), upscaler TAAU <-> NONE (1.1, 2.7 %). RT AO, GI and shadows show on close views (`--env OPENW3D_GRASS=0`, see below): AO on `islands_shadow_wall` 5.7 / 23 %, GI on `islands_shadow_wall` 0.8 / 2.9 %, shadows on `islands_gdi_ref` 0.66 / 1.8 %. Smooth silhouettes changes no Islands view visibly (at most 0.13 / 0.35 % on `islands_gdi_ref`). `Hdr 1 --from 1` and RT GI with `OPENW3D_RT=0`: `apply skipped`, no wait frame. 20 RT GI flips: no leak (751.6 -> 750.9 MB, images 121 -> 111).
- **Grass noise:** when these checks ran, grass sway and water waves ran on wall-clock time (`Rt_Wave_Time`), so views with near grass differed between any two runs by their load time (after/fresh up to 3.4 mean, 19 %, all grass); those checks ran with grass off. Fixed since: `Rt_Wave_Time` now follows the game time ("Grass, water and rain on the game clock" above), so later checks can keep grass on. Captures: `~/renegade-captures/td-9024bc/`.

## Live graphics options: resource groups rebuilt live (2026-12-26)

Task 4 of `docs/plans/2026-12-26-live-graphics-options.md`: HDR (with fire and the aerial haze), volumetric smoke, volumetric fog and its quality, dynamic and emissive lights, water with the weather pass, and clouds now change live. Builds on the apply path above.

- **Apply path:** `Device::Apply_Options` (`vk_options.cpp`) waits for the GPU, reads the option flags (`Read_Option_Flags`), runs the group table, reads the flags again, and re-makes the world pass targets and histories (`Invalidate_Histories`) for `REBUILD_HISTORY` or when a group switched the RT scene on or off (`RtEnabled` changed), so `SceneStorage` follows as after a fresh start. The first flag read is there for SSAO: it is made with the HDR resources and reads `RtEnabled` / `RtAoStrength` (RT AO wins).
- **Groups:** each rebuild destroys the group's objects (the device is idle), re-reads its options with their environment overrides, and makes them again through the same functions the start uses. `Rebuild_Hdr`: `Destroy_Hdr_Resources` (pipelines, haze, SSAO, bloom chain, `HdrOutput`; the images come back through `Hdr_Ensure`), `HdrOn = HazeOn = false`, `Create_Hdr_Resources`. `Rebuild_Smoke_Fire`: smoke pipeline and fire (`Create_Fire` follows HDR; the smoke pipeline's specialization reads `FireOn`). `Rebuild_Volumetric`: pipeline at the new quality, `RtFogHalf` and the fog histories destroyed deferred (re-made by their Ensure checks). `Rebuild_Dynlight`: the dynamic light pipeline, shared by dynamic and emissive lights. `Rebuild_Water_Weather`: the water pipeline and the weather pass (cloud shadows, wet ground). `Rebuild_Clouds`: the clouds' sampler and noise picture (`Destroy_Clouds`, split out of `Destroy_Weather`; `SetWeather` makes the noise again next frame). The ray traced features' option reads moved out of `Create_Rt_Resources` into `Create_Volumetric`, `Create_Smoke_Fire`, `Create_Dynamic_Lights`, `Create_Water_Weather`, called by both; without the RT pass layout (no ray queries) they leave everything off.
- **Order** inside one apply (the table is in dependency order, not bit order): CLOUDS before WATER_WEATHER (the weather pass is made for the clouds), HDR before SMOKE_FIRE (fire comes with HDR).
- **Rebuild set:** RT AO switched on or off now also rebuilds the HDR group (`Live_Rebuild_Set`), so SSAO takes over or steps back live.
- **Failure contract:** a create helper returns the enhancements that were wanted but could not be made (`Enhancement_Bit` mask); `Fail_Enhancements` switches each off with `Rhi_Set_Enhancement(which, false)`, sets `failed_enhancement[which]`, logs `options: <IniKey> could not be turned on; switched off`, and the group counts as failed. Fire without smoke failing stays off silently as at start (HDR is not switched off for it). Test hook: `OPENW3D_TEST_FAIL_GROUP=volumetric` makes the fog rebuild fail.
- **Test hook:** `OPENW3D_TEST_OPTION_THEN="<frame> Key=value,..."`, a second change at a later frame (Filmic on while HDR is off, then HDR on).
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, `islands_beach_n` unless named): every check `match` (after vs fresh at most 0.04 mean), 0 validation errors, applies 0.2-2.9 ms. Visible (old vs fresh): HDR 26.2 mean / 100 % both directions, Filmic turned on with HDR off then HDR on 9.2 / 73 % (the filmic look is there), volumetric fog 10.8 / 52 %, water 4.7 / 18 %, clouds 10.1 / 36 %, volumetric smoke 13.2 / 15 % and dynamic lights 3.5 / 12 % (C&C_Field `effects_fight`, blasts from frame 370), HDR with fire on the same view 8.6 / 54 %, emissive lights 0.65 / 1.9 % (C&C_Field `int_ref_mct`; nothing on `int_barracks_e` or the beach). Fog quality 1 <-> 3 rebuilds the pipeline (log shows the new step and ray counts) but changes no tested view visibly (at most 0.24 / 0.9 %): the temporal fog converges to nearly the same picture. Without ray queries (`OPENW3D_RT=0`) fog, dynamic lights and smoke: `apply skipped`; HDR still applies (smoke/fire group does nothing). Failure run: `options: VolumetricFog could not be turned on`, failed group 0x20, the after frame equals the fog-off frame. 20 flips: no leak (HDR 748.4 -> 747.8 MB, images 111 -> 101; fog 808.0 -> 807.3 MB, 124 -> 114). Captures: `~/renegade-captures/td-cdbcad/`.

## Live graphics options: bump maps, soft particles, grass and trees (2026-12-26)

Task 5 of `docs/plans/2026-12-26-live-graphics-options.md`: the four remaining resource groups below the upscaler change live. Same apply path, table and failure contract as the section above.

- **Surface flags:** `BumpStrength` (`OPENW3D_BUMP`), `GroundDetail` (`OPENW3D_GROUND_DETAIL`) and `SoftParticles` (`OPENW3D_SOFT_PARTICLES`) are read by `Read_Surface_Flags`, part of `Read_Option_Flags`, so the start and every apply read them the same way, before the groups run. `SoftParticles` is part of `Rt_Enabled_Wanted`: turning it on with no other RT feature switches the RT scene on, and the world pass targets are re-made as for any `RtEnabled` change.
- **`Rebuild_Traces_Rocks`** (`REBUILD_TRACES_ROCKS`, bump maps): `Destroy_Traces` / `Destroy_Rock_Resources`, then `Create_Traces` / `Create_Rock_Resources`. Traces already on the ground (tracks, trampled grass) are dropped; new ones follow the option. Pipelines in the main cache made with the old rock shader stay valid (a pipeline does not need its shader module afterwards). Bullet holes and decals are not part of this group and keep their kind.
- **`Rebuild_Relight_Pipelines`** (`REBUILD_RELIGHT_PIPELINES`, bump maps and the upscaler): the GI pipeline and the two relight pipelines are split out of `Create_Rt_Resources` into `Create_Relight_Pipelines` / `Destroy_Relight_Pipelines` (also used by the start and `Destroy_Rt_Resources`). Their specialization constants follow the options: the GI and relight ray counts follow the upscaler (fewer with a temporal one), the surface detail `RtRelightBump` follows `BumpStrength`. Without the RT layout (no ray queries) the group does nothing. If they cannot be made, ray traced GI and relighting are switched off (`Rhi_Set_Ray_Traced_GI/Relight(false)`) together with the bump maps.
- **`Rebuild_Particle_Lighting`** (`REBUILD_PARTICLE_LIGHTING`, soft particles): `Destroy_Particle_Lighting` / `Create_Particle_Lighting`. Lit particle pipelines in the main cache were made with the old particle layout and vertex shader: `Get_Pipeline` records their keys (`ParticleLitPipelineKeys`) and the rebuild destroys and drops them, so they are made again on their next draw.
- **`Rebuild_Grass_Trees`** (`REBUILD_GRASS_TREES`, grass): `Destroy_Tree_Resources` / `Destroy_Grass_Resources` (with the scatter state, as `LevelChanged` clears it: patches, places, cover, tiberium, tree meshes and sites), then `Create_Grass_Resources` / `Create_Tree_Resources`. Tufts, tiberium crystals and trees are placed again from the next draws. The textures' `BumpScale` and `Cracked` depend on `GrassOn` when a texture is named; the game reloads them after the apply (`REBUILD_TEXTURES`, `WW3D::_Invalidate_Textures`).
- **Failure test hooks:** `OPENW3D_TEST_FAIL_GROUP=traces`, `relight`, `particles` or `grass` make that rebuild fail (next to `volumetric`). Grass failure run: `options: Grass could not be turned on; switched off`, failed group 0x800, 0 validation errors.
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`): every check `match` (after vs fresh at most 0.03 mean), 0 validation errors, applies 0.2-4.1 ms (grass 3.5 ms; `WW3D::_Invalidate_Textures` only releases the textures, which reload on their next use through the texture loader, so the reload is not part of the hitch; 250 frames later the grass frame matches the fresh start). Visible (old vs fresh): bump maps `islands_cliff_rock` 7.9 mean / 44 % (rock relief and cracks), `islands_beach_n` 0.8 / 2.6 %; grass `islands_foliage` 10.4 / 36 % both directions (the beach view has no grass). Soft particles (C&C_Field `effects_fight` with the blasts of the smoke checks, also with volumetric smoke off): the live apply matches the fresh start, but on and off are bit-identical even between two fresh starts, so the feature itself shows nothing on this view; tracked as its own issue. Without ray queries (`OPENW3D_RT=0`) bump maps and soft particles apply without crash; bump maps on the prelit beach change nothing there (the surface detail on prelit ground comes from the RT relight). 20 flips: no leak (bump maps 817.6 -> 816.6 MB, images 143 -> 132; grass 795.1 -> 794.9 MB, 113 -> 112; soft particles 808.0 -> 807.3 MB, 124 -> 114). Captures and side-by-sides: `~/renegade-captures/td-a1d7f5/` (`sidebyside/`).
- **Known:** toggle runs sometimes crash at game shutdown after the captures (exit code 5, DataSafe security fault in `LookupTableMgrClass::Shutdown`, game side; also seen in the Task 3 and 4 runs). Tracked as its own issue.

## Live graphics options: sun shadow maps (2026-12-26)

The shadow maps stand in for RT sun shadows (`Shadow_Maps_Active(option, RtEnabled && RtShadowMode != 0)`), which was decided once in `Create_Shadow_Resources`. Now it follows the `ShadowMaps` option, the RT sun shadow switch and `RtEnabled` live.

- **Rebuild set:** new group `REBUILD_SHADOW_MAPS` (bit 14). A `ShadowMaps` flip rebuilds it (also without ray queries, the row does not need them), and so does `RayTracedShadows` on or off with ray queries (next to `REBUILD_FLAGS | REBUILD_HISTORY`).
- **`Rebuild_Shadow_Maps`** (`vk_options.cpp`): not in the group table but run after the final `Read_Option_Flags`, for `REBUILD_SHADOW_MAPS` or whenever `RtEnabled` changed (any group can switch the RT scene off, and with it the RT sun shadows). Sampler, layouts, shaders and caster pipelines are made at start whatever the option says, so only the decision changes: `Read_Shadow_Map_Option` (option plus `OPENW3D_SHADOW_MAPS`, split out of `Create_Shadow_Resources`), then `ShadowMapsActive`. The world pipelines already carry it in their key (bit 1024) and specialization (`SHADOW_MAPS`), so the next draws get matching ones from the cache. On a change the casters and kept static casters are dropped and `ShadowMapValid` cleared; going on, the map grows at the next `Shadow_End_World` and is sampled from the frame after; going off, it shrinks back to the 1 x 1 dummy (`Shadow_Ensure_Map(1)`, the full map freed deferred). Failure: shaders or layout missing at start, or `OPENW3D_TEST_FAIL_GROUP=shadowmaps`, switch `ShadowMaps` off (`Fail_Enhancements`).
- **Image count:** `Shadow_Ensure_Map` now counts its map in `LiveImages` (its deferred free already went through `Destroy_Vma_Image`, so every resize lowered the count by one), and `Destroy_Shadow_Resources` frees through `Destroy_Vma_Image`.
- **Result** (`islands_shadow_wall` unless named): `RayTracedShadows` 1 -> 0 (`islands_beach_n`) logs `options: sun shadow maps on`, group 0x4003, the map is made at 2048 next frame; `ShadowMaps` 1 -> 0 with `OPENW3D_RT_SHADOWS=0` logs `off`, group 0x4001. Both `match` (after vs fresh at most 0.11 mean), 0 validation errors, applies 0.3-0.7 ms. Not `visible` on these views (old vs fresh 0.16 / 0.34 mean): the level's static shadows are baked, the maps only add those of dynamic casters, and none stand in either view. 20 flips: GPU bytes alternate by the 56 MB map (962 <-> 904 MB), images 146 <-> 145; one step of +12 MB / +10 images around flip 10 shows the same in a control run flipping `Filmic` (963 -> 974 MB), so it is the scene, not the maps. The `rrtest` leak verdict first flagged both; since it also counts growing round trips (4 of 17 here, a real leak grows in all) both runs are `leak: false`. Captures: `~/renegade-captures/td-765f8c/`.

## Live graphics options: upscaler, DLAA, HD textures and lit decals (2026-12-26)

Task 6 of `docs/plans/2026-12-26-live-graphics-options.md`: the upscaler (none, TAAU, DLSS, FSR), DLAA, HD textures and lit decals change live. Same apply path as the sections above.

- **Streamline at start:** DLSS needs the Streamline interposer to see `vkCreateInstance`, so it cannot be loaded later. `Context::Create` now loads it whenever `sl.interposer.dll` is there (signature-checked as before), not only when DLSS or Reflex is asked for (`Streamline_Load_Wanted`, `rhi_live_options.h`). `OPENW3D_STREAMLINE=0` keeps the old rule. `vulkan.log` says which (`Streamline: loaded (loaded so DLSS can be chosen live)`, `(asked for)`, `not loaded (...)`). `Rhi_Streamline_Loaded()` (`rhi.h`) tells the game whether a switch to DLSS can be live (`Live_Upscaler_Possible`). Cost: see `docs/BENCHMARK.md`, "Streamline loaded without DLSS".
- **Upscaler switch** (`Device::Switch_Upscaler`, `vk_options.cpp`): before the groups, when the upscaler changed. The old upscaler's resources go (the GPU is idle): `Dlss_Free_Feature` (the DLSS feature, Reflex stays; the next `Dlss_Render_Size` sets the mode again) or `Fsr_Release_Context` (made again by the next `Fsr_Evaluate`). For DLSS the outcome comes from `Upscaler_Switch`: live; restart (Streamline not loaded at start: the frame falls back to TAAU as it does at start, the choice stays DLSS, `RhiApplyResult::restart_upscaler`, logged); failed (Streamline loaded but DLSS not supported, or `OPENW3D_TEST_FAIL_GROUP=dlss`: upscaler `TAAU`, `failed_upscaler`). The game shows the failure for `failed_upscaler` too (Task 7: the group mask alone does not carry it for DLSS).
- **`Rebuild_Fsr`** (`REBUILD_FSR`, first in the group table so a fallback to TAAU comes before the relight pipelines read the upscaler): `Fsr_Initialize` if FSR was not chosen at start; failure (no loader DLL, `OPENW3D_TEST_FAIL_GROUP=fsr`): upscaler `TAAU`, `failed_upscaler`, group failed.
- **History:** a render scale, DLAA or upscaler change already rebuilds `REBUILD_HISTORY` (`Invalidate_Histories`: `HistoryValid = false`, the scene and motion targets and histories re-made at the new size).
- **DLAA:** DLSS at 100 % is DLAA (`Dlaa_For`). `LiveOptions::Set_Option` sets `Rhi_Set_Dlaa` from it for `Upscaler` (with the INI render scale) and for `RenderScalePercent` (with the upscaler that runs, command line and environment included). The start path is unchanged (only `UPSCALER_OPTION_DLAA` or `--upscaler dlaa`), so `--render-scale` still wins over an INI 100 %; the picture is the same either way (`Mode_For_Scale(1)` is DLAA).
- **HD textures:** not part of `RhiOptionState`. `LiveOptions::Set_Option("HDTextures")` (also `HDTexturesOption`) calls `HDTextures::Set_Enabled` and, when the effective switch changed (no pack: nothing), asks the next apply for `REBUILD_TEXTURES` through the new `RhiDevice::RequestOptionsRebuild` (added to the apply set and to `PendingOptionsRebuild`, so the wait text and the apply log line cover it). The game then calls `WW3D::_Invalidate_Textures`; textures reload on their next use through the texture loader, so the reload is not part of the apply time.
- **Lit decals:** `DecalMeshClass::Set_Lit_Decals` at once in `Set_Option("LitDecals")`, no device work (`apply skipped`). Only marks made from then on follow it; existing ones keep their kind, as at start.
- **Result** (`--render-scale 0.67 --visual-defaults`, `islands_beach_n` unless named; visible = old vs fresh start, before the toggle vs after shows camera settling too): every check `match` (after vs fresh at most 0.58 mean / 0.4 %), 0 validation errors, applies 0.1-4.3 ms. FSR -> DLSS 4.3 ms (old vs fresh 1.09 / 1.9 %), DLSS -> FSR 2.6 ms, TAAU -> DLSS 0.8 ms (1.17 / 2.3 %), DLSS -> TAAU 1.8 ms, NONE -> TAAU 0.7 ms (1.95 / 6.8 %), TAAU -> NONE 0.8 ms (after vs fresh 0.00); DLAA on/off with `--upscaler dlss` 0.2 / 0.1 ms (1.27 / 2.1 %). HD textures on/off with DLSS on `islands_cliff_rock` 0.2 ms, old vs fresh 5.23 / 29 % (the rock goes from blocky to detailed), after vs fresh 0.03. Lit decals (`firing.views`, `OPENW3D_CAPTURE_FIRE` from frame 160, after the switch at 150): the holes in the wall's shadow are dark like the fresh start's instead of glowing white; the whole-frame metric stays in the noise (0.08 mean, the holes are a few hundred pixels), so `visible` is judged by eye (`LitDecals_on/sidebyside/crop_old_fresh_after.png`). `OPENW3D_STREAMLINE=0`, TAAU -> DLSS: `options: DLSS needs Streamline, which loads only at start ...`, the after frame is the TAAU picture (after vs a fresh DLSS start 1.15, as old vs fresh 1.17), no crash. Failure run (`OPENW3D_TEST_FAIL_GROUP=fsr`, TAAU -> FSR): `options: FSR could not be loaded; upscaler TAAU`, failed group 0x2000, 0 validation errors. 20 flips: no leak (DLSS <-> FSR 885.5 -> 883.8 MB, images 170 -> 158; HD textures 899.2 -> 892.2 MB, 156 -> 118). Captures: `~/renegade-captures/td-b7478d/`.

## Live graphics options: the options screen (2026-12-26)

Task 7 of `docs/plans/2026-12-26-live-graphics-options.md`: the Enhancements and Visual upgrade tabs apply their graphics options when the options screen closes, through the apply path of the sections above.

- **On close** (`DlgConfigEnhancementsTabClass::On_Destroy`, `DlgConfigVisualUpgradeTabClass::On_Destroy`): every live option whose control differs from its INI value goes through `LiveOptions::Set_Option` (INI value plus `Rhi_Set_*` or the game setter, DLAA from `Dlaa_For`), then `LiveOptions::Request_Apply()` once. Unchanged options are left alone (`Set_Live_Option_If_Changed`), so closing without a change gives `options: apply skipped` and no wait text, also when the renderer runs with other values than the INI (`--visual-defaults`, capture runs). Forced controls (command line, environment) write nothing, as before. The upscaler is set before the render scale, so DLAA follows the upscaler that runs.
- **Restart note:** only Reflex, raw mouse and DLSS chosen while Streamline was not loaded at start (`Live_Upscaler_Possible(upscaler, Rhi_Streamline_Loaded())`, then `OptionNotes::Restart_Option_Changed`); the upscaler combo shows "NVIDIA DLSS *" in that case. The `*` is gone from every live label (and from their German and French texts in `localtext.cpp`); the Visual upgrade tab lost its restart note (its forced note stays at y 40).
- **Failure message:** `LiveOptions::Apply_Pending` keeps `Apply_Failure_Shown(failed_enhancement, failed_upscaler)` (`rhi_live_options.h`, tested in `LiveOptionsTests`): a DLSS failure sets no group bit, so `failed != 0` is not the test. `OptionNotes::Think` takes it once (`LiveOptions::Take_Failure`) and shows "Could not turn on: <names>. It stays off." with the checkbox labels (`DlgConfigEnhancementsTabClass::Option_Name`, read from the dialog resource; "Volumetric fog" for the fog combo) and "upscaler (using TAAU)", in table order (`For_Each_Apply_Failure`). The INI keeps the player's choice.
- **Mid-match:** the in-game options close the same way; the apply runs at the main-loop safe point (`mainloop.cpp`, after the pending resolution change), on the client only. Nothing goes over the network.
- **Checked** (menu tour, `OPENW3D_CAPTURE_TOUR` clicks on the real dialog, private INI via `OPENW3D_CONFIG_INI`, captures in `~/renegade-captures/td-532fe6/`): main menu, HDR and Grass off: `applied groups 0x1c83 in 0.8 ms`, INI updated, no restart box; Reflex on: restart box, `apply skipped`; `OPENW3D_TEST_FAIL_GROUP=volumetric` and fog Medium: "Could not turn on: Volumetric fog. It stays off.", INI says on (same for Grass, German text); in a level (C&C_Field), RT GI and Volumetric smoke off: `applied groups 0x83 in 1.1 ms`, the frame changes (rendiff mean 5.98, 20.5 % of pixels).
- **Checked in a two-client LAN match** (2026-12-27, main `2ca27831`, captures, logs and the driver script in `~/renegade-captures/td-42671a/`, run `run3`): a listen-server host (`OPENW3D_NET_TEST=host`, `--ip 127.0.0.1`, `--capture-play 150`) and a client in a second game folder (`OPENW3D_NET_TEST="join 127.0.0.1:4848"`) on C&C_Islands, both with `OPENW3D_SECOND_INSTANCE=1` and a private INI with a 1280x720 window. The client turns HDR off at frame 750 and on again at 1350 (`OPENW3D_TEST_OPTION`, `OPENW3D_TEST_OPTION_THEN`): `applied groups 0x483 in 235.5 ms`, then `in 2.4 ms`, no validation error. The host's `OPENW3D_NET_TEST_LOG` lists the client's soldier every second from the join to the client's planned exit (31 s, no gap), the host applies nothing (`options:` absent from its log), and the bandwidth on both sides stays at the same level through both applies (the log's `out` value: host 7736 to 11728, client 5916 to 7308 over that stretch; no gap, no spike). The client's frames change with the toggle (rendiff mean 8.7 / 21.8 % off, 11.2 / 30.9 % on again, against 0.3 to 3.4 between frames with the same setting; the bloom of the purchase terminal it faces goes and comes back), and the HDR-on frames before and after the round trip differ by no more than the noise. What a two-instance run needs: the server binds to the preferred LAN adapter, so a join to `127.0.0.1` needs `--ip 127.0.0.1` on the host; both instances in fullscreen or borderless on one screen leave the client stuck before the main menu, so each gets a private `OPENW3D_CONFIG_INI` with `Windowed=1`, `Borderless=0` and a small size; the second game folder (symlinks to the first, its own exe copy) keeps the two `_vulkan.log` files apart. `rrtest.py lan-check` runs this check (`--option Hdr=0 --from 1` repeats run3).

## Live graphics options: full sweep and the live/restart split (2026-12-26)

Task 8 of `docs/plans/2026-12-26-live-graphics-options.md`: every live option checked again on one build (main `86cb354b`, cross build, RTX 5060 Ti, 3440x1440, `--upscaler dlss --render-scale 0.67 --visual-defaults` unless named), plus the options wired after the plan was written (aerial haze, SSAO, shadow maps, materials, detail textures, sharpening). Captures and verdicts: `~/renegade-captures/td-aa87fd/sweep/`, apply times in `docs/BENCHMARK.md`, "Live option apply times (2026-12-26)".

What applies when the options close and what still needs a restart:

| Option | Live | Rebuilt groups / reason |
|---|---|---|
| Bump maps | yes | `TRACES_ROCKS`, `RELIGHT_PIPELINES` |
| Smooth silhouettes, filmic, detail textures | yes | flags only (`REBUILD_FLAGS`; pipelines keyed by the flag come from the cache) |
| Soft particles | yes | `PARTICLE_LIGHTING` (part of `Rt_Enabled_Wanted`) |
| Volumetric fog and its quality | yes | `VOLUMETRIC` (quality only while the fog is on) |
| Dynamic lights, emissive lights | yes | `DYNLIGHT` |
| HDR | yes | `HDR`, `SMOKE_FIRE`, `HISTORY` |
| Water | yes | `WATER_WEATHER` |
| Volumetric smoke | yes | `SMOKE_FIRE` |
| Grass | yes | `GRASS_TREES`, `TEXTURES` |
| Clouds | yes | `CLOUDS`, `WATER_WEATHER` |
| Aerial haze | yes | `HDR`, `WATER_WEATHER` (haze is made with the HDR resources, the weather reads `HazeOn`) |
| Screen-space AO | yes | `HDR`, `HISTORY` (scene targets re-made for storage usage) |
| Shadow maps | yes | `SHADOW_MAPS` (also after any `RtEnabled` change) |
| Materials | yes | `FLAGS`, `TEXTURES` (RT reflection class set when a texture is named) |
| Motion blur, depth of field, sharpening (and its strengths) | yes | read every frame, no rebuild (`apply skipped`) |
| RT shadows, AO, AO strength, reflections, GI, relight | yes | `FLAGS`, `HISTORY`; AO adds `HDR` (SSAO), shadows add `SHADOW_MAPS`. Without ray queries nothing happens (`apply skipped`), as at start |
| Upscaler none / TAAU / FSR | yes | `HISTORY`, `RELIGHT_PIPELINES`, FSR adds `FSR` |
| Upscaler DLSS | yes if Streamline was loaded at start | the Streamline interposer must see `vkCreateInstance`; with `OPENW3D_STREAMLINE=0` or no Streamline DLL the choice is kept, TAAU runs, restart note |
| Render scale, DLAA | yes | `HISTORY` |
| HD textures | yes | `TEXTURES` (requested by the game, reload on next use) |
| Lit decals | yes | game setter, no device work; only new marks follow |
| Lens | no effect yet | the row is not wired in the renderer |
| Resolution, window mode, vsync, display HDR | restart (or the existing mode switch) | swapchain topic, out of scope of the plan |
| Reflex, raw mouse | restart | left as they were by this plan (spec decision 3) |
| Lighting mode (Performance tab, `PrelitMode`) | restart | outside this plan (not a renderer enhancement) |

- **Sweep, on direction** (option switched on mid-run, `rrtest.py live-check`): all 36 checks `ok`, after vs fresh start within the tolerance (at most 0.62 mean / 1.2 % over a noise of 0, the largest for SSAO and the upscaler checks, both temporal), 0 validation errors, applies 0.1 to 3.1 ms (HDR the largest). Visible over noise (old vs fresh start): HDR 25.9 / 100 %, effects view volumetric smoke 13.2 / 15.5 %, grass (`islands_foliage`) 11.7 / 36.5 %, bump maps (`islands_cliff_rock`) 11.0 / 52.8 %, clouds 10.4 / 37.9 %, volumetric fog 10.3 / 50.5 %, filmic 10.1 / 77.7 %, aerial haze 6.7 / 35.1 %, HD textures 5.2 / 28.9 %, water 4.7 / 17.6 %, materials (`islands_cliff_rock`) 4.1 / 4.4 %, dynamic lights (effects view) 3.4 / 12.6 %, detail textures 2.7 / 14.2 %, RT relight 2.0 / 11.6 %, upscaler TAAU from none 2.0 / 6.8 %, SSAO (`islands_shadow_wall`, `OPENW3D_RT_AO=0`) 1.4 / 4.9 %, render scale 67 -> 100 (DLAA) 1.3 / 2.1 %, sharpening 1.2 / 2.5 %, DLSS from TAAU 1.2 / 2.3 %, FSR from DLSS 1.1 / 1.9 %, emissive lights (`int_ref_mct`) 0.7 / 2.0 %. Lit decals by eye (`LitDecals_on/crop_old_fresh_after.png`: holes in the wall's shadow dark as in a fresh start instead of glowing white).
- **No visible change on the views used**, `match` still holds: RT shadows, AO, AO strength and GI on `islands_beach_n` (they show on close views, see Task 3 above); RT reflections on `islands_beach_n` (Task 3 saw 8.9 mean there with water off; with `--visual-defaults` the water is on and draws its own reflections, so the view has no other reflective surface; likely cause, not traced further); smooth silhouettes, shadow maps (`islands_shadow_wall`, RT sun shadows off: 0.35 / 0.8 %), volumetric fog quality 1 -> 3 (0.25 / 0.9 %), soft particles on the effects view, depth of field (0.22 / 0.2 %); motion blur (still camera, 0).
- **Off direction:** run in this sweep for aerial haze, SSAO and shadow maps (all `ok`, applies 1.2 / 1.4 / 0.4 ms); the other options were checked in the off direction by Tasks 3 to 6 on earlier builds, materials, detail textures, sharpening, motion blur, depth of field and AO strength not at all yet (td-882b4a).
- **Leaks:** 20 flips per group, `leak: false` for every group not leak-tested in Tasks 3 to 6: dynamic lights, water and weather, clouds, volumetric smoke, shadow maps, aerial haze, SSAO, materials (GPU bytes about 2 MB lower at the end than after the first flip, live images 176 -> 162 or equal). Tasks 3 to 6 covered RT GI, HDR, volumetric fog, bump maps, soft particles, grass, upscaler and HD textures.
- **Without ray queries** (`OPENW3D_RT=0`): RT shadows, AO, AO strength, reflections, relight and emissive lights toggled 3 times each: no crash, 0 validation errors, every apply `apply skipped` (no RT resources, no failure message). Tasks 3 to 5 covered RT GI, volumetric fog, dynamic lights, volumetric smoke, HDR, bump maps and soft particles.
- **Fresh-start regression** (`capture-set td-aa87fd_live_final` and `_noise`, all 7 entries): against the newest earlier set of the same settings (`td-6b402e_vu12_rt`, main `4536544d`, Islands only) every view is within 0.2 mean, except `islands_shore_water` (3.55, 11 %): grass on the slope is missing. With `OPENW3D_GRASS_PLANT_MS=0` the same build matches that set exactly in 9 of 10 views (`islands_distance_haze` 0.008), so the start path renders as before the live options work; the missing grass comes from the planting budget of "Grass planting spread over frames" (td-b206bc). `vu_base_rt` (main `167d0651`) is far off in every entry, as expected: the visual upgrades and `--visual-defaults` came after it. Noise between the two final sets: 0 except rain (6.3 mean, random drops) and firing (0.06).

## Screen-space AO without ray tracing (2026-12-26)

VU-08 of the visual upgrade (`docs/visual-audit.md`): ambient occlusion for GPUs without ray queries, so corners, wall bases, ceiling edges and the ground under overhangs darken as they do with the RT AO.

- **What it does** (`vk_ssao.cpp`, `vk_ssao.h`, `ssao.comp`, `ssao_blur.comp`, `ssao_apply.comp`, `ssao_common.glsl`): three compute passes on the upscaler's push-descriptor layout when the world pass ends (`Ssao_Pass`, after `Shadow_End_World`, before `Rt_End_World`, the haze and tone mapping). `ssao.comp` is a GTAO-style horizon search (the integration of XeGTAO) at half resolution (`Ssao_Size`, rounded up): per AO pixel 2 slices through the view vector, 6 taps per side (quadratic spacing, snapped to render pixel centres) find the highest horizon within 2 m, falling off over its outer 60 %; the visible arc between the horizons, projected on the normal from the depth, is the visibility. The radius in pixels shrinks with distance (`Ssao_Radius_Pixels`, at most 64 AO pixels; below one pixel no search). A 4 x 4 interleaved pattern rotates the slices; under a temporal upscaler it moves every frame. `ssao_blur.comp` is a 5 x 5 depth-aware blur (neighbours more than 5 % of the distance nearer or farther do not count), `ssao_apply.comp` a depth-aware bilinear upsample that multiplies the HDR world image in place by `max(1 - strength x occlusion, RT_AO_FLOOR)`, the RT AO's factor (`Ssao_Apply` = `Ao_Apply`). SceneColor gets storage usage while SSAO is active (as with RT).
- **What it is applied to:** as the RT AO (`rt_composite.comp`), the colour of what the depth shows, except its emissive share (since 2026-12-26, "AO spares emissive light" below). Sky pixels are skipped; blended effects drawn over a darkened wall are spared by the upscaler's reactive mask where one runs (`factor` mixed toward 1 by it); the HUD comes later. The first-person weapon is drawn with its own projection and the player's body is at the camera: no AO in front of 0.6 m, full from 1.2 m (`Ssao_Near_Fade`).
- **Foliage:** grass blades and leaves write depth. The first version treated every lawn as one deep crevice and took Islands' grass nearly black (`islands_gdi_ref` mean error 30.6). Pixels with a `GrassHeight` (blades > 0, leaves < 0) never occlude, and a grass pixel takes world up as its normal, so grass still darkens at a wall's base.
- **Dead zone:** a heightfield's gentle bends gave a few percent of horizon occlusion everywhere, which the strength turned into a dimming of all open ground (Islands beach sRGB 218 to 208). Occlusion below 0.1 counts as open, above it is rescaled to the full range (`Ssao_Occlusion`, `SSAO_OCCLUSION_DEAD_ZONE`): the beach and the sea are now unchanged, corners keep their darkening.
- **Toggle and default:** `RhiEnhancement::SCREEN_SPACE_AO`, INI `ScreenSpaceAO`, `--ssao`, on; Options > Visual upgrade "Screen-space AO", now visible. `OPENW3D_SSAO=0/1` overrides (table env column), `OPENW3D_SSAO_STRENGTH` and `OPENW3D_SSAO_RADIUS` tune, `OPENW3D_SSAO_DEBUG=1` shows the factor as grey. Live options (`rhi_live_options.h`): a flip rebuilds `REBUILD_HDR | REBUILD_HISTORY` (made with the HDR resources, as the haze; the re-made scene targets pick up the storage usage); the HDR group is live (Task 4 of the live options plan), so the change applies when the options close. Switching the RT AO on or off live rebuilds `REBUILD_HDR` too, so SSAO starts or stops with it (the activation is decided with the HDR resources).
- **RT / non-RT:** only when the RT AO does not run and HDR is on (`Ssao_Active(option, RtEnabled && RtAoStrength > 0, HdrOn)`; the LDR path has no float image to work on in place and keeps its look). With the RT AO the pass is not created ("Screen-space AO: off (RT AO runs)" in `vulkan.log`): RT captures with and without `--ssao off` differ by run-to-run noise only (PSNR 40-inf dB, mean error at most 0.6).
- **Constants:** `SSAO_RADIUS` 2 m (shorter than the RT AO's 4 m: a screen-space search only sees what is on screen, and long reaches draw halos around soldiers in front of far walls); `SSAO_STRENGTH` 2.0 (a 90 degree corner, horizon occlusion 0.3-0.5, goes to between 0.4 and the floor: clearly visible, the floor keeps a soldier there readable); 2 slices x 6 steps.
- **Result:** non-RT, before against after (noise reference: a second before run): changes over noise in every view; strongest in the interiors (`int_wf_mct` 15.9 % of the pixels over 8/255, `int_ref_mct` 15.7 %, `int_nodref_mct` 15.7 %, `int_ref_corridor` 13.0 %: ceiling edges, wall bases, under the terminals), wall bases outdoors (`field_shadow_wall` 11.2 %, `islands_shadow_wall` 7.6 %), small in snow (`snow_overhang_light` 1.0 %: the cave is mostly open ground). Cost +0.10 ms Islands, +0.37 ms Field without RT (`docs/BENCHMARK.md`, "Visual upgrade budget", not counted). Captures: `~/renegade-captures/td-56cfc8/` (side by sides in `side_by_side/`).
- **Left out:** ~~the AO darkens emissive surfaces in corners too~~: done, "AO spares emissive light" below.

## BLAS batch: scratch failure retries in smaller batches (2026-12-26)

All BLAS builds of a frame go into one `vkCmdBuildAccelerationStructuresKHR` with one scratch buffer sized to their sum (`vk_raytrace.cpp`, step 1). When that allocation failed, every BLAS of the batch was freed and erased, so the scene never referenced unbuilt structures, but the next draws queued the same batch again and it failed again on the same memory.
- **Change:** the decisions live in `vk_rt_blas_batch.h` (tests: `tests/ww3d2/RtBlasBatchTests.cpp`). On a failed scratch allocation the static builds of the batch stay in `RtPending` (their `RtBlas` entry keeps no AS and `Address = 0`, so step 2 does not instance them) and `RtScratchBudget` drops to half of what the batch asked for. The next batches take builds only while their scratch fits the budget; the first build of a batch always joins (one build can't be split), so a failing single build is dropped as before and the next draw queues it again. Dynamic (skinned) builds are built for their frame only: they always join and are dropped on a failure. A frame whose batch left nothing pending doubles the budget, and past 1 GB it is unlimited again.
- **Address only after recording:** `blas.Address` is now set when the build command is recorded, not when the AS object is created, so no failure path can leave an instanceable BLAS that was never built.
- **Order:** the build sizes are queried before the input buffer is made (the query ignores device addresses), so a build that waits for the budget allocates nothing.
- **No budget by default:** the largest level-start batch measured is 112 BLAS, 3553 triangles, 0.07 MB scratch (Field; `docs/BENCHMARK.md`, "BLAS batch at level start"), far below the 64 MB that would justify a standing per-frame budget. The budget only appears after a failure.
- **Switches:** `OPENW3D_RT_FAIL_SCRATCH=N` (test) fails the first N batch scratch allocations. `OPENW3D_RT_LOG=1` now logs every frame that builds static geometry or defers builds (up to 500 lines) besides every 120th frame, with the batch's scratch MB, deferred builds and the budget; skinned meshes build every frame and used up the 20 lines before a level had loaded.
- **Check:** Field with `OPENW3D_RT_FAIL_SCRATCH=3` under the validation layer (set up as in "World-phase boundaries: by-eye and validation checks"): three failed batches (112, 63, 40 builds), then the 105 static builds drain over frames 5 to 8 in halving chunks and the scene is complete by frame 9. The validation output has the same two message types as the run without forced failures, in the same numbers (`VUID-vkCmdDrawIndexed-None-07848`, td-46bb06; `InvalidImageLayout` of the shadow-map array, td-d2269b), and no message on acceleration structures.

## AO spares emissive light (2026-12-26)

Follow-up of "Screen-space AO without ray tracing": SSAO and the RT AO darkened the whole colour of a pixel, so terminal screens, wall panels and lamps in corners lost their own light with the AO meant for the ambient term (the plan's "applied to ambient/prelit light only, not to emissive").
- **How the share gets to the AO passes:** the HDR world image's alpha was written by the draws but never read (aerial haze, tone map, post and the RT passes only pass it through). Opaque world draws now write `1 - emissive share` there (`ffp.frag`, specialization constant 3 `AO_SHARE`, on for pipelines without blending whose colour format is `R16G16B16A16_SFLOAT`, i.e. the world image; decided from the pipeline desc alone, so pipeline manifests stay valid). Blended draws blend alpha with `ZERO, ONE` into that image and keep the share of the surface under them; nothing in the game blends with the destination alpha. Grass and trees write alpha 1 (share 0); the clear (alpha 0) reads as share 1 (sky, skipped anyway).
- **The share:** lit draws: `luma(emissive) / luma(emissive + ambient + diffuse)` of the vertex lighting before the clamp (`ffp_vert_body.glsl`), carried in the specular varying's alpha (`TA_SPECULAR` of a lit draw reads alpha 0 as before). Unlit draws of pictures named like lamps and screens (`Texture::Glow`, the emissive lights' name test) and opaque: share 1 (`DrawConstants::particle_params.w`). The glow of cracked Tiberium soil adds its part. Prelit (baked) light, the sun highlight and fog count as non-emissive, as before.
- **Applied:** `ssao_apply.comp` and `rt_composite.comp` (in place, i.e. the HDR path; the LDR copy path has no share) use `factor + (1 - factor) x share` (`Ao_Spare` in `vk_rt_defaults.h`, with `Ao_Emissive_Share`, `Ao_Share_Alpha`, `Ao_Share_From_Alpha`; tests in `tests/ww3d2/RtDefaultsTests.cpp`). The RT sun shadow term is unchanged.
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, interior and islands, before = the parent commit): RT: changes over noise only on screens and panels (`int_barracks_n` 7.0 % of pixels over 8/255, the big terminal and both wall panels; `int_barracks_far` 2.8 %, `int_nodref_mct` 1.7 %), walls, floors and ceilings unchanged, open Islands views bit for bit identical. Non-RT (SSAO): the MCT screen of `int_wf_mct` keeps its brightness where SSAO took its upper edge down; elsewhere mean error at most 0.03. Cost: one division per vertex and a few ALU per pixel, not measurable. Captures, crops and side by sides: `~/renegade-captures/td-bcf8db/`.
- **Left out:** ~~additive glow overlays drawn over a surface are still darkened with it where no temporal upscaler's reactive mask spares them~~: done, "Additive glow overlays spared without a reactive mask" below. ~~Other additive effects (explosions, muzzle flashes) over a darkened wall are still spared only by the reactive mask~~: done, "Other additive effects spared without a reactive mask" below.

## Additive glow overlays spared without a reactive mask (2026-12-27)

Follow-up of "AO spares emissive light": lamp flares and screen or panel glows drawn additively over a surface were darkened with the surface by SSAO and the RT AO unless a temporal upscaler's reactive mask spared them (the mask exists only with DLSS, FSR or TAAU).
- **How:** additive blends into the HDR world image (DESTBLEND ONE, op ADD, SRCBLEND ONE or SRCALPHA) blend the alpha with `ZERO, ONE_MINUS_SRC_ALPHA` instead of `ZERO, ONE` (`vk_draw.cpp`, `add_share`, decided from the pipeline desc alone). The fragment shader (`ffp.frag`, specialization constant 4 `ADD_SHARE`) writes the overlay's weight in alpha: the brightest channel of what it adds x 0.9 (the reactive mask's weight, `Ao_Overlay_Weight` in `vk_rt_defaults.h`). SRCALPHA pipelines turn into ONE with the shader multiplying by alpha, so the alpha is free for the weight. The complement of the share under the overlay shrinks by it (`Ao_Overlay_Alpha`), so `Ao_Spare` gives exactly `mix(factor, 1, weight)` on top of the surface's own share, what the AO passes do with the reactive mask (test in `tests/ww3d2/RtDefaultsTests.cpp`).
- **Which draws:** only non-particle draws whose picture is named as a glow, self-lit panel or halo (`Texture::Glow`, `SelfLit`, `Halo`; `DrawConstants::particle_params.w` = 1); other additive draws in those pipelines write weight 0 and keep the share under them. Explosions, muzzle flashes and other additive effects are left out on purpose: the alpha is also the bloom's glow weight (`vk_filmic.h`), and an explosion over a wall would then bloom with the glow gain ("explosion cores stay controlled"). Since then they are spared through an alpha raised instead of lowered, see the next section.
- **Bloom:** the spared flares also count as glow for the bloom, as lamps do.
- **With a temporal upscaler** both the mask and the share spare the overlay: `1 - (1 - factor)(1 - share)(1 - weight)^2` instead of one factor of `(1 - weight)`, a little more sparing on those pixels only.
- **Result** (`--upscaler none --render-scale 1 --visual-defaults`, RT AO, sets interior, field, effects and firing, before = the parent commit, noise = a second before run): only the console flares in the refinery and weapons factory change (`int_ref_corridor` 0.022 % of the pixels over 8/255, `int_wf_mct` 0.015 %, `int_ref_mct` 0.008 %), every changed pixel brighter (+25 to +29/255 on average); field, effects and firing at noise. Cost: one multiply-add per pixel of additive draws, not measurable. Captures, rendiff and 4x side by sides: `~/renegade-captures/td-82eb85/`.

## Other additive effects spared without a reactive mask (2026-12-27)

Follow-up of the glow overlays: explosions, muzzle flashes, tracers and every other additive draw over a surface were still darkened with it by SSAO and the RT AO where no temporal upscaler's reactive mask spares them. They could not lower the alpha as the glows do: the alpha is also the bloom's glow weight (`1 - alpha`), and an explosion over a wall would bloom with the glow gain.
- **How:** the same pipelines and blend (`ZERO, ONE_MINUS_SRC_ALPHA` on the alpha, `ffp.frag` `ADD_SHARE`); these draws are marked with `particle_params.w` = 2 and the shader writes their weight negated, so the alpha under them is multiplied by `1 + weight` (`Ao_Effect_Alpha` in `vk_rt_defaults.h`; the world image is a float target, nothing clamps the negative source alpha). The AO passes fold the alpha back above 1 (`ssao_apply.comp`, `rt_composite.comp`, `Ao_Share_From_Alpha`: share `= min(|1 - alpha|, 1)`), the bloom keeps reading `clamp(1 - alpha)`.
- **Result of the encoding:** over a surface without emissive light (alpha 1) the share becomes exactly the weight, what the AO passes do with the reactive mask; several layers spare at least as much as masks in a row. A fully self-lit surface (alpha 0) stays at 0, fully spared and full glow. The glow weight never rises (tests in `tests/ww3d2/RtDefaultsTests.cpp`). A partly self-lit pixel whose alpha passes 1 is spared a little less and glows less under the effect.
- **Rejected first try:** moving the alpha towards 2 (blend constant per draw) instead of multiplying. The console screens' animated overlays (dynamic meshes, not prelit, over self-lit screens with alpha near 0) pushed those screens' alpha through 1: they lost their bloom glow and went visibly darker (`int_wf_mct`, `int_ref_corridor`). The multiply leaves alpha 0 where it is.
- **Which draws:** every additive draw (DESTBLEND ONE, blending on) not already marked as a glow overlay, only without object motion attached (no reactive mask) and with SSAO or the RT AO on (`vk_draw.cpp`). With a temporal upscaler the mask alone spares them, as before.
- **Result** (`--upscaler none --render-scale 1 --visual-defaults`, RT AO, sets interior, effects and firing, before = main): the refinery and weapons factory consoles change (`int_ref_corridor` 0.13 % of the pixels over 8/255, `int_wf_mct` 0.11 %, `int_ref_mct` 0.07 %): the overlay's haze over the screens' dark part is no longer darkened away (no more hard edge where the self-lit part starts), the partly self-lit part is a little dimmer. Effects (explosions in the open, little AO there) and firing at noise. Cost: one negation per pixel of additive draws. Captures, rendiff and side by sides: `~/renegade-captures/td-2d7c16/`.

## Verification

`tests/render/rendiff.py` against `captures/baseline_d3d9_v2/<map>` (5 maps × 8 views).
- They were recorded with the match clock pinned.
- A second run is pixel-identical on all 40 images, so the capture is deterministic.
- They replace `baseline_d3d9`, which was recorded from the renderer before the RHI change. It
  differs from v2 only in the clock text. Every step must
yield **0.000 mean error** on D3D9. Vulkan (Phase 2) will be judged by the same harness with
tolerances.

## RT water by default (2026-12-26)

VU-09 of the visual upgrade (`docs/visual-audit.md`): the RT water (reflections, refraction, waves, shore foam) and what comes with the Water option (waterfall sheets, wet ground in rain) on by default where ray tracing exists.

- **What it does:** no new code path. `RhiEnhancement::WATER` defaults to on in the enhancement table (`rhi_enhancements.h`), so new installs, `--visual-defaults` and the INI default get the existing `rt_water.comp` pass ("RT water", "Waterfalls" and "Wet ground" above).
- **Toggle and default:** INI `Water`, `--water`, Options > Video "RT water"; on (was off). `OPENW3D_WATER=0/1` overrides, `OPENW3D_WATER_WAVES` and `OPENW3D_WATER_CLARITY` as before. An existing INI keeps its `Water` value.
- **RT / non-RT:** RT only. `WaterOn` is read in the RT setup, so without ray queries it stays false: no water pass, no waterfall shading, no wet ground, and the picture is the same bit for bit (`OPENW3D_RT=0` Islands before/after: mean error 0.000 in all ten views). The table row keeps `needs_ray_query` false because VU-12 (raster water) will add a non-RT path under the same toggle. With the RT lighting items already on by default, the RT scene is built every frame anyway, so the water adds no scene cost.
- **Constants:** unchanged (waves 1, clarity 4 m, Fresnel F0 0.02 capped at 80 %).
- **Result:** changes over noise where water is in view. `islands_shore_water` (mean error 8.3): the rocks and the far island reflect in the sea, the shore gets a foam line and clear shallow water instead of the flat scrolling texture. `islands_beach_n` (4.4): the far sea reflects the rocks and the sunset sky, the near channel keeps its texture look. Small changes in the other Islands views with water in the distance. Cost Islands +0.34 ms (water pass 0.14 ms, the rest CPU in draws +0.36 ms, see `docs/BENCHMARK.md`), Field 0.00 (no water at the spawn); running total Islands 1.76 ms, Field 2.98 ms. Captures: `~/renegade-captures/td-38ee02/`.

## Sharpening: Clarity and CAS (2026-12-26)

The picture looked soft out of the box; the user ran the game through vkPost with Clarity.fx (local contrast) followed by CAS to fix that. The renderer now has the same two steps built in, so no external layer is needed and the HUD stays untouched.

- **What it does:** two steps on the finished world image (`vk_sharpen.cpp`, CPU reference and constants in `vk_sharpen.h`, tests `tests/ww3d2/SharpenTests.cpp`). (1) Clarity: the luma is blurred at half resolution with a separable Gaussian (`sharpen_blur.comp`, 7 taps per side 2 half-resolution pixels apart, sigma 3.5 taps, a radius of about 28 output pixels); each pixel is then Hard Light blended with the grey layer `0.5 + (luma - blur) / 2`, the darkening side pushed further by a smoothstep boost (dark intensity 0.40, light intensity 0), only in the luma range 50..205 of 255 with soft edges, at strength 0.40. (2) Contrast Adaptive Sharpening (AMD FidelityFX CAS, MIT, the non-scaling 3x3 filter: soft min/max over cross and diagonals, lobe `-1 / mix(8, 5, sharpness)`) at sharpness 0.45. Both run in `sharpen.comp` in one full-resolution pass: each 8 x 8 group computes the Clarity of its pixels plus a one-pixel border once into shared memory and runs CAS from there, so there is no full-resolution intermediate image. Written from the published algorithms, no ReShade shader code.
- **Where:** the last step of `Post_Process` (`vk_post.cpp`), after the HDR tone map, after the upscaler (TAAU, DLSS, FSR) and after depth of field / motion blur, before the HUD phase. The image there is display-referred 0..1 with HDR on or off, so the pass is the same in both cases (as vkPost, which works on the swapchain image). Without a temporal upscaler and with a render scale below 100 % it runs at the render resolution before the bilinear blit to the back buffer.
- **Toggle and defaults:** `RhiEnhancement::SHARPEN`, INI `Sharpen`, `--sharpen on|off`, Options > Configuration > Visual upgrade "Sharpening", on by default; `OPENW3D_SHARPEN=0/1` overrides. Strengths: INI `SharpenStrength` (CAS sharpness in percent, default 45) and `ClarityStrength` (percent, default 40), 0 turns that step off; `OPENW3D_SHARPEN_STRENGTH` / `OPENW3D_CLARITY_STRENGTH` override them. Everything is read every frame, so the options apply live without a rebuild (`Live_Enhancement_Rebuild` returns 0). Options dialog: the "Visual upgrade" tab has two sliders (0..100 %), "Sharpen strength" (CAS) and "Clarity strength", under the Sharpening checkbox; they apply live when the options close. Forced by the environment variable they are greyed out and show the percent this run uses (`Sharpen_Effective_Percent` in `vk_sharpen.h`, shared with `Sharpen_Pass`).
- **FSR:** with `OPENW3D_FSR_SHARPNESS` set, FSR's own RCAS already sharpens, so CAS is skipped under FSR and Clarity still runs (`Sharpen_Cas_Runs`).
- **Checks:** `OPENW3D_SHARPEN_SPLIT=0.5` leaves the left half of the image unsharpened, a side by side in one frame. With RT profiling (`OPENW3D_RT_PROFILE`) the pass has its own row `sharpen` (the row `resolve+upscale` before it holds everything since the previous mark).
- **Result:** clearly visible in every view: texture detail on rock, walls and ground is crisper, rock relief and crevices darker and deeper, grass blades separate. Off against on: mean error 0.3 to 4.3, up to 23 % of pixels changed by more than 8/255 (`islands_foliage`), most on Islands and Field, least on snow and in interiors (the blend-if range leaves bright snow and dark rooms mostly alone). No halos at the rock/sky edges. HUD text is not sharpened: on `islands_gdi_ref` the opaque glyph pixels of the message box and the credits differ by at most 1/255. With the option off the picture equals main: main against off is bit-identical where two main runs are, and the remaining small differences (`islands_distance_haze` 0.46, `snow_gdi_ref`) appear in the same size between two runs of the same build. In motion under TAAU (the `firing` sequence) the frame-to-frame change grows by 18 % while the local detail grows by 76 %, so the pass adds no visible shimmer of its own (judged from the sequence, not from a long play). Cost 0.34 ms at 3440 x 1440 on the RTX 5060 Ti (`docs/BENCHMARK.md`). The comparison against vkPost follows below. Captures: `~/renegade-captures/td-b71271/` (before, after, sbs, crops, hud, motion_taau, rendiff, bench).
- **Against vkPost (2026-12-27):** the build of the change (`renegade_td-b71271.exe`) run with `OPENW3D_SHARPEN=0` (equal to the old build, see above) under vkPost with the player's own `vkPost.conf` (effects `Clarity:cas`, `casSharpness = 0.45`; Clarity.fx with its defaults: radius 3, offset 2.0, blend mode 2, blend-if 50..205, strength 0.40, dark 0.40, light 0, the same numbers as the built-in constants). The game's capture reads the image before a layer sees it, so vkPost takes the pictures itself: `screenshotOriginal = on` saves the image before and after its effects, `screenshotAtFrame = 700` at a fixed frame. One run per view with only that view and `--capture-preroll 1200`, so frame 700 falls inside the frozen view; a second run with `OPENW3D_SHARPEN=1` and the same vkPost setting gives the built-in result at the same frame (its "original" screenshot). All three images are swapchain images with the HUD. Eight views of the visual test set: `islands_foliage`, `islands_cliff_rock`, `islands_gdi_ref`, `islands_beach_n`, `field_ground_closeup`, `field_obelisk`, `snow_ground_closeup`, `int_barracks_e`.

| View | vkPost vs off: mean / > 8 % | built-in vs off | vkPost vs built-in | Local detail off / vkPost / built-in |
|---|---:|---:|---:|---:|
| field_ground_closeup | 5.93 / 27.6 | 6.34 / 28.1 | 1.56 / 2.1 | 5.25 / 9.35 / 9.73 |
| field_obelisk | 2.37 / 9.0 | 2.33 / 9.0 | 0.99 / 1.2 | 2.12 / 3.88 / 3.82 |
| int_barracks_e | 1.62 / 4.7 | 1.68 / 5.3 | 1.01 / 1.1 | 1.57 / 2.66 / 2.67 |
| islands_beach_n | 1.76 / 7.5 | 1.72 / 6.4 | 1.07 / 2.4 | 1.22 / 2.16 / 2.22 |
| islands_cliff_rock | 3.02 / 15.8 | 3.19 / 13.7 | 1.42 / 4.6 | 2.62 / 4.33 / 4.41 |
| islands_foliage | 3.79 / 20.6 | 4.84 / 26.6 | 2.31 / 10.3 | 4.49 / 6.94 / 8.02 |
| islands_gdi_ref | 3.69 / 20.4 | 4.77 / 26.2 | 2.29 / 10.2 | 4.44 / 6.88 / 7.98 |
| snow_ground_closeup | 1.76 / 3.1 | 1.48 / 2.5 | 1.19 / 0.6 | 0.99 / 1.86 / 1.64 |

(Mean error and pixels changed by more than 8/255; local detail = mean absolute luma difference to a 3x3 box blur.)

- **Verdict:** the built-in pass gives the vkPost look. vkPost and built-in differ from off by about the same amount in every view, and from each other far less than either differs from off (mean 1.0 to 1.6 on Field, the interior, snow and the Islands rock and beach; this includes the difference between two runs). Field, the interior and the Islands rock are equal by eye in the 1:1 crops. Two small differences: on the bright, saturated Islands grass the built-in pass is a little stronger (local detail +15 %, grass blades a touch crisper; `islands_foliage`, `islands_gdi_ref`), on bright snow a little weaker (-12 %, `snow_ground_closeup`). The cause was not looked into; a guess is a different luma or blend-if weighting at the bright end. Neither is worth a change: both are within what the strength sliders adjust. vkPost also sharpens the HUD (on `int_barracks_e` the message text changes by up to 31/255), the built-in pass leaves it alone (at most 2/255). Cost: built-in 0.34 ms at 3440 x 1440; vkPost cost 1.7 ms in `docs/BENCHMARK.md`, measured with a third effect (`PD80_01B_RT_Correct_Color`) that the profile no longer has, so vkPost with only these two was not timed. Captures and scripts: `~/renegade-captures/td-026dc3/` (off, vkpost, builtin, sbs, crops, rendiff, stats.md, vkpost_shots with the raw vkPost screenshots, scripts).

## Pipeline manifest and prebuild at level load (2026-12-26)

Graphics pipelines are built the first time a draw needs a state combination. With a warm pipeline cache that is ~0.1 ms each, but the cache is thrown away on a driver or GPU change (header check, "Pipeline cache" above) and a game update that changes a shader makes its entries useless. Cold, a pipeline costs 100-400 ms of CPU in the driver, each a visible freeze: on Field 1.7 s on the first in-game frame and 340 ms later in play (`docs/BENCHMARK.md`, "Pipeline builds with a cold cache"). Decision and options compared: `docs/specs/pipeline-prebuild.md`.

- **Change:** every lazily built graphics pipeline goes through `Device::Create_Graphics_Pipeline`, which times it and logs `Pipeline built: <kind> <ms> (frame <n>, #<count>)` (first 300). The builders are split into "capture the state" and "build from the captured numbers": `Get_Pipeline` fills a `vkrhi::FfpPipelineDesc` (`vk_pipeline_manifest.h`: FVF, stride, topology, blend, colour write, fill mode, target formats, stencil, the flag bits) and `Build_Ffp_Pipeline` builds from it alone; `Trace_Pipeline`, `Fire_Spark_Pipeline`, `Grass_Pipeline`, `Tree_Pipeline` and `Shadow_Pipeline` likewise capture a short list of numbers (formats, motion, kind, stride) for their `Build_*`. The FFP key is now a hash of the whole description. With blending off the blend factors are left zero (they were the current render states, ignored by Vulkan either way).
- **Manifest:** each new pipeline's kind and numbers are added to `vkrhi::PipelineManifest` (deduplicated, at most 1024 entries) and saved as text to `%LOCALAPPDATA%\OpenW3D\vk_pipeline_manifest.txt` together with the cache (180 quiet frames after the last build, and at shutdown), via a temporary file and a rename. The first line carries `PIPELINE_MANIFEST_VERSION`; a file of another version is dropped whole, so bump it whenever a kind's numbers change meaning. Unlike the cache data it does not depend on the driver, so it survives driver updates and game updates.
- **Prebuild:** when `Rhi_Get_Level_Name()` changes (set when a level starts loading, before the loader thread runs), `Present` starts worker threads (`vkrhi::Prebuild_Thread_Count`: one per physical core, at least 4 where cores allow, at most 8, two logical cores left free; up to 4 before td-1d70eb) that build every manifest entry into `PipelineCache` and destroy the pipeline again at once: they never touch the draw path's maps, the draw later gets a cache hit through the normal synchronous path. `VkPipelineCache` is internally synchronized. The builders read only shader modules and layouts made at device creation; `Apply_Options` and `Destroy_Draw_Resources` wait for (and cancel) a running prebuild before they replace or destroy any. An entry whose layout or shader is missing this session (feature off) is skipped. When the workers are done, the cache is saved if it grew. A miss (a state never seen before) still builds synchronously as before.
- **In-flight entries:** `vkrhi::PrebuildClaims` (`vk_prebuild_claims.h`) keeps one state per entry of the prebuild list (pending, a worker's, done, the draw path's), keyed by kind and numbers. Before each draw path build (`Get_Pipeline` and the five other lazy builders) `Device::Await_Prebuild` looks the entry up: if a worker is compiling it, the render thread waits for that worker and then gets a cache hit instead of compiling it a second time (logged as `Pipeline prebuild: draw waited <ms> for a worker's <kind> pipeline`); if no worker has picked it yet, the draw path takes it and the workers skip it. The end-of-prebuild line counts the waits and the entries the draw path took. Measured on Canyon cold (`docs/BENCHMARK.md`, td-db6bda): no duplicate compiles any more, but the first-frame time is unchanged. The suspected cause, a rock pipeline compiling 2.5x slower on a busy worker than on the render thread, was wrong: the 172 ms render-thread compile was only the tail of the worker's compile of the same pipeline (td-1d70eb, below).
- **Result:** Field cold, second session: 0 in-game builds over 3 ms (first in-game frame 1688 -> 2.7 ms, later 340 -> 0.6 ms), no play frame over 20 ms. Prebuild 2.1-2.3 s of worker CPU inside the ~8 s loading screen; warm about 10 ms. Images bit-identical to the base build on Field and the interior and effects sets.
- **Not covered:** the main menu's pipelines at startup (670 ms cold, before any level; by decision the prebuild runs at level load only, follow-up td-1c9337 needs a decision). The first session after install is covered by the shipped default manifest (next section). AMD/Intel not measured.
- **Switches:** `OPENW3D_PIPELINE_PREBUILD=0` records the manifest but never prebuilds. `OPENW3D_PIPELINE_PREBUILD_WAIT=0` lets a draw compile a pipeline itself even while a worker compiles it (the behaviour before td-db6bda, for comparisons). `OPENW3D_PIPELINE_PREBUILD_THREADS=<n>` sets the worker count (1-16). `OPENW3D_PIPELINE_PREBUILD_ORDER=0` prebuilds the level's entries in build order instead of by expected compile cost (section "Pipeline prebuild: level entries by compile cost"). `OPENW3D_PIPELINE_PREBUILD_TRACE=1` logs one line per prebuild entry (`Pipeline prebuild trace: entry <i> <kind> start <ms> end <ms>, thread CPU <ms>`, times since the prebuild started), adds that start time to each `Pipeline built:` line while the workers run, and when a draw's wait started. `OPENW3D_PIPELINE_CACHE=0` (cache neither loaded nor saved) leaves the manifest on, which is how the cold numbers were measured (with `__GL_SHADER_DISK_CACHE=0` for NVIDIA's own cache).

## Pipeline prebuild: worker count (2026-12-27)

td-1d70eb asked why a rock pipeline took 443-457 ms on a prebuild worker but 172-176 ms on the render thread (td-db6bda), and whether CPU contention, a driver lock or NVIDIA sharing identical compiles was the cause.

- **Measured** with the per-entry trace (`OPENW3D_PIPELINE_PREBUILD_TRACE=1`, switches above), Canyon cold, first session, same environment as the td-db6bda rows (`docs/BENCHMARK.md`, "Pipeline builds with a cold cache"): a rock pipeline costs 435-441 ms on a single worker and 446-452 ms with four, and the worker's own thread CPU time (430-450 ms) equals the wall time. So there is neither contention nor a lock: four workers slow each other by 2-3 %. The render thread's 172 ms was no full compile. It came while a worker was compiling the same pipeline, and the driver let it finish with the worker's compile; in the same runs the other rock build on the render thread took 25-41 ms, impossible for a cold compile. Without workers the render thread needed 391-414 ms for a rock pipeline in the td-bd9588 and ad7415 runs.
- **The driver keeps compiled stages:** NVIDIA reuses a compiled shader stage for later pipelines with the same stage. An entry whose fragment variant (shader module, specialization constants, attachment outputs, blend state) was compiled before costs 0-25 ms (the vertex stage at most); a new fragment variant costs ~130 ms lean, ~320-350 ms full `ffp.frag`, ~440 ms rock. If two entries with the same variant run at once, the second worker blocks in the driver until the first is done (entry 14 on 4 workers: 158 ms of wall time, 30 ms of CPU).
- **Why the first frame waited:** the cost is scheduling. Canyon's first frame needs about 3 s of compiles (the first ~30 of its 47 tagged entries); four workers in build order started the two rock pipelines at places 15 and 19 only at 295 and 498 ms, because the cheaper entries before them kept every worker busy, and finished them at 747 and 944 ms, while the first in-game frame began at ~682 ms.
- **Change:** `vkrhi::Prebuild_Thread_Count` (`vk_pipeline_manifest.h`) replaces the fixed cap of 4: one worker per physical core (half the logical cores, as with SMT), never fewer than the old rule gave (min(logical - 2, 4)), at most 8, two logical cores always left for the loader and the main thread. CPUs with up to 8 logical cores keep their workers as before; 12 logical cores get 6, 16 or more get 8. The cap of 8 is the most measured here.
- **Result** (16 logical cores, so 8 workers; `docs/BENCHMARK.md`, `td-1d70eb_*` rows): first-frame waits on Canyon 216 ms with 4 workers, 52 ms with 6, 0 / 0 / 0 / 21 ms in four runs with 8; Field 24 ms -> 0 in three runs. The rock pipelines start at 1 and 170-236 ms and are done by 480-760 ms. Each compile is 5-25 % slower with 8 workers (rock 480-575 ms) and the prebuild costs 16.3-17.4 s of worker CPU instead of 13.9 s, but it ends after 2.2-2.3 s instead of 3.6 s, so it overlaps less of the play. Loading (prebuild start to first in-game frame) 667-698 ms in six of seven 8-worker runs, as with 4 (682-685 ms); one run took 777 ms. Frame time unchanged (Canyon 6.60 ms, Field 6.07 ms avg), no play frame over 20 ms.
- **Not done here:** ordering the level's entries by expected cost, for CPUs that keep 4 workers. Done since: section "Pipeline prebuild: level entries by compile cost".
- **Not measured:** AMD and Intel drivers, CPUs with fewer cores (simulated only by `OPENW3D_PIPELINE_PREBUILD_THREADS`; the loader and main thread had 8 free logical cores in every run here).

## Pipeline prebuild: level entries by compile cost (2026-12-27)

Follow-up of the worker count section above: CPUs with up to 8 logical cores keep 4 prebuild workers (2 with 4 logical cores), and with 4 workers Canyon's first in-game frame still waited ~216 ms for two rock pipelines that the workers reached late in the level's build order.

- **Change:** `vkrhi::Order_By_Compile_Cost` (`vk_pipeline_manifest.h`, called in `Start_Pipeline_Prebuild` before the workers start) reorders the loading level's tagged block of the prebuild list; the own and the rest of the shipped entries stay behind it, as before. Each entry moves `(workers - 1) x expected cost / 400` places earlier: with 4 workers a new rock fragment variant about 10 places, a new full `ffp.frag` variant 7, a new lean one 3, grass, trees and traces 1, an entry whose fragment variant came before it 0.2. One worker keeps the build order.
- **Expected cost** (`Prebuild_Cost_Ms`, the cold NVIDIA times of the section above): new fragment variant 440 ms rock, 330 ms full, 130 ms lean; other kinds 40 ms; 10 ms if an entry before it in the build order has its fragment variant. **Fragment variant** (`Prebuild_Fragment_Variant`): for FFP entries the module (rock, lean, full), the specialization constants (shadow maps, materials, detail, emissive share, additive share), the colour outputs (format, write mask, motion and reactive attachments), blending on, and lit particles (another pipeline layout); vertex layout, topology, depth target, the PN bit and the blend factors themselves do not count. Checked against the one-worker trace of `td-1d70eb_t1_Canyon`: every entry it calls a twin took 0-20 ms there, and Canyon's places 23 and 30 (ZERO/SRCCOLOR and ONE/SRCCOLOR blends) are one variant (130 and 0 ms). A twin always stays after its variant (its key is at least 360 x (workers - 1) larger), so it finds the stage compiled instead of blocking a second worker in the driver.
- **Emissive share in the header:** to name the specialization constants without Vulkan headers, `Ffp_Ao_Share` and `Ffp_Add_Share` (`vk_pipeline_manifest.h`) now decide `AO_SHARE` and `ADD_SHARE` for `Build_Ffp_Pipeline` too (one rule for both), with `static_assert`s in `vk_draw.cpp` on the Vulkan and D3D9 enum values they read.
- **Why not plain longest first, and why the factor grows with the workers:** sorting the whole block by cost pulls in long compiles the first frame does not need (Canyon's places 35 and 46, full `ffp.frag`) and was slower than the build order in a simulation with 2-4 workers. Moving by a number of places keeps the need order roughly and only starts the long compiles sooner. With few workers the first frame waits for the sum of the compiles anyway, so moving entries far only reorders that sum. The factor was tuned by a simulation over every map's shipped block with the costs above: with it, summed over the 13 maps, the first half and the first two thirds of each block finish sooner than in build order for 2, 3, 4, 6 and 8 workers (Canyon, 4 workers: its first 31 entries done at ~765 ms instead of ~903). A fixed factor tuned for 4 workers was worse than the build order with 2.
- **Result** (cold first session, `docs/BENCHMARK.md`, `td-8f3e16_*` rows): Canyon with 4 workers waits 77-94 ms in six runs and 0 ms in a seventh (whose loading took 767 ms) instead of 203-230 ms in seven runs in build order; the first frame's builds are done at 816-831 ms of the prebuild instead of 942-957 ms. The first rock pipeline now starts at 1 ms, the second at ~360 ms (in build order ~295 and ~490 ms), and that second rock is the remaining wait. Field with 4 workers 0 ms instead of 27 ms. With 2 workers Canyon waits 645 ms instead of 862 ms. The default 8 workers on this CPU: 0 / 0 ms (before 0 / 21 ms). The prebuild takes as long as before (3.6 s with 4 workers, 13.8-14.1 s of worker CPU), frame time unchanged (Canyon 6.58-6.62 ms, Field 6.07 ms avg).
- **Not measured:** AMD and Intel drivers. If a driver keeps no compiled stages, twins cost a full compile: the order then still starts the long compiles sooner, but the cost guess of twins is low. Loading (prebuild start to first in-game frame) was 669-689 ms in eight of the eleven runs with the cost order and 767, 787 and 916 ms in three (each with one or two more loading-screen frames; 4, 2 and 8 workers), in build order 667-686 ms in all nine runs here (the td-1d70eb runs in build order had one at 777 ms). Most likely noise of the loader, but not explained: the order only changes what the workers compile, and the loading-screen frames build nothing new.

## Generated materials in shading (2026-12-26)

VU-10 of the visual upgrade (`docs/visual-audit.md`): the material maps the HD pack generates on the player's PC (`setup/hd/hd_materials.py`, `Data\HD\materials\<stem>_mat.png`: R roughness, G metalness, B ambient occlusion, at most 256 px) give lit and prelit world surfaces a highlight of the sun and a reflection of the sky, per pixel.

- **What it does:** `SetTextureName` marks textures with an entry in `materials.txt` (`Texture::Material`; glass never). On first use by an opaque draw (`Prepare_Textures`, main thread) `Texture::Get_Material_Map` reads the PNG, decodes it with `vk_png.h` (a small bounds-checked decoder for 8-bit RGB/RGBA, non-interlaced, which is what the generator writes; the game has no PNG library) and uploads it with a box-filtered mip chain. The draw binds it at descriptor binding 7 (a white 1x1 otherwise). `ffp.frag` (specialization constant 1 `MATERIALS`, pipeline key bit 2048, so pipelines without it and the lean plain-draw variant stay as they were) samples it at stage 0's UV and adds: a GGX sun lobe (height-correlated Smith, Schlick Fresnel weighted by `MATERIAL_FRESNEL`, f0 = 4 % for dielectrics up to the albedo for metal, metal tinted by the albedo), times the map's AO and a "sunlit" factor from the light the pixel got (baked light has no sun direction: shaded sides stay matte); plus the sky (the split-sum environment approximation, Karis 2014, of the RT ambient colour or half the fog colour), scaled by the light the pixel got. Not on blended draws, particles, foliage, water, sky, lamps, screens, crystals, rocks. The RT reflection class follows the same option (`Rt_Materials_On`; `OPENW3D_RT_MATERIALS=0|1` still overrides it for the reflections alone).
- **Why per pixel:** the first attempt used the per-texture averages of `materials.txt`. Most entries average 0.8 to 0.95 roughness, so the lobe was barely visible, and raising its strength only blew the few metal surfaces out to white. The maps vary inside a texture (smooth paint and bare panels against grime, seams and rust), so the highlight follows the texture's detail. User decision 2026-12-26.
- **Toggle and default:** INI `Materials`, `--materials`, Options > Enhancements "Surface materials" (now visible); on. `OPENW3D_MATERIALS=0|1` overrides it. Live: switching rebuilds the pipelines and renames the textures (`Live_Enhancement_Rebuild`). Tuning overrides: `OPENW3D_MATERIALS_STRENGTH`, `_ROUGHNESS` (scale), `_FRESNEL`, `_ENV` (sky).
- **Without maps:** no material maps (HD pack not generated on this PC, or a texture without one) means no highlight: the picture is the same as with the option off (Islands with an empty materials folder: mean error 0.000 in nine views, 0.005 in `distance_haze`, noise).
- **RT / non-RT:** the raster term runs on both paths. Without ray queries it is the same code; the slanted Islands panels then sit in the sun shadow maps' shadow (VU-07) and stay matte. With RT the reflection class of the texture comes from the same materials.
- **Constants (`vk_materials.h`):** `MATERIAL_STRENGTH` 2 (1 was barely visible with the camera facing the low Islands sun), `MATERIAL_FRESNEL` 1, `MATERIAL_SKY` 1, `MATERIAL_MIN_ROUGHNESS` 0.25 (narrower lobes alias at render resolution), `MATERIAL_MAX_HIGHLIGHT` and `MATERIAL_MAX_ADDED` 0.6: the cap on what a pixel gains per channel. At 1.5 the Islands metal ramp turned white (variant p1); at 0.6 it keeps a coloured sheen and a soldier in front of a lit panel stays a dark shape. The faint sheen of paint and concrete is far below the cap.
- **Result:** clearly visible on Islands and Snow: the war factory's slanted concrete and the yellow trim catch the light along their scratches and panels (`islands_wf_exterior` mean error 1.6, `snow_wf_exterior` 3.5, `snow_nod_ref` 4.2); interiors get a soft sheen on tiled floors and wall panels (`int_ref_mct` 6.6). Field is a night map: its moonlight gives little highlight (`field_agt_tower` barely changes). All changes over the noise reference. Cost Islands 0.00 ms (noise), Field +0.24 ms (world raster GPU); running total of the visual upgrade Islands 1.76 ms, Field 3.22 ms, under the 3.5 ms limit the user set on 2026-12-26 (Sharpening is not a VU item and not counted, user decision 2026-12-26; with it 2.10 / 3.56 ms, `docs/BENCHMARK.md`). Maps load on first sight of a texture (a few hundred, mostly 256 px; decode and upload on the main thread). Captures: `~/renegade-captures/td-eb34e5/`.

## Close-range detail textures (2026-12-26)

VU-11 of the visual upgrade (`docs/visual-audit.md`, findings 10 and 11): ground and rock pictures are stretched over many metres, so up close one texel is as big as a hand and the ground under the player's feet is a smear. Seven tileable detail pictures (six until the polished floor tile), made procedurally on the player's PC, are multiplied in under 15 m by the surface type the texture stands for.

- **Tiles:** `setup/hd/build_detail.py` (numpy, like the rest of the HD generator) writes `Data\HD\detail\{gravel,rock,sand,snow,ice,concrete,polished}.png`, 256 px RGB, seamless (every noise wraps at the tile edge: periodic value noise, Voronoi on a wrapping lattice, ripples with whole waves across), from a fixed seed so every PC gets the same pictures. No game data, no downloaded art. Each tile averages 0.5 and carries its detail as contrast (gravel: pebbles with dark seams; rock: ridged noise with wandering cracks; sand: fine grain with faint wind ripples whose crests are bent by noise and fade in and out in small patches (version 2: version 1 had straight parallel ripples that read as a regular grid on the beach; no tile may put a third of its contrast into one frequency, `tests/linux/test_build_detail.py`); snow: soft drifts, a sparse sparkle of single bright texels and a slight blue; ice: smooth with thin light cracks, blue; concrete: speckle, pores, blotches; polished (version 3): faint clouding, thin soft dark veins and a fine speckle, no pores, at half the concrete's contrast). The snow sparkle and the blue of snow and ice come through the tile, not a separate pass (finding 11). A PNG text chunk holds the generator version and size: `make_hd.py` makes them again only when they are not current. Takes well under a second.
- **Setup hook:** `make_hd.py` writes the tiles first in a `--game` run (so players whose GPU cannot run the upscaler get them too: they need no GPU) and in the quick `--repair`. `is_complete` counts them, so the version stamp is written only with the tiles. `hd_version.txt` goes to 3 (repair from 1): an existing version 2 set gets the tiles through the seconds-long repair at the next update. The tiles are not in `hdlist.txt` (missing tiles would make an older set look partial); uninstall removes the `Data\HD\detail` folder, which only holds ours.
- **Surface type:** a draw knows its picture, not the surface types of its polygons, so `SetTextureName` maps the texture name to a `SURFACE_TYPE_*` (`Detail_Surface_For_Name`, the words of the ground detail and materials heuristics) and that to a tile (`Detail_Tile_For`: sand; gravel for dirt, mud, grass and tiberium fields; rock; snow; ice; concrete for concrete and asphalt; none for metal, water, wood, glass, flesh, cloth, foliage). Interface pictures (load screens, HUD) and backdrops seen only from afar get none (`loadscreen` contains "scree"). Polished floors (`tile`, `tle`, `marbl`, `terraflr`, `redflr`, `woodflr`, `alienflr`: cht_tile*, l05_bthtle*, hnd_tile002, cht_marblgrn, cht_terraflr, l11_redflr, l11_woodflr, l10_alienflr) have no surface type but their own tile (`Detail_Name_Class` returns `DETAIL_NAME_POLISHED`, `Detail_Tile_For_Name` maps it to the polished tile, `Detail_Surface_For_Name` to none so the scatter keeps off them): the concrete grain and pores looked wrong on them. HD version 8 (repair from 7) brings the tile to version 7 sets through the quick repair. Busy and dark polished floors (`terraflr`, `marbl`, `redflr`: the terrazzo and checker marble, the marble pillars, the dark red halls) hid the faint tile behind their own pattern or darkness (under 1 % of pixels changed), so they get it at `DETAIL_BUSY_POLISHED_SCALE` 2.25 times the strength (`Detail_Strength_Scale_For_Name`, `Texture::DetailScale`; the blend runs past `2 x tile`, the darkest tile texel stays at 0.21 of the colour); plain and bathroom tiles keep the plain strength. The dark red halls (`redflr`) are dark from their light (about a quarter), not their picture (a mid red), so no factor shows there: they also get the tile as an additive sheen on the lit colour, after the generated material's highlight and before the sun shadow (`Detail_Sheen_For_Name`, `Texture::DetailSheen`, uniform `detail_sheen.x`; `ffp.frag` adds `amount x (2 x tile - 1) x Detail_Blend x smoothstep(0, 0.3, light)`, light = lit colour over picture, so unlit corners get none). `DETAIL_DARK_POLISHED_SHEEN` 0.3: the tile's 99th percentile adds 0.06, its 1st takes 0.07 away, its mean leaves the colour as it was.
- **Shading:** on first use (`Prepare_Textures`, main thread) `Device::Get_Detail_Tile` reads the PNG with `vk_png.h` (shared with the material maps, `Upload_Png_File`) and uploads a mip chain; trilinear, 16x anisotropic, repeat (`DetailSampler`). The draw binds it at descriptor binding 8 (a white 1x1 otherwise). `ffp.frag` (specialization constant 2 `DETAIL`, pipeline key bit 4096, so pipelines without it and the lean plain-draw variant stay as they were) maps the tile in world space (`inverse_view`) on the plane the surface faces most, blended where it faces two (normal to the 4th power; vertex normal, else the face), in two layers: 0.5 tiles per metre (one tile spans 2 m) and 3.7 times finer, turned, against visible repetition, mixed 60 / 40. The colour factor is `mix(1, 2 x tile, Detail_Blend(distance) x strength)` on stage 0's texel, with `Detail_Blend` a smoothstep from 1 at the eye to 0 at 15 m. Explicit gradients (`textureGrad`), because the planes are picked per pixel. Not on particles, the special materials (sky, falls, crystals), water, foliage and the rock relief draws.
- **Toggle and default:** INI `DetailTextures`, `--detail-textures`, Options > Visual upgrade "Detail textures" (now visible); on. `OPENW3D_DETAIL_TEXTURES=0|1` overrides it, `OPENW3D_DETAIL_STRENGTH` the strength, `OPENW3D_DETAIL_BUSY_SCALE` the busy polished factor (1 = plain strength), `OPENW3D_DETAIL_SHEEN` the dark polished sheen (0 = none). Live: switching rebuilds the flags only (`Live_Enhancement_Rebuild`); the pipelines are keyed by it, the tiles stay loaded.
- **Without tiles:** no `Data\HD\detail` (HD setup not run on this PC) means no blend: Field and Snow with the folder moved away are bit-identical to the option off (mean error 0.000 in 18 views).
- **RT / non-RT:** the same raster code on both paths (`OPENW3D_RT=0` captures show the same changes).
- **Constants (`vk_detail.h`):** `DETAIL_FADE_END` 15 m (the plan; beyond it the picture's own texels are small on screen), `DETAIL_STRENGTH` 0.85 (clearly visible by eye, user decision 2026-12-25, while the picture's colour and brightness stay; the mean of 0.5 keeps it), `DETAIL_TILES_PER_METRE` 0.5 (about 8 mm per texel), `DETAIL_FINE_SCALE` 3.7.
- **Result:** clearly visible up close: crisp pebble grain on the Field ground (`field_ground_closeup` mean error 3.6), fine grain on the Islands cliff where its picture blurs (`islands_cliff_rock` 2.4), wind ripples on the beach (`islands_shore_water` 0.8), the Glacier floor (an ice texture) gets the ice tile's cracks and blue (`snow_ground_closeup` 2.7), concrete walls get speckle (`field_shadow_wall` 3.5). Distant views do not change (`field_distance_haze` 0.002, `snow_distance` 0.000). Cost +0.02 ms on Islands and Field (noise level); running total Islands 1.78 ms, Field 3.24 ms (Sharpening not counted; with it 2.12 / 3.58 ms). Captures: `~/renegade-captures/td-899baf/`. Sand tile version 2 (the straight ripples of version 1 drew a regular stripe grid on the Islands beach): the stripes are gone in `rain_shore_water` and `islands_shore_water`, the grain stays; `islands_beach_n` sand lies beyond the fade and does not change. Captures: `~/renegade-captures/td-b59398/`.

## Raster water without ray tracing (2026-12-26)

VU-12 of the visual upgrade (`docs/visual-audit.md`): without ray queries the Water option did nothing, so the sea stayed the game's flat, bright cyan scrolling picture. Now the raster path shades the same water planes in `ffp.frag`, close to the RT look.

- **Which surfaces:** the ones the RT pass flags as water (`vk_raytrace.cpp`): not dynamically lit, animated texture coordinates on stage 0 or 1, and large, flat and level (`Water_Raster_Surface`: wider than 20 m, rising less than 6 % of that plus 5 cm; until td-83e542 2 %, which left the 3-5 % downhill stretches of M02's creek plain beside the level one, a hard edge across the river), and of such a surface only the triangles within about 30 degrees of level (`Water_Flat_Triangle`, `WATER_FLAT_NZ`; steeper ones, a creek's falls, keep their look; per pixel in both passes), measured from the draw's vertices in world space once per draw (`Device::Water_Raster_Plane`, `vk_water.cpp`, cached by buffer, version, range and world matrix). Additive draws are left alone. On Islands that is the one sea draw (`water_caustic_gridmike.tga`, opaque, prelit, two modulated stages; logged as `Raster water:` in `vulkan.log`).
- **Shading:** special material 9 (`fall[0].x`, `vk_draw.cpp`), so the draw takes the full fragment shader and the lean plain-draw variant stays as it was; no new pipeline key or specialization constant. After the stage cascade, `Water_Raster` replaces the colour: the six travelling waves of `rt_water.comp` bend the normal (short waves fade first with distance, and all slopes by 1 / (1 + d / 60 m), so far swells do not band the reflected sky); Schlick Fresnel with F0 0.02 (`Water_Fresnel`) mixes the body colour towards the sky's colour along the reflected direction (horizon colour low, the sky's colour higher; from the weather, which the device now asks for while the raster water runs: `WantsWeather` bit 4; a neutral grey-blue without it), at 80 % since the sky's colour stands in for a mirror. The body is the game's water colour, deeper and blue-green (x 0.50 / 0.68 / 0.72) where the water is deep, the picture's own light colour (x 1.15) where it is shallow, by `Water_Transmittance` (exp(-depth / clarity)). For alpha-blended water the shallows are see-through by the blend instead. Shore foam (`Shore_Foam`: full at the waterline, gone at 1.5 m) is broken up by drifting value noise, the sun's glint (two lobes, as in the RT pass) is darkened by the sun shadow maps where they run.
- **Depth:** the water's depth over the ground behind it comes from the soft particles' depth copy (`ParticleDepth`, `vk_soft_particles.h`): a water draw into the scene depth triggers the copy like a particle or a waterfall sheet, `Behind()` gives the distance along the view axis, turned into the vertical depth with the view direction. Without a copy this frame (water drawn first, other depth target) the water counts as deep and gets no foam.
- **Waterfalls:** the waterfall sheets, mist and foam (part of the Water option, "Waterfalls" above) need no ray queries; they now run with the raster water too.
- **Toggle and default:** the existing Water option: INI `Water`, `--water`, Options > Video "Water" (was "RT water"); on. `OPENW3D_WATER=0/1` overrides it, `OPENW3D_WATER_WAVES` (1) and `OPENW3D_WATER_CLARITY` (4 m) tune both paths, `OPENW3D_WATER_RASTER_STRENGTH` (1) blends the raster look over the game's. `Water_Raster_Active(option, RT water running)`: raster only when the RT water pass is not running (no ray queries, or its pipeline failed). Live: switching rebuilds the water group as before; the raster path reads `WaterWanted` (`Read_Surface_Flags`) per draw.
- **RT / non-RT:** with ray queries nothing changes (Islands RT captures bit-identical to the VU-11 ones). Without, `OPENW3D_RT=0` Islands before/after changes over noise where water is in view.
- **Constants (`vk_water_raster.h`):** `WATER_F0` 0.02 (water's index of refraction 1.33), `SHORE_FOAM_DEPTH` 1.5 m (the plan), clarity 4 m and the wave set of the RT pass (both paths look alike), `WATER_MIN_EXTENT` 20 m and `WATER_MAX_RISE` 0.02 (the RT pass's water test).
- **Result:** clearly visible. `islands_shore_water` (mean error 5.2): the bright cyan sheet becomes a darker blue-green sea with moving waves that catch the sunset sky towards the horizon, and a foam line along the beach, close to the RT picture. `islands_beach_n` (3.9): the near channel keeps its caustic picture, slightly deeper; the far sea takes the sky's colour. Small changes in the other Islands views where the sea shows at the horizon. Cost +0.09 ms Islands, +0.04 ms Field (noise, no water) without RT; not counted (non-RT only). Captures: `~/renegade-captures/td-6b402e/` (side-by-sides non-RT before, after, RT in `sidebyside/`).

## Stronger lights for heavy explosions (2026-12-26)

VU-13 of the visual upgrade (`docs/visual-audit.md`): a heavy blast (artillery, heavy shell, grenade launcher) lit about the same small patch as a rocket, and the weapon lights were off by default, so most players never saw them.

- **Scale by damage radius** (`Code/Combat/transientlights_scale.h`, used by `TransientLights::Add_Explosion`): radius `clamp(3 r, 8, 30)` m up to r = 10 m as before, then 1.5 m more per metre up to 45 m (`EXPLOSION_LIGHT_MAX_RADIUS`, reached at 20 m). Brightness 1x up to r = 4 m, rising linearly to 2.5x (`EXPLOSION_LIGHT_MAX_GAIN`) at 12 m. Life unchanged (0.35 s + 0.04 s per metre up to 10 m). The ion cannon's 170 m burst keeps its own values.
- **Height:** the light sat 0.6 m above the ground point. The pass shades with N·L, so ground 15 m away got N·L of about 0.04: the light lit only the smoke (particles add extra lights without N·L) and the gravel barely changed, even with 2.5x. Over the same 4-12 m ramp the light now rises to 4 m (`EXPLOSION_LIGHT_MAX_HEIGHT`, inside a heavy fireball; N·L about 0.26 at 15 m). Small blasts keep 0.6 m. This is not in the plan's interface; without it the larger radius is not visible on the ground.
- **Damage radii of the test blasts** (logged once, `effects` set): Rocket_Light and Barrel_Fuel 4 m (unchanged), Tank_01 and Ground Explosion 01 5 m, SAM 6 m, Shell_Heavy and Grenade_01 8 m (1.75x, 38 % of the way up), Shell_Artillery 12 m (2.5x, 33 m, 4 m high).
- **Toggle and default:** no switch of its own; it tunes the existing weapon lights (`DynamicLights`, `--dynamic-lights`, Options > Enhancements "Weapon lights"). Their code default is now on (`rhi_enhancements.h`): the audit row for VU-13 lists "existing `DynamicLights`, default on" and the approval took every item's proposed default, but the code default was still off, so with `--visual-defaults` the change was bit-identical (all 8 `effects` frames). An existing INI keeps its value. `OPENW3D_FLASH_SCALE` still scales all flashes.
- **RT / non-RT:** the lights pass needs ray queries; without them nothing changes (`OPENW3D_RT=0` captures run, no RT scene, the option is not effective).
- **Tests:** `tests/Combat/TransientLightsScaleTests.cpp` (small and medium blasts unchanged, heavy ones larger and brighter within the caps, monotonic, NaN and negative radii as 0).
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, C&C_Field `effects`, `docs/BENCHMARK.md` "Visual upgrade budget"): against the parent at code defaults (lights off) mean error 0.5-10.9, 0.2-46 % of the pixels over 8/255, largest in `seq_004`/`seq_005` after the artillery shell: the smoke cloud glows from inside and the gravel in front of the blast and the bunker walls catch warm light. Against the parent with `--dynamic-lights on` (scaling alone) mean error 0.3-0.5 in the frames of small and medium blasts and 3.6-3.7 (25-27 % of the pixels) after the artillery shell. Cost: 0 on Islands, +0.10 ms at the Field spawn, and in a running fight (5.8 dynamic lights at a time, at most 7) the `lights` pass takes 0.33 ms (0.25 ms with the old scale), frame +0.18 ms. Captures: `~/renegade-captures/td-532d51/`.

## Fire core and white blend (2026-12-26)

VU-14 of the visual upgrade (`docs/visual-audit.md` finding 14): the first frames of a heavy explosion were a large flat white disc.

- **Cause, found in the captures:** with the bloom off (`OPENW3D_BLOOM=0`) the disc is a pale cream smoke cloud around a brown-orange fireball. Bloom over that smoke lifted every channel of scene plus bloom over 0.8, and the tone map's "white is white" mix (meant for screen-blended light that stops at 1 per channel, e.g. the ion cannon beam over the sky) turned all of it to grey-white. The fire core colour and the white blend added a little on top. Changing only those two (first attempt) left the disc as it was by eye.
- **White-is-white mix:** with FILMIC it now tests the scene's own light (`lit`, before the bloom is added), not scene plus bloom (`hdr_tonemap.comp`). Screen-blended light that really is white still goes white; bloom alone no longer bleaches.
- **White blend:** the excess-over-1 mix towards grey `0.6 * clamp((m - 1) * blend)` uses `HDR_WHITE_BLEND` 0.25 instead of 0.5 with FILMIC (`vk_filmic.h`, `White_Blend` is the CPU reference, `params.w` of the pass). Without FILMIC the pass keeps 0.5 and tests scene plus bloom: bit for bit the old one.
- **Fire core:** `fire_color`'s hottest colour (temperature 1.65 and above, `shaders/fire.glsl`) is `FIRE_CORE_MAX` 1.25 times `FIRE_CORE_TINT` (1.0, 0.72, 0.36) instead of (1.50, 1.26, 0.72), and the step below it (1.20) is (1.16, 0.80, 0.30) instead of (1.22, 1.04, 0.60): still above 1 so the core blooms, but orange enough to stay yellow-orange through the filmic curve and its bloom, and hotter still reads as brighter and yellower. Flames, jets and the fire glow on smoke stay below 1.2 and are almost unchanged.
- **Toggle:** none of its own; it is part of the FILMIC tone mapping (`--filmic`, on with HDR). With HDR or FILMIC off nothing changes in the pass; the fire colour change applies wherever the ray-marched fire runs (with HDR).
- **RT / non-RT:** the fire volumes are the RT/HDR smoke pass. Without ray queries (`OPENW3D_RT=0`) the sprite explosions go through the same tone map pass: they come out less white and more orange than before (mean error 0.1-0.8, 0.7-3.9 % of the pixels over 8/255), never whiter.
- **Tests:** `tests/ww3d2/FilmicTests.cpp` models the pass with scene light and bloom apart: the fire core with up to 0.8x its own bloom keeps red over blue by more than 0.15 in every grade, bright cream smoke under bloom by more than 0.1 (cream, not white), and the old pass fails both checks (the test can tell); `White_Blend` is 0 up to 1, rises, at most 0.6.
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, C&C_Field `effects`, against the parent build): mean error 0.2-1.1, 1.6-7.2 % of the pixels over 8/255 in the blast frames `seq_000`-`seq_005`, nothing in the late frames `seq_006`/`seq_007`. By eye: the white disc of `seq_001`, `seq_004`, `seq_005` is a glowing yellow-orange ball, the orange fireball shows through. The cream smoke and the bloom over it still make the outer ball fairly flat; bloom strength and threshold are VU-19. Cost 0 (`docs/BENCHMARK.md` "Visual upgrade budget"). Captures and side-by-sides: `~/renegade-captures/td-cd2682/` (`sbs/crop_*` show the explosion region).

## Smoke column after heavy explosions (2026-12-26)

VU-16 of the visual upgrade (`docs/visual-audit.md` finding 16): dark smoke that rises and catches light after a heavy blast. A heavy explosion now leaves a dark column of smoke that rises from the blast spot for a few seconds and drifts away.

- **What it is:** a particle emitter made in code (`BlastEffects::Add_Explosion`, `Code/Combat/blasteffects.cpp`), not a renderer pass. It is named `smoke_column`, so the particle buffer takes it as a gas (`Is_Smoke_Emitter_Name`): with volumetric smoke (RT) its particles are marched as a lit medium together with the rest of the smoke (`vk_smoke.cpp`); without ray queries, or with volumetric smoke off, they are ordinary alpha-blended sprites. Its picture is the smoke cell of the stock emitter `e_smk_black1` (`e_master01.tga`; fallbacks `e_19_smoke1`, `e_smoke2`): texture, frame mode and frame keys come from it, everything else is set here. The blend is forced to alpha (`SRC_ALPHA`, `1 - SRC_ALPHA`), because a dark column cannot be drawn with the "screen" blend much stock smoke uses.
- **Rules** (`Code/Combat/smoke_column.h`, tests in `tests/Combat/SmokeColumnTests.cpp`): none below a damage radius of 4 m (bullets, grenades, light rockets); from 4 to 12 m the column grows: life 8 to 12 s (`SMOKE_COLUMN_LIFE_MAX` 12), rise 2.6 to 3.6 m/s, particle radius at birth 0.9 to 1.8 m (they grow to 2.5 times that), darkness 0.45 to 0.7. Crate explosions and the energy explosions the blast code already skips get none.
- **Readability:** the base is fed for 2 s only (`SMOKE_COLUMN_FEED_S`, 14 particles a second, so 28 a column). After that the base clears and the column lifts off the ground, so the soldiers and vehicles under it show again. Opacity peaks at 0.4 early in a particle's life and falls to 0. At most three columns at a time (`SMOKE_COLUMNS_MAX`); a fourth replaces the oldest, which disappears (it is the most faded one). A slight lean (0.25, 0.1 m/s), the same for every column. A first version with 2-5 m particles, 1.6 m/s rise and opacity 0.7 sat on the ground as a dense 10 m ball for about 4 s; a second, darker one was nearly black and opaque as unlit sprites. Both were retuned by the captures.
- **Toggle:** none in the menu (like VU-13/VU-14; the audit had it under `VolumetricSmoke`, but the plan wants the sprite path without RT too, so it does not follow that switch); `OPENW3D_SMOKE_COLUMN=0` turns it off (measuring, comparing). Level unloads drop the columns (`BlastEffects::Reset` from `CombatManager::Unload_Level`). Client-side only, never networked or saved; dedicated servers never get here.
- **RT / non-RT:** with RT the column is lit by the sun, the sky and the fireball like the other smoke: light grey while the blasts flash, then dark. Without ray queries (`OPENW3D_RT=0`) the sprites are unlit and come out dark grey to black at night, but translucent: the building behind shows through. Lighting those sprites is VU-17.
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, C&C_Field `effects`, before = `OPENW3D_SMOKE_COLUMN=0`, which is the parent build otherwise): the standard sequence (frames 35-91) ends while the fireballs still fill the spot, so the column was judged on a longer one (`OPENW3D_CAPTURE_SEQUENCE="35 8 40"`, frames 35-315, about 8 s of game time). From `seq_002` (about 2 s) a column stands over the blast spot. By `seq_004` it has risen past the building with the base clear. In `seq_006`/`seq_007` (6-8 s) a dark plume drifts above the building and leaves the top of the view. Mean error 0.5-1.1, 1-3 % of the pixels over 8/255 in `seq_001`-`seq_007`, unchanged `seq_000` (before the first column). Cost: the fight `smoke march` +0.17 ms, RT total +0.18 ms (`docs/BENCHMARK.md` "Visual upgrade budget"). Captures and side-by-sides: `~/renegade-captures/td-4bedce/` (`sbs/final/`).

## Soft particles: depth that matches the camera (2026-12-26)

Soft particles were on and off bit-identical on C&C_Field `effects_fight` with the blasts. Three faults, all in the fade:

- **Handedness:** `ffp.frag` turned the copied depth back into a view distance with the left-handed D3D formula (`p32 / (d - p22)`). The game's camera is right-handed (`_34 = -1`, view z negative in front), so the scene came out about 0.13 m in front of the eye whatever the depth, and the fade went by the particle's distance from the eye: nothing within the 0.75 m fade, a uniform dimming at `OPENW3D_SOFT_FADE=100`. `Behind()` now uses `d = (z p22 + p32) / (z p23)` for both handednesses, as `trace.frag` already did; the soft fade calls it. The waterfall sheet and mist use the same `Behind()` and had the same fault (their contact foam and mist fade near rock now take effect). Reference and tests: `Soft_Particle_Behind` in `vk_soft_particles.h`, `tests/ww3d2/SoftParticleTests.cpp`.
- **Copy before the world:** the world depth was copied once a frame at the first soft particle. On Field a few blast sprites (shock wave, debris) come right after the sky, before the terrain, so the copy held the cleared depth for every later particle. Opaque world draws (and grass and trees, `OpaqueWorldDone`) after the copy now mark it stale and the next particle copies again, at most 4 copies a frame (`ParticleDepthState`); a barrier before the copy orders it after the depth writes and earlier reads of the copy. Blended draws that write depth (some alpha sprites of the blasts) do not count.
- **Screen blend:** the fireball sprites (`e_master01.tga`) are drawn with `ONE, INVSRCCOLOR` (screen) and were skipped. A faded source leaves the destination for screen as for additive, so they fade their colour now (`Soft_Particle_Kind`).
- **What changes:** with HDR on, the blast fireballs are the ray-marched fire of the smoke pass (`vk_fire.cpp`, `rt_smoke.comp`), so soft particles find little to do there (on vs off 0.004 % of the pixels at `effects_fight`). With the fire off (`OPENW3D_FIRE=0 OPENW3D_SMOKE=0`, as for a player without HDR) the glow of the fireball sprites now fades where it meets the buildings, the pipe and the ground (3.7 % of the pixels, mean 0.93, on a view looking down at the blast spot, `effects_down 56 -38 14 45 -27 1`). The alpha sprites of these blasts write depth, so the gate still skips them and the particle lighting does not reach them (follow-up issue). Captures: `~/renegade-captures/td-d68d77/`.

## Shipped default pipeline manifest (2026-12-26)

The level-load prebuild above only helps from the second session on: a fresh install has no manifest yet, so its first session compiled every pipeline on the spot (Field cold: 1.8 s on the first in-game frame, 641 ms later in play, two play frames of 200 and 72 ms). Decision: `docs/specs/pipeline-prebuild.md`, option (b).

- **File:** `vk_pipeline_manifest_default.txt` in the game folder, next to `renegade.exe` (found through `GetModuleFileNameA`, not the working directory). The setup ships it from `setup/installer/files/` (`build.py` copies it, `files.txt` lists it, so update and uninstall handle it). Same text format and `PIPELINE_MANIFEST_VERSION` as the player's manifest; a file of another version is ignored whole.
- **Merge:** `vkrhi::Prebuild_Entries(own, shipped, level)` (`vk_pipeline_manifest.h`): first the shipped entries tagged with the loading level, in that level's build order (td-61d3ed, below), then the player's own entries, then the remaining shipped entries; each entry once. The shipped list is read only and never written into the player's `vk_pipeline_manifest.txt`, so both keep their own 1024 cap and a new shipped list replaces the old one whole. The load line in `_vulkan.log` reads `Pipeline manifest: <own> entries, <shipped> shipped (<merged> prebuild entries)`, the start line `Pipeline prebuild: <n> manifest entries, <m> of them shipped for <map> first, on <t> threads`.
- **Map tags (td-61d3ed):** a shipped entry may end in ` @ ` and the maps that built it, each with the entry's place in that map's build order: `ffp ... 1a40 @ C&C_Canyon.mix:0 C&C_Field.mix:0 ...` (a session writes its entries in the order it built them, so place 0 is the first pipeline that map drew with; the place is optional). The player's manifest never carries tags and the tags are no part of an entry's identity, so `PIPELINE_MANIFEST_VERSION` stays 1; an older exe would skip tagged lines as malformed, but the file ships with its exe. Map names compare without directory and case. Only runs with the default settings tag (the first combo, run on every map): the `HDR=0`, `Upscaler=0` and RT-off runs on three maps add pipelines of a setting, not of a map, so those 128 entries stay untagged and come after the player's own. In the 2026-12-26 list 66 entries are tagged (Field 37, Canyon 47).
- **Why the order matters:** the loading screen is short now. From the prebuild start (level load) to the first in-game draw it took 0.4-0.8 s on Canyon (2026-12-26, cold), against 3.4 s wall for the whole 194-entry prebuild and 1.2 s for Canyon's 47 tagged entries alone. Level first alone did not help (Canyon's costly first-frame pipeline sat at place 38 of the list); the build-order places moved it to 16 and put what the first frames draw at the front.
- **Making it:** `rrtest.py default-manifest <name> --write setup/installer/files/vk_pipeline_manifest_default.txt`. One 8-view capture per map (all 13 multiplayer maps) and one 15 s `--capture-play` run at the spawn (gunfire and tracers, which the still views never show), all with the setup's default `openw3d.ini` (private copy per run through `OPENW3D_CONFIG_INI`); then the combos `HDR=0` (8-bit colour target instead of RGBA16F), `Upscaler=0` and all ray tracing off on Islands, Field and Glacier_Flying (views only). Each run writes only the pipelines its own session built to the file in `OPENW3D_PIPELINE_MANIFEST_OUT` (game side: `Device::SessionManifest`, independent of the player's manifest). The tool merges them with the entries that more runs built first and tags each entry with the maps of the default-settings runs that built it and its earliest place in their build order (`tag.txt` in each run folder; `--remerge` merges an earlier run's files again without starting the game, and takes the tag from the run plan of its arguments for runs from before `tag.txt`). 35 runs, about 15 minutes, 194 entries on 2026-12-26 (all FFP entries with `FFP_MATERIALS`, the default). Regenerated 2026-12-27 with Rock displacement on by default: 162 entries (67 tagged), the rock entries of the default runs now with `FFP_DISPLACE`. Fewer because the `Upscaler=0` runs no longer add their own variants: without an upscaler the draws now write motion vectors as well (flags `..01`/`..03` like the default runs), so the 32 motion-less RGBA16F entries of 2026-12-26 are gone. Regenerated 2026-12-28 with Terrain mapping on by default: 166 entries (64 tagged), 16 rock entries of which 6 displaced and 4 tagged terrain mapping entries (`FFP_ROCK` without `FFP_DISPLACE`, the ground draws in the rock shader's terrain mode); `tests/ww3d2/ShippedManifestTests.cpp` fails if those go missing. Make it again whenever `PIPELINE_MANIFEST_VERSION` is raised, a default in `openw3d.ini` changes, or new pipeline kinds or flags appear (a stale list is harmless: unmatched entries cost worker time only, and misses still build synchronously).
- **Result (Field and Canyon, first session, cold: no own manifest, `OPENW3D_PIPELINE_CACHE=0 __GL_SHADER_DISK_CACHE=0`, default INI, `docs/BENCHMARK.md` "Pipeline builds with a cold cache"):** builds after the first in-game frame 641 ms -> 0-1 ms, loading plus first frame 1790 ms -> 96 ms (Field) and 329 ms (Canyon), play frames over 20 ms 2 (200 and 72 ms) -> 0, frame time unchanged (6.01 -> 5.96 ms avg on Field). The prebuild of 194 entries costs about 10.4 s of CPU on 4 worker threads and 2.7 s of wall time. That outlasts the loading screen: it finishes around frame 300-340, a few seconds into play, without a frame over 20 ms, but entries late in the list are not ready on the first frame. The order only moves that cost between maps: with the maps in alphabetical order Canyon's first frame cost 18 ms and Field 238 ms (a 206 ms build at frame 55); ordered by how many runs built an entry, Field 96 ms and Canyon 329 ms. Prebuilding the loading level's entries first followed in td-61d3ed (next bullet). With a warm cache the entries are cache hits (35 entries took 9-10 ms of worker CPU in the td-bd9588 runs, so roughly 50 ms for 194; not measured).
- **Result of level-first (td-61d3ed; Field and Canyon, first session, cold as above, same exe, `OPENW3D_PIPELINE_MANIFEST_OWN=0`, the shipped list untagged vs tagged, `docs/BENCHMARK.md` "Pipeline builds with a cold cache"):** synchronous builds after the level started, Field 291 ms -> 116 / 5 ms, Canyon 357 / 404 ms -> 207 / 203 ms (two runs each); prebuild wall time (3.4-3.5 s) and frame time (6.07 / 6.68 ms avg) unchanged. What is left on Canyon is one rock pipeline (181-186 ms) at place 15 that a worker was still compiling when the first frame needed it: the draw compiles it again instead of waiting for the worker (td-db6bda).
- **Limits:** entries depend on the target formats, so settings outside the covered combos (e.g. DLSS or FSR, other render paths) are only partly covered and fall back to the player's own manifest from the second session. Depth and colour formats can differ by GPU vendor (not checked on AMD/Intel); such entries just never match there. The main menu (about 700 ms at frame 4) is still built synchronously, td-1c9337.

## Write-once GPU data: placement log, no staging (2026-12-26)

Grass tufts, tree meshes and static BLAS input buffers are mapped and written once, then read by the GPU every frame (vertex fetch, any-hit alpha test, hit shading). VMA puts them in host-visible device-local memory: all of VRAM with ReBAR or on UMA, but on a discrete GPU without ReBAR a window of about 256 MB, after which it falls back to host memory read over PCIe. Nothing logged where they landed.

- **Change:** these buffers go through `Device::Create_Static_Buffer` (same VMA flags as before) with a class (grass, trees, BLAS input). `Init_Static_Memory` logs at startup whether host-visible device-local memory spans VRAM or is a small window (`vk_static_buffer.h`, unit-tested in `tests/ww3d2/StaticBufferTests.cpp`). `Log_Static_Placement` logs per class the bytes and buffers created since the level started by placement (device-local host-visible, device-local, host) and the BAR heaps' budgets, 600 frames into each level, at each level change and at exit. Skinned-mesh BLAS input (new every frame) keeps `Rt_Create_Buffer` and is not counted.
- **Proxy:** `OPENW3D_STATIC_MEMORY=host` masks the device-local host-visible types out of these allocations, so they land in host memory like on a PC whose BAR window is full.
- **Result:** 7-11 MB of grass and under 1 MB of static BLAS input per level on Field and Islands. Host memory costs at most 0.15 ms per frame at 3440x1440 native (densest meadow), 0.12 ms at the Field spawn and nothing measurable on Islands with all RT features (`docs/BENCHMARK.md`, "Write-once GPU data placement").
- **Not done:** staging this data into plain device-local memory (`VMA_ALLOCATION_CREATE_HOST_ACCESS_ALLOW_TRANSFER_INSTEAD_BIT`-style: copy from staging in the frame's upload command buffer where the BAR window is small). It was built and measured (commit `62f662ad`), but the proxy cost is under the issue's 0.5 ms close rule, so the extra upload path was not kept.
- **Switch:** the log is always on (a few lines per level); `OPENW3D_STATIC_MEMORY` is a test switch, default unchanged.

## Pipeline cache saved on a worker thread (2026-12-26)

Every map had one 20-24 ms frame in its first in-game seconds, also with all RT features and smoke off (play.log frame 32-58 of the td-b63d16 bench runs on Field, Under and Islands). Cause: `Device::Present` saved the pipeline cache once no pipeline had been built for 180 frames, on the render thread: `vkGetPipelineCacheData` plus writing the file (28 MB then; 173 MB on 2026-12-26 with the shipped prebuild manifest, which took 85-115 ms per save) and the manifest files. The frame of the spike moved with the map because it is 180 frames after that map's last build.

- **Change:** saves during play run on `Device::PipelineSaveJob` (`vkrhi::BackgroundJob`, `vk_background_job.h`: one job at a time on a `std::thread`, `Start` refuses while busy; unit-tested in `tests/ww3d2/BackgroundJobTests.cpp`). The quiet-frame rule and a finished prebuild that grew the cache only set `PipelineSavePending`; `Present` starts the job once it is idle. Reading a `VkPipelineCache` needs no external synchronization, so draws and prebuild workers keep creating pipelines into it meanwhile. The job writes copies of the manifests (their dirty flags are cleared when it starts and set again if a write fails). `Destroy_Draw_Resources` waits for the job before its own synchronous save at exit or option apply, and before destroying the cache. `Log` was already mutex-protected.
- **Log:** `Pipeline cache saved: <KB> in <ms> (worker|render thread), ...`.
- **Result (Field, RT shadows/AO/reflections/GI/relight and smoke off, as `td-b63d16_Field_rtoff`):** largest frame of the first 600 play frames 23.7 ms -> 8.2 ms (avg 7.3 ms); three saves of 85-95 ms ran on the worker. The later 13-19 ms frames of that 60 s run are not saves (the last one finished at frame 332) and the 6.7 s hitch on Islands is a different one (td-8c13fc).

## Lit particles without ray tracing (2026-12-26)

VU-17 of the visual upgrade (`docs/visual-audit.md` finding 17): without ray queries every smoke sprite was the original flat picture, and the game's smoke is dark soot, so a column over a blast was a black blob whatever the sun did. Now alpha-blended smoke sprites are lit by the sun in `ffp.frag` when soft particles are on and the device has no ray queries.

- **Which lighting** (`Particle_Light_Mode`, `vk_particle_light.h`): soft particles on and `OPENW3D_PARTICLE_LIGHT` not 0; with ray queries the RT particle light (`ffp_particle.vert`, unchanged), without them the raster light (`RasterLitParticles`, set in `Create_Particle_Lighting`, no resources). With RT nothing changes: `RasterLitParticles` is false whenever the RT layout exists.
- **Which draws:** world-pass, scene-depth, alpha-blended (`SRCALPHA`/`INVSRCALPHA`) draws without depth bias, lighting off and `DrawLighting` unknown, not halos, not over everything (`ZFUNC` always). Unlike the soft fade the light needs no depth copy, so it also takes the sprites that write depth (the C&C_Field blast smoke and the VU-16 column, `e_master01`, td-672cc3), which keep getting no fade. There is no FVF test: W3D's particle buffers carry a normal, so the RT path's "no normal" test lets almost none of them through (475 of 16000 blended draws on the effects run).
- **Shading** (`Particle_Raster_Lit` in `ffp.frag`; reference and tests `Particle_Normal`, `Particle_Sun_Term`, `Particle_Raster_Light`, `Particle_Raster_Glow` in `tests/ww3d2/ParticleLightTests.cpp`): an approximate normal per pixel from the screen-space alpha derivatives (`dFdx`/`dFdy`, taken in uniform control flow before any discard): it leans outwards from dense to thin by up to 0.8 (full from 0.03 alpha per pixel), so a puff's edges face sideways and its middle the camera. With `n.l` against the sun (view space): the side facing the sun gains up to 0.5, a dense sprite loses 0.12 everywhere and 0.45 more on the side away from the sun, a thin sprite on that side gains up to 1.0 (the sun through it), capped at 1.5. The sun's share of the authored look is 0.7, less for a dim sun (full from a sun colour luma of 0.45; Field's moon 0.52, Islands' sunset sun 0.8). The term scales the colour (0.25..1.5), and its part above 1 is added in the sun's colour (at most 0.35), because a factor alone does nothing on black soot.
- **Why not sky plus sun:** the first version weighed sun against `D3DRS_AMBIENT` as the sky, like the RT particle light. W3D keeps that render state white (`00ffffff` on Field and Islands) and puts the ambient into its lights, so the sun's share came out at a third and the captures were bit-identical to before. The RT path has the same weakness (td-9bd144).
- **Lean shader:** raster-lit draws set `particle_params.z = 2`; `LeanDraw` now also needs `z <= 0`, and the lean module zeroes it, so plain draws keep the 36-register variant.
- **Toggle and default:** part of `SoftParticles` (`--soft-particles`), off with `OPENW3D_PARTICLE_LIGHT=0`. `SoftParticles` defaults to on since 2026-12-27 ("Soft particles on by default" below), so a new install without RT gets the light. Startup log: `Soft particles: on, lit: raster (no ray queries)`, and `Raster lit particles: first draw (sun ..., colour ...)` once.
- **Result** (`OPENW3D_RT=0`, `--upscaler dlss --render-scale 0.67 --visual-defaults --soft-particles on`, before = `OPENW3D_PARTICLE_LIGHT=0`): the standard `effects` sequence (frames 35-91) is fireball and glow only, mean error 0.003-0.2. A later Field sequence (`OPENW3D_CAPTURE_SEQUENCE="60 8 30"`): the smoke column over the building turns from a black void into moonlit grey smoke (mean 0.65-1.27 from `seq_003`). Islands at sunset, blasts on the grass behind the beach (`islands_fx.json`, one camera looking towards the sun, one with it behind): the black blob becomes warm grey smoke with lighter sunny edges (mean 0.6-1.45). Captures, diffs, side-by-sides and the Islands set in `~/renegade-captures/td-aac485/`.

## Lit smoke with ray tracing (2026-12-27)

With ray queries the C&C_Field blast smoke (with volumetric smoke off, `OPENW3D_SMOKE=0`, the sprites e_master01) stayed a black void with the building's outline, while the raster light (above) made it moonlit grey. Two causes, two fixes; captures, diffs, side-by-sides and the bisect runs in `~/renegade-captures/td-672cc3/` (README there).

- **RT particle light reaches W3D's particle buffers:** `particle_lit` no longer tests for a vertex without a normal; W3D's particle buffers carry one (FVF `0x252`), so almost no smoke got the RT light. Alone this changed 0.018 % of the pixels: for sunlit smoke the vertex factor (`Particle_Rt_Base`) is about 1, and the authored look is black soot.
- **Per-pixel sun light after the RT one** (`ffp.frag`, `particle_params.z = 1`; reference and tests `Particle_Sun_Share`, `Particle_Shared_Light`, `Particle_Shared_Glow`, `Particle_Rt_Pixel_Share` in `vk_particle_light.h`): the raster path's alpha-gradient normal, sun term and glow in the sun's colour, with the sun's share scaled by the vertex's shadow ray (`ffp_particle.vert` passes it in the specular alpha; particle draws carry no specular) and by the strength `OPENW3D_PARTICLE_GLOW` (draw constant `particle_ambient.w`; default 1, 0 off, at most 3; startup log `Soft particles: on, lit: on, glow 1.00`). Smoke in the sun's shadow keeps the RT look.
- **Relighting rescaled the smoke** (`ffp.frag` reactive mask): `rt_relight_finish.glsl` spares a pixel by the reactive mask, which holds the largest alpha of the blended draws there (MAX blend). Soft smoke is many thin layers, so the mask stayed far below its coverage and the relighting ratio of the building behind (about 2 or more at night, `OPENW3D_RT_RELIGHT_DEBUG=2`) scaled the smoke's own colour: a dark, or with the glow a bright, slab with the building's outline. Bisect: `--rt-relight off` alone removes it, `--rt-gi`, `--rt-ao`, `--rt-shadows` off do not; fade and clouds play no part. Soft fade-alpha particles now raise the mask by 4x their alpha (`min(alpha * 4, 1)`); the upscalers see these pixels as more reactive too.
- **Result** (RT on, `--upscaler dlss --render-scale 0.67 --visual-defaults`, `OPENW3D_SOFT_PARTICLES=1 OPENW3D_FIRE=0 OPENW3D_SMOKE=0`, Field `OPENW3D_CAPTURE_SEQUENCE="60 8 30"`): before (FVF change only) against after, mean error up to 1.07, up to 3.3 % of the pixels over 8/255 from `seq_004`: the slab becomes a soft, moonlit grey column (`sidebyside/seq_00[467]_final_before_vs_after_spritesmoke.png`); `OPENW3D_PARTICLE_GLOW=0` keeps the soot black but without the slab. With the default volumetric smoke on, glow on against off differs by mean 0.02, no pixel over 8/255.
- **Cost** (30 s fight on Field, a blast every 2 steps, sprite smoke, DLSS 67 %): frame 6.10 ms with the glow, 6.12 ms with `OPENW3D_PARTICLE_GLOW=0`, p99 6.5 / 6.6: noise. A few ALU and two derivatives per lit smoke pixel, no pass, no resource.
- **Open:** the white tank inside the Hand of Nod shows through the lit smoke as a dark shape (it is relit and not covered enough by the mask there).

## Bloom tuning (2026-12-26)

VU-19 of the visual upgrade: the old bloom (strength 2, soft knee centred on 0.8 with half of it as knee, so light from 0.4 up bloomed) put a glow over everything bright in the 2002 content: the sunset sky, sand and grass of Islands, lit walls and pale smoke. It washed out the picture and turned the smoke around a fireball into a flat cream ball (td-cd2682 diag captures).

- **Constants** (`vk_filmic.h`, defaults of `HdrBloomStrength` / `HdrBloomThreshold`, env overrides stay): `BLOOM_THRESHOLD` 1, `BLOOM_STRENGTH` 0.5, `BLOOM_KNEE` 0.5. The knee now starts at the threshold (vk_hdr.cpp passes the shader the centre `threshold + knee`, `Bloom_Knee_Centre`), so nothing at or below 1 blooms: unlit content never does, lit highlights, fire and lights above 1 do. `OPENW3D_BLOOM_THRESHOLD` therefore means the lower edge now, not the knee's centre.
- **Self-lit surfaces:** lamps, strip lights and screens stop at 1 like the rest, so threshold 1 alone took their glow away. A debug view showed they are lit meshes with an emissive material (not the unlit `Texture::Glow` pictures), whose emissive share the world image's alpha already carries (`1 - share`, ffp.frag `AO_SHARE`). The bloom's first step reads it back as a glow weight and moves the threshold towards `BLOOM_GLOW_THRESHOLD` 0.3 and the light's gain towards `BLOOM_GLOW_GAIN` 6 (`Bloom_Glow_Weight`, `Bloom_Share` are the CPU reference of `hdr_bloom_down.comp`). The sky keeps the clear's alpha 0, which reads as share 1; so the pass also reads the scene depth (binding 1) and pixels at the far plane (sky, and particles drawn in front of it, which write no depth) get no glow weight: an explosion against the sky blooms by the normal threshold. Without a matching depth image the glow is off (centre and gain of the normal path).
- **Why these values:** gain 3 / threshold 0.4, 6 / 0.3 and 12 / 0.2 were captured on Field and the interiors (`~/renegade-captures/td-ca7a55/experiments/`): the screens are thin lines on black and the lamps small, so the halo differs little between them; 6 / 0.3 gives the lamps about their old glow without washing the screens and keeps the dark parts of a screen out. Strength stays at the plan's upper bound 0.5.
- **Toggle:** none of its own (part of `HDR`, like VU-14); the env overrides restore the old look for comparisons. With HDR off nothing changes.
- **RT / non-RT:** the same pass with and without ray queries; the non-RT pair changes in the same views by the same amount.
- **Tests:** `tests/ww3d2/FilmicTests.cpp`: threshold >= 1, strength 0.05..0.5, nothing at or below the threshold blooms and blooming light rises with brightness, the old defaults did bloom unlit content (the test can tell), glow weight 1 / 0 / partial for self-lit, plain and edge pixels and 0 for the sky, a white lamp puts at least a quarter of its light into the glow, a white wall none, the fire core under 5 %.
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, against the parent build): Islands and rain change most (mean error 2-11, 12-65 % of the pixels over 8/255; the haze over grass, sand, rocks and buildings is gone, the sunset sky keeps its colours, the picture has its contrast back), the interiors less (mean 0.1-3.8), Field at night least (mean under 0.3), blast frames `seq_000`-`seq_005` 1.3-3.9 (the fireball keeps an orange core and structure instead of a cream disc). Nothing black or NaN-speckled. Lost: the sun's halo on `islands_sky_sun` (the sun stays below 1 and lies in the sky); back since "Sun disc halo with HDR" below. Captures, diffs and side-by-sides in `~/renegade-captures/td-ca7a55/`.

## Sun disc halo with HDR (2026-12-27)

Bloom tuning took the sun's halo away: the engine draws the disc (`Combat/backgroundmgr.cpp` `SkyClass`, additive `Sun.tga`, `Texture::Sky` 2) at 1 at most and in the sky, so it stays under the threshold and outside the self-lit glow. Lowering the threshold for the sky would bring back the glow over the sunset dome that bloom tuning removed, so only the disc changes.

- **Gain:** with HDR the disc's light is multiplied by `SUN_DISC_HDR_GAIN` 4 (`vk_filmic.h` `Sun_Disc_Gain`; `OPENW3D_SUN_DISC_GAIN`, 1..8, 1 = drawn exactly as before). It then lies above the threshold and blooms by the normal path; the tone map takes the core back to white. The sky, the sun's halo picture, the moon and the clouds keep their light. Only into the float world image (`Device::Sun_Disc_Hdr`); with HDR off nothing changes.
- **Path:** the disc's draw is special material 8 (`ffp.frag`, colour times `fall[0].y`), which the clouds already used to dim it. `vk_clouds.h` `Sky_Draw` now also sends the disc that way without the clouds (gain only, nothing dimmed); `Weather_Sky_Constants` puts the gain into `fall[0].y` with or without them.
- **Why 4:** 3, 4 and 6 were captured on Islands (`~/renegade-captures/td-da3638/experiments/`): 3 gives a faint glow, 6 blows the disc up into a large white ball with rays, 4 a small bright disc with a soft glow, the look the visual audit called fine before the tuning.
- **Tests:** `tests/ww3d2/FilmicTests.cpp` (the white disc lies above the knee, puts at least as much light into the bloom as with the old bloom, its rim at a quarter does not bloom, gain 1 without HDR, gain at most 4) and `tests/ww3d2/CloudsTests.cpp` (`Sky_Draw` with and without the clouds and HDR).
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, before = same build with `OPENW3D_SUN_DISC_GAIN=1`): only the views with the sun in the picture change (`islands_sky_sun`, `islands_wf_exterior`, `islands_nod_ref`, `islands_gdi_ref` and their rain twins: mean error 0.2-0.4, 1.6-3.2 % of the pixels over 8/255); the disc is a white core with a pink-orange glow, also where it stands just behind a rock edge. Same with `OPENW3D_RT=0` and with the clouds off (there the disc was not visible at all before). Cost: no new pass; one draw per frame. Captures, diffs and side-by-sides in `~/renegade-captures/td-da3638/`.

## Interiors: power-off lights stay off, lamp halos seen from outside (2026-12-26)

With volumetric fog on, the C&C_Field interiors turned pink and overexposed (weapons factory MCT mean error 92 against 0.2.0, refinery 53), with per-pixel speckle on walls and ceilings. Bisected to the lamp halo medium (`9564be70`); `OPENW3D_VOLUMETRIC_LAMP_HALO=0` alone gave clean walls. Two causes:
- **Power-off lights always on.** `LightPhysClass::GroupID` became `uintptr_t` (upstream 64-bit change), so `READ_MICRO_CHUNK` asked for 8 bytes of a 4-byte micro chunk; `ChunkLoadClass::Read` refuses to read past the chunk end, and every light kept group 0. Buildings put group 0 in `PowerOnLights`, so their red emergency lights (one at every interior lamp, colour 1 0 0, range 6.3 m) were never switched off: 224 instead of 148 level lights at C&C_Field, in the RT light list, in the fog and for dynamic objects. `READ_MICRO_CHUNK_AS(cload, id, var, uint32)` (wwlib/chunkio.h) reads the stored type and assigns it; `Save` writes the id as 32 bits again. Test: `tests/wwlib/ChunkMicroReadTests.cpp`.
- **The eye inside the halos.** The light medium only adds light. Inside a building the eye stands in many overlapping halo spheres (radius up to 8 m), so every view ray gathered about the full lamp light, and the one shadow ray per stretch (the picked lamp often behind a wall) turned it into speckle. A lamp's halo now fades with the eye's distance from the lamp: none within its halo radius, full from `FOG_LAMP_EYE_FAR` (2) x the radius (`Fog_Lamp_Eye_Fade`, spec constant 19, `OPENW3D_VOLUMETRIC_LAMP_EYE_FAR`, 0 = no fade). Street lamps seen from the street keep their halos.
- **Result** (visual set, user INI, against main `11cf532d`): interiors back near 0.2.0 (`int_wf_mct` 92 to 22, `int_ref_mct` 53 to 24, `int_nodref_mct` 38 to 7, barracks 20-30 to 8-11, the rest of the difference is the newer defaults), no pink, no speckle; outdoor views change by the run-to-run noise, the Field street lamp halos stay. Captures and side-by-sides in `~/renegade-captures/td-689638/`.

## Vignette and film grain (2026-12-26)

VU-20 of the visual upgrade, an option, off by default (user decision 2026-12-25): a lens look that darkens the screen's edges and adds a fine, moving film grain, as modern military shooters do.

- **Where:** its own compute pass `lens.comp` (`vk_lens.cpp`, `Lens_Pass`), the last step of `Post_Process` after depth of field, motion blur and the sharpening, at the output resolution (3440 x 1440 after DLSS), before the HUD, so HUD and text get neither. The plan put it into the tone map pass; there it would sit before the temporal upscaler, which treats grain that changes every frame as noise and averages it away (and before CAS, which would sharpen it). Without a temporal upscaler and a render scale below 100 % it runs at the render resolution before the bilinear blit, like the sharpening.
- **Vignette:** `Vignette(r)` (`vk_filmic.h`, CPU reference): 1 inside `VIGNETTE_START` 0.3, then a smoothstep down to `VIGNETTE_CORNER` 0.85 at the corners. `r` is screen-shaped (length of the pixel's offset over the half size, divided by sqrt 2): the middle of every edge sits at 0.71 and gets about 0.91. A round vignette (by the half diagonal) was tried first: on 21:9 it left top and bottom almost untouched and only the sides darkened, which read as uneven lighting more than as a lens. The crosshair area stays at full brightness (`Vignette(0.4) >= 0.98`).
- **Grain:** a monochrome offset of up to +-`GRAIN_AMPLITUDE` 0.015 on the display value, triangular distribution (the sum of two uniform numbers from a pcg3d hash of pixel and frame index, so it changes every frame and has no pattern), weighted by `Grain_Weight(luma)` = 0.4 + 0.6 x 4 l (1 - l): full in the midtones, 40 % in deep shadows and highlights, so the black floor of the grade stays readable and white stays white.
- **Toggle:** `RhiEnhancement::LENS`, `--lens on|off`, INI `Lens`, Options > Visual upgrade "Vignette and grain" (now visible), `OPENW3D_LENS=0/1` overrides. Read every frame, applies at once. `OPENW3D_LENS_STRENGTH=<0..2>` scales vignette darkening and grain together for tuning (1 = the constants above). Only with HDR on (`Lens_Active`, like the filmic pass): without HDR the LDR picture is unchanged.
- **RT / non-RT:** the same pass on both; it only reads the finished picture.
- **Tests:** `tests/ww3d2/FilmicTests.cpp`: `Vignette(0) == 1`, `Vignette(1) >= 0.85` and `< 0.95`, monotonic, clamped, edge middle `< 0.93`, centre `>= 0.98`; `0 < GRAIN_AMPLITUDE <= 0.015`; `Lens_Active` false without HDR or with the option off; `Grain_Weight` within 0..1, 1 at mid-grey, under 0.5 in black. `tests/ww3d2/EnhancementTableTests.cpp`: the LENS row has the env `OPENW3D_LENS`.
- **Cost:** pass `lens` 0.08 ms Islands, 0.09 ms Field (one read and write of the 3440 x 1440 picture); frame +0.10 / +0.20 ms. Option, default off: not counted toward the budget (`docs/BENCHMARK.md` "Visual upgrade budget").
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, before without, after with `--lens on`): every pixel changes by the grain, so judged by mean error and by eye. Mean error 1.6-4.0 Field (night: dark pixels get less grain), 3.4-6.6 Islands, 2.8-5.0 snow, 1.9-4.8 interiors, 2.9-3.3 blast frames; no view black or speckled. By eye: the edges and corners darken visibly on every view, the centre with the crosshair does not; the grain shows on flat sand, snow and walls at 1:1 and is gone from the HUD. Captures, diffs, benches and side-by-sides (`sidebyside/`, `*_x2.png` are 2x crops of centre and corner) in `~/renegade-captures/td-ee22db/`, the round vignette in `after_round/`.

## RT lighting accumulates over frames before its filter (2026-12-27)

Reported while playing (DLSS 67 %, sharpening and clarity on, RT relighting, AO and GI): shadows and shaded surfaces flicker, small bright and dark spots that change every frame, also standing still. Reproduced on `islands_shadow_wall` (8 consecutive frames, `OPENW3D_CAPTURE_SEQUENCE="200 8 1"` with `OPENW3D_CAPTURE_SEQUENCE_VIEW=1`): the door panel in the wall moved by 1.36/255 mean between frames against 0.20 on the lit wall next to it.

- **Cause:** with a temporal upscaler the RT passes trace one ray per pixel with a new pattern every frame (AO 1 ray, GI 1 ray, relighting 1 sun ray + 1 bounce ray) and rely on the upscaler to average it. The three a-trous passes turn the 1-ray noise into blotches of 10-20 pixels that change every frame; DLSS keeps them as detail instead of averaging them, and the sharpening adds to it. Isolated on the door: AO off 2.03 -> 0.76, GI off -> 1.49, sharpening off -> 1.43, RT shadows off no change (the door is not in sun shadow).
- **Fix:** `rt_accumulate.comp` (`Rt_Accumulate`, `vk_raytrace.cpp`) blends each frame's rays into a history of that signal before its filter, for the AO / shadow mask (`RtMaskHistory`), indirect light (`RtGiHistory`) and relighting (`RtRelightHistory`). The pixel's surface point goes into last frame's view (`rt_previous_vp`, last frame's jitter put back, nearest texel); the history is used only where its stored view distance matches the distance from last frame's eye (3 % + 0.1 m), is clipped to this frame's 3 x 3 neighbourhood mean +- 1.5 sigma (agreeing rays, e.g. a shadow that moved or a lamp switched on, replace it at once; in noisy penumbra and AO the box is wide), then this frame is blended in by 0.15. The history is the accumulated (unfiltered) signal, so the filter sees about 1/0.15 frames worth of rays. It is reset after a camera cut, a resize, or a frame without the pass. Only with a temporal upscaler: without one the pattern is fixed and nothing flickers. Constants and the CPU reference in `vk_rt_accumulate.h`, tested by `tests/ww3d2/RtAccumulateTests.cpp`. `OPENW3D_RT_ACCUMULATE=0` turns it off for comparison.
- **Memory:** one render-resolution RGBA16F history per signal (17.6 MB each at 2293 x 960); the result is copied into it rather than ping-ponging two, to keep the memory at one image per signal.
- **Result** (cross build, user settings, DLSS 67 %, 3440 x 1440): mean frame-to-frame change door 1.36 -> 0.24 (p99 6.0 -> 0.9), weapons factory interior `int_wf_mct` 1.14 -> 0.26 (p99 5.9 -> 1.0), lit wall 0.20 -> 0.14; the Field shadow corner and the Islands beach were already calm. Stills against `OPENW3D_RT_ACCUMULATE=0` over the whole visual set: mean error at most 3.7 (`int_wf_mct`, less grain on walls and floor), the rest under 2.2, nothing different by eye. A dolly capture (camera moving through the preroll) shows no trails on the moving weapon or the wall. Khronos validation layer 1.4.370 (forced host layer, see above): no messages from the new pass.
- **Cost** (bench Field, 60 s): accumulate + copy 0.06 ms indirect, 0.12 ms relighting, 0.09 ms mask; frame 8.11 -> 8.43 ms average, p99 8.80 -> 9.00 ms.
- **Moving objects** (2026-12-27): the pixel's surface point is first moved back by its object motion, then put into last frame's view, so vehicles, characters and doors find their history where they were and the distance check compares with where the point was. The motion is the world pass's `ObjectMotion` (rgb = last frame's world position - this frame's, the same target `motion.comp` reads for the upscaler; skins carry their per-vertex motion in it), bound to every RT pass as set 0 binding 8 (`Rt_Dispatch`; the 1x1 dummy without a temporal upscaler). Only texels with a in 0.5 .. 1.5 are motion (`Rt_Accum_Object_Motion`): rocks put their relief normal there (a 2 .. 3) and unwritten pixels keep 0. Grass pixels are not moved: their signal is the ground's under them (`rt_grass_to_ground`), and the blades' sway is not its motion. CPU reference `Rt_Accum_Previous_Point` in `vk_rt_accumulate.h`, tested in `RtAccumulateTests.cpp`. `OPENW3D_RT_ACCUMULATE_MOTION=0` goes back to the camera only for comparison.
  - **Check** (cross build, DLSS 67 %, `OPENW3D_LENS=0`, test vehicle `OPENW3D_CAPTURE_VEHICLE="Nod_Light_Tank_Player 0.06"` sliding side-on past `islands_shadow_wall`, about 8 render pixels a frame): a diagnostic build that painted GI pixels whose history was rejected bright green showed the tank's leading edges and turret rim green with the camera only and clean with the object motion, apart from a thin rim where the hull meets the ground. With the camera only the rest of a side-on vehicle passed the distance check anyway (it moves parallel to its own surface), but read its history from 8 pixels behind. Measured flicker on the tank changed little at that speed (12 x 12 block frame-to-frame change on the hull 0.73 -> 0.72, p95 3.24 -> 3.08); at night on Field the tank carries little ray noise and on and camera-only differ by a smooth 0.7 / 255 over the tank, nothing else. Static views are bit-identical with and without (static geometry writes 0 motion). `OPENW3D_MOTION_TEST="0 0 1"` (every object claims a 1 m move) raises the door's frame-to-frame change from 4.2 to 6.0, as expected when the history is looked up 1 m away: the motion reaches the pass. Khronos validation layer 1.4.370: only the 10 `ShaderOutputNotConsumed` messages already there before. Cost: one more texel read per accumulated pixel (no new pass or image). Captures and the diagnostic in `~/renegade-captures/td-fa0cd4/`.
  - Captures, side-by-sides, GIFs and benches of the accumulation itself in `~/renegade-captures/td-4d9ae3/`.

## Grading strength pass (2026-12-27)

VU-18b of the visual upgrade (user decision 2026-12-25): VU-18 was kept deliberately subtle; with the lighting items (RT AO, sun shadows, GI) and the other post items in, its grade is retuned so the change against the 2002 look is clearly visible. Constants only, no new pass.

- **Pivot:** the grade's contrast pivoted on 0.18 (`0.18 * (c / 0.18)^contrast`), linear mid-grey. The tone map output is display-referred (the 2002 content's own values), where 0.18 is a dark shadow: every contrast above 1 lifted and flattened everything brighter, i.e. most of the picture (an offline re-grade of the captures with contrast 1.25 around 0.18 washed out the sky and the sand). Now `GRADE_PIVOT` = 0.46 (display mid-grey, sRGB of 18 % grey) in `vk_filmic.h` and `hdr_tonemap.comp`: contrast deepens the lower mid-tones and brightens the highlights. Values below about 0.1 stay near where they were because the black floor lifts them back (0.08 -> 0.078 with the night grade).
- **Grades (`LevelGrades`):** default contrast 1.25, saturation 0.80, neutral, floor 0.025; `C&C_Islands` (`SUNSET_GRADE`, was `WARM_GRADE`) contrast 1.35, saturation 0.75, balance 0.98/1.0/1.02, floor 0.025: the sunset sky already tints everything orange and the old warm balance doubled it, so it is now slightly cool, which together with the low saturation takes the orange out of the sky and the lime out of the grass; night (`C&C_Field`, `C&C_City*`) contrast 1.30, saturation 0.76, balance 0.94/1.0/1.07, floor 0.035; snow (`C&C_Glacier_Flying`) contrast 1.25, saturation 0.78, balance 0.96/1.0/1.04 (more contrast clips the bright snow ground). The curve (`D`, `E`) is unchanged: with the pivot at 0.46 and contrast 1.3 its white (`f(1)` = 0.8) comes back to about 0.94.
- **Tests:** `tests/ww3d2/FilmicTests.cpp` `Check_Strong` for every grade: contrast >= 1.2, saturation <= 0.82, grey 0.25 comes out darker than 0.24 (luma) and 0.75 brighter than 0.78 (visible); readability: display 0.15 (a soldier in shade) keeps >= 0.105 in its darkest channel, 0.70 stays below 0.98 (no clipping from the upper mid-tones). Islands: the captured sky (0.66, 0.48, 0.36) and the grass lose chroma. `Apply_Grade` in `vk_filmic.h` is the CPU reference of the shader's grade; the fire core and smoke checks run through it.
- **Tuning method:** the values were picked with an offline re-grade (undo the old grade on the captured TGAs, apply a candidate; `~/renegade-captures/td-2da37f/regrade_lib.py`), then confirmed with real captures.
- **Result** (`--upscaler dlss --render-scale 0.67 --visual-defaults`, against the parent): every view of islands, field, snow and interior changes over noise (mean error 4.9-12.6, PSNR 25.7-32.4 dB). By eye: Islands grass less lime, sky less orange, rocks and shade deeper; Field cooler with deeper mid-tones; interiors darker in the lower mid-tones, lit floors and doorways keep their brightness; snow slightly cooler and crisper. Cost 0 (same pass, same instructions; only constants change). Captures and side-by-sides (`vu_base_rt | before | after`): `~/renegade-captures/td-2da37f/`.

## Snow mission grade (2026-12-27)

The snow mission M02 showed pink sunlit snow and rock, magenta snow in shade, and snow that read very bright. The cast is in the content, not in a pass: with every enhancement off (`--hdr off`, RT, clouds, haze, materials off) the sunlit snow is already (0.78, 0.64, 0.56) and the shade (0.57, 0.52, 0.60); the level lights it with a peach sun (`Materials: sun colour 0.93 0.81 0.54`) under a lilac sky (`Aerial haze: horizon 0.42 0.40 0.46`). M02 had no grade of its own, so the default grade's contrast 1.25 pushed the bright snow further up.

- **Change:** `SNOW_GRADE` in `vk_filmic.h` and a `LevelGrades` entry for `M02.mix`: exposure 0.92, contrast 1.20 (the lowest `Check_Strong` allows), saturation 0.75 (the readability floor), balance 0.86/1.0/1.06, black floor 0.025. The clearly cool balance turns the peach sunlit snow near white and the lilac shade a cool blue; the lower exposure and contrast keep the snow's detail. Constants only, same pass, cost 0.
- **Maps:** a capture scan of M01, M03 to M11 and M13 found no other snow-ground mission (M05 and M07 have snowy mountains but are night and dusk towns with their own light), so only M02 gets the grade. `C&C_Glacier_Flying` keeps `COOL_GRADE`.
- **Tests:** `FilmicTests` checks that M02 gets `SNOW_GRADE`, its exposure is below 1, the captured sunlit snow comes out with r - b < 0.08 and green with red, the captured shade comes out r <= g <= b; the snow grade passes `Check_Strong`, `Check_Readable` and the fire core check. The cream smoke check measures the snow grade against what the grade alone leaves of the smoke (the white mixes must keep 70 % of its r - b), because the cool balance takes the warmth out on purpose.
- **Tuning:** exposure 0.85 made the snow dull grey (mean 0.33 against 0.40), 1.0 kept it pale; 0.92 gives white snow with visible detail.
- **Result** (code defaults, RT on, 8 generated views of `M02.mix` against the parent): every view changes over noise (mean error 9.3 to 13.9, 81 to 95 % of the pixels above 8/255; noise of two runs at most 0.03 mean). Sunlit snow at the spawn (171, 143, 130) -> (137, 135, 131), snow in shade (140, 128, 150) -> (110, 118, 143). Without RT the same. Captures, side-by-sides and the map scan: `~/renegade-captures/td-ccdffb/`.

## Environment overrides read once (2026-12-27)

`Rhi_Get_Upscaler`, `Rhi_Get_Dlaa` and `Rhi_Get_Render_Scale` read `OPENW3D_UPSCALER` / `OPENW3D_RENDER_SCALE` with `getenv` on every call. `Temporal_Active()` calls `Rhi_Get_Upscaler`, and the draw path calls `Temporal_Active()` several times per draw (`Get_Sampler` up to five times alone). Under Proton each `getenv` scans a few hundred entries, about 1 us: 2.1-2.4 ms of the 2.8-3.1 ms CPU per frame in `DrawIndexedPrimitive` at Field (docs/BENCHMARK.md "Draw path: getenv in Get_Sampler").

- `RhiEnvOnce` (`rhi/rhi_env_once.h`, portable): reads a variable at construction and keeps the value (nullptr if unset). Used as a function-local static in `rhi.cpp`; C++11 makes its construction thread-safe. The game never changes its own environment, so the override behaves as before.
- New per-draw or per-frame code must not call `getenv` directly: cache it in a `static const` (as most features already do) or use `RhiEnvOnce`. `OPENW3D_MOTION_LOG` in `SetMotionObject` was the other per-draw call and is now a `static const bool`.
- The push descriptor rework (constants through a dynamic-offset UBO or push constants, vertex data at stride-aligned ring offsets) is not done: push, vertex binds and `vkCmdDrawIndexed` together measured about 0.1 ms per frame.
- Test: `tests/ww3d2/EnvOnceTests.cpp` (value kept after the environment changes, unset stays nullptr, empty stays empty).

## RT idle skip keeps the scene for cloud shadows and wet ground (2026-12-27)

`Rt_Scene_Wanted` (see "RT scene only on frames that trace") did not count the weather pass (`Rt_Weather_Pass`, `rt_weather.comp`), which traces against the TLAS (cloud shadows, rain shelter, puddle reflections) and sits in step 5 of `Rt_End_World` behind `RtTlasValid`. With volumetric smoke as the only RT feature, cloud shadows and wet ground vanished on frames without smoke and popped in when smoke appeared.

- **Change:** the strength math of the pass moved to `vk_clouds.h` (`Cloud_Shadow_Strength`, `Ground_Wetness`, `Weather_Pass_Draws`); `Device::Weather_Strengths` feeds it the frame's state and is asked by both `Rt_Weather_Pass` and `Rt_Scene_Wanted`. A frame keeps its RT scene exactly when the weather pass would draw something (shadow > 0 or wetness > 0).
- **Cost:** on a cloudy or wet map with smoke as the only RT feature the idle skip no longer saves the scene build there (Field spawn, 3440x1440, no upscaler, 45 s bench: 2.85 ms/frame with the weather missing -> 3.30 ms with it, `OPENW3D_RT_IDLE_SKIP=0` 3.39 ms; RT profile scene 0.22 ms + weather 0.26 ms, before 0 + 0). Clear dry maps still skip. The default settings (RT shadows/AO/GI/relight on) already built the scene every frame and are unchanged.
- **Tests:** `CloudsTests` covers the shadow strength (off without clouds, sun, noise picture, cover or strength; weaker at night and under a closed cover), the wetness clamp and when the pass draws.
- Bench runs: `~/renegade-captures/td-0eecd8/bench/`. The 8-view captures of the three builds are byte-identical (`~/renegade-captures/td-0eecd8/rendiff/`): those frames had the RT scene on already, so they cannot show the difference.

## Skin BLAS refit (2026-12-27)

CPU-skinned meshes (characters) draw from the dynamic vertex buffer, so every skin got a new BLAS each frame: its inputs copied, two buffers allocated, an AS object created, a full build, all freed after the frame. With a crowd that grew to 0.5-0.9 ms of CPU and 0.2-0.3 ms of GPU per frame at 32-64 soldiers (docs/BENCHMARK.md "RT scene with a crowd of skinned characters"). Now a skin's BLAS is kept and refitted.

- **Identity:** a skin's place in the dynamic vertex buffer moves with what else is visible, but each skinned `MeshClass` instance owns its own polygon range in its `DX8SkinFVFCategoryContainer` index buffer (`Register_Mesh_Type` adds skins per instance). So a skin draw is keyed by (index buffer, its version, index range, vertex count, min index, stride, attribute layout, alpha), not by the vertex buffer. Two soldiers of one model never share a key. A new skin registered into the same index buffer bumps its version: every skin of that buffer is built anew once, the old entries are freed 30 frames later.
- **Two slots per skin:** two frames are in flight and the last one may still trace a skin's BLAS and read its hit-shading attributes, so each skin keeps two sets (AS, its storage, the host-visible input buffer). A frame takes the slot the GPU has finished with: built last frame, the other slot (two frames old) is built now as a refit (`MODE_UPDATE`) with the last frame's tree as source; after a gap (not drawn, a frame without tracing, a failed batch) both are finished and it gets a full build. The material table is written per frame, so the attribute address follows the slot. No new barriers: the existing barrier after each frame's builds orders them before the next frame's builds that read the source tree. The plan is `Rt_Skin_Step` in `vk_rt_skin_refit.h` (test `ww3d2_rt_skin_refit_tests`).
- **Full rebuild** every 256 frames per skin (`RT_SKIN_REBUILD_FRAMES`, `OPENW3D_RT_SKIN_REBUILD`; 32 until a 2026-12-27 measurement found no trace cost from older trees and 0.05 ms of GPU per frame at 64 soldiers for the 32-frame rebuilds, docs/BENCHMARK.md "RT skin refit: full rebuild every 256 frames"), staggered by key so a crowd that appeared together does not rebuild on one frame: a refit keeps the tree of the last build and its boxes loosen as the pose moves away. All builds keep `PREFER_FAST_BUILD`, now with `ALLOW_UPDATE`; the update scratch size is taken from the first size query, so refits skip it.
- **Per frame** only positions and normals are copied from the draw and written into the slot's input buffer (indices, UVs, colours stay from the first build); the object bounds follow the pose. A skin not drawn for 30 frames is freed (both slots, deferred until its frame slot comes round).
- **Scratch:** a frame's BLAS batch used to allocate and free its scratch buffer; batches up to 16 MB (every skin frame) now reuse a per-frame-slot buffer that grows by 1.5x (`Rt_Blas_Scratch_Pool_Size`); bigger batches (a level's static geometry) still get a buffer of their own, so the kept one stays small.
- `OPENW3D_RT_SKIN_REFIT=0` restores the old per-frame build. `OPENW3D_RT_LOG=1` now adds the CPU time of skinned-mesh copies and of the BLAS work to the `RT: GPU time` line and `refits` to the `RT: frame` line. The capture harness got `OPENW3D_CAPTURE_SOLDIERS="<count> [preset] [spacing]"` and `OPENW3D_CAPTURE_SOLDIERS_AT="x y degrees"` (`rendercapture.cpp`) for crowd scenes.
- **Result:** 32 / 64 soldiers: CPU BLAS work 0.33 -> 0.07 / 0.63 -> 0.13 ms, copies 0.14 -> 0.09 / 0.28 -> 0.17 ms, GPU "scene" 0.31 -> 0.19 / 0.39 -> 0.23 ms (DLSS 67 %); images pixel-identical with and without, also while the soldiers animate; validation layer clean.
- **Not checked:** AMD/Intel refit speed and quality, Vulkan synchronization validation.
- **Big pose changes (2026-12-27):** measured with a crowd that runs, dives, kicks and slides 3 m back and forth (`OPENW3D_CAPTURE_SOLDIERS_ANIM`, `OPENW3D_CAPTURE_SOLDIERS_MOVE`, see `rendercapture.cpp`; docs/BENCHMARK.md "RT skin refit under big pose changes"): the trace passes cost the same with refitted trees as with a fresh build every frame, also with the 32-frame rebuild switched off (`OPENW3D_RT_SKIN_REBUILD=1000000`, about 5000 frames of refits on one tree). The rebuilds cost about 0.055 ms of GPU "scene" per frame at 64 soldiers. Poses that do not come back (2026-12-27): soldiers that fall and lie for good (`OPENW3D_CAPTURE_SOLDIERS_ANIM` names ending in `!` play once and hold) and soldiers running round circles so place and heading keep changing (`OPENW3D_CAPTURE_SOLDIERS_MOVE="<m> <s> circle"`) trace as fast with refitted trees as with fresh builds, also never rebuilt; the 256-frame rebuild stays as a bound (docs/BENCHMARK.md "RT skin refit with poses that do not come back").
- **Only keys that come back (2026-12-27, M01 fix):** every draw from a dynamic vertex buffer took the skin path, also draws whose key changes every frame. In M01 right after the intro about 300 tiny dynamic draws per frame (about 3.5 triangles each) got a new key every frame, so each made a kept skin (two AS objects, four buffers) that was never refitted and lived until the 30-frame eviction: 9000 kept BLASes, 360 ms of CPU BLAS work per frame, the game at 5 fps. Now a dynamic draw becomes a kept skin only when the same key was also drawn last frame (`RtSkinCandidates`, vk_rt_skin_refit.h); until then it is built for this frame only, as every dynamic draw was before the refit. Real skins start refitting one frame later; the crowd keeps 187 of 192 skins refitted per frame (docs/BENCHMARK.md "M01 after the intro").

## Soft particles on by default (2026-12-27)

VU-17 ("Lit particles without ray tracing") lights alpha smoke sprites without ray queries only when `SoftParticles` is on, and the option defaulted to off, so new installs and `--visual-defaults` on GPUs without RT never got it. User decision 2026-12-27: `SoftParticles` defaults to on for every GPU, the RT path included (no per-path default).

- **Change:** `default_on` of the `SOFT_PARTICLES` row in `rhi_enhancements.h` (INI default, `--visual-defaults`); `EnhancementTableTests` checks it. Existing `openw3d.ini` files keep their stored value, as for every option.
- **What it turns on with RT:** the depth fade (`vk_soft_particles.h`, scene-depth copy before the first soft particle), the RT particle light (`ffp_particle.vert`) and, through `Rt_Enabled_Wanted` and `Rt_Scene_Wanted`, the RT scene on every frame. At code defaults the scene was on anyway (water, weapon lights, smoke and the RT lighting want it); with every other RT feature off the Field weather pass still kept it on in the measured case.
- **What it turns on without RT:** the fade and the VU-17 raster light (`Soft particles: on, lit: raster (no ray queries)` with no flag given).
- **Cost** (`docs/BENCHMARK.md`, "Soft particles on by default"): world raster +0.00 / +0.09 / +0.13 ms on Islands / Field / the `effects` fight, frame time within noise; +0.08 ms on Field with every other RT feature off.
- **Look with RT:** over the noise on every view with particles but tiny (mean error at most 0.055, PSNR 56 to 69 dB), not visible by eye: with HDR the fireballs and smoke are ray marched, and the RT particle light lights only the sprites without a normal (td-9bd144). Captures in `~/renegade-captures/td-c3740f/`.

## Smooth silhouettes: weld per lock, grouping kept (2026-12-27)

The welded normals of a vertex buffer (`Get_Welded_Normals`, vk_draw.cpp) were rebuilt over the whole buffer whenever its version changed. Skins draw from the shared dynamic vertex buffer, whose version changes with every lock, so each skin category's lock re-welded all 5000+ vertices: 15 rebuilds and 0.96 ms CPU per frame with 64 soldiers in view (docs/BENCHMARK.md "Smooth silhouettes in a crowd").

- **Range:** `Buffer::Lock` records its byte range. A draw that lies inside the buffer's last lock welds only that lock (`Weld_Range`, vk_weld.h); otherwise the whole buffer as before (static buffers, which are filled by many locks at load and then welded once). All visible skins of a category are written in one lock, so welds across the skins of one character (seams between its meshes) stay; what is lost is welding against stale vertices of earlier locks, which was never meant.
- **Grouping kept:** which vertices share a position is kept per buffer and welded vertex count (`WeldGroups`; the same skins give the same count each frame wherever their lock lands). The next weld first checks that every vertex still sits bit-exactly on its group's first vertex; if so it skips the hash table and only sums the normals, otherwise it builds a new grouping. Coincident vertices of a skin are deformed alike, so the check holds while the same skins are visible. Two groups that come to coincide are not merged then (different parts of a mesh that touch for a moment). The result is otherwise the same as a fresh weld (`WeldNormalsTests`). The kept groupings are bounded, because the lock's count changes with every set of characters in view and every skin LOD switch while the shared buffer is drawn every frame: a count not welded for 256 frames is dropped in the periodic sweep, and past 16 counts a new one first drops all not used this frame or the last (all of them if that is not enough), so the few counts that repeat each frame (one lock per skin category) stay kept.
- **Memory:** the weld's working vectors (`WeldScratch`) are kept on the device instead of allocated per rebuild.
- **Switch:** `OPENW3D_PN_WELD_RANGE=0` welds the whole buffer from scratch every time (the old path), for comparisons.
- **Perf log:** the `perf:` line ends with `welds <rebuilds> verts <vertices> weld <ms>` per frame (`DrawPerf::Add_Weld`, vk_draw_perf.h).
- **Result:** 64 / 32 soldiers: weld CPU 0.96 -> 0.45 / 0.47 -> 0.22 ms per frame, images pixel-identical to the old path (still and animated crowd).
- **Not checked:** vehicles with smooth silhouettes in a crowd (one character model measured), AMD/Intel CPUs.

## RT render targets: half-size fog image, freed when switched off, VRAM log (2026-12-27)

The RT passes keep their images (RGBA16F, 8 B per pixel, at render resolution; RtSurface RGBA32UI, 16 B) in `Rt_Ensure_Image` (`vk_raytrace.cpp`). Three changes, sizes and rules in `vk_rt_targets.h` (test `ww3d2_rt_targets_tests`):

- **RtFogHalf at half resolution each way** (`Rt_Ensure_Half_Image`, `Rt_Half_Extent` = (n + 1) / 2). The volumetric fog march and the smoke's half-resolution march only ever wrote the top left quarter of a full-size image. Every cell the shaders touch fits the new size at odd and even sizes: `rt_volumetric.comp` marches cells with cell x 2 < render size, its upsample clamps to (render - 1) / 2, its resolve uses (render + 1) / 2 cells; `rt_smoke.comp` mode 1 writes and mode 2 reads below render / 2. The shaders address the image with `texelFetch`/`imageStore` in cell coordinates, so they are unchanged (comments only).
- **Images of switched-off passes are freed right away** (`Rt_Free_Unused_Targets`, once per frame before the ray passes) instead of at the RT shutdown: shadows and AO off frees RtMask[2], RtReservoir[2] and the mask history; indirect light off frees RtGi[2], RtGiTexture and its history; relighting's light images (RtRelight[2], RtRelightBaked, its history) go when relighting is off, also when the bump maps keep the surface detail pass running, which never used them (`Rt_Relight_Light_Images`, the same test as the DETAIL_ONLY branch of `Rt_Relight_Passes`, which now makes the light images only after that branch); the accumulation histories go without a temporal upscaler; the fog histories with the fog or its history off, RtFogHalf with fog and smoke both off. Turning a pass on makes them again through the Ensure checks (one frame of allocation, an options change). Passes skipped only by content (no indirect-lit objects in view) keep their images, so nothing allocates and frees while playing.
- **VRAM log:** `Rt_Log_Target_Bytes` sums the VMA allocation sizes of the RT targets after the ray passes and logs a line when the sum changes (a resize, a pass on or off): `RT targets 3440x1440: 574.5 MB (output+surface ..., shadows/AO ..., indirect ..., relight ..., histories ..., fog ...)` (MB = 2^20 bytes).
- `OPENW3D_RT_TARGETS_KEEP=1` restores the old behaviour (full-size RtFogHalf, nothing freed early, relight light images also for the detail pass) for comparisons.
- **Result** (BENCHMARK.md "RT render targets"): all RT on at 3440x1440 native 604.7 -> 574.5 MB; GI and relighting off 483.8 -> 332.6 MB; images bit-identical; switching GI or relighting off in game frees 71.7 MB at 2293x960 (DLSS 67 %), no growth over repeated toggles, validation clean.
- **Not checked:** a real 4K output (the numbers for 4K are scaled from the 3440x1440 allocations); AMD/Intel allocation padding.

## RT scene keep window by seconds (2026-12-27)

Prelit and level instances stayed in the TLAS for `RT_PERSIST_FRAMES` = 600 frames after their last draw, and static BLASes nobody used were freed after `RT_EVICT_FRAMES` = 600 frames. 600 frames are 2.5 s at 240 fps and 20 s at 30 fps, so high frame rates lost casters behind the camera (their shadows popped when turning round) and rebuilt their BLASes after every look around, while low frame rates kept stale geometry long.

- **Change:** both windows are seconds of a steady clock (`RtFrameSeconds`, taken in `Rt_Begin_Frame`; `LastSeconds` next to `LastFrame` on `RtBlas` and `RtPersistentInstance`). Policy in `vk_rt_residency.h` (test `ww3d2_rt_residency_tests`): `RT_KEEP_SECONDS` = 15 s for both; a BLAS kept alive by a persistent instance takes that instance's last draw, as before. Refitted skins keep their 30-frame window (`RT_SKIN_EVICT_FRAMES`), per-frame skin BLASes stay per frame.
- **Memory bound:** every 64 frames (the eviction sweep) `vmaGetHeapBudgets` is read; while any device-local heap is at 90 % of its budget or more, the window is 2.5 s (what 240 fps had), so the kept geometry gives memory back. A change is logged (`RT keep: memory pressure ...` / `pressure gone`).
- **Log:** every 30 s (10 s with `OPENW3D_RT_LOG`) a line `RT keep: frame, window, N static BLAS resident (MB, AS storage plus hit attributes), prelit instances kept, static BLAS evicted, of them rebuilt (since start), VRAM usage of budget; RT GPU time of the frames that built static BLASes (average, max)`. A rebuild is a static BLAS key freed by the window and drawn again (`RtEvictedKeys`, cleared at the RT shutdown and past 100000 keys).
- **Switch:** `OPENW3D_RT_KEEP_SECONDS=s` sets the window; `0` restores the 600-frame windows (A/B runs).
- **Bench aid:** `OPENW3D_CAPTURE_PLAY_TURN=s` (`rendercapture.cpp`, with `--capture-play` and `--capture-views`) moves the play camera to the next view every s seconds of wall time, a look around for the same seconds at any frame rate.
- **Result** (`docs/BENCHMARK.md`, "RT scene keep window"): Islands look-around at 94 fps uncapped, 9 s out of view per direction: 568 rebuilds in a minute with the 600 frames, 0 with 15 s; 29 prelit casters behind the camera were missing from the TLAS with the old window. 0 rebuilds at a 60 fps cap either way. 0.4 MB more BLAS kept. The rebuild frames' GPU cost was small on Islands.
- **Risk:** a prelit or level object that moves (keyed by its transform) leaves its old placements in the TLAS for the window, now 15 s at any frame rate (before 600 frames: shorter above 40 fps, longer below). The shadow maps' kept casters detect movers (8 frames of new placements); since `4df87245` the RT scene does the same plus a distance check (`vk_rt_mover.h`, counted as `moving geometries not kept` in the keep line).
- **Movers checked in play** (2026-12-27): the doors and elevators of the shipped maps are not prelit, so they never reach the kept set and leave no trail. A temporary diagnostic (patch in `~/renegade-captures/td-6472d5/`) listed every door and elevator per level and logged each draw whose placement changed on 8 frames in a row with its keep flags. Doors (`MPDR_0`, `MPGDR_0`, the weapons factory `WEP#SHUNT`) are on every multiplayer map, elevators only in the campaign (M00 to M11, e.g. `HND_ELEV02`, `COM_LIFT` in M01). C&C_Field: the soldier walked out of the power plant (`OPENW3D_PLAY_INPUT`) and its door opened and closed twice in view. M01: the camera was fixed on `HND_ELEV02`, which went up and down while AI soldiers opened doors. Every moving draw, the door panels and the elevator car and doors included, was dynamically lit (not baked, not level geometry, so `Rt_Instance_Persists` is false). The keep line stayed at `0 moving geometries not kept` and the kept counts went up and down with the view only. So the detection guards only prelit movers in mod or custom maps; none of the shipped content has one.
- **Not changed:** the shadow maps' kept casters (`SHADOW_PERSIST_FRAMES`) and the kept tree crowns (`TREE_KEEP_FRAMES`) still count frames (follow-up td-db5564); the geometry name cache (`GEOMETRY_KEEP_FRAMES`) only costs a rehash on a miss.

## Off-screen units in the RT scene (2026-12-27)

Units (vehicles, characters) are in the TLAS only in frames that draw them: they move, so they are not kept like prelit geometry (`Rt_Instance_Persists`). The scene draws only what passes its frustum and visibility culling, so a unit whose shadow falls into the view while the unit itself is culled cast no ray traced shadow, and the shadow popped in when the unit came into view.

- **Change:** `CombatManager::Render_Shadow_Only_Units` (`combat.cpp`), after the scene render, draws such units with `RhiTraceMode::SHADOW_ONLY` (in the TLAS and the shadow map casters for this frame, never on screen), together with the player's own body in first person (the path that existed). Candidates are the `SmartGameObj`s that are in the scene, not hidden and not stealthed, and that the scene did not draw in this render: `PhysClass::Get_Last_Render_Frame` against `PhysicsSceneClass::Get_Render_Number`, a counter of scene renders stamped in `Render_Objects`. `LastVisibleFrame` was not usable: it carries the simulation frame, which stands still while the capture harness renders its views (and in any render without an update), so a unit drawn once counted as drawn in every later view.
- **Selection** (`unit_shadow_reach.h`, test `combat_unit_shadow_reach_tests`): the capsule the unit's bounding sphere sweeps away from the sun, `(2 r + 5 m) / sun_z` long (at most 60 m), must not lie wholly outside any frustum plane, and the sphere must be within 120 m of the camera (the harvester across the map, culled but inside the long frustum, is left out). Dazzles are switched off for these draws (`DazzleRenderObjClass::Enable_Dazzle_Rendering`), or a culled vehicle's headlight halos would show.
- **Switches:** `OPENW3D_RT_OFFSCREEN_UNITS=0` leaves the off-screen units out (A/B runs). `OPENW3D_RT_OFFSCREEN_LOG=1` writes per render the units, those the scene drew, those drawn shadow only and the to-sun vector to `_offscreen_units.log` in the working directory.
- **Checked** (cross build, C&C_Islands at sunset, to-sun -0.72 -0.51 0.47, captures in `~/renegade-captures/td-6ddb92/`): with a soldier (`OPENW3D_CAPTURE_SOLDIERS_AT`) or a mammoth tank (`OPENW3D_CAPTURE_VEHICLE`) just out of frame and its shadow in view, both builds give the same image: the scene's grid cull tests the cull box (the soldier's bounding sphere is 3.4 m), which still reaches the frustum, so the unit is drawn off screen and was in the TLAS already. At this sun height no shadow outruns its unit's cull box, so no case was found where the change shows on screen. It matters where a shadow is longer than that margin (lower sun, tall units) or the unit is culled by the level's visibility table. The log confirms the selection: drawn units are skipped, the far harvester is left out by the distance cap.
- **On-screen case** (td-03996d, captures in `~/renegade-captures/td-03996d/`): the mammoth's cull box is 7.4 x 13.8 x 4.9 m (half extents 3.71 6.89 2.46, barrels included), so on flat ground its corner along the shadow (about 7 m from the centre) reaches as far as the shadow of its 3.8 m top (1.88 x 3.8 m): culled exactly when its shadow leaves the frame. Islands has the lowest sun of the 13 multiplayer maps (to-sun z: Islands 0.47, Mesa 0.57, Hourglass and Volcano 0.64, Complex 0.71, Under 0.77, Canyon, Field and Walls 0.82, City and Glacier_Flying 0.91), so no map gives a longer shadow on flat ground. What does show it is a unit standing high: a mammoth on top of the rock at 36 -142 on Islands (`OPENW3D_CAPTURE_VEHICLE=GDI_Mammoth_Tank_Player`, `OPENW3D_CAPTURE_MODELS_AT="36 -142 0"`, `OPENW3D_CAPTURE_MODELS_DIST=0`; its base ends up at about 13 m) casts its shadow 25-32 m away on the grass, around 56..62 -128..-124, where it lengthens the rock's shadow. Looking down at that patch with tank and rock out of frame (views file `rockshadow.views`: `sh_down 59 -126 14 59.1 -125.93 0`, `sh_down_low 58 -127 8 58.1 -126.93 0`), the scene culls the tank and `OPENW3D_RT_OFFSCREEN_UNITS=0` vs `1` differs by eye: 9.5 % of the pixels above 8/255 in `sh_down_low`, 3.5 % in `sh_down`, a soft tank-shaped shadow (wide penumbra this far from its caster) that is missing with the switch off. Control `rock_side` (tank in view, drawn by the scene in both runs): 0.05 %. The same situation in play: a unit on a cliff, a roof or a bridge above the player, or an aircraft, whose shadow falls into the view far from it.

## Offline subdivision probe (experimental, phase 3 probe, 2026-12-27)

Superseded by "Smooth vehicles (SmoothVehicles, on by default; generated by the setup)" below: the script now lives in `setup/hd/hd_meshes.py` (its command line stays for measurements).

Not part of the renderer or the setup: the probe (then `tools/geometry/subdiv_probe.py`) subdivides `.w3d` meshes from the player's archives into loose files (Loop, creases at `--crease-deg`, at authored normal splits and at lone folds between flat plates (`--fold-ratio`, keeps angular armour hard), UV seams kept, skins subdivided in the bind pose of their hierarchy, splitting only edges whose ends share a bone, vertices moved only along the normal unless `--full-loop`), staged into `<game>/Data` for one run with `rrtest.py capture|capture-set|bench --stage-dir DIR` (a file already in `Data` is refused; the copies are removed afterwards, also on error). Collision meshes are never replaced; `--split-collision` keeps them byte for byte as hidden meshes (hit tests ignore the hidden flag) and adds render-only copies to the HLOD, which works for models placed through their HLOD (vehicles) but hides map terrain, whose meshes the level places one by one. Results: `docs/BENCHMARK.md`, "Geometry probe 2: offline subdivision of round meshes". Its 48 ms CPU cost was RT kept-skin churn from the sorted (alpha-blended) subdivided meshes, gone since `1267af06`; at level 2 those sorted meshes still split into hundreds of pool draws (`SortingRendererClass::Flush_Sorting_Pool`). Each draw used to copy its mesh's whole vertex range (35 MB a frame); the pool now writes one vertex block per draw with just the vertices it uses (`sortingrun.h`, `OPENW3D_SORT_RUN_RANGE=0` for the old layout), 8.55 -> 6.48 ms with the same image. Opaque meshes of the pool (opaque polygons or passes of a sorted mesh: no blending, depth written, LESS/LEQUAL test, not over an earlier sorted pass of the same vertices) skip the depth sort and are drawn first, one draw each (`Sorting_Hoistable`, `OPENW3D_SORT_HOIST=0` sorts them all again): level 2 draws 2092 -> 815, and RT no longer builds a BLAS per run.

Skins (2026-12-27, `docs/BENCHMARK.md` "Subdivided skins: frame cost and motion"): subdivided skins look right only in the bind pose. In motion every edge between two bones stretches, because the engine binds a vertex to one bone (`W3dVertInfStruct`, no weights) and the new vertex on such an edge follows one end rigidly: tank road wheels turn into a saw-tooth once the suspension settles (level 2; smeared at level 1), soldiers get wedges at the hips and spikes at the shoulders (both levels). Characters also cost too much (64 animated soldiers: +0.56 ms CPU in draws at level 1, +2.0 ms frame at level 2). So GEO-02 leaves skins unsubdivided (`--no-skins` in the probe, `skins=False` with reason `"skin"` in Task 2); doing them right would need weighted influences in the engine or subdividing only edges whose ends share a bone. New ids on a split edge now come from the end with the lower welded id, so both copies of the edge follow the same bone (the old lower-index rule could part them; no game file had that case). Since td-3c2d18 the probe splits only edges whose ends share a bone (triangles with one or two split edges become two or three, no T-junctions), and the stretching is gone at both levels (`docs/BENCHMARK.md` "Subdivided skins without stretching"); vehicle skins can join GEO-02, characters stay out for cost. GEO-02 subdivides them since td-12cdaa: `--skins-only v_*` (Task 2's `skins=True`) splits the skins of the vehicle files and left the 13 skins of `dsp_*` props (flags, windsocks, chains, Tiberium trees) as they were until td-55603c checked them in motion: no stretching or gaps, so `skins=True` covers `v_*` and `dsp_*` (`docs/BENCHMARK.md` "Subdivided prop skins"). A subdivided skin's header box and sphere are written in model space (the bind pose), as the exporter writes them; until td-55603c they came from the bone-space vertices, a box in the wrong place for `MeshClass::Get_Obj_Space_Bounding_Box` (bare props placed by their lowest point stood up to 1.5 m in the air).

## Smooth vehicles (SmoothVehicles, on by default; generated by the setup) (2026-12-27)

GEO-02: rounder wheels, barrels and hull curves on vehicles and props, made offline on the player's PC. The setup option "Smooth vehicle shapes" (unchecked; level 1 checked below it, level 2 selectable) runs `make_hd.py --meshes 1|2`, which runs `setup/hd/hd_meshes.py make()`: the vehicle and prop models of `always.dat` / `Always2.dat` (`v_*`, `dsp_*`, `p_*`, `w_rock*`) are subdivided normal-only (Loop positions moved only along the normal, creases at 35 degrees, authored normal splits and lone folds kept), and each file in which a mesh changed goes to `<HD folder>\meshes\<file>.w3d` (temporary name, then renamed), with `meshes.json` written last: `{"version", "level", "skins", "files"}`. While a run is busy the index keeps the last run's `files` and adds `pending`, so a killed run leaves nothing the game loads and nothing the next run would take for the player's. Files the generator never listed are never touched; the uninstaller deletes only the listed ones.

- Left as they are: collision and hit meshes (kept byte for byte with the hidden flag; a render-only copy goes into the HLOD, so hits and collisions use the original shapes); meshes the engine sorts (a shader of the first pass blends without alpha test: `MeshModelClass::read_shader_ids`) when more than half of their triangles blend, and every mesh with a static sort level, reason `"blended"` (`blended_share`, `MAX_BLENDED_SHARE` 0.5): the 755 wholly blended sorted meshes of the 449 files are decals, logos, glass, shadow cards and muzzle flashes, flat and with nothing to round, and their blended triangles interleaved with other sorted meshes are what split the sorting pool into many small draws (td-9198a2). Since td-74b06e the 33 sorted meshes with a small blended part are subdivided: the tyres of the Nod buggy, Nod truck and mobile artillery (opaque tread with a blended hub decal of 4 to 20 triangles in one pass) and the medium tank's hatch; the pool draws their opaque triangles first (td-b90689). Their blended triangles are split only along edges they share with opaque ones (td-9497d7, `subdivide(keep=)`), so a hub decal that is its own geometry keeps its few triangles and the depth sort stays short. The medium tank's gun (62 of 78 triangles blended) and the recon bike's suspension skin (8 of 12) stay as they are; skins of `dsp_*` files (not checked in motion); skins of `v_*` files are subdivided, splitting only edges whose ends follow one bone (td-3c2d18).
- Game: `HDMeshes` (`Code/ww3d2/hdmesh.h`, index and switch in `hdmesh_index.h`) reads `meshes.json` once. `WW3DAssetManager::Load_3D_Assets(const char *)` loads the replacement from the HD folder when the option is on and the file is listed, else (or if it fails to load) the archive's model as before. `OPENW3D_HD_MESHES_LOG=1` logs each replacement to `_hdtextures.log`.
- Option: `RhiEnhancement::SMOOTH_VEHICLES` (`SmoothVehicles`, `--smooth-vehicles on|off`, `OPENW3D_SMOOTH_VEHICLES`), on by default; it does nothing until the files exist, and the Visual upgrade tab greys its checkbox with "Not generated (setup option)". The INI value and `--visual-defaults` are a default that capture runs (`--capture-map`) count as off, like the HD textures, so regression baselines and benches stay comparable; the flag and the variable are explicit and win.
- When a change applies: the plan expected restart-only, because prototypes were thought to live across maps. They do not: the level unload calls `WW3DAssetManager::Free_Assets` (`Code/Commando/level.cpp`, `CombatManager` scene shutdown), and models load again on first use. So the option is not restart-only (table column `restart` false, no renderer rebuild): a change applies to models loaded after it, i.e. fully from the next map, and the note next to the checkbox says so. Models already loaded in the running map keep their shape until it ends.
- RT and non-RT behave the same: the subdivided meshes are ordinary meshes for the raster and the RT scene (skins go through the skin refit as before). No fallback is needed; without the files the option is inert.
- Constants and why: `MAX_BLENDED_SHARE` 0.5 (td-74b06e) takes every mixed tyre and leaves the mostly blended gun; it costs nothing on Islands and +0.25 ms `CPU in draws` with the buggy close up at level 2, about +0.07 ms since the blended triangles stay unsplit (td-9497d7: 774 -> 479 draws); level 1 default (free within the noise; level 2 costs 0.03 ms GPU and up to 0.08 ms CPU at five vehicles close up), the probe's crease angle 35 degrees and fold ratio 0.5 (angular armour stays angular), `--split-collision` always (multiplayer compatibility). Measurements: `docs/BENCHMARK.md` "Smooth vehicles (SmoothVehicles)".
- HD version 5: `make_hd.py` treats textures of version 4 and later as current (`TEXTURES_SAME_FROM`), so an update of a complete version 4 set gets the stamp and, when ticked, the meshes, without texconv or the upscaler.
- Play check (td-09a559, 2026-12-27; scripted, judged from logs and by eye on the frames, captures and scripts `~/renegade-captures/td-09a559/`): C&C_Field practice game, level 2 files in a test HD folder (`OPENW3D_HD_TEXTURES_DIR`, the installed level 1 set untouched), each run once with `--smooth-vehicles off` and once `on`, the same scripted input (`OPENW3D_PLAY_INPUT`). The player is moved onto open ground (`OPENW3D_CAPTURE_MODELS_AT=56 -51 180`) and put in a vehicle (`OPENW3D_NET_TEST_SERVER="12 vehicle <preset>"`), with an enemy target vehicle 16 m ahead (`OPENW3D_CAPTURE_VEHICLE`, `OPENW3D_CAPTURE_VEHICLE_TEAM=0`); `OPENW3D_NET_TEST_LOG` logs position, health and armour of every vehicle once a second. A: driving a Humvee, 4 s of machine gun at the Medium Tank's turret, then ramming it, reversing and ramming again. B: driving a Medium Tank, one shell at the Humvee's side (wheels and body), then driving into it and away.
  - Hits: register on the original shapes in both modes. B: one shell takes the Humvee from health 150 / armour 150 to 145 / 0, the same off and on. A: the machine gun takes the tank's armour from 400 to 220 (off) and 232 (on); the gun fires in real time, so the number of rounds in 4 s varies with the frame rate. The tracer impacts sit on the turret in both.
  - Collision: the Humvee pushes the tank from x 40.00 to 36.73 (off) and 36.72 (on), stops reversing at the same spot (x 81.47, the refinery tunnel), and pushes the tank again to x 33.4 / 33.7. The Medium Tank shoves the Humvee by 0.3 m in both. After that B's paths split (vehicles steer towards the camera's aim and the play runs in real time), so they were not compared any further. No vehicle sank into the ground, floated or got stuck on the other vehicle in either mode.
  - LOD popping (pull-back capture, `lod.views`: one vehicle game object, so it is LOD-managed, unlike the bare `geo_vehicles` models, seen from the same 37-degree-down angle at 8 to 90 m): both vehicles change to their lower LOD between 35 and 40 m, at the same distance off and on. The step is a visible pop in both modes, because the lower LOD is darker and the Humvee's wheels melt into the body. It is the same off and on, so the level 2 meshes do not make it worse; at 35 m the rounded and the original top LOD look the same at that size (`sidebyside/lod_switch_zoom.png`). Correction (td-4da1aa, 2026-12-27): that step is not a LOD switch. With `OPENW3D_LOD_LOG=2` the Humvee stays at its top LOD (level 3 of 4) at 29.5, 34.5, 39.5 and 49.5 m. The near look comes from an RT dynamic light: a nearby vehicle's headlight lights the Humvee, and its light drops out when the camera moves on (see "Geometry probe: LOD budgets").
  - Harness: a vehicle spawned by `OPENW3D_NET_TEST_SERVER` inside other geometry (the first spot, 54 -51 on the refinery pad) never moves although it is awake and simulating; spawn it on open ground. Shield strength now goes into the net log (`O <id> <S|V> x y z health armour`), and `OPENW3D_CAPTURE_VEHICLE_TEAM` sets the test vehicle's team (see "Test vehicle hook").

## Smooth characters (SmoothCharacters, on by default; generated by the setup) (2026-12-28)

Rounder infantry and faces: the character models (`c_*` of `always.dat` / `Always2.dat`: bodies, heads and their LODs; the campaign's actors and cutscene characters are in `always.dat` too) go through the same offline generator as Smooth vehicles (`setup/hd/hd_meshes.py make()`, setup option now "Smooth vehicle and character shapes", `make_hd.py --meshes 1|2`), with a game switch of their own. Split from td-0242c0 (route 1b, user decision 2026-12-28).

- Generator: `SOURCES` and `SKIN_FILES` include `c_*.w3d`. Characters are skins: only edges whose ends follow one bone are split (td-3c2d18), so nothing stretches in motion and the two copies of a welded edge take the same bone (no cracks at UV or smoothing seams). Their crease settings differ from the vehicles' (`CHARACTER_CREASE_DEG` 80, `CHARACTER_FOLD_RATIO` 0): with the vehicles' 35 degrees and lone-fold rule about two thirds of a soldier body's edges stayed hard (minigunner body: 300 of 811 welded edges over 35 degrees plus 228 lone folds; a limb is a tube of 6 to 8 sides whose long edges bend 45 to 60 degrees), and the first captures showed almost no change. At 80 degrees only the top tenth of the bends stays hard (boot soles, collar and helmet rims), plus authored normal splits and open edges. Level as chosen in the setup (1 or 2), as for the vehicles.
- Left as they are: the characters' `K_*` bone hit boxes (hidden and projectile-collision in the file; they would get a render copy that is hidden too: `process_w3d` gives a collision mesh that the file hides no copy; that also drops such never-drawn copies from 15 vehicle and prop files, bounding boxes, the stealth tank's `V_DAMCOLL0..3` and the C4's hidden shadow box) and `C_SHADOWMESH` (blended). `c_nod_sk_l0` .. `_l3` (Sakura, 4 skins) have an old HModel chunk (0x300) instead of an HLOD; its header names the hierarchy (`S_B_HUMAN`), which `_hlod_hierarchy` reads too, so they are subdivided like the other characters (td-ec3c50; until then reason "skin: hierarchy not found"). No HD version bump: the next run of `--meshes` makes them.
- Game: `hdmesh::Group_Of` (`hdmesh_index.h`): a file whose base name starts with `c_` follows SmoothCharacters, every other listed file SmoothVehicles. `hdmesh::Index` keeps one switch per group (explicit / default / capture mode as before) and counts the listed files per group, so `HDMeshes::Is_Generated(Group::CHARACTERS)` is false for an index of an older setup run (vehicles only) and the options screen greys Smooth characters with "Not generated (setup option)" until the setup runs again. `HDMeshes::Find` picks the switch by the file's group. `meshes.json` is unchanged.
- Option: `RhiEnhancement::SMOOTH_CHARACTERS` (`SmoothCharacters`, `--smooth-characters on|off`, `OPENW3D_SMOOTH_CHARACTERS`), on by default, its own checkbox "Smooth characters" on the Visual upgrade tab (row 76 under Smooth vehicles, rock displacement moved down a row). Like SmoothVehicles: the INI value and `--visual-defaults` count as off in capture runs, flag and variable win; a change applies to models loaded after it, i.e. fully from the next map (no renderer rebuild, `Live_Enhancement_Rebuild` 0).
- RT and LOD: the subdivided characters are ordinary skins for the raster and the RT scene (skin copies and the Skin BLAS refit as before; the RT shadows in the captures follow the rounder shapes). Every LOD (`_l0` .. `_l3`, `HEAD0` .. `HEAD3`) is subdivided, so the LODs keep their order of cost; with Max detail LOD on (the shipped INI) characters keep their top LOD, with it off the predictive LOD budget sees about three times the polygons and may pick lower LODs sooner.
- HD version 11: only the meshes changed, textures and material maps of version 10 stay current (`TEXTURES_SAME_FROM` 9, `MATERIALS_SAME_FROM` 10); an update makes the meshes again when the option is ticked. Disk: level 1 about 75 MB (characters 30 MB of it), level 2 about 201 MB (characters 82 MB); the setup asks for 85 / 215 MB.
- Look and cost: `docs/BENCHMARK.md` "Smooth characters (SmoothCharacters)"; captures `~/renegade-captures/td-4d4931/`. With Smooth silhouettes (PN triangles) on, the raster already rounds the silhouettes of the original meshes, so the difference is smaller there (it still shows in shading and in the RT shadows, which trace the meshes).

## Skin shading (SkinShading, on by default; skin from the generated material maps) (2026-12-28)

Faces and hands no longer look like plastic or stone: bare skin of characters gets subsurface scattering, in the raster path and in the RT passes. Split from td-0242c0 (user decisions 2026-12-28: skin is classified by a new channel generated in `setup/hd/hd_materials.py`, not by names at run time).

- **Where skin is (setup):** the material maps' alpha channel (until HD version 11 always 255) is now the skin weight. Only pictures the name rules class as `character` or `skin` (`SKIN_CATEGORIES`: `c_*`, first-person hands `f_hm_*`, heads and faces) get it; for those, `skin_mask` keeps skin-coloured texels (red the largest, then green, then blue: a hue of about 2 to 38 degrees; saturation 0.15 to 0.72; brightness from 0.2 up, so light and dark skin both count) that lie in a coherent area of such texels (at least about half of the texels within 1/64 of the picture around them), which drops brown camouflage specks, leather seams, the orange visor of the rocket soldier and stray hair texels. `materials.txt` gets the share of skin as a sixth column (`make_hd.py write_materials_index`); 79 of 1333 pictures have skin (heads 0.2 to 0.9, bodies 0.01 to 0.3, the GDI first-person hands 0.15). HD version 12 (`MATERIALS_SAME_FROM` 12): textures of version 9 stay, the maps are made again (CPU only, about 16 s on the reference PC).
- **Game side:** `HDTextures::Find_Skin` (parser `hdmaterial_line.h`: a line without the column reads 0, so an older set, whose maps carry 255 in alpha, is never taken for skin); `SetTextureName` stores it in `Texture::Skin`. A draw whose picture has a share of at least `SKIN_MIN_SHARE` binds the material map (binding 7, as for Surface materials) whatever the Surface materials option, and the pipeline keeps `FFP_MATERIALS` when either option is on.
- **Raster (`ffp.frag`, `skin.glsl`, CPU reference `vk_skin.h`):** `material.y` carries the strength. Per texel, weight = map alpha x strength. The light the texel got (lit colour over its picture, per channel; any light: sun, the four dynamic lights, ambient, baked) is softened with per-channel exponents `SKIN_EXPONENT` 0.65 / 0.88 / 0.97 below full light (`Skin_Light`): the shade lifts, red the most, so shaded skin turns warm instead of grey, fully lit skin keeps its colour. With a sun, the light that scatters past the edge of the sunlit side is added in the colour of skin: wrap lighting with `SKIN_WRAP` 0.5 minus plain N.L (`Skin_Wrap_Extra`, at most 1/3 at the edge), times `SKIN_SCATTER_TINT` 1 / 0.38 / 0.22 and `SKIN_SUN_SCATTER` 0.9, times the sun colour and the picture (vertex normal, the generated normal map's where bump maps run). Before the specular add and the sun highlight, which stay sharp; the shadow maps darken it after.
- **RT:** the instance's skin share goes into `RtMaterial.flags` bits 16-23 (`Skin_Pack`; the `RT_MATERIAL_*` bits end at 1024). `rt_lighting.comp`: the sun shadow on a skin pixel loses `SKIN_RT_SHADOW_SOFTEN` 0.35 of its strength at full share (light through ears, nose and fingers; softer shadow edges). Dynamic hits of skin in `rt_gi.comp`, `rt_reflect.comp` and `rt_relight.comp` take the wrapped, reddened sun (`Skin_Sun_Rt`) instead of max(N.L, 0). Per instance (the share of the picture), as the RT passes have no material maps.
- **Toggle and default:** `RhiEnhancement::SKIN_SHADING`, INI `SkinShading`, `--skin-shading on|off`, `OPENW3D_SKIN_SHADING=0|1`, checkbox "Skin shading" on the Visual upgrade tab (row 136, under Terrain mapping); on. Live: `REBUILD_FLAGS` (the draws read `SkinOn`, pipelines are keyed by `FFP_MATERIALS`, the share is read when a texture is named whatever the option). `OPENW3D_SKIN_STRENGTH` (1) scales it, 0 turns the raster part off.
- **Without maps:** no HD set, or one older than version 12: every share is 0, nothing is bound and the picture is as before.
- **Result:** clearly visible on faces and arms up close: the flat grey-green faces of the soldiers in daylight (Hourglass, sun) turn into warm skin with a red shaded cheek and jaw; at night (Field, lamps and moonlight) the dark grey faces become warm brown; in the M01 intro the officer's face and raised arm warm up. Uniforms, helmets, weapons and the level do not change (rendiff: changes only on the characters; the frame-wide mean error of the day views is cloud animation noise). Raster without RT shows the same change. Cost: 64 soldiers in view on Field, 7.89 ms per frame on and off (noise). Captures `~/renegade-captures/td-eb358b/` (before/, after/, rendiff/, sidebyside/, bench_*).
- **Not done:** per-texel skin in the RT passes (no material maps there; per instance only), a blurred screen-space diffusion (the softened light stands in for it) and transmission through ears against the sun.

## Smooth buildings (SmoothBuildings, on by default; generated by the setup) (2026-12-28)

Rounded hard edges on the base structures (barracks, refinery, power plant, weapons factory, AGT, Obelisk, Hand of Nod, airstrip, interiors), from the same setup option as Smooth vehicles and characters (now "Smooth vehicle, character and building shapes", `make_hd.py --meshes 1|2`), with a game switch of its own (td-da644b).

- Why a bevel, not subdivision: the shells are boxes with large flat walls and 90 degree edges. Normal-only Loop keeps every such edge a crease (nothing changes), and without creases it melts walls and corners by a quarter of a wall triangle (metres). `hd_meshes.bevel()` instead cuts a strip along each convex hard edge (faces meeting at more than 40 degrees, `BEVEL_DEG`; the 12 to 16 facets of round towers, silos and pipes stay): around each vertex the triangles form sectors separated by bent edges, a sector's corners move into the sector by the width from every hard edge bounding it (in the faces' planes: flat walls stay flat and keep their texture in place), a strip of four triangles fills each edge (two halves, each mapped like its face; the middle on the quarter-circle arc between the faces) and a fan fills corners where several strips end. Strip vertices take normals between the faces' and the middle's vertex colours the average of both sides (within one mesh), so the edge shades round. Concave edges (floor against wall, baseboards, inner corners) stay sharp: the first try filleted them too, and in the interiors a 25 cm fillet pulled the floor's texture up the baseboards with a ragged outline. They, and open rims, hold a corner on their line instead (a constraint of width 0): a wall corner beside a ramp (Hand of Nod) moves along the ramp's edge, and at a building's open bottom rim the strip runs down to the rim at full width. Where a strip ends beside a corner that stays (a concave neighbour, a sector bounded by three edges), the small hole left is fanned shut (`_holes`: loops of open edges around one input vertex, closed straight or through the corner that stayed); the first version left about 350 such holes on the Islands Hand of Nod (dark slits in the review captures).
- Width: `BEVEL_RUN_SHARE` (6 %) of the straight run of hard edges an edge belongs to (a long corner cut into several triangle edges counts whole, `_edge_runs`), between 25 cm and 60 cm at level 1 and 45 cm and 90 cm at level 2 (`BEVEL_WIDTH`, `BEVEL_MAX_WIDTH`). 25 cm everywhere read only within a few metres (review of the first version: the full views looked the same); 12 cm was tried before that and was hardly visible even at 3 m. Never more than 0.3 of the height of a triangle at the edge (small trims keep their shape, nothing flips).
- UVs: a new vertex takes its UVs only from the input triangles (`_uv_lookup`): the triangle at its place around the same input vertex, in its plane and mesh, when that triangle's patch runs on from the source vertex's (a tiled picture: the texture stays in place), else the nearest point of a triangle that uses the source vertex. The shells' lightmap UVs are an atlas with a patch per few triangles; the first version extended a triangle's mapping over its plane, which read the next patch or empty atlas (a black slit down the Hand of Nod's corner and cream strips, 761 of 2321 new vertices of that shell).
- Which meshes: the structure files of `always.dat` (`mg<xxx>_*`, `mn<xxx>_*`: interiors, MCTs, frames and parts; `hdmesh::Is_Building_Name` / `hd_meshes.BUILDING_RE`) and the shells, which are meshes of each map's terrain file (`mp_field.w3d`, `mp_city.w3d`, ..., found in every archive by mesh names `M[GN]xxx`: `holds_buildings`). In a terrain file only those meshes change. A shell is split by material into up to a dozen meshes whose hard edges lie on the seams between them, so all meshes of one structure (first five letters of the name) are bevelled together and the result is split back; every new triangle belongs to one side's mesh. Skipped: hidden meshes, blended or alpha-tested meshes (decals, glass, fences), non-normal geometry. `mgwep_ag_2.w3d` gets the Weapons Factory monitor repair (`hd_monitor.py`) first, because the bevelled copy is loaded in place of the repaired file `make_hd.py` puts into `Data/`.
- Collision unchanged: building shells are terrain the level places mesh by mesh, and they collide, so the vehicles' hidden-copy trick does not work for them (`docs/geometry-audit.md` finding 6). The bevelled meshes keep their collision flags, and `WW3DAssetManager::Load_3D_Assets` reads the archive's file once more for a building file and attaches each colliding original mesh model to the replacement of the same name whose counts differ (`MeshModelClass::Set_Collision_Model`). `MeshClass::Cast_Ray`, `Cast_AABox`, `Cast_OBBox`, `Intersect_AABox` / `Intersect_OBBox` and the building damage distance (`BuildingGameObj` closest polygon, `building.cpp`) use `Peek_Collision_Model()`: hits, movement and splash damage are those of the original shapes. Rendering, decals and the RT scene use the bevelled shape. A level's static light solve is not stored per vertex for these meshes (no user-lighting chunks in the multiplayer `.lsd` files), so the different vertex counts lose nothing; the prelit vertex colours and lightmap UVs are carried through the bevel.
- Walk check (td-2075de, 2026-12-28, `~/renegade-captures/td-2075de/`, script `walk.sh`): C&C_Field, the player put 4.5 m from the Hand of Nod front with `OPENW3D_CAPTURE_PLAYER_AT="-97.2 57.2 -45"`, then `OPENW3D_PLAY_INPUT` walks it forward into the building for 32 s, strafing left and then right while it pushes. With `--smooth-buildings off` and `on` it stops at the same spot (-94.18 55.00 after 1 s, -94.23 55.03 / 55.02 at the end) and the once-a-second positions never differ by more than 2 cm. That spot is a concave corner (the front wall meets the sloped buttress), which the bevel leaves sharp; a walk along a bevelled convex edge follows below.
- Convex edge walk (td-f0f700, 2026-12-28, `~/renegade-captures/td-f0f700/`, script `walk.sh`, repeats `walk_repeat.sh`): C&C_Islands, the weapons factory outer corner of the `isl_c_wep_0` close-up (edge at about -55.8 43.4; face A runs -x from it, face B -y). The player is put 2.3 m in front of face A with `OPENW3D_CAPTURE_PLAYER_AT="-60.0 46.0 -90"`; `OPENW3D_PLAY_INPUT` walks it into face A, slides it along A and around the bevelled edge (forward+left), back onto the edge diagonally (back+right) and then on with forward+right. Four runs with `--smooth-buildings off` and five with `on` (13.1k instead of 8.5k world triangles, so the bevel was drawn): up to 7 s every once-a-second position agrees within 5 cm across all nine runs (face A contact at y 43.74-43.79, at the edge -55.74..-55.78 43.68..43.72), and the edge catch at 8 s within 10 cm, off and on spread over the same range (-55.72..-55.80 43.64..43.74). At the catch the soldier sits exactly on the edge and the next move is a knife edge that scatters with frame timing in both modes: off went down face B three times and stayed stuck on the edge once, on went down face B four times and along face A once. Runs that took the same branch match within 4-8 cm to the end. So the bevel does not change where the soldier can stand or slide at a convex edge either, as expected from the unchanged collision model.
- Game: `meshes.json` gets `"buildings"`: the listed terrain files with bevelled shells. `hdmesh::Index::Group_Of` sends them and the `mg<xxx>_` / `mn<xxx>_` files to `Group::BUILDINGS`. Option `RhiEnhancement::SMOOTH_BUILDINGS` (`SmoothBuildings`, `--smooth-buildings on|off`, `OPENW3D_SMOOTH_BUILDINGS`), on by default, checkbox "Smooth buildings" on the Visual upgrade tab (row 88; rock displacement and the rows under it one row down), greyed with "Not generated (setup option)" for an index without building files. Like the other two: the INI value and `--visual-defaults` count as off in capture runs; a change applies from the next map (`Live_Enhancement_Rebuild` 0).
- Size and time: about 60 MB more at level 1 (55 MB whole copies of the 30 files listed under `"buildings"`: the multiplayer terrains, extra pieces of the flying maps, the encyclopedia models `enc_*`, the tutorial and one campaign piece; 5 MB for 30 structure files), a few seconds more generation time; HD version 13 (meshes only). With the campaign buildings (HD version 16) about 115 MB more again at either level (whole copies of about 100 campaign level files; `l05.w3d` and `l07.w3d` 13 MB each), 254 / 381 MB for all meshes at level 1 / 2, about 15 s more generation time. Captures, look and cost: `~/renegade-captures/td-da644b/`, `docs/BENCHMARK.md` "Smooth buildings (SmoothBuildings)".
- Campaign maps (td-d165b9, HD version 16): the campaign levels (`M00_Tutorial.mix`, `M01.mix` ... `M13.mix`, `CAMPAIGN_ARCHIVE_RE`) name their buildings per mission (`CH-E_WALL1`, `AR2-E_BARN004`, `COM^EXT08`, `5_VILL_N014`) and split a house into many small meshes by material, next to rocks, cliffs, mountains and terrain in the same level file, so there the meshes are picked by shape (`hd_meshes.campaign_buildings`): a wall mesh has at least half its area in exactly upright faces (normal within `WALL_NZ` 0.05 of horizontal, about 3 degrees), at least 2 m² of it, and 60 % of that wall area faces one direction modulo 90 degrees within 5 degrees (`PICK_SQUARE_*`; the azimuth times four on a circle, so turned buildings count). Rocks, cliffs and mountains have almost no exactly upright area (0 to 5 %); carved stones and faceted rock walls are upright but point every way. Flat meshes (at least 90 % of their area in two planes) that share a vertex position with a wall mesh join it (roofs, floors, steps), and a structure named like the multiplayer shells (the tutorial's `MGBAR^000` ...) comes whole once one of its meshes is a wall mesh (their sloped and curved parts fail the shape test). Meshes that touch are bevelled together, per bone. On M01 that picks the church, cabins, barn, shacks, guard towers, the compound walls and fences, and none of the 40 mountain, rock and terrain meshes. A wall share of 0.3 instead of 0.5 also picks more houses on M03, M10 and M11 but some mountain and path meshes too (`L1A-1P-MTN33`, `3_MOUNT078`, `TERRA_02`), so it stays at 0.5. In campaign files only edges bending more than 70 degrees are bevelled (`CAMPAIGN_BEVEL_DEG`; box corners, eaves and frames are 90): the stone walls of the M03 village have ridged tops (two slopes at about 64 degrees) whose plank and stone pictures already run at a grazing angle, and a strip there smeared them into a comb of streaks. Every `.w3d` of those archives that always*.dat does not hold is looked at, except models of the other groups and `x*`, `o_*`, `h_*` (cinematic sets, barrels and billboards; `PICK_SKIP`); the tutorial's map-only structure files (`mgbar_ag_3.w3d` ...) are bevelled like those of always.dat. The game finds a generated file by its name alone, so a name that two map archives hold with different contents is left out (`map_files` clashes; none in the retail data today). Campaign level files are listed under `"buildings"` like the multiplayer terrains, so the game needs no change: `Group_Of` puts them under SmoothBuildings and the asset manager attaches the original collision. The multiplayer name rule no longer applies in campaign archives: on M02 it matched `MNTTOP1+`, a mountain top, which was bevelled until then. Generation picks 140 files (102 written) in about 15 s; the picked meshes go from 127k to 476k triangles over all campaign files (M05 `l05.w3d` 17k to 66k, M01 `lvl_01_ext011.w3d` 2.9k to 11k).
- Campaign captures (`~/renegade-captures/td-d165b9/`, `before/` = `--smooth-buildings off`, `after/` = on, the same exe and HD set, 27 views on M01, M03, M05, M10 at 7 m and 16 m from building corners; `views/`, `cap.sh`, `rendiff/`, `sbs/`): the rounded corners are plain by eye on the M01 church and guard tower, the M03 Nod tower base and village stone walls, the M05 houses (0.2 to 19 % of pixels over 8/255 against 0.03 to 0.18 % between two off runs, one animated view 1.1 %). Known limit: where the coplanar triangles around a moved corner have different texture mappings, the corner can match only one of them, so the picture slides by up to about a tenth of a tile on such a wall (M03 `3_VILLAGE001`, the left wall of `m03_3_2f`); one M03 mesh (`3_VILLAGE006`) had an outlier far larger than that, fixed with HD version 18 ("Hole fills" below). Cost on M05 (bench, two runs each): 4.75 to 4.84 ms both ways; the bench path sees few buildings (12.0k vs 12.5k triangles per frame), so it shows only that there is no general cost.
- Overlays (td-271071, HD version 17, 2026-12-28): the 126 terrain and campaign level files with bevelled buildings were whole copies, 171 MB at level 1 although most of each file (ground, rocks, cliffs) is unchanged. `hd_meshes.overlay()` now writes only the meshes that differ from the original, and `meshes.json` lists those files under `"overlays"` too (`hdmesh::Index::Is_Overlay`, `HDMeshes::Is_Overlay`). `WW3DAssetManager::Load_3D_Assets_Overlay` adds the overlay's meshes first, then loads the archive's file as usual, except that a mesh of the same name is not added but gives its model as the collision shape of the bevelled one (as `Attach_Original_Collision` did, which read the file a second time for these files). An overlay that does not open or holds no mesh falls back to the original file; an index of an older run (no `"overlays"`) keeps loading whole copies. Size: the overlays are 84 MB instead of 171 MB (multiplayer terrains and `enc_*`: 20 MB instead of 35 MB), the whole level 1 mesh set 168 MB instead of 254 MB. The rest is the bevel itself: a bevelled shell has 2 to 3.5 times the vertices and triangles of the original (`mp_field.w3d`: 5.5k to 12.4k vertices, 2.9k to 9.6k triangles in the changed meshes), so the issue's estimate (60 of 66 MB unchanged terrain) was too high; leaving out `enc_*` would save only 1.6 MB more. Check (`~/renegade-captures/td-271071/`, `cap.sh`, `walk.sh`, `rendiff/`; same exe, the same bevel as whole copies and as overlays, SmoothBuildings on): C&C_Field building views identical (max 8/255, no pixel over 8/255), against off up to 11 % of pixels changed (the bevel shows); M01 differs only in the animated soldiers (0.5 % of pixels at most, a repeat of the whole-copy run differs by 0.1 % in the same places). The td-2075de walk into the Field Hand of Nod stops at -94.18 55.00 with both sets.
- Hole fills (td-96e909, HD version 18, 2026-12-28): the `3_VILLAGE006` outlier came from the triangles that close the small holes beside a bevelled corner (`_holes`): a fill joins corners of different faces, and each corner kept its own face's UVs, so where the faces of a wall are mapped one by one, tiles apart, a few centimetres of fill showed several tiles of the picture squeezed together (a streak). Now every fill corner is a copy of its own (`bevel` returns `fixed`), and `_bevel_write` maps one whose UVs disagree with the fill's parent triangle by that triangle alone: its mapping extended over its plane for a tiled picture, the nearest point of it in an atlas (a lightmap, which must not be read outside its patches); corners that already agree keep their UVs. Measured per triangle as the largest UV difference between a bevelled triangle and its parent's mapping at its corners (tiles): meshes over 1 tile on M01 / M03 / M05 / M10 39 / 15 / 124 / 47 before, 1 / 0 / 19 / 0 after; M03 worst 7.6 before (`3_DOCKWALL`; `3_VILLAGE006` 3.8, `3_VILLAGE002` 7.3), 0.2 after (`3_VILLAGE006` 0.09, `3_VILLAGE001` 0.16, the known limit above); M10 worst 16.1 (`CON#031`) to 0.16. No mesh on these four maps got worse. What is left (M01 `PRSN-GTOWER` 26, M05 `5_VILL_C011` 3120, `CATH-INT012` 95, `5_VILL_F009`, `5_VILL_K007`, `5_INT-E_004` about 3.4, a dozen M05 meshes about 1.5; all unchanged by this fix) are no fills but original wall triangles whose moved corner is shared with a coplanar triangle of another UV gradient (the known limit above, larger there), or a parent so thin that the measure blows up; not looked at by eye (td-c6511d). Not checked in game: the numbers come from the generator's output (script in the td log), no capture was taken.

## Geometry probe: scatter (experimental, OPENW3D_GEO_SCATTER, off by default) (2026-12-27)

Superseded by "Ground clutter (GroundClutter, on by default)" below (2026-12-27): the probe's env variables are gone.

Phase 3 candidate 3 (`docs/specs/visual-geometry.md`, plan `docs/plans/2026-12-27-visual-geometry-audit.md` Task 6): small rocks and rubble made procedurally, no map data. Code: `vk_scatter.cpp`, `vk_scatter_place.h` (pure placement helpers, `tests/ww3d2/ScatterPlaceTests.cpp`), `shaders/scatter.vert` / `scatter.frag`. No `RhiEnhancement`, no INI key, no menu entry: off unless the env variable is set, so the shipped look does not change. Needs grass on (it rides on the grass system's recorded draws); with grass off it stays off.

- Env: `OPENW3D_GEO_SCATTER=1` turns it on. `OPENW3D_GEO_SCATTER_DENSITY` (default 4, 0.1 to 40) is instances per square metre on rock ground; soil gets 0.12 of it, the band at a cliff foot 3x, the band at a wall foot 5x (with a falloff over the band). `OPENW3D_GEO_SCATTER_PLANT_MS` (default 1.0) is the planting budget per frame; render capture stills plant at once, as grass does. Planting pauses inside a ground triangle too (a large terrain triangle in the wall band took up to 6 ms): `ScatterCursor` keeps the candidate count and how far the triangle's own scatter and its band are, at most 64 candidates per step, work counted as candidates times walls tested plus the floors and roads tested; the random sequence carries over, so the result is the same as planting at once. `OPENW3D_GEO_SCATTER_LOG=1` logs walls, every planted surface and band, planting time per frame and every 60 frames instances, cells, instances drawn, draw calls, CPU (cull and record) and GPU time of the scatter draws.
- Where: the grass system's static, prelit level draws (`Grass_Record_Draw`). Steep triangles (`|n.z| < 0.6`) of a draw seen for the first time are walls, kept in a 2 m grid: cliffs if the picture is rock (`Texture::Rock`), masonry if it is anything that is not soil, foliage, water, glow or tiberium (most building pictures have no `Texture::Detail` class, so `Detail < 0` alone found none). Ground is up-facing triangles (`|n.z| >= 0.72`) of soil and rock pictures (`Detail > 0`) and grass: rocks on rock ground, a few on soil, and the band within 1.5 m of a wall (`Scatter_Near_Wall`: 3D distance to the wall triangle; a wall hanging more than the band above the point drops nothing). The nearest wall decides: rubble at masonry (coloured 70 % from the wall's picture, 30 % from the ground), rocks at a cliff. Nothing under floors and roads (the grass cover). Ground triangles are kept in a grid too, so walls that turn up after the ground there was planted get their band later (queued, within the planting budget). Without that, nearly every wall foot stayed empty: the terrain is seen from the spawn, building walls only when the camera comes closer.
- Colour without a texture binding: a small CPU copy (about 64 texels) of each picture; an instance takes half the texel under it and half the picture's mean, times the ground's baked vertex light. Rubble keeps the hue of 70 % wall picture and 30 % ground but takes the ground's brightness (`Scatter_Instance_Color` in `vk_scatter_place.h`: between 0.9 and 1.1 times the ground colour's luma, by the square root of the mixed / ground luma), so concrete rubble on dark night gravel no longer glows. The vertex light is read as a D3DCOLOR (bytes B, G, R: `Scatter_Vertex_Light`); until 2026-12-27 the probe multiplied the blue light into red. `scatter.frag` shades a face turned up like the ground with the colour as it is (the sun share the ground had is taken out of the sun term), other faces by the sun and sky, and darkens only the lowest 4 cm (to 0.8); on average a stone is about as bright as the ground under it (before: about half, rubble read as dark mulch on Islands). RT relights the instances as the ground below (relight ratio view `OPENW3D_RT_RELIGHT_DEBUG=2`: the same ratio on rubble and gravel), so night and lamps change both alike. Without RT the grass pass gets no shadow-map shadows: rubble (like grass) in a wall's shadow stays as bright as its baked light says (Field `geo_fld_rock_lamp` non-RT). All instances share one write-once buffer (600 000 x 32 bytes, `Create_Static_Buffer`, counted as grass), in 6 m cells per kind.
- Draw: inside the grass pass (same attachments; the instances write their height above the ground to `GrassHeight`, so the RT passes light them like the ground below, as grass). Cells in view and within 60 m go into one `vkCmdDrawIndirect` per kind from the frame ring (2 draws a frame; the ring got `VK_BUFFER_USAGE_INDIRECT_BUFFER_BIT`, the device `multiDrawIndirect` and `drawIndirectFirstInstance` when the GPU has them, otherwise a draw per cell). Distance thins cells out from 18 m like grass. `scatter.vert` builds a rock as a jittered icosahedron (60 vertices) and rubble as a jittered box (36 vertices) from the seed; vertices are jittered by their number so faces stay closed, each vertex computes its face's normal (flat shading). About a third is buried. Sizes: rocks 5 to 27 cm, rubble 8 to 27 cm half extent.
- Not in collision (nothing is added to physics), not in the ray tracing scene. Since the height output makes RT light them as the ground below, there are no floating or detached shadows; there is also no self shadow and no contact shadow from RT (the fragment shader darkens the foot instead).
- Findings (captures `~/renegade-captures/td-f9ded7/scatter/`): see `docs/BENCHMARK.md` "Geometry probe: scatter".
- Ground lit at run time (2026-12-27): C&C_Glacier_Flying has no prelit level geometry (every level draw has `D3DRS_LIGHTING` on and `RhiDrawLighting::DYNAMIC`), so `Grass_Record_Draw` saw none of it and the map had no scatter. With the probe on (and only then, so grass and tiberium see what they always saw) it also records dynamically lit level draws (`GrassDraw::Lit`, `DrawLevel`): they grow no grass and stay out of the tiberium soil search. Scatter takes their light from the draw's lamps, material and global ambient as the fixed function pipeline does (`Grass_Draw_Lighting`, `Scatter_Lit_Light`: emissive, ambient, diffuse by the angle, point lamps faded and cut at their range, spots without their cone), per corner with the vertex normal; captured only while the surface is still to be planted. Their flat triangles whose vertex normals point down (cave roofs, overhang undersides) get nothing. A picture blended over such ground (ice over the snowy rock `l02_mnt02`, a second pass over the same vertices with its own copy of the indices, so not the same `Key`) tints the instances toward its mean by its vertex alpha. The scatter draw takes the projection and fog from a lit ground draw when the frame has no grass draw. Ground class: snow and ice pictures and rock with snow on it (`RockKind::Snow`) get 0.25 of the density (rock ground 1, soil 0.12), `Scatter_Ground_Density`. Captures `~/renegade-captures/td-d01a8c/`.

## Ground clutter (GroundClutter, on by default) (2026-12-27)

Phase 3 GEO-01 (`docs/specs/visual-geometry.md`, plan `docs/plans/2026-12-27-visual-geometry-improvements.md` Task 1): the scatter probe above as a shipped option. Small rocks on rock ground and rubble at the feet of walls and cliffs, made in `scatter.vert` from a seed, no map data, not in collision, not in the RT scene. Code: `vk_scatter.cpp`, `vk_scatter_place.h` (`tests/ww3d2/ScatterPlaceTests.cpp`), `shaders/scatter.vert` / `scatter.frag`.

- Toggle: `RhiEnhancement::GROUND_CLUTTER`, INI `GroundClutter`, `--ground-clutter on|off`, `OPENW3D_GROUND_CLUTTER`; code default on. Effective only with Grass on (planting rides on the grass system's recorded draws; with Grass off there is no scatter state and nothing is drawn, and Grass back on makes it again through `Create_Grass_Resources`).
- Setting: `GroundClutterDensity` (INI, 1 low, 2 high, default 2; `OPENW3D_GROUND_CLUTTER_DENSITY`; `Rhi_Get/Set_Ground_Clutter_Density`; `--visual-defaults` resets it to 2). High is the probe's 4 instances per square metre on rock ground (the density the audit judged visible), low half of it (`Scatter_Clutter_Density`); the ground classes and the cliff and wall bands scale with it as before. Options screen: one combo "Ground clutter: Off / Low / High" on the Visual upgrade tab (`IDC_GROUND_CLUTTER_COMBO`) that writes both keys, as the volumetric fog quality combo; forced by a flag or env it is greyed out and shows the value of the run.
- Live: both apply on OK/Apply. `REBUILD_SCATTER` (`Device::Rebuild_Scatter`): the scatter state is dropped and made again with the new density; the grass stays as it is. Walls come from the static draws the grass system took (`GrassStatic`), offered again every frame and taken once per draw (`WallDraws`), and the ground surfaces plant again within the 1 ms budget. No pipeline, layout or grass resource is made again. The density re-plants only while the clutter is on (`Live_Rebuild_Set`).
- Size cap: no chunk larger than `SCATTER_MAX_EXTENT` = 25 cm across (mine readability). Each instance's size is a target extent between the kind's smallest (rocks 8 cm, rubble 10 cm) and 25 cm, mostly near the cap (25 cm minus the range times r squared, so the clutter is visible by eye next to grass; readability is the toggle's and the density's job), and its aspect is scaled so that a bound of its largest corner-to-corner distance (box: 2 x 1.35 x |scale|, rock: 2 x 1.25 x largest axis) equals that target. `Scatter_Instance_Extent` measures the real corners as the shader builds them; the test holds every one of seeds 0..99 999 within the cap for both kinds. The probe's rubble reached 0.4 to 1.4 m across, its rocks up to 0.8 m.
- Shapes: rubble is one of `SCATTER_RUBBLE_SHAPES` = 3 shapes from the 8 corners of a box, picked from the seed (`hash(seed + 41) % 3`): a jittered box, a wedge (the top corners pulled to a ridge) and a chipped box (one corner pushed in to 30 % towards the middle). Same 36 vertices, so the draws are unchanged. Rocks stay jittered icosahedra.
- Planting budget: 1 ms per frame (`SCATTER_PLANT_BUDGET_MS`, a constant now; capture stills plant at once as grass does). `OPENW3D_GROUND_CLUTTER_LOG=1` logs walls, planting times per frame and the draws' GPU time (was `OPENW3D_GEO_SCATTER_LOG`).
- RT and non-RT: as the probe. The instances write their height above the ground into `GrassHeight`, so the RT passes light them like the ground below: no floating or detached shadows, no self or contact shadow (the fragment shader darkens the foot). Colour: as the probe after its colour fix (`Scatter_Instance_Color`: the picture under them, for rubble the wall's hue at the ground's brightness, times the ground's baked light).
- Fallback: no grass, nothing; no multi-draw indirect, a draw per cell.
- Removed: `OPENW3D_GEO_SCATTER`, `OPENW3D_GEO_SCATTER_DENSITY`, `OPENW3D_GEO_SCATTER_PLANT_MS`.
- Live versus a level start: placement depends on the order in which walls and ground surfaces are first seen (a surface's random stream is shared by its own scatter and its wall band), so after a live re-plant chunks lie in other places than after a fresh start, with the same look (`docs/BENCHMARK.md` "Ground clutter").
- Grassy wall feet (Islands): the grass is 0.38 to 0.40 m tall and hid the 25 cm chunks; since 2026-12-27 it is cut short in the band at wall feet while the clutter is on ("Ground clutter: short grass at wall feet" below).
- Pictures blended over prelit ground (2026-12-27): the layer tint of the snow map ("Ground lit at run time" above) now applies to prelit ground too. A later pass over the same triangles (`Scatter_Same_Triangles`: the same indices or a copy of them) tints the instances toward its picture's mean by its vertex alpha, read from the baked colour on prelit draws and from the vertex colour on lit ones (`Scatter_Layer_Alpha_Offset`); a layer without a vertex colour tints nothing (its coverage would come from its picture's alpha, which the fixed function stages may or may not use). At most the topmost `SCATTER_MAX_LAYERS` = 2 layers count, each over the one below (`Scatter_Keep_Layer`, `Scatter_Blend_Layers`). Grass and tiberium layers do not tint (`Scatter_Layer_Colours`): grass and crystals have their own look on top, and a green tint on rocks in a lawn looked like moss. Layered surfaces in the capture views: Islands `grnd1` under `snd` (sand), Field `l11_gravel` and `l03_bushes` under `l03_wetdrt`. The Field chunks on gravel were pink-grey and brighter than the wet dirt painted over it; now they have its dark brown-grey. Cost and captures: `docs/BENCHMARK.md` "Scatter colour: pictures blended over prelit ground".
- Captures, cost and budget row: `docs/BENCHMARK.md` "Ground clutter (GroundClutter)" and "Geometry budget".

## Ground clutter: camera state from any ground draw (2026-12-28)

User report (M01 intro, main `7b4e1c26`, Rock displacement on): small pink chips floating over the canyon rim, blamed on rock displacement. They are the ground clutter, and they are the same with displacement on and off (`~/renegade-captures/td-d21756/`, side-by-sides `late_seq001_off_top_on_bottom.jpg`, `f290_off_top_on_bottom.jpg`: only the rock around them changes). Reproducing them showed a real bug: the intro capture drew no clutter at all. Grass and clutter take their projection, viewport and fog from a recorded ground draw (`Grass_Record_Draw`): from a grass draw, or, in a frame without grass, only from a lit one. The M01 canyon is prelit ground and rock with no grass in view, so `GrassProjection` kept whatever an earlier draw left: nothing in a capture that starts the campaign directly (a zero matrix, every chunk at the screen centre at depth 0, i.e. not drawn), the previous level's (the menu's) in a session. Now any recorded ground draw sets it while no grass draw has in that frame (`Scatter_Takes_Draw_State`, `vk_scatter_place.h`, `tests/ww3d2/ScatterPlaceTests.cpp`); on the intro frames it equals the world camera's projection (checked against `WorldProjection` in a diagnostic build). The intro captures now show the clutter where the user saw it.

- The chips still read as floating: flat-shaded, one colour each and lighter than the relief-shaded rock around them; without the rock parallax (`OPENW3D_ROCK_DEPTH=0`) they look the same, so it is not the parallax carving the rock below them. User decision 2026-12-28: the chips get the rock's look and a contact shadow ("Ground clutter: rock grain and contact shadow" below).

## Ground clutter: rock grain and contact shadow (2026-12-28)

Same report (M01 intro rim, `l10_cliff1` rock ground): chips should read as lying on the rock. Captures `~/renegade-captures/td-d21756/chips/` (before = branch head with the camera fix only, after = this change; `side_by_side/*_crop_right_*` are the rim at full size; rendiff in `rendiff/`).

- Grain: a detail atlas of the ground pictures (`ScatterState::Detail`, B8G8R8A8, 8 x 8 tiles of `SCATTER_DETAIL_SIZE` = 256 texels, 2048 x 2048, 16 MB; `vk_scatter_place.h`). A picture gets a tile the first time it is scattered (`Scatter_Picture`: its first level at most 256 texels across, resampled), each texel stored as half its ratio to the picture's mean (`Scatter_Detail_Texel`); the tiles go up one by one before the grass pass (`Scatter_Before_Pass`, a staging copy each into the frame's upload buffer). More than 64 pictures: the rest stay plain. The instance carries its tile in the normal's unused `w` byte (`Scatter_Tile_Byte`, snorm, -127 none) and the ground triangle's uv per metre in the high byte of the seed (`Scatter_Uv_Per_Metre`, `Scatter_Pack_Uv_Scale`: 16 steps per doubling; the seed keeps 8 random bits, mixed with the position). `scatter.vert` lays the picture along each face from the instance's ground uv, at least 128 texels per metre (`DETAIL_MIN_TEXELS_PER_METRE`: at the ground's own scale a 25 cm chip spans one or two texels of a picture that repeats every few metres, a smooth blob; 48 per metre at 128-texel tiles still read as smooth plates with a few dark dots), and fades it out between 1.5 and 4 texels per pixel (no mip levels). `scatter.frag` multiplies the colour by the bilinear tile texel (wrapping inside the tile), contrast held to 0.45 to 1.6 (single dark texels made black dots). The picture that textures a chip is the topmost layer covering more than half where it lies (`ScatterGround::TopPic`), else the ground's own, with the ground's uv.
- Colour: with a tile the instance takes the ground picture's 3 x 3 texels around it (not half texel, half mean), so a chip on a dark streak is dark, then the layers and the baked light as before.
- Sun: the sun term is now taken against the ground's own normal (`in_ground_normal`), not against a flat ground: on the sloped rim the faces lying like the ground got up to a third brighter than the ground around them.
- Contact shadow: a second pipeline in the grass pass (`Grass_Pipeline(4)`: `scatter.vert` with `shape.z = 1`, `scatter_shadow.frag`; colour times 1 - alpha, no depth write, the height, motion and reactive targets untouched) draws a flat spot of 8 triangles (`SCATTER_SHADOW_VERTICES` = 24) under every chip in view, from the same indirect commands, before the chips and the grass (so grass drawn later covers it). 1.35 times the chip's half width, a centimetre over the ground and 3 cm towards the eye, darkening up to `SCATTER_CONTACT_STRENGTH` = 0.55 in its middle with a smoothstep to the rim, faded by fog. It is pushed away from the sun by the chip's height, at most 0.6 of its radius (`Scatter_Contact_Shift`; none with the sun overhead or below 3 degrees). Rubble spots use the rock size (the kind is per draw, the shadow draw takes both).
- Layout: the grass descriptor set has binding 5 (the atlas, fragment); grass pipeline keys now shift the depth format by 4 (kind 4 needs the third bit).
- `OPENW3D_GROUND_CLUTTER_LOG=1` also logs every planted ground with its picture, tile, mean, rock class and the layers over it.
- Cost: two more draws a frame (the shadows), 16 MB of atlas, a 256 KB upload per new picture; not measured with a bench run.

## Ground clutter: short grass at wall feet (2026-12-27)

On Islands the wall feet are grass, 0.38 to 0.40 m tall, and the clutter's chunks stand only 3 to 4 cm above the ground on average (25 cm across at most, bedded a quarter or a third into the ground; `Scatter_Instance_Top`), so they were hidden. User decision 2026-12-27: shorter grass in the wall band, not larger chunks (the 25 cm cap is for mine readability).

- Rule (`vk_scatter_place.h` `Scatter_Grass_Shorten`, `tests/ww3d2/ScatterPlaceTests.cpp`): within `SCATTER_GRASS_SHORT_FULL` = 0.6 m of the nearest clutter wall (masonry or cliff, the same walls and overhang test as the rubble band) the grass loses `SCATTER_GRASS_SHORTEN` = 94 % of its height (about 2 cm left: stubble, lower than the mean chunk; the test holds that), then grows back with a smoothstep to full height at the band's edge (1.5 m). 85 % was tried first on paper and leaves about 6 cm, higher than the chunks.
- Data: the grass tuft's unused `normal.w` byte (SNORM, 127 = all cut); `grass.vert` multiplies the blade height by `1 - max(in_normal.w, 0)`. `GrassHeight` follows by itself, so the RT passes see the short grass too. Tiberium and its tufts never get a value.
- Where it is set: at planting (`Grass_Plant`, `Device::Scatter_Grass_Short_At`: one wall-cell lookup per tuft), and for grass already planted when walls turn up later (`Scatter_Add_Walls` then `Scatter_Shorten_Grass`: only grass cells whose box touches a wall cell with a new wall; writes the mapped tuft buffer and marks the patch for a flush, as `Grass_Cover_Patch`). `GrassPatch::Short` keeps a CPU copy, since the mapped buffer is write only.
- Off and live: only while the clutter is on (no scatter state, no cut). `Rebuild_Scatter` (GroundClutter or its density on Apply) first lets all grass grow back (`Scatter_Unshorten_Grass`); with the clutter still on the walls come again from `GrassStatic` and cut it again in the next frame.
- Captures and cost: `docs/BENCHMARK.md` "Ground clutter: short grass at wall feet".

## Ground clutter: nothing on narrow strips (2026-12-27)

In `geo_snow_pillar` (C&C_Glacier_Flying) a line of rocks seemed to stick to the cave wall high up. They lay on the sloped top of a thin rock fin: two walls of `l02_mnt02` 0.85 m apart, with a ground strip on top rising from 1 to 8 m. From the cave floor only the rocks over its near edge show.

- Rule (`vk_scatter_place.h` `Scatter_On_Strip`, `Scatter_Wall_Drops`, `tests/ww3d2/ScatterPlaceTests.cpp`): a ground point gets no clutter when, within `SCATTER_STRIP_REACH` = 1 m, a wall drops away on one side and another wall, dropping or rising, stands on the opposite side (more than 120 degrees apart seen from above), and no wall rises on the drop's side. That covers the top of a thin fin or wall and a narrow shelf on a cliff; a cliff's top edge, a wall's foot, a corridor between two walls and a cliff top's corner keep their clutter.
- Drop: the wall's part within reach (the triangle clipped to a 2 m square around the point) rises at most `SCATTER_DROP_TOP` = 0.2 m above the ground's plane and reaches `SCATTER_DROP_HEIGHT` = 0.5 m below it, heights along the ground's normal, so a sloped top edge running in the ground's plane counts as level. A wall rising from the ground has material above it there whatever its lean, also when it is sunk into the floor. A first version looked at the wall's point nearest a spot above the ground point; leaning walls sunk into the floor (Islands tunnels) read as drops and wall-foot rubble went missing. The same-side rule covers walls split into a strip under the floor and the part above.
- Where: `Device::Scatter_Emit`, the one path of the base scatter, the wall band and the late band; the walls come from the point's wall cell (every wall within the band is in it). The walls tested count as planting work.
- Walls that turn up after a surface was planted do not take its instances away again (as for the floor and road cover).
- Captures and counts: `docs/BENCHMARK.md` "Ground clutter: nothing on narrow strips".

## Rock displacement (RockDisplacement) (2026-12-27)

GEO-03 (plan `docs/plans/2026-12-27-visual-geometry-improvements.md` Task 3, spec `docs/specs/visual-geometry.md`): the displaced-rock probe below as a shipped option. Code: `vk_displace.h` (`Displace_From_Options`, `Displace_Effective`, `Displace_Failed`, constants; `tests/ww3d2/DisplaceTests.cpp`), `ffp_disp.tesc` / `ffp_disp.tese`, the rock draw in `vk_draw.cpp`, `Read_Option_Flags` / `Apply_Options` / `Displace_Height_Now` in `vk_options.cpp`. How the tessellation and the displacement work is unchanged from the probe (next section).

- Toggle `RockDisplacement` (INI, `--rock-displacement on|off`, `OPENW3D_ROCK_DISPLACEMENT`), on by default. Height `RockDisplacementHeight` (INI int, cm, clamped 35..100, default 70; `OPENW3D_ROCK_DISPLACEMENT_HEIGHT`; `--visual-defaults` resets it to 70): the full relief height. Visual upgrade tab: checkbox "Rock displacement" and slider "Rock height" (35..100 cm, value shown as "70 cm") on one row, the note "Rock displacement: needs Bump maps." under it.
- Effective only with Bump maps on (the relief it pushes the rock out by comes with them; `BumpStrength > 0`) and GPU tessellation. Bump maps off: inactive, not failed: every rock draw is today's draw, no displaced pipeline is bound (the per-draw test), and the options screen greys the checkbox and the slider and shows the note. Bump maps is on another tab, so the greying follows its value when the options were opened. Code defaults have Bump maps off, so the default look does not change.
- Without tessellation (a GPU without it, `OPENW3D_NO_TESSELLATION=1`): the displacement modules are not made; wanted at start, the option is switched off for the run and logged ("Rock displacement could not be turned on"); turned on in the options, `Apply_Options` reports it as failed ("Could not turn on"), like Smooth silhouettes.
- Live: the modules exist whenever tessellation does, so the toggle needs no restart; displaced draws use their own pipelines (`FFP_DISPLACE`, made on first use), so a flip only re-reads the flags (`REBUILD_FLAGS`). The height reaches `ffp_disp.tese` per draw in `fall[2].x` (rock draws used only `fall[0..1]`), read every draw from `Rhi_Get_Rock_Displacement_Height` (or the env), so the slider applies on Apply with no rebuild at all (`RhiOptionState::rock_displacement_height`, ignored by `Live_Rebuild_Set`). Pixels per segment (6), most segments per edge (32) and the far cut-off (40 m) are constants and stay specialization constants; the probe's mode 2 (terrain and walls) is gone (left out by the user).
- RT (decision 3): RT passes trace the undisplaced BLAS as in the probe; no acne, light leaking or detached shadows seen in the RT side-by-sides. The probe's open question, `geo_isl_gdi_corner` over the noise with RT and no rock in view (audit finding 4), is explained: captured alone it is pixel-identical with displacement on and off, whatever RT pass is off; captured right after the rock close-up (`rock_corner.views`, as in the `geo_islands` set) it differs by mean 2.7 with RT on, and is pixel-identical again with `--rt-gi off --rt-relight off` (shadows, AO or reflections off alone: still 2.7). So it is RT GI / relight history from the preceding view (the displaced rock) that has not yet settled after the capture's hard camera cut, not an error of the corner's own image. Judged harmless (no fix): in play the history follows what is in view, and the harness cuts between unrelated views; how many frames it takes to settle after such a cut was not measured.
- Fallback summary: no tessellation = today's rock; Bump maps off = today's rock; shadow maps, BLAS and collision never displaced.
- Pipelines: the shipped manifest carries the displaced rock pipelines (8 `FFP_DISPLACE` entries since 2026-12-27, built by the default-settings runs, whose INI has Bump maps on), so they are prebuilt at level load like the rest; `tests/ww3d2/ShippedManifestTests.cpp` fails if they go missing.
- Checked (`docs/BENCHMARK.md` "Rock displacement"): before/after captures, the default and no-tessellation runs within noise, the Khronos validation layer (0 errors, with and without tessellation, and in the live toggles), live toggles of the option, the height and Bump maps, distance steps for popping. Plan deviation: the distance-step views are in their own file, `tests/render/visual_set/geo_islands_steps.views`, not in `geo_islands.views` (a visual-set entry has at most 10 views, `tests/linux/test_rrtest.py`).

### Rock displacement: open edges and walkable rock stay put (2026-12-28)

User report (M01, main `3545fc7e`, HD v10 with smoothed meshes level 1): holes at rock bases through which the sky showed, rocks standing in the air, rock looking "organic" as if the texture moved; with "Rock displacement" off it was all gone. Reproduced on M01 (`--map M01.mix`, spawn by the bridge, and the campaign intro in the canyon), not caused by HD v10 or the meshes. Cause: displacement pushed every rock place out along its smooth normal, also where the rock mesh ends. Where rock meets something that is not displaced (water, the ground of the same mesh drawn with another texture, the open base of a boulder, a neighbour mesh whose vertices do not meet it) the edge lifted off by up to the full height (70 cm) and opened a gap to whatever lay behind; boulders puffed up and their base edge left the ground. Rock floors (rock texture facing up) were raised too, above their collision, and as they are always close to the camera their tessellation and relief changed most while walking: the surface you walk on morphed.

- **Open edges pinned.** `vk_rocks.cpp` counts every rock triangle once (`DisplaceEdges` in `vk_displace.h`: by its three welded places, whatever corner order or pass draws it) and marks a place open when one of its edges is used by only one rock triangle. Rock normals carry it in w (1 may move, 0 open); `ffp_disp.tese` multiplies the displacement by the interpolated w, so open edges and the tessellated points on them do not move and the displacement grows to full over the first row of triangles. Undisplaced rock draws get w = 0 (rock.glsl reads w as how far the place moved).
- **Walkable rock not displaced.** The displacement is scaled by `Displace_Slope_Share(world normal z)`: full on walls and overhangs, none facing up flatter than about 37 degrees (z 0.8), smoothstep from z 0.55. Rock floors and gentle slopes stay where their collision is; the lumpy outlines on cliffs stay.
- Checked (captures, rendiff and side-by-sides in `~/renegade-captures/td-d406e0/`): M01 bridge views and the canyon intro, the gaps at the water edge and the cliff foot and the puffed boulder are gone, M01 with the fix is close to displacement off on floors; Islands `geo_islands` with `--bump-maps on`: displacement on against off still changes rock_close by 53 % of the pixels (lumpy cliff outlines), against main's displacement only `geo_isl_rock_grass` (a walkable slope) changes much.
- Not checked: whether wall rock still swims visibly in motion (tessellation levels and the relief mip follow the distance); the user's "organic" screenshots showed floors and low rock seen from above, which no longer move.

### Rock displacement: no further than the rock is round (2026-12-28)

User report after the fix above (M01, main `7508c9b3`): small grey boulders turned into stretched shapes with thin flaps along their top edges and a smeared, swirled texture ("cloth, not rock"), a long boulder puffed up; a ledge showed a sky-coloured triangle at its end. Reproduced in the campaign intro canyon (`OPENW3D_CAPTURE_CAMPAIGN=1`, a boulder a few metres east of the spawn). Cause: every place could move out by the full height (70 cm), whatever the shape there. A surface displaced along normals that turn folds once it moves further than its rounding radius, and stretches long before: a boulder with 80 cm faces and 90 degree edges has a radius of about half a metre, so its sides swelled past its edges into flaps and its texture was pulled along; concave corners fold over and their back faces, culled, show what lies behind.

- **Reach per place.** `vk_rocks.cpp` also sums, per welded place, the weights of the face normals and the world lengths of the faces' edges at it. `Displace_Place_Reach(mean edge, coherence)` (`vk_displace.h`) turns that into metres: the rounding radius `edge / (2 sin a)` (a polygon round a circle: a is the faces' angle to the vertex normal, its cosine the coherence `|sum of unit normals| / sum of weights`), times 0.2, at most 10 m. The rock normal's w now carries that reach (0 on open edges as before) instead of 1/0, and `ffp_disp.tese` moves a point by `height x min(reach, RockDisplacementHeight)`. Per place, so both sides of an edge agree and no cracks open; subdividing a mesh halves edges and angles alike, so smoothed meshes keep the same reach.
- Effect: gently curved cliffs (faces 15 degrees from the normal, 3 m edges: over 1 m) keep the full height; small hard-edged boulders get a few centimetres (a corner of 80 cm faces about 10 cm) and keep their silhouette and a sharp texture.
- Checked (captures, rendiff and side-by-sides in `~/renegade-captures/td-0998e0/`): the canyon boulder looks like displacement off, cliffs in the canyon and at the M01 bridge are as displaced as before. Remaining artefact: where two rock meshes cut into each other and only one of them is round, they now move by different amounts and their cut line shifts (a hard-edged patch on the spawn rock in `spawn_w`).
- Not checked: the user's exact ledge and ground-seam spots (no savegame of that run); folds there should be gone with the reach, unverified.

### Rock displacement: rock layers blended over sand stay flat (2026-12-28)

User report after the fix above (M01 intro cutscene, main `a0895162`, displacement on): rock ground swirled like marble, small boulders and grass seen through a semi-transparent ground layer, sky-coloured planes under a ledge; later also "overlapping textures on the rocks flicker in motion". Reproduced with the campaign intro (`OPENW3D_CAPTURE_CAMPAIGN=1`, `OPENW3D_CAPTURE_SEQUENCE="20 40 5"`: the camera's flight over the canyon rim, the user's frames are `seq_018` to `seq_039`). Cause: the canyon rim is sand with a rock picture blended over it by alpha. `Rock_Draw` takes such a layer as rock, so it was tessellated and lifted up to 70 cm while its sand base stayed flat: a translucent, swirled sheet floating over the boulders and vehicles. Its triangles also counted as rock for the open edges, so the real rock next to it was not pinned there.

- **Only opaque rock feeds the open edges and the reach** (`Displace_Feeds` in `vk_displace.h`, `Rock_Normals` in `vk_rocks.cpp`): a blended rock layer adds to the smooth normals only (its shading lays the relief by them) and takes its movement from the opaque rock under it; the coherence for the reach is summed from opaque rock alone (`Cell::Solid`).
- **A rock layer blended over a surface that has another base is not displaced at all** (`Displace_Layer`, `vk_draw.cpp`): left in place but tessellated it z-fought with its flat base (patches, flicker in motion). A layer over rock alone still moves with the rock.
- The sky-coloured planes under the ledge (`seq_018`) are the same with displacement off: the cutscene camera looks under the map's edge there (original data).
- Checked (captures, rendiff and side-by-sides in `~/renegade-captures/td-098764/`): intro frames before/after/off; the floating layer, the swirl and the see-through boulders are gone, the rock-over-sand layers look like displacement off; the td-0998e0 canyon views are unchanged (sky noise only).
- Remaining: where a low rock wall stands right next to a parked vehicle (the tank at the canyon rim, `seq_034` to `seq_039`) the wall still bulges out over part of it, as displacement only moves outward. Not checked: flicker in motion elsewhere (a single capture per frame cannot show z-fighting that changes with the camera).

### Rock shader: rock pictures painted over sand keep the ground's bump map (2026-12-28)

User report after the fix above (M01 intro, main `7b4e1c26`, HD v10, bump maps and displacement on): the canyon rim looks "organic", marble-like veins that seem to move. Reproduced with the intro at frames `OPENW3D_CAPTURE_SEQUENCE="220 24 10"` (the camera over the rim looking down at the tanks; the user's frames are about `seq_000`, `seq_002` and `seq_014`). Toggles at the same frames: `OPENW3D_ROCKS=0` (rock shader off, bump maps on) makes the rim look like layered rock; `OPENW3D_ROCK_DEPTH=0` removes the worm-like cracks but keeps the marble. So the rock shader itself, not the HD texture or the detail tile: it is made for cliff pictures stretched over 15 to 60 m, blurs the picture where it is stretched and lays the same picture again at 5.3 m by the place in the world. On a rock picture painted by alpha over sand (a ground texture already tiled at its own size) the second, smaller copy of its veins and the blur made the marble, and the parallax slid it with the view.

- **A rock picture blended over ground of another kind is no longer drawn by the rock shader** (`Rock_Layer_Shaded`, `vk_rock_layer.h`, used by `Rock_Draw`): it keeps the generated normal map like its sand base (`Bump_Factor`). Opaque rock and rock blended over rock alone are unchanged. With that the `other_base` branches downstream (`Displace_Layer`'s flat case, `rock.glsl` `fall[1].z`) are no longer reached by rock pictures.
- Checked (captures, rendiff and side-by-sides in `~/renegade-captures/td-2e4965/`): the rim layer looks like rock with bump maps on, as with the rock shader off; the cliffs and opaque rock are unchanged.
- Not this change: in the same frames the rim's opaque rock is lifted by displacement toward the close cutscene camera, hides part of the tank and the soldiers and shows stretched streaks on its now steep face (gone with displacement off; `experiments/td-2e4965_scan_after_nodisp`). That is the wall bulging over vehicles (td-635f25).

### Rock displacement: close to the camera a share of the distance at most (2026-12-28)

Seen in the M01 intro (`OPENW3D_CAPTURE_CAMPAIGN=1`, frames 200 and 360; td-098764 `seq_036`, td-2e4965 `seq_014`): the low rock wall at the canyon rim rose over the tank and the soldiers standing behind it and showed stretched streaks on its face; gone with displacement off. Cause: not the height itself but where the camera is. The cutscene camera passes about a metre or two over that wall, and displacement moves rock toward whoever looks at it: 70 cm that far from the lens cover a large part of the view (a quarter of the screen height), so the low wall covered the vehicles behind it (the camera distance is inferred from how much the limit changes, not measured).

- **A place moves at most a share of its distance from the camera** (`Displace_View_Reach`, `DISPLACE_NEAR_SHARE` 0.15 in `vk_displace.h`; `ffp_disp.tese` takes `min(reach, height, distance x share)`, the share per draw in `fall[2].y`). The bulge then covers at most about 8.5 degrees of the view: the full default height (70 cm) from 4.7 m on, about a third of it 1.5 m away. The point's distance is computed from the same interpolated position on both sides of an edge, as the far fade's, so no cracks open. `OPENW3D_ROCK_DISPLACEMENT_NEAR=<share>` overrides it for experiments (100 = no limit).
- Checked (captures, rendiff and side-by-sides before/after/off in `~/renegade-captures/td-635f25/`, sequence `190 30 10`): the tank, the second vehicle and the soldiers are visible again at the rim, the wall's face has no long streaks; the rim still shows its lumpy outline (after against off still up to 21 % of the pixels). A share of 0.10 (`experiments/`) was only a little closer to displacement off; 0.15 keeps more relief on rock beside the player.
- Not checked: gameplay views of cliffs within 4.7 m of the third-person camera now get less displacement there (the rock shader's parallax relief is unchanged). A wall still bulges up to its full reach over a vehicle parked right at its foot when seen from further away, as displacement only moves outward. Other maps: next section.

### Rock displacement and rock shader on other maps than M01 (2026-12-28)

The rules above were made and checked on M01 only. Checked on five other maps (main `41ee8993`, `--bump-maps on`, displacement on against off, a second "on" run as noise reference): M02 (snow, campaign), M08 (desert canyon, campaign), C&C_Canyon, C&C_Mesa and C&C_Volcano, 6 to 8 rock views each. The views were found by capturing two views (toward and away from the level centre) at one object position per 25 m cell (`OPENW3D_CAPTURE_FIND=` lists every object) and keeping the rock-heavy ones; generated overview views lie outside these maps.

- Hold everywhere: no holes or see-through gaps at rock bases or water edges, no floating rocks or chips, no marble-like or swirled rock pictures in the stills (motion not checked), and the big cliffs keep their lumpy outline (M08 and Canyon canyon walls, Mesa cliffs; on against off 15 to 44 % of the pixels over 8/255 where cliffs fill the view). Walkable rock and gentle slopes stay put.
- C&C_Volcano: displacement on and off are within noise in every view (its mountains most likely do not reach `Rock_Draw`, not traced); nothing to judge there.
- New failure forms, one issue each: big hard-edged boulders on M02 swell into a smeared flap (td-2c8beb: 2 to 3 m boulders with big faces get a large reach from `Displace_Place_Reach`); a Canyon overhang lip moves down with a band of stretched streaks (td-175228); an M08 rock bank running out into sand gets washed sand patches, a step line at its foot and loses its ground clutter inside the moved rock (td-e54357); on M08 rock bulges over a door frame and lifts a stretched curb beside a sand path (td-ff62b8).
- M08 captures twice hung at shutdown after all pictures were written (td-cb83b5), not related to displacement as far as seen (the "off" run exited normally, two other "on" runs too).
- Captures, rendiff reports, side-by-sides (off left, on right) and crops: `~/renegade-captures/td-b97ec7/` (`views/` has the views files, `scout/` the search montages, `*.sh` / `*.py` the run scripts).

### Rock displacement: hard edges keep a smaller share of their radius (2026-12-28)

Found by the other-maps check (td-b97ec7, M02 view `m02_v11_out`, bump maps on): the big snow boulders by the road swelled round and the near one pulled its left side into a flap with a smeared texture. A probe of the per-place values showed why: they are closed meshes without open edges, 3.6-4.5 m faces meeting at about 45 degrees to the vertex normal (coherence 0.68-0.73), so `Displace_Place_Reach` gave every corner a rounding radius of 2.6-3 m and 0.5-0.6 m of reach, nearly the full 70 cm. Each corner then moved along its bisector by a different relief, so the box inflated and its faces tilted into flaps.

- **The share of the radius falls with the faces' angle to the normal** (`Displace_Reach_Share` in `vk_displace.h`): 0.2 up to 30 degrees (spread sin a 0.5), smoothstep down to 0.04 from 45 degrees (0.707) on. Faces at 45 degrees and more make an edge and not a rounded surface, and that edge stays however finely the mesh is cut, so the subdivision argument above only holds below that. Result: the M02 boulders keep about 12 cm, small hard boulders 2-3 cm (before: 3-10 cm). Mountain ridges with 8-10 m faces at 40 degrees still get half a metre and more, craggy cliffs at 30 degrees the full height. No shader change: the reach still comes in the rock normal's w.
- Sharpness on the checked maps (all closed rock places in the views, binned by the faces' angle to the normal): most rock lies at 10-40 degrees; at 40-50 degrees M02 has 99 + 16 places, M08 245 + 49, Canyon 58 + 36, which now move less where their faces are short.
- Checked (captures, rendiff and side-by-sides off/before/after in `~/renegade-captures/td-2c8beb/`): `m02_v11_out` and `_close` match the silhouette of displacement off again with the relief still on the faces (before vs after mean 10.4, 24.7 % pixels); Canyon and M08 cliff views are about as displaced as before (before vs after mean 0.9-1.9, off vs after 4-10); noise 0.
- Remaining: a seam low on the near boulder where two of its meshes meet is there with displacement off too (original data).

### Rock displacement: ray traced passes find displaced rock pixels (2026-12-28)

Found by the rock views of td-b97ec7 (M08 `m08_v08_in`, main `41ee8993`): with displacement on, a rock bank running out into sand got washed, translucent-looking patches where the sand lies over its foot, a hard horizontal step line where the slope meets the flat sand, soft cracks on its lower half, and dark hard-edged blotches over its upper rock (`bank_wide`). Bisected by options: the same with the sand layer drawn flat and with RT shadows or AO off, gone with level relighting off. Cause: `rt_surface.comp` finds each pixel's surface in the ray tracing scene, which has the rock undisplaced, and takes a hit along the view ray only within 2 % of the distance + 5 cm of the drawn depth. Displaced rock further out than that found nothing, so level relighting (and the other ray traced passes) skipped those pixels: they kept the baked light next to relit neighbours, in the shape of the relief's high places, and lost the relief's light (`rt_relight.comp` applies it), which made the cracks soft.

- **A rock pixel not found along the view ray is looked for back along the rock's normal** (`rt_surface.comp`, `Displace_Normal_Search` in `vk_displace.h`): from the drawn place, a tolerance out, along the relief normal that rock writes into the motion target for the relighting (`vk_rocks.cpp`), over twice the most the rock may move there plus the tolerance (the relief normal leans from the smooth one). The surface found is taken as seen at the drawn depth, so shadows, relighting and bounces start at the displaced place. The height comes in the surface pass's push constants (`vk_surface.cpp`), 0 when no rock is displaced (no extra ray then).
- Tried first: looking further behind along the view ray (height over the cosine to the normal). It found the patches too, but at creases went past the undisplaced rock's edge and took the light of rock further behind: a dark band along the top of the bank.
- Checked (captures, rendiff and side-by-sides in `~/renegade-captures/td-e54357/`): `m08_v08_in` and two bank views before/after/off; the patches, the step line and the washed sand are gone, the foot looks like displacement off, the cracks are crisp again; displacement off unchanged (noise); Canyon `v09` overhang now relit like the rock around it.
- Remaining: along the top crease of the `bank_wide` bank a narrow darker lip (the normal search finds the bank's top face there, whose baked light differs). The ground clutter chips on the displaced slope are still buried, as they are planted on the undisplaced surface: td-3972f5.

### Rock displacement: ceilings stay put like floors (2026-12-28)

Found on C&C_Canyon (td-b97ec7, views `cc_canyon_v09_in` / `_close`): a rock overhang over a brick wall was pushed down, looked thicker, and its lip showed a band of vertically stretched texture. Cause: `Displace_Slope_Share` exempted only rock facing up; the overhang's underside faces down, so it moved down by the full reach (70 cm), and the row of triangles where the face turns into the underside was pulled along with it.

- **Rock facing down is treated like rock facing up** (`Displace_Slope_Share` takes `|z|`, `ffp_disp.tese` `abs(n.z)`): ceilings and the undersides of ledges flatter than about 37 degrees stay where their collision is over the space below; walls and steep overhangs (up to about 57 degrees from vertical) keep the full displacement.
- Checked (captures, rendiff and side-by-sides off / before / after in `~/renegade-captures/td-175228/`): the overhang's underside is back at its height and the streaked band is gone, the face above keeps its relief (after against off still 36 % of the pixels, after against before 6 %, all at the lip). Regression against td-b97ec7's "on" runs: M02 within noise, C&C_Canyon changes only at the overhang, M08 only in `m08_v12_in`, where the ledge over the prison door no longer bulges down over the door frame (half of td-ff62b8; its curb beside the sand path stays). Captured again after rebasing onto the hard-edge reach and the RT normal search above (`rebased/`, `side_by_side/rebased_*`): main still lowers the lip with the streaked band, after does not (main against after mean 2.6-2.7, 4-5 % of the pixels, noise 0; off against after 35-36 %).
- Remaining: the row of triangles at the lip (normals about 45 degrees down) still moves partly, so the lip's outline is a little lumpier than with displacement off.

### Rock displacement: near an open edge a share of the distance at most (2026-12-28)

Found by the check on other maps (M08 view `m08_v12_in`, main `41ee8993`): beside a sand path a rock strip rose into a curb with flat, stretched texture and swelled sideways over the lower half of a door; the rock band above that door bulged over its frame. A diagnostic build that logged the rock places and triangles there (positions, smooth normals, open edges, reach) showed the M08 rock is very coarse: places 5 to 10 m apart, and the curb is a row of sliver triangles 8 to 13 m long and 0.6 to 1.4 m tall, pinned at their foot (an open edge on the sand) and free at their top. `Displace_Place_Reach` measures a place by its faces' mean edge length, so the slivers' long edges gave their top places 5 m of reach: the top moved the full 70 cm while the foot 0.6 m below stayed, the strip sheared and its texture stretched. (A first guess, holding places of walkable faces by the faces' own normals, changed nothing: the slivers are 55 to 70 degree faces, not walkable ones.)

Now a place also moves at most a share of its distance to the nearest place on an open edge (`Displace_Open_Reach`, `DISPLACE_OPEN_SHARE` 0.25, about 14 degrees of shear): `DisplaceEdges` keeps each edge's world length and the places it joins, and `Open_Distance` is the shortest edge from a place to an open one (0 on an open edge, asked when the reach is rebuilt, so it follows edges as they close). The full default height from 2.8 m on, so cliffs pinned at their foot keep it a few metres up; the 0.6 m strip keeps 15 cm. `OPENW3D_ROCK_DISPLACEMENT_OPEN` overrides the share for experiments (100 = no limit). Shares 0.15 and 0.10 were captured too: the curb is gone with all three, so the larger one stays.

Partly fixed: the band above the door. The rock wall behind the door frame is one continuous rock surface with no open edge at the frame; the face above the door reaches a place 5.7 m up that is far from any open edge, so on main `bb1ed4aa` with this change alone the wall behind the frame still moved out 25 to 40 cm and covered the frame's top, the same at shares 0.15 and 0.10. Rebased onto the ceiling rule (td-175228, the band's lower faces lean down) it covers only a sliver of the frame's top edge (`crops/m08_v12_in_off_before_after_rebased.jpg`). What remains is rock moving outward into a mesh that is not displaced and that the rock mesh does not know about (like vehicles at a wall foot, td-635f25); filed as its own issue. Captures (off, before, after, after on the rebased main, the share variants, rendiff): `~/renegade-captures/td-ff62b8/`. On the six M08 views off vs after (rebased) keeps a mean error of 3.0 to 7.1 (before 4.2 to 9.9): the relief stays clearly visible.

### Rock displacement: ceiling and floor places carry no reach (2026-12-28)

Left over from the open-edge fix above (M08 `m08_v12_in` and `_close5`, main `360ff7d0`): a strip of stretched rock still came down over the top edge of the prison door frame, in `_close5` over most of its right half. The issue (td-2eadeb) blamed the rock wall behind the frame, but a probe of the rock places there showed otherwise: the frame's top edge is an open edge of that wall (its corners are rock places with w = 0), and the strip lies 5 m in front of the frame. It is the lower lip of a rock slab over the path between the camera and the door: its side faces have little reach (6-8 cm, 0.3 m from the sand on top), its underside is a ceiling (normals z -0.92 to -1.0) whose places had 1.4 to 3.2 m of reach from `Displace_Place_Reach`. The shader stops the underside by the slope share of the interpolated normal, but the reach is interpolated linearly across the lip row between the two: halfway the normal is still steep (z about -0.55, slope share 1) while the reach is already near a metre, so the lip moved its full 70 cm x relief out and down, with a stretched texture, and from the camera covered the frame behind it. A diagnostic build that painted the moved distance showed exactly that row.

- **The slope share goes into the per-place reach too** (`Displace_Place_Move` in `vk_displace.h`, used by `Displace_Place`, so `Rock_Normals` and the ground clutter on rock agree): w = min(place reach, open reach) x `Displace_Slope_Share` of the place's smooth normal. Ceiling and floor places now carry 0 and hold the rows next to them like an open edge; walls keep their reach. The shader still applies the slope share by the interpolated normal as before.
- Tried first and dropped: (1) holding rock where another static mesh stands against it (points of steep non-rock triangles over a rock triangle pinned its places): the frame shares its corners with the rock, so nothing matched there, and with the rock's own border counted it flattened whole M08 walls (`m08_v09_in`); (2) a stricter slope share for rock facing down (none from 45 degrees down): it only moved the slab's top rim. Neither changed the frame.
- Checked (captures, rendiff, side-by-sides and crops off / before / after in `~/renegade-captures/td-2eadeb/`, second "before" run as noise, 0 to 0.02 mean): the frame's top edge looks like displacement off again in both views (`crops/m08_v12_in*_door_off_before_after.jpg`); before against after 0.6-0.8 % of the pixels there, all at the slab. The other M08 views change little (`m08_v08_in` 4.7 %: the bank's lower rows next to its walkable foot move less), off against after still 17 to 35 % (relief kept). C&C_Canyon: only the overhang changes (`cc_canyon_v09_in` / `_close` 4.4-4.7 %): its lip row now stays with the underside, which was the remainder of the ceiling rule above (`crops/cc_canyon_v09_in_close_lip_off_before_after.jpg`), the face above keeps its relief (off against after 33-34 %).

## Geometry probe: displaced rock (experimental, OPENW3D_GEO_DISPLACE, off by default) (2026-12-27)

Superseded by "Rock displacement (RockDisplacement)" above (the env variables below are gone).

Phase 3 candidate 1 (`docs/specs/visual-geometry.md`, plan `docs/plans/2026-12-27-visual-geometry-audit.md` Task 4): the cliffs, mountains and cave walls that the rock shader already draws with a relief (`vk_rocks.cpp`, `rock.glsl`) are tessellated and really displaced by that relief. Code: `vk_displace.h` (pure helpers: edge level, distance fade, env parsing, which draws; `tests/ww3d2/DisplaceTests.cpp`), `shaders/ffp_disp.tesc` / `ffp_disp.tese`, the pipeline flag `FFP_DISPLACE` in `vk_draw.cpp`. No `RhiEnhancement`, no INI key, no menu entry: off unless the env variable is set.

- Env (read once at device creation): `OPENW3D_GEO_DISPLACE=1` turns it on for rock (2 is parsed for terrain and walls but displaces nothing yet: follow-up td-21d176). `OPENW3D_GEO_DISPLACE_CM` (default 70, at most 100; 35 was hardly visible) is the full relief height; `OPENW3D_GEO_DISPLACE_PX` (default 6, 2 to 64) the target on-screen length of a tessellated segment. The values reach the shaders as specialization constants. Most segments per edge 32; from 40 m on a patch stays one triangle.
- Needs the rock relief, which is part of "Bump maps" (off at code defaults, so `--visual-defaults` alone has no rock draws: runs need `--bump-maps on`), and GPU tessellation (`vk_tessellation.h`: without it the modules are not made, the log says nothing about the probe and rock draws as today).
- Which draws: every `Rock_Draw` (prelit rock, and soil blended over rock: it must move with the rock, or the rock would cover it). They get the PN pipeline's patch topology with their own control and evaluation shaders; the vertex and fragment stages stay the rock ones. The rock relief (binding 3) is now visible to the evaluation stage too.
- Levels (`ffp_disp.tesc`): each edge by its on-screen length over the target, as `Displace_Edge_Level`; an edge wholly behind the camera or wholly past one side of the view (20 % margin) and edges from 40 m on stay one segment. Decided by the edge's two end points alone, so both patches at an edge agree.
- Displacement (`ffp_disp.tese`): the flat triangle is interpolated linearly; each new vertex moves out along the smooth rock normal (`Rock_Normals`, welded by place over all rock meshes) by the relief height at its world place: the same relief map, tiles, region shifts and side blend as `rock.glsl`, without parallax and with one bedding for every draw (the per-draw bedding of the rock picture would move neighbouring meshes and the soil layer apart). Only outward, so where rock meets meshes that are not displaced it pushes into them instead of opening a gap. The relief's mip follows the segment size. It fades out between 55 % and 90 % of 40 m (`Displace_Fade`), before the tessellation stops.
- The rock shader is mapped at the undisplaced place: the evaluation stage writes the offset into the rock normal's w (always 0 for rock before), and `rock.glsl` subtracts it before it computes the world place and its derivatives. Without this the derivatives on the displaced micro-triangles grew, the relief's mip went up and the cracks vanished. Tried and dropped: taking the parallax march out where displacement takes over (none, half) and halving the relief's slope there; both lost the cracks and made the rock look smoother than without displacement (`PARALLAX_GIVE_WAY` in `rock.glsl` stays 0). The shading comes from the relief normal as before; the geometry adds silhouettes, occlusion between bumps and depth for SSAO and the RT passes.
- Not displaced: shadow maps, the RT scene (BLAS), collision. Pipeline manifests recorded with the probe on carry `FFP_DISPLACE`; a run without it skips those entries (`VK_ERROR_FEATURE_NOT_PRESENT`, as PN without tessellation).
- Findings and cost: `docs/BENCHMARK.md` "Geometry probe 1: displaced rock".

## Geometry probe: LOD budgets (experimental, OPENW3D_LOD_BUDGET_SCALE / OPENW3D_LOD_LOG, off by default) (2026-12-27)

Removed (2026-12-27, phase 3 Task 4): longer LOD distances were left out by the user, so the budget scale, the LOD log and `lod_budget.h` are gone; `Optimize_LODs` is back to the draw distance factor and max detail LOD alone. The text below describes the removed probe.

Phase 3 candidate 4 (`docs/specs/visual-geometry.md`, plan `docs/plans/2026-12-27-visual-geometry-audit.md` Task 7). No `RhiEnhancement`, no INI key, no menu entry. Code: `PhysicsSceneClass::Optimize_LODs` / `Log_LOD_Stats` (`Code/wwphys/pscene.cpp`), budget and statistics helpers in `Code/wwphys/lod_budget.h` (tests `tests/wwphys/LodBudgetTests.cpp`).

- `OPENW3D_LOD_BUDGET_SCALE=<f>` (read once, 0.01 to 100, default 1) multiplies both LOD polygon budgets on top of the draw distance factor; it has no effect while "Max detail LOD" is on, so probe runs add `--max-lod off`.
- `OPENW3D_LOD_LOG=1` writes `_lod.log` in the working directory every 300 frames: the average per frame of visible dynamic and static objects, how many have more than one LOD, how many are below their top LOD, their summed cost against the budget, and the CPU time of `Optimize_LODs`. A file, since the game's stderr does not reach the test tool under Proton; `rrtest.py` does not move it, copy it after the run.
- `OPENW3D_LOD_LOG=2` also writes, for the dynamic objects with several LODs, a `lod-change:` line for every LOD change (with each level's max screen size) and, on every camera move of more than 1 m, a `camera:` line followed by one `lod:` line per object (level, distance, screen size, cost). This tells a real LOD switch from something that only looks like one.
- **Vehicle "far LOD" pop at 35-40 m (td-4da1aa, 2026-12-27): not a LOD switch.** The td-09a559 pull-back capture (Field, `lod.views`) showed the Humvee and the Medium Tank getting darker with black wheels between 35 and 40 m. Findings (captures, logs and scripts `~/renegade-captures/td-4da1aa/`): the Humvee's HLOD stays at level 3 of 4 in every view (`logs/humvee_final_lod.log`); the step stays with HD textures off (`strips/hd.png`), and the shipped `v_gdi_humvee.dds` / `v_gdi_medtnk.dds` mips have no dark level; it follows the camera, not the distance (a 40 degree FOV shows no step at 40 or 50 m, `strips/fov.png`); with `--dynamic-lights off` the vehicle looks "far" at every distance (`strips/bis4.png`). The bright hubs and the lighter body are the beam of a vehicle headlight near the capture spot (a spot of `TransientLights::Add_Headlight` at about 70 -57); the light is in the list in every view (game time is frozen during the views), but its contribution vanishes when the camera moves a few metres (`strips/split.png`, `strips/dyndiff.png`). That camera-dependent loss was the GDI harvester's headlight lamp sitting inside its own cab (fixed in td-7d4b56, see "Headlights"; captures `~/renegade-captures/td-7d4b56/`). Vehicles in play keep their top LOD with Max detail LOD on.
- Findings: `docs/BENCHMARK.md` "LOD budgets and distance". In short: the shipped INI already has max detail LOD on and the draw distance at 150 %, static level geometry has no LODs, and no setting changes draws, triangles or the image on Islands and Field; `Optimize_LODs` costs about 0.01 ms a frame.

## Lamps blown out in campaign saves (2026-12-27)

User report: in M02, loaded from a savegame, the lamps of a tunnel entrance blew out into a large white-cyan glare and the sunlit snow beside it was nearly white and pink. The user's `_vulkan.log` showed `Filmic: grade for 'savegame18.sav'`: the renderer got the save's file name as the level name, so M02 ran with the default grade (exposure 1.0, contrast 1.25, no cool balance) instead of `SNOW_GRADE`, and the pipeline prebuild found no manifest for it either. Two changes:

- **Savegames get their map's level name:** `CombatManager::Load_Level_Threaded` passes `Rhi_Set_Level_Name` the map the save was made on (`SaveGameManager::Peek_Map_Name`, resolved by `Code/Combat/level_render_name.h` `Level_Render_Name`: `savegame18.sav` on `M02.lsd` becomes `M02.mix`; `.mix` and `.lsd` names as before). Affects every map with its own grade or manifest when loaded from a save. Test: `tests/Combat/LevelRenderNameTests.cpp`.
- **Self-lit glow gain 3 instead of 6** (`vk_filmic.h` `BLOOM_GLOW_GAIN`, see "Bloom tuning"): 6 put 73 % of a white lamp's light into the bloom, so large self-lit areas (the lit tunnel mouth) spread a white halo; with 3 it is 37 %, lamps and screens still glow visibly. `OPENW3D_BLOOM_GLOW_GAIN=6` brings the old look back. Test: `FilmicTests` (a white lamp's glow share times strength stays under 0.4 and above 0.25).
- **Bisect** (close view of the tunnel, savegame18, share of a 1000x420 crop above 92 % grey): unfixed 0.91 %, grade fixed 0.44 %, plus gain 3 0.34 %, glow off 0.15 %, bloom off 0.14 %. RT off, HDR off, particle glow, particle light, soft particles and emissive RT lights changed the halo little; volumetric fog was off in the user's run. A moving camera (`OPENW3D_CAPTURE_DOLLY`) gave no extra glare.
- **Result** (user INI, against main `b4371d8f`): savegame18 views of the tunnel mean error 10.6 to 12.3, 84 to 97 % of the pixels over 8/255 (the snow grade: snow near white instead of pink, lamps bright without the cyan halo). With the same build at gain 6 as reference, the gain alone: Islands every view mean 1.2 to 1.6 (a faint whole-frame haze from self-lit content is gone, under 0.1 % of the pixels over 8/255), interiors and snow up to 1.5, Field at night least; screens and lamps keep a visible glow. M02 started from the menu changes by the gain only (mean 1.5). Captures, rendiff reports, bisect runs and side-by-sides in `~/renegade-captures/td-294491/`.

## BC7 HD textures (2026-12-28)

Follow-up 4 of `docs/hd-texture-audit.md` (td-c14c38): the opaque HD textures of vehicles, weapons, characters and logos are BC7 instead of BC1 (generator version 9, `hd_recipe.json` `bc7`, 226 opaque textures of the 264 listed; alpha textures stay BC3). BC1 shows blocky hue steps on painted gradients; BC7 is 7.6 to 9.7 dB closer to the uncompressed upscale on the six samples measured (`~/renegade-captures/td-c14c38/texture_crops/`). Cost: +194.9 MiB disk and, at full size, VRAM (195.0 MiB BC1 -> 389.9 MiB BC7).

- **File:** BC7 has no D3D9 FourCC, so texconv writes it with the DX10 header (`-dx10 -f BC7_UNORM`). `ddsheader.h` (portable) parses both header forms: DX9 FourCC DXT1 to DXT5 and DX10 with `DXGI_FORMAT_BC1/BC2/BC3/BC7_UNORM` (single 2D texture only). `DDSFileClass` reads its header with it and keeps the data offset (148 bytes with the DX10 header, 128 without).
- **Format path:** `WW3D_FORMAT_BC7` (appended before `WW3D_FORMAT_COUNT`), `D3DFMT_RHI_BC7` (a private FourCC `BC7U` in `rhi.h`; Direct3D 9 never sees it), `VK_FORMAT_BC7_UNORM_BLOCK` in `Get_Upload_Format`, 16 byte blocks in `Get_Format_Info`. `Is_Block_Compressed` (`ww3dformat.h`) replaces the DXT1 to DXT5 lists in the texture loader. `Has_Alpha` is false for BC7, as for DXT1: the generator writes BC7 only for opaque textures, so no alpha blending is switched on.
- **CPU texels:** `bc7decode.h` (portable, header only) decodes BC7 blocks for `DDSFileClass::Get_Pixel` / `Get_4x4_Block` (thumbnails, conversion to an uncompressed format) and for the RHI's `Decode_Image` (glow colour, generated normal maps, `SaveSurfaceToFile`). `tests/ww3d2/DdsBc7Tests.cpp` checks it against Pillow 13's decoder over every mode (and, during development, every partition of every mode) and the header parser on generated files.
- **No BC7 on the GPU:** `Reference_Supports_Format` answers BC7 from the device (`Bc7_Supported`: `textureCompressionBC` and sampled, linearly filtered `VK_FORMAT_BC7_UNORM_BLOCK`), not from the D3D9 reference table, so `DX8Caps::Support_Texture_Format(WW3D_FORMAT_BC7)` is real. Without it `DDSFileClass` drops a BC7 HD replacement and loads the original texture (not the HD picture decoded to 32 bits). Every Vulkan 1.3 desktop GPU has BC; `OPENW3D_NO_BC7=1` simulates one without it.
- **Generator:** `make_hd.compress_format` picks BC3 for textures with alpha, BC7 for `bc7` stems and BC1 for the rest; version 9 makes older sets again (`TEXTURES_SAME_FROM` and `REPAIR_FROM` 9: an older exe cannot read the new files and the setup ships both together). `hd_mips.read_dds` and the repair ignore BC7 files (they only repair DXT5 levels). Generating the 264 stems on the reference machine: 97 s with BC1, 151 s with BC7 (texconv on the GPU, under wine).

## Volumetric smoke: explosions' dirt trails stay sprites (2026-12-28)

In the M01 intro battle small flat grey patches lay on the ground. They were the emitter `e_exp_trail01`: the dust trails of the clods an explosion throws. Its name has "trail", so `Smoke_Emitter_Name` (now in the portable `Code/ww3d2/smoke_emitter_name.h`, tested by `ww3d2_smoke_emitter_name_tests`) took it for gas and its particles were marched as volumetric smoke. The particles end on the ground and linger, so the sphere cut by the ground read as a flat blob; drawn with the "screen" blend, the medium is near-white, lit grey (white with `OPENW3D_FIRE=0`, where the smoke glow is 1). As the original sprites they are faint tan dust puffs, which is what they now stay: `exp_trail` and `exptrail` (`E_EXPTRAIL`, `E_EXPTRAIL2`) are in the exclusion list. Found by keeping one emitter at a time as sprites in the same capture frame. Rocket trails (`e_RocketTrail`) never were volumes either, since "rock" matches; that is a separate issue. Captures: `~/renegade-captures/td-da0883/`.

## Rock displacement: ground clutter rides on displaced rock (2026-12-28)

With rock displacement on, the scree chips on the M08 rock bank above the sand vanished (view `m08_v08_in`). The clutter plants chips on the undisplaced ground triangles with face normal z >= `SCATTER_MIN_UP` (0.72), but `ffp_disp.tese` moves rock out along the smooth normal wherever its z is below 0.8 (`Displace_Slope_Share`), so on faces of 37 to 44 degrees and on flat faces beside steep ones (whose smooth normal leans) the rock bulged over the chips and buried them. Of the three options in the issue, skipping chips where displacement can act would have left the slope as bare as the bug, and aligning the slope limits would have changed walkable rock; so the chips now move out with the rock:

- **Per instance:** `Device::ScatterInstance` is the grass tuft plus 4 bytes (36 bytes, a scatter-only vertex input; grass keeps 32): the smooth normal and reach of the rock at the chip's place, snorm (`Displace_Pack_Place`; reach over the highest height setting, 1 m). On opaque rock ground the scatter looks up its triangle's three places in the rock cells (`Device::Rock_Place`, the same centimetre keys as `Rock_Normals`, a centimetre off tried as the scatter rounds its own transform) and interpolates them at the chip as the evaluation shader does (`Displace_Place_At`: normals linear then normalized, reach linear). Elsewhere the bytes are 0 and nothing moves. `Displace_Place` holds the cell maths `Rock_Normals` used inline, the open-edge cap included (`Displace_Open_Reach` with the share of `OPENW3D_ROCK_DISPLACEMENT_OPEN`, read once by `Rock_Open_Share`), so both read the same normal and reach and a chip near an open edge rises no more than the rock there. Checked again on main 80f0a20c: chips on the M08 bank with displacement on as before the rebase.
- **In the shader:** `scatter.vert` moves the chip and its contact shadow along that normal by `Displace_Lift`: the relief height at the place (`rock_relief.glsl`, the function and mip `ffp_disp.tese` now includes too) times the reach, the height setting and the near share, faded by distance and on walkable rock and ceilings. The relief map is binding 6 of the grass set (vertex stage); the push constants grew a vec4 (height, 0 while displacement is not effective; near share, `Displace_Near_Share`, shared with the rock draws; far cut-off; pixels per segment).
- **Limits:** chips are planted once; a place whose neighbouring rock meshes are drawn for the first time after the chips there were planted keeps the normal and reach of that moment (the rock draws update theirs). The tessellated surface is linear between its vertices while the chip samples the relief at its own place, so a chip can sit a centimetre or two off where the relief changes fast within a segment. Off rock and with displacement off nothing changes (rendiff `before_off_vs_after_off`: 0.003 to 0.04 % of pixels).

Captures: `~/renegade-captures/td-3972f5/` (`side_by_side/crop_m08_v08_in_on_before_after_offref.jpg`: before on, after on, after off).

## Sharp HUD text (SharpHudText, on by default) (2026-12-28)

The HUD counters (ammunition in clip and in total, health, armour, score; `hud.cpp` `Render2DTextClass` with `FONT12x16.TGA` and `FONT6x8.TGA`) were the small bitmap fonts of the archive scaled up with the HUD (200 % at 1440 lines), i.e. visible pixel steps. With the option they are drawn from a glyph atlas that a TrueType font rasterizes at about the size the text has on screen (`font3d_sharp.h`, `Font3DDataClass::Build_Sharp`, `Render2DTextClass::Select_Texture`).

- Font: Share Tech Mono (SIL Open Font License 1.1), shipped by the setup as `fonts/ShareTechMono-Regular.ttf` (`setup/installer/files/fonts/`, licence in `licenses/ShareTechMono-OFL.txt`); `rrtest deploy` copies it into the game folder. Rasterized through `FontCharsClass` (GDI on Windows and Proton, FreeType on the native build), bold, at the point size whose digits are 0.85 of the original cell height, with a dark rim half an original pixel wide (the original ammunition digits have one; readable on sky and sand). No game data is used. Without the file the HUD keeps its bitmap fonts (debug log line `Sharp HUD text: ... not found`).
- Layout unchanged: every character keeps its advance, extents, clipping and wrapping of the original font; only its quad becomes the atlas cell (2 font heights square) around the original quad's centre. HUD scale and German and English texts work as before (the atlas has every Latin-1 character the original font has).
- Atlas per font and oversampling (screen pixels per font pixel rounded up, 1 to 4; 1 = not enlarged, original font): 16 x 16 cells, A4R4G4B4, made once on first use (FONT12x16 at 2x: 1024 x 1024, 2 MB). A renderer switches between original and atlas only while it holds no characters, so a text drawn once keeps its look until it is drawn again; the HUD counters are drawn every frame, so the option applies live on Apply.
- Option: `RhiEnhancement::SHARP_HUD_TEXT` (`SharpHudText`, `--sharp-hud-text on|off`, `OPENW3D_SHARP_HUD_TEXT`), Enhancements tab "Sharp HUD text", nothing for the device to rebuild.
- Not affected: the names, messages, chat, menus and subtitles are `Render2DSentenceClass` text, already rasterized by GDI at a point size that follows the screen height (`StyleMgrClass`), so they were sharp before. The HUD's textures (radar, health bar frame, weapon pictures): see HD HUD below.
- Rim around in-game sentence text (2026-12-28): with the option on, the in-game `Render2DSentenceClass` text (target names, message window with chat and EVA/game messages, objectives, help text, weapon names, credits and time, player names, radar compass) gets a dark 1 px rim for readability over bright and busy scenes (`render2dsentence_rim.h`). `Draw_Sentence` first draws every chunk once per neighbouring screen pixel in black with the text's alpha, then the text over it; font, sizes, layout and wrapping stay. Only renderers that call `Enable_Rim(true)` (the HUD ones in `hud.cpp`, `textwindow.cpp`, `multihud.cpp`, `gamedata.cpp`, `radar.cpp`) get it, so menus, dialogs, loading screen and subtitles are unchanged; additive sentences get none. `OPENW3D_SENTENCE_RIM=0` turns only the rim off. A sentence drawn once (target name) takes a changed option at its next draw. Captures: `~/renegade-captures/td-1ee7d4/` (`sbs/`: target label, messages, credits and time).
- Captures: `~/renegade-captures/td-11cd1e/` (C&C_Islands `islands_beach_n` with `OPENW3D_CAPTURE_HUD=1`, 3440 x 1440, option off and on; `sbs/` crops of the ammunition and health counters).

## HD HUD (HdHud, on by default) (2026-12-28)

The HUD's own pictures (frame and health/armour bars and radar in `HUD_MAIN.TGA`, the chat box, the weapon, vehicle and character pictures, powerup icons, seats, reticles, the purchase screen's pictures) were the archive's 64 to 256 pixel textures drawn at about 2x on a 1440-line screen: soft and stepped. The HD generator now makes them 4x on the player's PC and the game loads those instead.

- Generator (`setup/hd/make_hd.py` `make_hud`, HD version 14): the 136 `hud_*` and `hd_reticle*` stems of `hd_recipe.json` `hud` (names only). `realesrgan-x4plus-anime` (same Real-ESRGAN release as `realesrgan-x4plus`, BSD-3; compared with x4plus and 4xLSDIRCompactC3 on hud_main, the radar and the weapon pictures it keeps the rings and outlines cleanest), edge padding (UI art does not tile; the world textures' wrap would bleed the opposite side in), the alpha channel upscaled by the same network as a grey picture (sharp rims; bicubic alpha would blur them), colours and alpha tone-matched to the original, exactly 4x (the HUD's pixel coordinates scale with it), BC7 with alpha (DX10 header, full mip chain) into `Data/HD/hud/<stem>.dds`. About 35 s and 42 MB.
- Game: `HDTextures` indexes `<HD folder>\hud` beside the world set; `HDTextures::Find` takes a world replacement while HD textures are on, else the HUD picture while HD HUD is on (`hdtexture_hud.h`, `hdhud::Pick`), so the two options are independent. The rest of the load is the HD texture path (BC7 falls back to the original on a GPU without BC7).
- Coordinates: most HUD drawing uses UVs normalized by a constant (`INFO_UV_SCALE` 1/256), which a 4x texture leaves correct. Three places divided pixel coordinates by the live texture width (powerup icons, the current weapon picture, the weapon chart); with an HD replacement loaded that width is 4x and the picture would shrink to a corner. They use `TextureClass::Get_Original_Width` now: the loader stores the original's size when it loads a replacement (thumbnail cache, else the archive's DDS header read without the override, else a TGA header); without a replacement it is the loaded size, so nothing changes with the option off.
- Option: `RhiEnhancement::HD_HUD` (`HdHud`, `--hd-hud on|off`, `OPENW3D_HD_HUD`), Visual upgrade tab "HD HUD" (beside Skin shading; the Enhancements tab has no free row inside the tab area), greyed out while the pictures are not generated. The INI value counts as off in capture runs unless set explicitly (regression baselines keep the original HUD, as HD textures and the smooth meshes). Applies live: when the effective switch changes the next apply reloads the loaded textures (`REBUILD_TEXTURES`, as for HD textures).
- Captures: `~/renegade-captures/td-b42c64/`.

## Terrain mapping (TerrainMapping) (2026-12-28)

Renegade's ground pictures (sand, dirt, grass, snow, gravel) are laid on from above, and its rock pictures are stretched over whole cliffs: on steep slopes one texel is pulled over metres. Where materials meet, a layer blended by the vertices' alpha fades over several metres as a soft smear.

- **Option:** `TerrainMapping` (INI, `--terrain-mapping on|off`, `OPENW3D_TERRAIN_MAPPING`), on by default, live (`REBUILD_FLAGS`: the draws read the flag again), no ray queries needed. Visual upgrade tab: checkbox "Terrain mapping" (row 100, forced note moved to row 112, page 135 units tall). `OPENW3D_TERRAIN_DEBUG=1` paints the side-mapped share red and the blended layers blue (terrain mode only).
- **Which draws** (`vk_terrain.cpp` `Terrain_Draw`, after `Rock_Draw` said no): prelit world triangle lists without alpha test or texture transform whose stage 0 picture is ground (`Texture::Terrain`, `vk_terrain.h` `Terrain_Kind`: sand, snd, beach, drt, dirt, gras, grs, gravel, scree, grnd, mud, snow, snw, `_ice`, soil, earth, road; not decals `d_`, `w_`, `cht_`, screens, walls, concrete, tiberium, water, backdrops) or rock that the rock shader does not take (Bump maps off, the code default, or a rock layer over other ground). Opaque draws, and layers blended `SRCALPHA, INVSRCALPHA` over an opaque surface (`SurfaceLayerDraw`). They use the rock shader's pipelines (`FFP_ROCK`, `ffp.frag` compiled with `ROCK`) in its terrain mode, `fall[0].x` -3; `Rock_Shader()` falls back to the terrain's own copy of that module when the rock relief is off. Rock shader draws (rock, soil lying on rock) keep their path and get the sides for their picture (below).
- **Smooth normals** (`Terrain_Normals`): as for rock, the levels' meshes have none; the sum of all terrain triangles' normals at a welded place (cm), in their own cells, so the sides take over without steps from triangle to triangle or mesh to mesh and rock's normals and displacement reach are untouched. Sent like the rock normals (vertex binding 3, w 0).
- **The picture's size** (`Terrain_Scale`, `TerrainScaleSum`): once per index range, texture units per metre on the draw's flat ground (|normal z| >= 0.7: how the coordinates change over world xy, weighted by the area seen from above, averaged in log space). A draw without flat ground (a cliff) takes its triangles' less stretched direction (the larger singular value of the metre-to-coordinate map: for a picture laid on from above or wrapped around, the unstretched axis). Remembered per picture for draws where neither can be measured. Logged once per picture ("Terrain mapping: l10_cliff1.tga, 14.9 m per picture").
- **Shader** (`terrain.glsl`): `Terrain_Steep` (keep in step with `vk_terrain.h`): by the smooth normal (from 26 to 53 degrees) and only where the level's mapping is really stretched (texel aspect from 1.15 to 1.5), so flat ground keeps its mapping and a face the artist mapped by hand stays as it is. There `Terrain_Sides` lays the same picture on from the two sides that see the place best (on world y-z and x-z, up stays up, `textureGrad` with the world derivatives), at the measured size; where the two sides meet and where the level's mapping gives way to them, `Terrain_Edge` lets the texel that stands out more (its light against the picture's mean around it) win instead of cross-fading: a picture shows where its share passes a threshold set by its texel's height (spread 2.5 x the height over 0..1, band +-0.07). The generated normal map's light ratio fades out where the sides show (it follows the stretched mapping). Rock (`rock.glsl`): its stretched base picture is replaced by the sides in the same way where steep (fall[2].z carries the scale; the relief, grain and parallax stay), its painted relief fades there.
- **Layer edges:** a blended layer's share by the vertices' alpha becomes `Terrain_Edge(alpha, height)`: its texels that stand out stay longer, plus a slow waviness (value noise at 3.1 m and 0.9 m) so the edge does not run along the triangles. Road gravel over dirt (M01), sand over the cliff foot (Mesa), snow drifts (M02) now end in a crisp, irregular edge; rock shows through the sand where its layer thins. `Terrain_Edge` is monotonic in alpha, keeps 0 and 1, and over texels of all heights keeps about the painted share (`tests/ww3d2/TerrainTests.cpp`). A first version sharpened around alpha 0.5 instead: a rock layer painted at about 40 % over grass on M01 (Bump maps off) then all but vanished, so the threshold now follows the texel's height over the whole range.
- **Unchanged:** rays, shadows, collision, baked light, grass and clutter planting see the level as it is. HD textures: the size is in texture coordinates, so it holds for any resolution. Materials and detail tiles still apply to terrain draws (their constants are set before the terrain's `fall[]`).
- **Result** (cross build of `td/td-b2c1c9`, player INI: RT, Bump maps and rock displacement on; before = the same exe with `--terrain-mapping off`): clearly visible on M01 (canyon walls crisp rock instead of smears, `m0109_in` mean error 12.3, 28 % of pixels over 8/255), C&C_Canyon (cliffs, `cy07_out` 4.0 / 12 %), C&C_Mesa (`mesa03_out` 14.4 / 45 %: rock showing through the sand at the cliff foot), M02 snow (`m0208_out` 5.4 / 19 %: the drift's edge), C&C_Field at night (grass over rock, 0.1 to 2.1). Views from a scout of object positions plus the debug overlay, five per map. Captures, side-by-sides and rendiff reports: `~/renegade-captures/td-b2c1c9/` (`before/`, `after/`, `rendiff/`, `side_by_side/`, crops in `probe/`).
- **Cost:** camera held at the Canyon cliff (`cy07_out`, 30 s benches, RT on, twice): world raster +0.12 ms (1.54 to 1.66 ms), frame +0.09 to +0.18 ms. Terrain draws now use the rock shader's pipelines: the shipped pipeline manifest carries them since 2026-12-28 (tagged `FFP_ROCK` entries without `FFP_DISPLACE`), so they are prebuilt at level load; combinations not in it are built on first use (the player's own manifest records them for the next start).
- **Live:** `rrtest.py live-check TerrainMapping 1 --from 0` on M01 (`m0109_in`): applied in 0.2 ms, 0 validation layer errors, the change visible (mean 14.5); after the toggle against a fresh start mean 1.4 with 0.002 % of pixels over 8/255 (max 21): a faint drift over the whole image, not the terrain (the RT relight history across the switch, as seen for other live toggles); `~/renegade-captures/td-b2c1c9/live/`.
- **Bump maps off** (the code default; rock pictures then take the terrain mode, there is no rock shader): M01 `m0109_in` mean 16.5, 49 % of pixels: the cliffs and the rock layer over the scree below them; `before/m01_bumpoff`, `after/m01_bumpoff`, crop `probe/m0109_in_bumpoff_left.jpg`.
- **Open:** seams between meshes whose measured sizes differ show as a change of scale on the sides (the original pictures already have seams there).

## Screen-space contact shadows (2026-12-28)

Split from the characters epic (user decisions 2026-12-28): a short screen-space march toward the sun so characters, vehicles, clutter and props touch the ground and walls, on every GPU, only where RT sun shadows do not run (they give contact shadows themselves).

- **What it does** (`vk_contact_shadows.cpp`, `vk_contact_shadows.h`, `contact_shadows.comp`, `contact_shadows_apply.comp`, `contact_common.glsl`): two compute passes when the world pass ends, after `Shadow_End_World` and `Ssao_Pass`, before `Rt_End_World`, the haze and tone mapping (`Contact_Pass`). `contact_shadows.comp` marches each render pixel 1 m toward the sun in 16 steps (start dithered per pixel: fixed 4 x 4 Bayer without a temporal upscaler, interleaved gradient noise moved every frame with one, so TAAU, DLSS and FSR accumulate it instead of shimmering). A step whose pixel shows a surface in front of the ray point by more than the bias (2 cm + 0.2 % of the distance) and up to the assumed thickness (30 cm + 1 % of the distance, fading over the next half) is a hit; the strongest hit, weighted `1 - 0.6 t^2` along the ray, is the occlusion. It is weighted by the sun's height (none below 3 % of the way up, full from 12 %), the facing of the depth normal (N.L 0 to 0.2) and the distance (the SSAO near fade for weapon and body, out between 60 and 90 m). `contact_shadows_apply.comp` filters it with a depth-aware 3 x 3 kernel and multiplies the HDR world image in place by `max(1 - 0.7 x occlusion, 0.3)`: the strength and readability floor of the sun shadows (`RT_SHADOW_STRENGTH`, `RT_SHADOW_FLOOR`). Emissive light is spared as by SSAO (`Ao_Spare`), so are blended effects through the reactive mask or the alpha share; sky pixels are skipped. Grass blades and leaves (`GrassHeight`) never occlude and take world up as their normal.
- **With the shadow maps:** the march reads this frame's map (drawn just before by `Shadow_End_World`; `Shadow_Post_World_Descriptors` writes a `ShadowState` for it, the cached one for the draws stays). Its lit fraction at the pixel scales the occlusion, so a pixel already in a cast shadow is not darkened twice; its top-down roof layer keeps the sun's contact shadows out of rooms (the refinery interiors are bit for bit unchanged). Without the shadow maps both gates are 1. The pass therefore adds what the map cannot hold: the gap its normal offset and bias leave between a boot or a wheel and its shadow, the shadows of small things (rock chips, a gun on an arm) and detail beyond the first cascade.
- **Local lights:** the non-RT path has no light list on the GPU (the RT light buffer is part of the RT scene), so `Contact_Pass` picks each frame the `CONTACT_MAX_LIGHTS` = 4 strongest of the level's point and spot lights (`SetSceneLights`, the same list the RT light buffer starts from) by `Contact_Select_Lights`: intensity (luminance of the colour, none below 0.1, full from 0.5) times `atten_end^2 / (atten_end^2 + eye distance^2)`, none whose reach ends before the far fade. They go to `contact_shadows.comp` in a small uniform block from the frame ring (binding 5, view space). The march then runs once more per light toward its position (the contact length, stopping 25 cm short of the lamp), weighted by the light's intensity, its own fall-off at the pixel (`1 - smoothstep(atten_start, atten_end, d)`), its spot cone (soft rim over a quarter of `1 - spot_cos`) and the facing; the strongest weighted occlusion of the sun and the lights wins. A light whose weight cannot beat the occlusion already found is skipped. Not gated by the shadow map or the roof layer (interiors are where they matter); by day under open sky (roof layer, only with valid shadow maps) the lamps keep 25 % (`CONTACT_LIGHT_DAY_DAMP`, times the sun's height weight and its colour's brightness, so not at night). The pass now also runs without a sun above the horizon when a light is picked. `OPENW3D_CONTACT_LIGHTS=0..4` caps the count (0: the sun only, as before). Cost: 0.36 ms inside the Field barracks at 2293 x 960 (`docs/BENCHMARK.md`).
- **Toggle and default:** `RhiEnhancement::CONTACT_SHADOWS`, INI `ContactShadows`, `--contact-shadows`, on; Options > Visual upgrade "Contact shadows". `OPENW3D_CONTACT_SHADOWS=0/1` overrides (table env column), `OPENW3D_CONTACT_STRENGTH` (0..1) and `OPENW3D_CONTACT_LENGTH` (metres) tune, `OPENW3D_CONTACT_DEBUG=1` shows the factor as grey. Live: a flip rebuilds `REBUILD_HDR | REBUILD_HISTORY` as SSAO (made with the HDR resources, the scene image needs storage usage); switching RT sun shadows on or off now also rebuilds `REBUILD_HDR`, so the pass starts or stops with them.
- **RT / non-RT:** `Contact_Shadows_Active(option, RtEnabled && RtShadowMode != 0, HdrOn)`. With RT sun shadows the pass is not made ("Contact shadows: off (RT sun shadows run)"): RT captures with the option on and off are pixel-identical. On an RT GPU with `--rt-shadows off` it runs, together with the shadow maps that stand in for the RT shadows there. Without HDR it does not run (no float image to work on in place).
- **Result** (`OPENW3D_RT=0`, `--visual-defaults`-like INI, before = the same exe with `OPENW3D_CONTACT_SHADOWS=0`, noise = a second before run): over noise on 49 of 52 views of the sets islands, field, interior, geo_islands, geo_field, geo_vehicles_day, but small in area: at most 0.66 % of the pixels over 8/255 (`geo_vday_humvee_wheels`, `geo_vday_medtnk_turret`; `geo_isl_gdi_wall_foot` 0.19 %), interiors at most 0.07 % (`int_ref_*` identical: roof gate). A row of soldiers on Hourglass in daylight (`OPENW3D_CAPTURE_SOLDIERS`): 0.12 to 0.66 % (noise 0.002 %): the band between boots and their shadow-map shadow, rifles shading arms and chests, the rock chips under the vehicles. With RT sun shadows: pixel-identical. With the shadow maps on, most of what contact shadows add elsewhere is already shaded by the map (gated, no double shadow), so the change is clear in 2x crops and subtle in the whole frame. Cost +0.14 / +0.19 ms Islands, Field within run noise (`docs/BENCHMARK.md`, "Visual upgrade budget", not counted). Captures, rendiff, side by sides and debug views: `~/renegade-captures/td-eb5851/`.
- **Left out:** strong local lights (the march goes toward the sun only; the non-RT path has no GPU list of level lights): td-f4c736.

## Ambient life (2026-12-28)

Option row AmbientLife / `--ambient-life` / `OPENW3D_AMBIENT_LIFE` (default on, Visual upgrade tab), read by the game every frame; off stops and removes every emitter. Render only: plain W3D particle emitters (`Combat/ambientlife.cpp`) in the physics scene like the surface effects, with pictures drawn in code once per level (no game data); nothing saved, sent or simulated. Rules and budgets in `rhi/rhi_ambient_life.h` (tests: `tests/ww3d2/AmbientLifeTests.cpp`).

- Dust behind vehicles: `VehicleGameObj::Update_Wheel_Effects` reports each vehicle; the wheels in contact pick the ground (sand, dirt and Tiberium field, rock as gravel, snow, grass; none from concrete, metal, water, mud), the speed is the physics velocity or the motion since the last frame (cinematic and scripted vehicles), the rate grows from 2 to 14 m/s up to 26 puffs a second, at most 90 particles a vehicle. Puffs are born 0.7 m above the contact points behind the wheels. A vehicle that stops reporting has its emitter stopped and dropped after its last puff.
- Sparks: `SurfaceEffectsManager::Apply_Effect` for hits that are near and in view; lead bullets (bullet, shotgun, silenced, sniper) on light metal 16, heavy metal 24, additive, falling, 0.6 s; at most 24 bursts alive, 80 m from the camera.
- Wind drift: four times a second a ray down and one up from the camera decide the ground and whether there is open sky; over grass and foliage leaves (2x2 picture of four leaves), over sand and dirt wisps of dust, over snow powder, born in a 28 m box half its size ahead of the camera and upwind of it, carried by the map's wind (at least 2.2 m/s).
- Birds: outdoors, every 18 to 55 s (first after 4 s), 4 to 9 dark sprites with a four-picture wing beat (one frame key, wrapped by the particle buffer's frame mask) cross the sky 28 to 50 m over the ground at 10 m/s; at most two flocks. `OPENW3D_AMBIENT_FLOCK_DELAY=s` (captures) sends the first one after s seconds across the view. `OPENW3D_AMBIENT_DUMP=1` writes the pictures as TGAs into the game folder.
- Triangle sprites, as the game's own emitters. `pointgr.cpp` maps a picture cell onto the triangle (0.5, 0), (0, 0.866), (1, 0.866) inscribed in it, with the corners at circumradius 2 x size: so every picture is drawn inside that triangle's incircle (`Tri_Picture`, `AMBIENT_TRI_*`), which shows 2 x size across. The first attempt drew the pictures over the whole cell: the triangle cut them into flat, straight-edged shapes, which read as "dark sprites under the RT particle light"; with the incircle the puffs are round and the RT particle light lights them like the game's smoke (no change to the light was needed). The drift dust gets its colour at creation (a new emitter when the ground changes between dust and snow): `Reset_Colors` on the running emitter gave a pink haze.
- `OPENW3D_AMBIENT_LOG=1` writes `_ambient.log` into the game folder: once a second what the camera's probe found (ground, surface, outdoors, drift kind, wind, particle counts), and once a list of points on a 10 m grid around the camera with leaf ground (grass, foliage). Many grassy-looking places are other surfaces (the Islands meadows are sand under the renderer's grass), so leaves blow only where the map says grass or foliage.
- The enhancement failure masks of the Vulkan device are 64 bits now (this is the 35th enhancement).
- Cost: C&C_Islands 30 s capture-play, two runs each, off 8.34 / 8.34 ms average (p99 8.7 / 9.7), on 8.32 / 8.32 ms (p99 8.6 / 8.7): within noise. The +1.8 ms p99 of the first attempt's single pair did not repeat. Captures in `~/renegade-captures/td-ab5121/`.

## Metal glint at fresh bullet holes (2026-12-28)

Option row MetalGlint / `--metal-glint` / `OPENW3D_METAL_GLINT` (default on, Visual upgrade tab "Metal glint"), read by the trace pass every frame, so it applies to holes already made; needs traces (Bump maps). Rules in `rhi/rhi_metal_glint.h` (tests: `tests/ww3d2/MetalGlintTests.cpp`), mirrored by `trace.frag`.

- Why a fake: there is no per-pixel roughness target. Raster highlights are forward-shaded from the per-texture material maps and RT reflections take roughness per instance, so a mark cannot make its spot glossy for either. A G-buffer roughness target written by every opaque draw was judged too costly for one effect (user decision 2026-12-28): the glint is made inside the trace pass instead.
- What it does: on the metal hole pictures (`RhiTraceKind::METAL`, `METAL_2`) the bare ring torn free of paint (atlas colour factor above the paint's, `Metal_Glint_Bare`) is brightened in the multiply pass by a sheen from every side (0.55) and a Blinn highlight (peak 3, exponent 28) of the light (the sun, or the relief pass's light from above without one) on the picture's bent surface, broken into streaks by fine noise. Full for 40 s, gone by 150 s (`Metal_Glint_Freshness`; holes last 300 s). Being a multiply it keeps the light and shadow under it: no glint in a shadow. The multiply's top is raised from 2 to 4 for these pixels only (on a float scene image; an 8-bit one clamps at 2).
- `OPENW3D_METAL_GLINT_STRENGTH` (0..3, default 1) scales it, read once.
- Not done: matte soot (scorch marks already darken by the multiply; removing a forward highlight they sit on would need the roughness target). RT reflections do not see the glint.
- Cost: the trace pass stays at 0.005 to 0.006 ms with 21 holes at 2293 x 960, glint on or off (`OPENW3D_RT_LOG`). Captures, rendiff and side by sides: `~/renegade-captures/td-2bba97/` (holes from `OPENW3D_TRACE_TEST` on the Islands GDI wall, before = the same exe with `OPENW3D_METAL_GLINT=0`).
