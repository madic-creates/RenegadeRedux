# Pipeline compile freezes with a cold cache

Issue: td-bd9588. Status: decided by the user (2026-12-26, td log of td-bd9588), implemented.

## Problem

Graphics pipelines are built synchronously on the draw that first needs them. With a cold cache (first start, game update, driver update, new GPU) each build costs 100-400 ms of driver CPU, a visible freeze. Measured on Field: 2.7 s in 35 builds per session, 340 ms of it in play after the first frame (`docs/BENCHMARK.md`, "Pipeline builds with a cold cache"), over the close rule of 50 ms.

## Options compared

| option | removes in-play freezes | cost / risk | vendor support |
|---|---|---|---|
| (a) saved manifest, prebuild on worker threads at level load | from the second session on, also after a driver update | a manifest gets stale when the state description changes: versioned, dropped whole | any Vulkan 1.3 GPU (only `vkCreateGraphicsPipelines` and an internally synchronized `VkPipelineCache`) |
| (b) shipped default manifest from capture runs of all maps | also in the first session | capture runs per release, setup file list | as (a) |
| (c) asynchronous builds with a fallback (skip the draw or a generic pipeline) | yes | swaps freezes for brief pops or missing objects | any GPU |
| (d) `VK_EXT_graphics_pipeline_library` plus `VK_EXT_extended_dynamic_state3` | mostly (link instead of compile) | big rework of the uber shader setup; needs a fallback path anyway | not on every driver (from memory, not checked here: missing on older AMD/Intel Windows drivers and some integrated parts; current NVIDIA and Mesa RADV have it), so a full fallback path stays |

## Decision

(a) now, (b) as a follow-up issue if it does not fit. Prebuild at level load, not at startup. The manifest is versioned with the pipeline state description; stale files are dropped. The synchronous build stays as the fallback for misses. Must work on any Vulkan 1.3 GPU, so no pipeline-library requirement. (c) and (d) are out of scope.

Implementation and results: `docs/RHI_DESIGN.md`, "Pipeline manifest and prebuild at level load". (b) followed in td-ad7415: `docs/RHI_DESIGN.md`, "Shipped default pipeline manifest"; td-61d3ed prebuilds the loading level's shipped entries first, in that level's build order (map tags in the shipped file). Prebuilding the menu pipelines at startup is still excluded by this decision; td-1c9337 asks whether to change it.
