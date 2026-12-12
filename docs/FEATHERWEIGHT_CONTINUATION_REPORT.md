# Featherweight engine continuation implementation report

> Follow-up: [Vulkan and SIMD implementation report](VULKAN_SIMD_REPORT.md) records the subsequent timeline, transfer-queue, timing-telemetry and SIMD source changes. Its status supersedes the older deferrals below. All changes remain unbuilt and unverified.

November 28, 2026. This report covers the latest continuation scope and supersedes the implementation-status tables in [the earlier ledger](PERFORMANCE_CONCURRENCY_REPORT.md).

**All changes in this continuation are source changes only. No build, shader compilation, tests, sanitizer runs, benchmarks, live captures or verification runs were performed.** Your instruction to skip testing and verification remains in effect, including where the attachment recommends Phase A or section 6 acceptance work. The saved executable and earlier results predate these changes. Nothing was released or committed.

The largest additions are indexed presentation in both renderers, context-aware GRV movie streaming, removal of eager RGB retention from gameplay clips, palette deduplication, decoder-generated row history, palette-space fades, and next-clip preparation for legacy navigation. The main remaining architectural item is the persistent PCM engine. Legacy navigation still keeps whole indexed clips rather than consuming them through the frame ring.

## Implementation details

### Indexed presentation and RGB fallback

`IndexedPresentation` exposes an indexed surface, its palette, its logical source frame and its crop. Both renderers use it by default for compatible 640 by 320 video and the visible band of a 640 by 480 surface. Native foreground text surfaces and black holds also have indexed representations. Other geometry and unindexed content use the RGB compatibility path.

Both graphics shaders now accept packed R8 indices followed by a 256-entry RGBA palette, or RGB24 fallback input. Indexed buffers use the compact indexed allocation; they do not reserve RGB24-sized gaps. Vulkan push constants and D2D constants select the input format. Vulkan retires outstanding submissions before replacing a buffer layout and updates both descriptor sets. Format changes invalidate row caches.

At 640 by 320, the indexed pixel payload is 204,800 bytes plus a 1,024-byte palette, compared with 614,400 RGB pixel bytes. These are layout sizes, not a measured bandwidth result. Vulkan writes palette entries only when its upload slot needs a different palette or reinitialization. D2D must recopy the palette whenever WRITE_DISCARD replaces the input allocation, including an index-only frame change. The D2D compute path still fully initializes the pixel and palette data consumed by the shader.

RGB presentation remains available with `indexedVideo: false`. It materializes one compatibility surface as needed; it does not restore eager RGB storage for every gameplay frame. Exporters and existing tools retain eager RGB behavior unless they explicitly request indexed retention.

### Gameplay frame retention and palettes

Runtime eager decoding sets `preferIndexed`. It keeps index buffers and empty RGB frame slots, preserving existing frame-count and duplicate-frame semantics. `vdxFramePixels` materializes a compatibility frame on demand; `vdxFramePalette` resolves either palette IDs or the legacy palette array.

Runtime palettes are interned into a palette table with a 32-bit ID per frame. Duplicate chunks share the previous index buffer and palette ID. Tools that keep eager RGB retain their previous palette-array representation. Indexed clips no longer reserve the legacy per-frame palette array.

Normal indexed eager frames allocate no full RGB output vector, which also removes the full-frame RGB zero-fill for that path. RGB-only background fallbacks and eager tool decoding still allocate RGB storage. No unsafe reserve-and-resize shortcut or custom no-initialization allocator was introduced: ordinary vector resize initializes its new elements.

Completed GRV playback retains one plate and its selected palette. FIRSTFRAME_NEXT_VIDEO still selects frame zero. Compatibility RGB needed for native background operations is materialized separately; normal GPU presentation uses the retained indices.

### Context-aware movie decoding

The eight-slot worker now owns a shared immutable snapshot of background indices, foreground matte, active palette and merge-once state. RGB background bytes are copied only when indices cannot represent the supplied background. The worker keeps the staged decode palette separate from the active presentation palette.

The streaming decoder implements ordinary stills, skipped stills, foreground/protection-mask operations, transparent delta compositing, palette updates and merge-once consumption. Movie frames remain ordered. The public stream API can still materialize RGB for compatibility callers.

