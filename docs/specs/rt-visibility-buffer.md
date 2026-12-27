# RT surface pass from a visibility buffer

Issue: td-52ba3b (evaluation). Status: design proposed, not implemented; whether to build it is open (follow-up td-cf2a54, needs a user decision).

## Problem

`rt_surface.comp` traces one ray per pixel from the eye to find the RT scene's surface the rasteriser drew there (instance custom index, primitive index, barycentrics, distance; `rt_pack_surface` in `rt_common.glsl`). Every ray traced pass reads that record. The ray is the pass's whole cost: TLAS walk about a quarter, BLAS descent to the hit the rest (`docs/BENCHMARK.md`, "RT surface pass: where the ray's cost goes"). Without it the pass costs what its other work costs.

Measured (`docs/BENCHMARK.md`, "RT surface pass: visibility buffer evaluation"): `surface` 0.45 ms -> 0.04 ms at DLSS 67 % (2293x960, user settings), 0.90 -> 0.09 ms native 3440x1440. The gain halves with the render scale, as the pixel count does, but stays the largest single item of the pass.

## Idea

The rasteriser already knows which draw and which triangle covers each pixel. Write that per pixel during the world raster and let the surface pass rebuild the rest without a ray.

## Design

### What the raster writes

- One more colour attachment in the world rendering scope, `R32G32_UINT`: x = the draw's RT ordinal + 1 (0: the draw is not in the RT scene), y = `gl_PrimitiveID`. Cleared to 0 at the start of the world phase, written with depth test and depth write like the colour.
- Needed whether or not a temporal upscaler is on (today the motion and reactive attachments exist only with one, `World_Masks_Attached`), so the attachment count of the world scope becomes 2 or 4.
- Only opaque, depth-writing draws write it: exactly the draws `Rt_Record_Draw` keeps. Every other pipeline in the same rendering scope (blended draws, glows, fire in `vk_fire.cpp`, sparks) keeps the attachment with colour write mask 0. Integer attachments cannot blend, so their blend state for it is always off.
- Passes with their own rendering scope (grass, trees, scatter, tiberium, traces) do not get it. Grass then leaves the ground's id under its blades (see "Grass" below).

### Draw to RT instance

- One BLAS per draw, its triangles in the draw's index order (`Rt_Record_Draw`): the draw's `gl_PrimitiveID` is the BLAS primitive index. For tessellated draws (PN silhouettes, displaced rock) the fragment shader's `gl_PrimitiveID` is the patch index, which is the input triangle, so it holds there too.
- The custom index is not known at draw time: the material slot is assigned when the TLAS is built (`Rt_Write_Materials`, end of the world phase), and static instances are kept in `RtPersistent` and only appended to `RtFrameInstances` there. So `Rt_Record_Draw` hands out a per-frame ordinal for each recorded draw (a counter reset in `Rt_Begin_Frame`), remembers the draw's instance key under it, and the draw passes the ordinal to the shader (draw constants; 0 for draws it does not keep). At the TLAS build a per-frame buffer maps ordinal -> instance custom index (0 when the instance did not make it into the TLAS, e.g. its BLAS is not built yet). Draws of the same instance key within a frame map to the same entry.
- The first-person weapon (other camera) and alpha-tested draws with generated coordinates stay at 0, as today the ray does not find them either.

### Surface pass without the ray

Per pixel: read the ordinal and primitive, look up the custom index, read the material (already done today after the hit), fetch the triangle's three indices and positions through the material's buffer references (`rt_triangle`, `rt_position`), transform them with `to_world`, and intersect the pixel's view ray with that one triangle analytically. That gives barycentrics and `t` as the ray query does. Keep the existing depth check (`abs(t - distance) > rt_primary_tolerance`) so a stale or mismatched id gives "nothing found" rather than a wrong surface.

- Displaced rock and PN-tessellated draws: the raster point lies off the flat BLAS triangle. Intersect the triangle's plane and clamp the barycentrics to the triangle; the record is then the nearest point of the flat triangle, about what the ray finds within its depth window today.
- Swayed tree trunks (`Tree_Draw`) and leaves: the scene has them unswayed; the analytic hit against the unswayed triangle is close. Leaves are already not looked up (`rt_leaf`).

### Grass

Grass pixels move the point down to the ground and trace straight down (`rt_grass_to_ground`, `RT_PRIMARY`). Two choices:

1. Keep the downward ray for grass pixels only. Simple; the gain shrinks by the share of grass pixels on screen (on Field large; not measured).
2. Use the ground id left under the blade (grass does not write the attachment) and intersect the vertical ray with that triangle's plane. Usually the same triangle; at triangle edges the plane extends a little past it. Needs a capture check.

Start with 1, measure the grass share, then decide on 2.

## Cost estimate (not measured)

- Raster: the attachment is 17.6 MB at 2293x960 (8 bytes a pixel), 39.6 MB native. Clear, writes with some overdraw and one read in the surface pass: about 0.05-0.1 ms at DLSS 67 %, twice that native. `world raster` is 1.07 ms today.
- Surface pass: one ordinal lookup, three index and three position loads and one triangle test per pixel instead of the traversal: a few hundredths of a millisecond above the 0.04 ms of the no-ray variant.
- Net: about 0.25-0.3 ms at DLSS 67 % (4 % of the 7.0 ms frame at user settings), about 0.6 ms native. Less where grass keeps its ray.

## Cost of the change

- Every pipeline in the world rendering scope gets the attachment (`vk_draw.cpp` FFP variants including rock, PN and displaced, `vk_fire.cpp`, and whatever else draws inside `Begin_Rendering`'s world scope); `ffp.frag` and the rock variant write it. Pipeline keys change, so the pipeline manifest version and the shipped default manifest (`docs/specs/pipeline-prebuild.md`) must be bumped and rebuilt.
- `Rt_Record_Draw` and the TLAS build get the ordinal table; one more storage buffer for the surface pass.
- RT off: no attachment, no change.
- Verification: capture diff of the visual test set against the ray version, judged against the run-to-run noise; the surface record should agree on almost all pixels (exact barycentrics differ in the last bits).

## Risks

- A draw recorded with an ordinal whose instance is dropped from the TLAS later in the frame: covered by the 0 entry and the depth check.
- Frames that do not trace (`trace` false in `Rt_End_World`): the attachment is written but not read; the clear and writes still cost.
- Every future pipeline in the world scope must know about the attachment, a lasting maintenance cost.
