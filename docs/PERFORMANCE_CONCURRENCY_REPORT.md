# Engine performance and concurrency completion report

> Latest targeted work: [Vulkan and SIMD implementation report](VULKAN_SIMD_REPORT.md). Source changes only; no current-tree validation.

> Historical ledger: the latest source implementation and all current limitations are in [Featherweight engine continuation implementation report](FEATHERWEIGHT_CONTINUATION_REPORT.md). The tables below describe earlier passes and are superseded by that report. Earlier binaries and validation results do not cover the current source changes.

Date: November 28, 2026. Baseline: `10af0430c7d90e2c0ed27ba7a794d005c1918b76`, release `1.0.20261120.6`.

**Continuation status:** The micro-optimization changes added after the first pass have not been built, tested, benchmarked or verified, as requested. All results and binaries in the validation section are from the earlier pass and do not cover this continuation.

## Continuation micro optimization pass

- CPU raycasting now caches a column-major vignette table by dimensions/falloff, projection offsets and distance correction by width/FOV/supersampling, and ray directions by camera angle. These arrays are prepared on the main thread before workers read them. Wall intersections still use the current map and player position each frame.
- Raycast workers use one function pointer and a caller-owned context for synchronous dispatch. The per-worker std::function task vector and per-dispatch wrappers are removed; exception slots are reused, and the completion barrier still keeps the caller's functor alive through worker completion.
- Column rendering hoists wall coordinates, wall height/span, texture footprint and camera-angle sine/cosine out of the pixel loop. Supersample normalization and the hardware-thread count are also reused.
- CPU intro compositing caches projection rays lazily for visible columns, keyed by width/FOV/angle, and computes sprite source/destination row offsets once per row instead of once per pixel. Empty/offscreen/fully transparent sprites return early. Live wall casts are retained.
- Cursor LZSS back-references now use memcpy for disjoint references, memset for single-byte runs, and bounded block copies for overlap, retaining the cursor decoder's strict invalid-offset behavior and truncated-input handling.
- Console alpha repair now processes four pixels per SSE2 iteration, with a scalar tail. It still visits the whole DIB; partial-row repaint remains unimplemented.
- Delta decoding selects RGB/index output, foreground-matte and written-pixel tracking policies once per call through template specialization, removing span-empty checks from the pixel writer.
- PCM rendering selects specialized 8-bit/16-bit mono/stereo loops once per output batch. Supported layouts read already-bounded complete frames directly; mono channels reuse decoded samples. Other layouts retain the existing checked reader. Interpolation phase and arithmetic remain unchanged; fixed-point phase and SIMD interpolation are not implemented.
- No unsafe span-to-audio borrowing was introduced. Engine playback already uses shared owners; the editor's span overload still copies to establish asynchronous playback ownership.
- The megatexture alignment block remains unchanged: its prefix sum occurs only once after the first match, so the reported quadratic behavior was not present.

No tests, build commands, benchmarks, sanitizer runs or verification commands were run for this continuation. No new binary was produced. The source changes are uncommitted.

The four P0 findings now have code changes: transients load once, opcode tracing is opt-in, console refresh work is bounded at the live prompt, and D2D fully initializes a discarded compute-input buffer. Additional changes reduce redundant decode work, cache resource and input-loop lookups, stop idle scene presentation, retain one persistent GRV plate, and decode standalone movies ahead through an eight-slot indexed queue.

This is a substantial implementation pass, not completion of the entire proposed architecture. Eager GRV/navigation clips still retain RGB plus indices during playback. GPU palette lookup, general navigation prefetch, a persistent PCM mixer, and a separate render thread remain unimplemented. The item-by-item disposition below includes the optional suggestions and the findings that did not justify a change.

## Completed changes