Normal non-foreground GRV movie commands use this worker when `streamingVideo` is enabled. Foreground/matte-only commands continue through eager indexed decoding. Intro preloading in streaming mode prepares mapped compressed sources; it no longer eagerly retains all decoded intro frames or simulates their intermediate surfaces. Each command captures its actual ordered presentation context before starting the worker. Disabling `streamingVideo` keeps the eager indexed GRV path and the earlier context-simulation preload behavior.

A skipped streamed GRV movie stops PCM, drains video decoding without deliberately presenting intermediate frames, and commits its final plate. FIRSTFRAME_NEXT_VIDEO deliberately keeps the first frame instead. Quit cancels consumption. Worker exceptions restore playback timing/frame state, and worker shutdown occurs before borrowed source bytes are released.

The stream consumer accepts a message-pump callback. During starvation it waits in 8 ms condition-variable slices and invokes the callback outside its mutex. Leading duplicate chunks are skipped until a reference frame exists, and they no longer inflate the advertised frame count.

This is a bounded decoded-frame queue, not a claim that total movie memory is constant: compressed source mappings, extracted PCM, native background/foreground surfaces, renderer resources and decoder scratch remain separate. Unindexed RGB fallbacks can also use larger slots than normal indexed movies.

### Dirty rows and palette fades

The delta writer reports rows touched after foreground protection is applied. Common in-bounds tiles mark a row once per tile row instead of dividing a pixel position for every pixel. The native spill path marks the actual destination row. Stills mark all rows; duplicate frames mark none; palette-only deltas need no index-row upload.

Eager indexed clips store per-frame row metadata. Streaming publication keeps eight generations of row history. Each Vulkan upload slot records its own source identity, crop, frame and generation. It unions all changes missed by that slot, falling back to a full upload when history is unavailable, too old or discontinuous. This avoids the incorrect assumption that a slot only needs the latest delta. Unique surface identities also handle allocator address reuse.

Known indexed decoder surfaces bypass full-frame row comparisons. Unknown or mutable tool/foreground surfaces retain comparison-based tracking. D2D uses the metadata to maintain an authoritative CPU index snapshot, but still copies that entire snapshot after WRITE_DISCARD. Decoder row tracking does not change that API requirement.

Indexed palette fades hold an immutable index snapshot and scale 256 palette entries per tick. The RGB source-frame copy and per-pixel fade arithmetic disappear on that path. The same gain and rounding formulas are used. RGB-only content retains the earlier fade path. The ordinary presentation-level lookup table is now cached by level rather than rebuilt every call.

### Legacy navigation preparation

A lazily started worker prepares the next token in `animation_sequence` using captured room/name strings and context-free indexed decoding. There is at most one active job, one pending replacement and one prepared result. Replacement requests cancel stale decoding at chunk boundaries. A ready clip is consumed by `getOrLoadVDX`; a miss or failure uses foreground loading.

The worker does not read mutable VM or scene state. It shuts down on entering the raycaster and during normal or exceptional engine cleanup. This prepares a whole indexed clip, so current and prepared legacy clips can still consume memory proportional to clip length. Legacy navigation, transients and cached static animations have not all been converted to the streaming ring.

### Console, idle and cache memory

The console now retains 4,096 entries in 64-entry blocks allocated on demand. Startup messages remain available without allocating the entire ring on first use. Entry payload capacity is about 2.01 MiB at the limit, compared with about 8.03 MiB previously; initially only the blocks reached by logging are allocated.

The overlay defaults to at most 480 pixels high. It caches painted text rows and cursor state, clears/redraws/repairs alpha only for changed bands, and supplies a dirty rectangle through UpdateLayeredWindowIndirect. Cursor blinking normally affects only the input row. Resize/font-layout changes trigger a full repaint. GDI drawing is flushed before CPU alpha repair. The dirty rectangle may enclose unchanged space between separate dirty bands; no particular Windows compositor transfer cost is claimed.

The CPU raycast vignette uses radial symmetry to retain roughly a quarter of the original float table. It keeps floating factors rather than quantizing them. At 1920 by 1080 the factor payload is 2,075,760 bytes, about 1.98 MiB instead of 7.91 MiB. Allocation still happens only when the CPU renderer is used. Projection caches and the earlier function-pointer worker dispatch remain.

