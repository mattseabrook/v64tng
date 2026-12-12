# Vulkan and SIMD implementation report

November 28, 2026. This report records the Vulkan/SIMD follow-up to [the full continuation ledger](FEATHERWEIGHT_CONTINUATION_REPORT.md). It supersedes that ledger's earlier deferrals for these features.

**Source implementation only. No builds, shader compilation, tests, verification runs, benchmarks, captures or sanitizer runs were performed, following your instruction.** No executable was generated, and no commit or release was made. Earlier binaries and validation results do not cover these changes. Performance benefits below describe eliminated work or intended mechanisms, not measured improvements.

## Vulkan changes completed

### Timeline completion with the Vulkan 1.0 floor retained

Initialization queries instance extensions and enables `VK_KHR_get_physical_device_properties2` when available. It queries device extensions and the timeline-semaphore feature before enabling `VK_KHR_timeline_semaphore`. The application still requests Vulkan 1.0.

When available and enabled, a graphics timeline semaphore replaces per-frame fence waits and resets. Each submitted frame records its completion value; the host waits for that value before reusing mapped memory, command buffers, device buffers or descriptors belonging to the slot. Both GPU raycasting and ordinary video presentation use the same submission helper.

Acquire and presentation retain binary semaphores. Presentation-complete semaphores remain indexed by acquired swapchain image. Timeline signals are additional graphics-completion signals; they do not replace WSI synchronization. Unsupported/disabled timeline operation uses the existing frame-fence path. Fences remain allocated for that fallback.

### Dedicated transfer queue and independent raycast slots

Initialization optionally selects a transfer-only queue family, creates its queue, command pool, two command buffers and two binary completion semaphores. If no transfer-only family exists, uploads remain on the graphics queue.

Raycast tile/fog data and entity/edge data now have separate device-local buffers, cache metadata and descriptor sets for each of the two frame slots. Waiting for a slot's graphics completion protects its next host write and transfer. This removes shared destination-buffer overwrites and descriptor updates while another slot can still read its own buffers.

A dedicated transfer submission copies the current slot's upload regions and signals its completion semaphore. The graphics submission waits at compute-shader execution before reading them. Transfer buffers use concurrent sharing across the two queue families, avoiding explicit ownership transfers. Without a dedicated queue, copies and the transfer-to-compute memory barrier stay in the graphics command buffer.

Unchanged map/exploration and inactive unchanged entity data skip uploads independently for each slot. Destination-buffer size changes affect only the retired slot. Growth of the shared mapped upload ring still retires the whole device before replacing that allocation. Texture/layout changes and swapchain recreation retain their existing device-idle allocation paths.

This queue path covers raycast map/fog/entity uploads. Indexed video continues to use its persistently mapped host-visible storage input; video was not converted to transfer-queue device-local staging. Independent raycast slots increase the small device-buffer/descriptor footprint in exchange for safe reuse and possible overlap with the other slot's graphics work. Actual overlap and speed depend on the device and workload.

### Presentation modes and optional telemetry

The existing queried FIFO/mailbox/immediate choice now also accepts `fifo_relaxed`. Unsupported requests fall back to FIFO. Relaxed FIFO can tear after missed deadlines; it does not itself establish VRR support.

Optional `VK_GOOGLE_display_timing` support is enabled only when advertised and requested. Present calls attach IDs with no requested presentation deadline. After presentation, a bounded stack array collects up to 16 historical timings. `VulkanContext` retains the reported refresh duration, latest actual presentation time, interval and presentation margin, in nanoseconds. Swapchain recreation resets timestamp history and queries refresh duration again. Timing retrieval is optional and errors do not abort presentation.

**Not implemented:** `VK_EXT_present_timing`, automatic VRR detection, adaptive desired-presentation-time scheduling, refresh feedback integrated into the engine clock, a timing settings UI or exported PresentMon-style traces. The added GOOGLE extension path is telemetry, not a VRR pacing controller. There are no measured latency or pacing results.

## SIMD changes completed

A new shared module, [simd_pixels.h](../include/simd_pixels.h) and [simd_pixels.cpp](../src/simd_pixels.cpp), supplies scalar and x86 SIMD kernels. Startup feeds the existing CPU/OS feature decision into cached function-pointer dispatch. SIMD defaults to scalar until that initialization. Selection now includes SSE2 between scalar and SSSE3; AVX2 still uses the existing CPU and OS-state eligibility checks. Clang/GCC kernels use per-function ISA attributes instead of increasing the whole executable's instruction-set requirement. Non-x86 compilation selects scalar implementations.