- `game.cpp`: load transients only when the source name changes; reset frame counters and safely handle an empty clip. Replace completed GRV movies with a single persistent plate, preserving FIRSTFRAME_NEXT_VIDEO selection and its palette, then reset the presentation index to zero. Skip clean, non-raycast frames using a message-aware wait. Clear dirtiness before rendering so renderer retries survive. Count consecutive shared frame aliases without an unordered set. Use a 256-entry presentation-level gain table and reuse the intro visual-scale lookup.
- `d2d.cpp`: copy the entire RGB surface after WRITE_DISCARD, remove the redundant changed-row vector copy, and retry failed pixel/constant-buffer/staging uploads on subsequent ticks.
- `vulkan.cpp`: remove the transient-name force-full-upload condition. Preserve redraw requests across swapchain rebuilds. Mapped frame slots remain protected by their fences.
- `console.cpp`, `console.h`, `console_log.h`: disable opcode traces by default; check the GRV trace flag before filename/hex-string arguments are evaluated; add a lazy logging API and pre-format checks. Replace string/deque storage with 16,384 fixed entries, split long messages, render backward from the visible tail, reuse the DIB/DC until dimensions change, and batch producer refresh requests on a 33 ms UI timer. Worker log producers now touch an atomic refresh flag instead of UI HWND/visibility fields.
- `vdx_decode.cpp`: move pure indexing/eager decoding out of the UI/audio translation unit so production functions can be exercised natively. Decode indices without redundant RGB writes whenever the complete indexed surface will be materialized. Avoid copying previous RGB frames when indices supply the reference. Reserve frame vectors and initial audio capacity.
- `vdx_stream.cpp`, `vdx_stream.h`: replace synchronous standalone frame decoding with one worker and eight ordered frame slots containing indices and palettes. The worker uses immutable source chunks and its own decode state. The consumer waits on a condition variable, materializes the consumed frame, drains completed frames before reporting a later worker error, and cancels/joins before source bytes are released. Audio extraction still finishes before the playback start gate.
- `lzss.cpp`, `lzss.h`: introduce a caller-owned reusable scratch API returning the valid decoded prefix length. Preserve initialized high-water storage; grow geometrically; use memcpy for non-overlapping references, memset for runs, and chunked copies for overlap. Preserve zero-filled initial history, zero-distance fallback, malformed-stream diagnostics, and output limits.
- `bitmap.cpp`, `delta.cpp`, `delta.h`: use row-oriented scalar tile writes, select still RGB/index policies outside the pixel loop, add an in-bounds delta tile fast path, and allow indices-only delta output with validated geometry. Keep the native linear spill behavior in the checked fallback.
- `grv_runtime.cpp`, `grv_runtime.h`: capture RL names into an immutable, shared resource table at runtime load. Resolve numeric and named resources from memory. Cache resolved input instruction offsets and the top-bar target. Advance the invalidation generation at VM entry and every opcode, covering the native timer and all variable/script/persistent-hotspot mutations. Cached offsets remain valid when runtimes are copied; no cached view points into another runtime's persistent records. Decode hotspot bounds once per contains call and compute a persistent hotspot once per query.
- `assets.cpp`: build exact-case and case-insensitive root-file indices lazily; protect index access with a mutex; invalidate them on setAssetRoot. Preserve nested-path direct lookup and root-file fallback behavior.
- `cell_puzzle.cpp`, `cell_puzzle.h`: replace recursive move-vector allocation with inline storage. Capacity is 833, from at most 49 clone destinations plus 49 sources times 16 jump neighbors; the report's suggested capacity of 128 was not assumed safe. Preserve move iteration, pruning, tie selection, and RNG consumption.
- `audio.cpp`, `music.cpp`: snapshot PCM volume/spatial gains once per output batch, specialize common PCM layouts outside the frame loop, and snapshot legacy OPL and Redbook gain once per batch.
- `raycast.cpp`, `raycast.h`: cache CPU vignette/projection/ray values, compute FOV tangent once per preparation, hoist column wall invariants and remove per-worker task wrappers. Update accumulateColumn's declaration for the cached screen-factor input.
- `grv_palette_fade.h`: process RGB triples without a per-byte modulo in the main loop, preserving integer arithmetic and in-place behavior.
- `binary_file.h`, `game.cpp`, `vdx.cpp`, `grv.cpp`: replace the four cited iterator-based binary reads with sized single reads, including a GRV size limit before allocation.

Console commands added: `TRACE GRV|VDX|ALL [ON|OFF]` and `LOG ON|OFF`. Trace commands default to ON when the last argument is omitted. CONSOLE and INPUT messages remain enabled so commands remain usable when event logging is disabled.

## Scope disposition

“Implemented” describes the code change; Windows-only behavior still needs the runtime checks listed below. “Partial” names both the completed portion and the remaining portion.