Steady non-animated 2D scenes can use an infinite message-aware wait from the outer engine loop. Animation, PCM completion and pending background-music work retain timed progress. Inner video, fade, sleep and other deadline loops keep finite waits. OS timer/input messages still wake the outer loop; this is not a measured zero-CPU claim.

The archive cache now owns at most six GJD mappings using LRU eviction. Active clips and prepared sources keep their shared mapping owners, so six is a cache-reference limit, not a hard limit on all live mappings or RSS. RL name caches remain resident.

Vulkan avoids allocating video input buffers at a raycast texture resize until the 2D path needs them. Dirty-row snapshots allocate at their actual input stride. D2D creates CPU staging textures only on its compatibility path, and allocates the CPU raycast framebuffer only when rendering on the CPU. Its staging textures use MAP_WRITE rather than the dynamic-resource-only discard mapping.

### Microscope storage

Simply removing braces from `std::array<Move, 833>` would still run Move's default member initializers. The iterator instead uses three-byte slots with no default initializers and converts only valid slots to public Move values. `beginMoveIteration` fills caller-provided iterator storage, avoiding copies of the unused tail. Count delimits all reads. Public Move defaults and the 833 bound remain intact.

### Build, packaging and presentation options

`include/binary_file.h` was present in the working tree. It was explicitly staged in Git as requested. Required new decoder/header files are included with the source changes; no commit or release was made.

`scripts/snapshot_engine.sh OUTPUT.txt` packages working-tree engine headers, source, shaders, build scripts, supporting scripts and reports, including uncommitted files. It excludes the vendored JSON/tsf trees and generated binaries. It was added but not run. The existing user-owned `files.txt` was not regenerated or overwritten.

The super build now requests `-flto=thin`; release links request `/opt:ref,icf` and disable incremental linking. Super builds omit debug data. Existing `-O3` remains. No build was invoked, so compiler/linker acceptance and output size are not established. No PGO profile, training session, explicit `/Ob3` change or JSON-library replacement was added.

`vulkanPresentMode` accepts `fifo`, `mailbox` or `immediate`. Swapchain creation queries supported modes and falls back to FIFO when the requested mode is unavailable. No Vulkan version-floor increase is required by this option. There is no new settings UI; configuration remains through the existing config mechanism.

## Full scope disposition