| Operation | Added implementation | Integration and limits |
| --- | --- | --- |
| Two-color 4 by 4 VDX tile expansion | SSE2 bit-mask comparisons, SSSE3 byte shuffles and AVX2 word-mask comparisons; scalar fallback | Still and delta decoders expand 16 indices through the shared dispatcher. Equal colors use a 16-byte fill. Matte/protection, dirty rows and native spill behavior remain in the decoder writers. |
| Index-to-RGB24 materialization | SSSE3 four-pixel packing; AVX2 eight-index palette gathers; scalar fallback/tails | Compatibility materialization builds one 256-entry packed LUT and writes exact RGB24 output. Each four-pixel SIMD store writes exactly 12 bytes. Indexed GPU presentation still avoids RGB materialization entirely. |
| Index-to-BGRA32 conversion | SSE2 four-pixel palette stores and AVX2 eight-index gathers | D2D's CPU fallback consumes indices directly and builds a BGRA palette once per upload. Palette changes force all rows through CPU conversion. |
| BGRA-to-RGBA swizzle | SSE2 four-pixel shifts/masks and AVX2 eight-pixel shuffles | Vulkan's CPU raycast upload uses the shared kernel in place of scalar per-pixel swaps. Alpha and green are retained. |
| Nonspatial PCM interpolation, gain, clamp and stereo packing | SSE2 four-frame and AVX2 eight-frame kernels; scalar fallback/tails | Existing typed source readers gather batches of at most eight frames. Source phase still advances through the existing sequential double additions. The spatial rear-filter recurrence remains scalar. |
| CPU feature dispatch | Cached atomic function pointers selected from the startup level | Common kernels share selection rather than adding CPUID work inside pixel/sample loops. Dispatch still has a function call and cached-pointer load. |

PCM still uses the existing per-clip WASAPI worker/session lifecycle. This does not implement a persistent audio engine, lock-free clip queue, fixed-point phase, SIMD source gathering, spatial-filter vectorization or SIMD mixing across independent voices. Tile RGB writes and protected delta destination writes still use their existing scalar writers after index expansion. No ARM NEON kernels, AVX-512 paths, palette interning changes or new runtime SIMD override UI were added in this follow-up.

## Integration and files changed

- `include/vulkan.h`, `src/vulkan.cpp`: optional features and handles, timeline waits/submission, transfer queue, per-slot raycast storage/descriptors, presentation telemetry, relaxed FIFO selection and cleanup. Startup debug output identifies timeline/fence and dedicated-transfer/graphics-queue choices.
- `include/simd_pixels.h`, `src/simd_pixels.cpp`: shared dispatch and scalar/SSE2/SSSE3/AVX2 kernels.
- `src/system.cpp`: startup integration and SSE2 selection.
- `src/bitmap.cpp`, `src/delta.cpp`: shared tile expansion and RGB compatibility materialization.
- `src/audio.cpp`: bounded nonspatial interpolation batches.
- `src/d2d.cpp`: direct indexed CPU fallback conversion and palette-change invalidation.
- `scripts/test_engine.sh`, `scripts/test_stream_threads.sh`, `scripts/compare_vdx_decoders.py`: source-list dependencies include the new module for future use. These scripts were edited only; none was run. No new tests were written.
- Existing production `build.sh` discovers engine `.cpp` files, so the new module needs no additional production source list. It was not invoked.
- This report and both earlier ledgers identify the current implementation and preserve historical validation boundaries. The user-owned `files.txt` and saved executable were not regenerated.

## Configuration

Options use the existing configuration object, with these defaults:

```json
{
  "vulkanPresentMode": "fifo",
  "vulkanTimelineSemaphores": true,
  "vulkanTransferQueue": true,
  "vulkanPresentTiming": false
}
```

`vulkanPresentMode` accepts `fifo`, `fifo_relaxed`, `mailbox` or `immediate`. Timeline and transfer options are capability-gated. Timing telemetry is opt-in and additionally requires the GOOGLE extension. These initialization options require renderer reinitialization/restart to take effect. No extension is assumed merely because the configuration enables it.

## Remaining work and exact completion boundary

The requested timeline, dedicated raycast-transfer and tile/palette/swizzle/nonspatial-audio SIMD paths are implemented in source. Optional presentation telemetry is implemented through the GOOGLE extension; the EXT/VRR adaptive pacing portion remains unfinished.

Outside this follow-up, the prior ledger's remaining architecture still applies: persistent PCM engine and nonblocking stop; frame-ring consumption for all legacy navigation/transients/foreground commands; general render/job threading; allocator replacement; PGO; JSON code-size work; live memory/latency/CPU/GPU measurements; and release preparation. The new upload slots do not add a render thread or make all engine uploads asynchronous.

All current-tree compile acceptance, shader embedding, correctness, device compatibility, SIMD output equivalence, audio behavior and performance are unestablished. No results from the historical validated tree are attributed to this source pass. No tests, builds or verification were attempted under your standing instruction.