| Supplied scope item | Status and exact disposition |
| --- | --- |
| 1 executive findings | Addressed individually below. No estimate from the supplied report is presented as a measured speedup. |
| 2 existing strengths | Preserved SIMD dispatch, persistent music workers/start gates, raycast pool, archive mappings, duplicate-frame sharing, existing upload batching, Vulkan acquire-index semaphore discipline, intro snapshots and ghost preparation. |
| 3.1 transient reload | Implemented the source-name guard, counter reset, empty-clip handling, and Vulkan transient force-upload removal. |
| 3.2 opcode trace | Implemented a default-off atomic GRV trace gate before argument evaluation, lazy API, and console opt-in command. Trace entries use the GRV_TRACE category. |
| 3.3 console complexity | Partial: visible-tail rendering, timed refresh coalescing, cached DIB/DC and fixed ring are implemented. Alpha repair now uses SSE2 but still scans the entire DIB; partial-row repaint is not implemented. Deep scrolling can scan retained history. |
| 3.4 D2D discard correctness | Implemented full-buffer memcpy after discard, removed row-vector duplication, and added upload retry invalidation. NO_OVERWRITE/range dispatch alternatives were not selected. |
| 4.1 A redundant RGB writes | Implemented indices-only decode followed by one materialization. The standalone path follows the same policy; it does not also use the alternative “write RGB then skip palette-free materialization” strategy. |
| 4.1 B indices-only retained movies | Partial: standalone queued frames are indices plus palette. Eager GRV, navigation and preloaded clips still retain both representations. |
| 4.1 C persistent-frame retention | Implemented: currentVDX retains only the selected plate and its palette/indices after GRV playback. |
| 4.1 D allocation and zero-fill | Partial: streaming slots and decompression scratch reuse storage after warm-up; eager previous-RGB copies are removed when indices suffice. Eager frame vectors still allocate and initialize per decoded frame. |
| 4.2 LZSS | Implemented scratch reuse and block copies. API accepts a reusable vector and returns a length rather than requiring a fixed output span. Exact geometry-based reservation was not added; variable output remains bounded by the existing safety limit. |
| 4.3 scalar tiles | Implemented still row traversal/policies and common delta tile geometry fast path. RGB output remains packed RGB24. |
| 4.3 SIMD and delta write policies | Partial: compile-time RGB/index/matte/written-pixel policies are implemented in the unverified continuation. SSSE3/AVX2 tile variants and RGBA palette stores remain unimplemented. |
| 4.4 audio concatenation | Partial: initial capacity is reserved from stored audio chunk sizes. Compressed sizes are a hint, not an upper bound; further growth can occur. Audio is still concatenated, not consumed as a span list. |
| 5.1 idle scenes | Implemented clean-scene render suppression and message-aware waiting. Forced paints and existing raycast activity rules are preserved. Retry invalidation was added so a static scene can recover from upload/acquire failures. |
| 5.2 fades | Partial: exact presentation-level LUT and RGB-triplet scaling. Fades still operate on RGB surfaces and retain their source copy; palette-only/GPU fades are deferred. |
| 5.3 indexed GPU input | Not implemented: R8 upload, palette LUT shaders, CPU materialization removal, decoder-produced dirty-row upload, and palette-only GPU fades. Both graphics backends still accept RGB24. |
| 5.4 compare before Vulkan fence | Not implemented. Writing a mapped slot before its fence completes would violate current ownership; a separate CPU snapshot/double-buffer design is required. |
| 5.4 skip unchanged Vulkan compute | Not implemented. A slot's previous RGB snapshot is not proof that the shared output texture still contains that slot's image. Idle suppression removes the common redundant work without making that assumption. |
| 5.4 refresh-rate lookup | Implemented cache invalidation on WM_MOVE/WM_DISPLAYCHANGE, including display-mode changes on the same monitor. |
| 5.4 CPU raycast channel swap | Not implemented. The CPU renderer and overlays still emit BGRA, and Vulkan still performs its RGBA conversion pass. |
| 6.1 RL resolution | Implemented immutable numeric/named lookup tables, including safe shared reads from preload workers. Filesystem changes require a runtime reload to refresh these snapshots. |
| 6.2 input-loop lookup | Implemented branch-path caching, top-bar memoization, persistent-hotspot hoisting and mutation invalidation. It caches instruction offsets rather than constructing a second rectangle representation. |
| 6.3 asset filename index | Partial: lazy index and explicit root-change invalidation. No directory watcher or automatic refresh when a differently cased new file appears after indexing. Existing hits avoid stat calls. |
| 6.4 microscope allocations | Implemented inline recursive move storage. Root best/ranked/tie vectors remain; search stays synchronous. No AI job-worker migration. |
| 7.1 levels and categories | Partial: atomic event enable/disable and GRV/VDX trace bits; pre-format and explicit hot-site argument gates. No general severity threshold or arbitrary per-category mask. Ordinary consoleLogf argument expressions still follow normal C++ eager evaluation. |
| 7.2 ring logging | Partial: fixed entries, bounded retention, direct bounded prefix formatting and long-message splitting. A mutex deliberately protects multiple writers/readers and slot reuse. Ordinary consoleLogf still creates its formatted message string; no lock-free sink or binary trace export. |
| 7.3 console target | Refresh batching and visible-window work implemented. The proposed less-than-1-ms/frame Windows target was not measured. |
| 8.1 persistent PCM engine | Not implemented. WASAPI setup and PCM thread/session lifetime remain per clip, and wavStop still joins. No request queue, mixer or signal-and-fade replacement. |
| 8.2 resampler | Partial: batch volume/spatial snapshots plus specialized common PCM layouts and removal of their per-sample bounds/format checks. Unusual layouts keep the checked fallback. Fixed-point phase and SIMD interpolation remain deferred. Continuation changes are unverified. |
| 8.3 legacy OPL | Implemented batch volume snapshot. Vendored tsf and its separate wavetable gain pass remain unchanged. |
| 8.4 Redbook | Implemented batch volume snapshot. Track/session lifetime remains unchanged. |
| 9.1 thread model | Adds one bounded standalone decode worker during movie playback. Existing persistent music/raycast workers remain. The PCM/Redbook models are unchanged. |
| 9.2 phase 1 decode ahead | Partial: implemented for standalone vdxPlay sources. GRV/context-sensitive transitions, preloaded animations and normal navigation still decode eagerly; no next-animation-token prefetch. |
| 9.2 determinism | VM remains single-threaded. The new worker reads immutable chunk spans and private decode state; eager context snapshots remain unchanged. Ordered output and resource-table reads are tested. |
| 9.2 phase 2 render thread | Not implemented. UI/VM/presentation still share the main thread. No profiling evidence here establishes that a separate render mailbox is worthwhile. |
| 9.2 phase 3 job pool | Not implemented: work stealing, across-clip scheduling, audio/video parallel extraction, row-band parallel still decode and independent LZSS chunk prefetch. |
| 9.3 safety notes | Immutable RL snapshots are shared safely; existing mapped-archive mutexes and startup SIMD initialization remain. No worker accesses mutable VM variables. No broad thread-safety rewrite outside the changed paths. |
| 10 scratch and rings | Partial: reusable LZSS scratch and bounded standalone indexed slots. No eager per-transition arena or general decoder job scratch pool. |
| 10 palette deduplication | Not implemented for eager framePalettes; palettes remain stored per frame. |
| 10 pmr and mimalloc | Not implemented; no allocator dependency or global allocation override was introduced. |
| 10 decodedVideoBytes | Implemented adjacent shared-pointer accounting and explicit palette type size. This relies on the parser's existing rule that duplicate chunks alias the immediately preceding buffer. |
| 10 total memory budget | No process-wide RSS measurement or allocator trace. Frame-retention changes are described quantitatively below; full compressed inputs and PCM buffers can still scale with clip length. |
| 11 FOV tangent | Implemented once per CPU cache preparation, reused by cached samples and column plane/wall calculations. |
| 11 vignette sqrt | Implemented in the unverified continuation: a column-major LUT, invalidated by dimensions or falloff changes. Adds one float per CPU-rendered pixel of retained cache storage, about 7.91 MiB at 1920 by 1080. |
| 11 raycast task allocation | Implemented in the unverified continuation: function pointer plus synchronous caller-owned context; reused exception slots; no per-worker task wrappers. |
| 11 megatexture prefix sum | No change warranted for the claimed O(n²) issue: the prefix summation occurs only after the first matching triple, and the loop immediately breaks. That block is already linear overall. |
| 11 iterator file reads | Implemented all four cited reads: standalone VDX, sphinx font, logo load and decodeGrv. |
| 11 intro config and column rays | Implemented: scale lookup reuse plus lazy projection-ray caching across frames, camera trig reuse and per-row sprite-offset preparation. Map intersections remain live. Continuation changes are unverified. |
| 11 MonitorFromWindow | Implemented the refresh-rate query cache. Movement handling still performs the monitor lookup it needs for window placement. |
| 11 contains geometry | Implemented a single opcode/policy decode per contains call. |
| 11 cursor LZSS | Implemented in the unverified continuation: block copies and run fill, preserving the distinct strict-offset/error contract. |
| 11 wavPlay span ownership | No change. The span overload still copies to establish playback ownership; existing shared-owner runtime call sites remain. |
| 11 D2D sorted rows | Implemented removal of the redundant vector allocation; row batching remains. |
| 11 sizeof palette | Implemented explicit sizeof(std::array<RGBColor, 256>) in decodedVideoBytes. |
| Referenced measurement section 12 | The attachment ends at section 11 and contains no section 12 procedure. Validation performed here is listed below; live frame-pacing/latency/RSS measurements remain outstanding. |