| Attachment item | Disposition |
| --- | --- |
| Sections 1 and 2, earlier completed work | Preserved. Earlier validation remains historical and does not validate this tree. |
| 3 eager RGB memory | Removed from indexed gameplay eager retention; tools/RGB-only fallbacks retain RGB. Whole-clip index retention remains in legacy navigation/transients and non-streaming mode. |
| 3 indexed GPU presentation | Implemented in both backends with compact indexed inputs, palettes and RGB fallback. Shader sources were not compiled. |
| 3 navigation prefetch | Implemented one-worker next-token preparation; misses still load on the main thread. Not a navigation frame ring. |
| 3 per-clip PCM sessions | Not replaced. Existing thread/session creation and wavStop join remain. |
| 3 render thread and general jobs | Not implemented. Presentation remains on the UI/VM thread; dedicated movie and navigation workers remain separate. |
| 3 palette fades | Implemented palette-space fades for indexed content; RGB-only fallback remains. |
| 3 decoder dirty rows | Implemented, including per-slot missed-generation history and safe full-upload fallback. |
| 3 optional SIMD and console work | Console repaint implemented here; subsequent tile/palette/swizzle/nonspatial-audio SIMD is recorded in the Vulkan/SIMD follow-up. |
| 3 allocator, palette and RSS work | Palette deduplication implemented. No pmr/mimalloc/global allocator replacement or RSS measurement. |
| 4.1 missing binary header/build script | Both existed locally. Header explicitly staged; build script retained and its super flags changed. New snapshot helper includes them. No commit. |
| 4.2 continuation gate | Not run under the instruction to skip tests and verification. No binary or release produced. |
| 4.3 stream wait and message pump | Implemented short waits with an optional consumer-thread pump and cancellation. |
| 4.4 iterator initialization | Implemented uninitialized internal slots plus caller-provided iteration storage; public Move defaults preserved. |
| 4.5 console memory and repaint | Implemented segmented 4,096-entry retention, default height cap, dirty-band drawing/alpha and dirty-rectangle update. No latency/traffic measurements. |
| 4.6 vignette retention | Implemented quarter-table symmetry without lossy quantization. CPU path allocation remains lazy. |
| 4.7 event-driven idle | Implemented for eligible outer-loop 2D idle. Timed internal work and OS timer messages still make progress. |
| 4.8 gain LUT | Implemented caching by presentation level. |
| 4.8 eager RGB zero-fill | Eliminated by not allocating retained RGB on indexed runtime paths. No no-init allocator; tool/fallback RGB allocations still initialize. |
| 4.8 leading duplicate count | Implemented consistent skipping/counting before the first reference frame. |
| 4.8 mapping LRU | Implemented six cache-owned GJD mappings; active shared borrowers can exceed that total. |
| Phase A recovery/commit | Recovery/staging and packaging support done. Commit, build, test scripts, Windows sessions and measurements not performed. |
| Phase B indexed presentation | Implemented indexed shader/host paths, row metadata and palette fades. D2D still fully uploads after discard; mutable non-decoder surfaces still compare rows. |
| Phase C decode-ahead everywhere | Partial: context-aware normal GRV movie streaming and source-only intro preparation done; legacy next-token indexed prefetch done. Foreground/matte commands and legacy navigation/transients are not all frame-ring consumers. |
| Phase C palette/retention cleanup | Runtime palettes deduplicated, eager RGB retention removed and one persistent plate kept. No general transition arena or complete elimination of per-frame eager index allocation. |
| Phase D persistent audio | Not implemented: no persistent PCM client/worker/mixer, lock-free clip queue or signal-and-fade stop. Earlier batch gain snapshots and format-specialized resampling remain. Fixed-point phase remains absent; subsequent nonspatial SIMD interpolation is recorded in the Vulkan/SIMD follow-up. |
| Phase E lightweight polish | Idle, console, vignette, iterator, message pumping, mapping LRU and ThinLTO/ICF source changes done. No PGO, allocator substitution or JSON parser replacement. |
| Phase F present modes | Implemented FIFO/mailbox/immediate choice here. Follow-up adds relaxed FIFO and optional GOOGLE timing telemetry; adaptive VRR/EXT timing remains absent. |
| Phase F timeline/transfer queues | Subsequently implemented optional timeline completion and dedicated raycast transfer with per-slot buffers/descriptors; see follow-up. Binary WSI semaphores and fence fallback remain. |
| Phase F unified surface | Indexed 2D and RGBA raycast output share the existing texture/blit/present architecture. No general new scene/surface graph or render mailbox. |
| Section 6 acceptance and measurement | Not performed: no PresentMon, WPR/ETW, GPUView, memory sampling, audio latency capture, corpus rerun or structured live session. |

## Configuration and remaining limits

New options use these defaults through the existing configuration object:

```json
{
  "indexedVideo": true,
  "streamingVideo": true,
  "navigationPrefetch": true,
  "consoleMaxHeight": 480,
  "vulkanPresentMode": "fifo"
}
```

`consoleMaxHeight` at zero or below uses the full client height. The console retention limit and six-entry archive LRU are fixed in code. Turning indexed presentation off uses RGB compatibility materialization; it does not restore RGB retention for every gameplay frame. Turning streaming off selects eager indexed GRV decoding. Mode/layout switches may wait for Vulkan device idle while replacing the shared upload allocation.

There is no new executable containing this work, no regenerated SPIR-V/HLSL embedding, and no evidence of current-tree correctness, FPS, frame pacing, RSS, GPU usage or audio latency. Earlier benchmark numbers must not be interpreted as results for this continuation. Calculated storage sizes above exclude PCM, mapped compressed sources, native GRV surfaces, swapchain images, driver allocations and scratch capacity.

The largest unfinished implementation is Phase D's persistent PCM engine. Other unfinished work is full streaming of legacy navigation/transients, removal of their whole-clip index retention, a general job/render-thread architecture, PGO/JSON code-size work and adaptive VRR pacing. The follow-up adds tile/palette/swizzle/nonspatial-audio SIMD and optional Vulkan timeline/transfer/GOOGLE telemetry source paths. These remain explicit work items rather than completed features.