## Earlier pass validation and reproducibility

**These results predate the continuation changes and are not validation of the current source tree. The saved executable also predates those changes.** No new checks were run after the request to skip testing and verification.

All comparisons use the baseline commit identified above. Native tests call the production decoder, streaming queue, VM, resource resolver, asset lookup and fade code. They stub only the Win32 log sink.

| Check | Result |
| --- | --- |
| Full Windows cross-build | All 34 translation units compiled and linked with zero reported warnings/errors. The earlier-pass validation binary is `build/validation/v64tng.exe`; it does not contain the continuation changes. Release identity was preserved and the game installation was not replaced. |
| Full real VDX corpus | 3,620 resources and 90,595 eager frames have matching aggregate RGB, index, palette and audio hashes against baseline. Zero decode errors in either build. |
| Streaming corpus | All 3,620 resources also passed direct eager-versus-streaming RGB-byte, palette, frame-count and audio comparisons. |
| Context-sensitive VDX sample | First 80 resources, 7,293 base frames, with five additional flag combinations: foreground still, protection mask, skipped still, transparent overlay and skipped/transparent combination. Each uses background indices, foreground matte and merge-once palette state. Baseline/current hashes match; zero errors. This is a sample, not all context combinations of the full corpus. |
| AddressSanitizer and UndefinedBehaviorSanitizer | Passed 50,000 differential LZSS streams plus boundary cases; 128 still geometries; indices/RGB agreement; delta matte and malformed geometry; ordered streaming, full-queue cancellation and worker-error propagation; exact/in-place fade arithmetic; VM copy/variable/edge invalidation; inclusive/inverted hotspot bounds for both conventions; concurrent immutable resolution; lazy logging; filename indexing and bounded reads. |
| ThreadSanitizer | Passed 400 standalone queue drain, immediate cancellation and delayed cancellation stress runs with no reported races. This does not cover the Windows render/audio backends. |
| Microscope differential | 1,200 searches across both flavors and all recovered modes matched selected source/destination/kind and RNG consumption against the original implementation. Address/undefined sanitizers enabled. |
| Existing capture tooling tests | All 8 research/debug Python tests passed. These are offline tool tests, not a live game differential capture. |
| Formatting and helper scripts | git diff --check, Python compilation and shell syntax checks passed. |

Commands:

```sh
V64TNG_JOBS=4 scripts/check_windows_build.sh
ASAN_OPTIONS=detect_leaks=0 scripts/test_engine.sh
scripts/test_stream_threads.sh
ASAN_OPTIONS=detect_leaks=0 python3 scripts/compare_cell_puzzle.py \
  --baseline 10af0430c7d90e2c0ed27ba7a794d005c1918b76
python3 scripts/compare_cell_puzzle.py \
  --baseline 10af0430c7d90e2c0ed27ba7a794d005c1918b76 --benchmark
python3 scripts/compare_vdx_decoders.py \
  --baseline 10af0430c7d90e2c0ed27ba7a794d005c1918b76
python3 scripts/compare_vdx_decoders.py \
  --baseline 10af0430c7d90e2c0ed27ba7a794d005c1918b76 --skip-stream \
  --output /tmp/v64tng-vdx-timing
VDX_CONTEXT_CASES=1 python3 scripts/compare_vdx_decoders.py \
  --baseline 10af0430c7d90e2c0ed27ba7a794d005c1918b76 --limit 80 \
  --output /tmp/v64tng-vdx-context
python3 -m unittest discover -s research/debug -p 'test_*.py'
```

LeakSanitizer could not run under this environment's tracing restrictions. The first sanitizer invocation failed at leak-check shutdown; the subsequent runs disabled leak detection only. Address, undefined-behavior and thread sanitizer checks passed as listed. No leak-free claim is made.

Saved evidence is available under [build/validation/results](../build/validation/results/summary.json), including corpus hashes/statistics, sanitizer logs and the complete Windows build log. Reproduction scripts are included as new source files; the generated binary and evidence directory are build artifacts.

The normal build initially tried a read-only home cache and then attempted dependency downloads because its writable-root default ignored the installed read-only libraries. The validation wrapper selects the existing `/opt/windows-libs` installation, uses a writable dependency cache, suppresses only the release-version increment, and redirects installation under `build/validation`. An initial temporary output path also exposed the build script's sudo fallback for a nonexistent destination; creating the output directory resolved it. The final build completes without that fallback. The production build script remains unchanged.

## Retention and performance limits

For a W by H frame, persistent GRV retention now holds one RGB vector, one index vector and one 768-byte palette, instead of retaining every movie frame. At 640 by 320 this is 819,968 bytes of frame payload before container/control-block overhead, rather than approximately that amount times the unique-frame count. Existing background/foreground engine surfaces remain separate.

The standalone queue has eight ready slots plus worker and consumer index buffers, and one materialized RGB presentation surface. At 640 by 320, the warmed frame payload is approximately 2.54 MiB plus palettes and container overhead. This excludes compressed source, concatenated audio and LZSS scratch. Those allocations remain; the change bounds decoded frame retention, not total movie memory.

Reusable LZSS scratch retains its largest initialized allocation for the decoder/thread lifetime. It eliminates repeated valid-chunk allocation after warm-up, but is not a process-wide memory cap. The console ring contains 16,384 entries of 514 bytes each, about 8.03 MiB, with no per-entry string allocation. Ordinary formatted event messages and visible-line conversion still allocate.

The full baseline-plus-streaming corpus run took 111.288 seconds for baseline eager decoding and 122.415 seconds for the current build doing both eager and asynchronous decoding plus direct comparisons. Those workloads differ, so those durations are not a speedup comparison.

An equal-work full-corpus run with streaming validation disabled took 95.7989 seconds before and 94.6829 seconds after, with all hashes matching. That approximately 1.2% end-to-end difference includes hashing and filesystem work and is within the uncertainty of a single shared-host run. It does not demonstrate the supplied report's estimated decoder speedups. A second full-corpus pass separately measured eager indexing/decode time: 31.2296 seconds before versus 31.1133 seconds after. Its total harness times were 92.2895 and 92.6993 seconds. All hashes matched again. These results show no meaningful eager decoder throughput gain on this corpus; they do not substantiate the original 2–10x estimates. The removal of repeated transient loads, opcode log formatting and idle presents requires a live engine benchmark to quantify.

An optimized native microscope run completed the same 1,200 searches in 4.34906 seconds for current code and 4.66659 seconds for baseline, with identical moves and RNG consumption. This is a single-run observation of about 6.8% less search time, not a Windows latency measurement.

No Windows gameplay session was run. Live renderer correctness, static-room power/CPU usage, transient decode count, D2D discard behavior on real drivers, window move/resize/device-loss recovery, console latency at large scrollback, audio quality/start latency, A/V synchronization, and skip/quit behavior require a Windows run. Existing frame/chunk-boundary capture tooling was not driven against a live engine. No FPS, battery, GPU-time, audio-latency or process-RSS improvement is claimed.

## Remaining priorities

1. Run the Windows differential captures for intro, room navigation, transients, FIRSTFRAME_NEXT_VIDEO, flag-5/flag-7 effects, palette merging, fades, console scrolling and renderer resize/recovery. Capture frame times and CPU/GPU idle usage with both renderers.
2. Extend context-safe decode-ahead to GRV/navigation using immutable background, palette, matte and merge state. Then eliminate eager RGB retention and add next-token prefetch.
3. Introduce indexed GPU inputs and palette lookup in both renderers, then connect dirty rows and palette-space fades.
4. Replace per-clip PCM sessions with a persistent engine, keeping the existing start gate, ducking and stop/quit contracts, and validate on an audio device.
5. Remaining micro-optimization implementations include tile SIMD, partial-row console repaint, fixed-point/SIMD audio interpolation and GPU-native channel output. The continuation's policy/cache/SSE2 changes have not been measured or verified.

All source changes are left uncommitted for review. The pre-existing untracked `files.txt` was not modified. Disassemblies, research traces, vendored nlohmann/tsf headers, game assets and the release version were not edited. No production installation, PR, merge or publication was performed.
