# Win32 `v32tng.exe` 1.02b1 permanent disassembly

This is the canonical lossless NASM source project for the Windows 95
Trilobyte Media Player 1.02b1. It represents every byte of the original PE in
source and rebuilds the executable byte-for-byte.

| Artifact | Size | SHA-256 |
|---|---:|---|
| Original/rebuilt `v32tng.exe` | 144,896 bytes | `3c8c3fd3edc27717ae2a08b1f98c7a58f72bd91860a080a29e40d1da8854c36c` |

Run:

```sh
./build.sh
```

The build assembles [`src/main.asm`](src/main.asm), rejects executable-byte
`incbin` directives, and verifies the canonical PE SHA-256. It does not need
the original executable, Python, Ghidra, or any reverse-engineering tool.

## What “complete” means today

The project has complete mechanical source coverage:

- all 144,896 raw PE file bytes are explicit NASM source;
- all PE headers, section padding, imports, resources, relocations, debug
  directories, FPO data, and the NB10 CodeView tail are explicit data;
- 336 provisional Ghidra function entries are represented individually;
- all 25,181 instructions in analyzer-owned function ranges are decoded;
- all remaining bytes are explicit `db` data;
- there are zero `incbin` directives.

This is not yet complete semantic recovery. Ghidra's function ownership is
provisional and does not reveal the original Visual C++ object-module layout.
Some explicit data may later prove to be code, jump tables, inline constants,
or alignment. **All 336 tracked entries have descriptive roles (100% entry-role coverage).**
The labels describe observed operations. Their scope can be narrower than an
entire library routine, especially where multiple entries share code.

Exact coverage and the complete function address map are maintained later in
this README. This file is the public, monolithic research record for the
Win32 reconstruction.

## Addresses, opcodes, and function identity

An entry such as `00408A80` is a PE virtual address identifying where a native
x86 function begins. It is not an x86 opcode and is unrelated to GRV
bytecodes. A former filename such as
`00408a80_decompress_vdx_lzss.asm` combined that address with the verified
semantic working name.

The assembler does not derive placement from filenames. Exact placement comes
from the raw-file emission order embedded in `src/main.asm`, emission macros,
labels, instruction-size guards, and padding. Verified function files can
therefore use semantic filenames without changing the PE. Original addresses
remain in source preambles and in the function address map below.

The preferred image base is `00400000h`. With no rebasing, a debugger address
such as `00408DF6h` maps directly to `open_loose_vdx`. If the module is
rebased:

```text
repository_VA = runtime_address - runtime_module_base + 00400000h
```

## Loose-VDX command line

The original Win32 player does support direct loose-file playback. An empty
`WinMain` command line starts the game. The one reserved token is exact,
case-sensitive `SETUPEXEC`, which sets the setup-coordination flag, clears the
argument, and continues into normal game startup. Every other non-empty
command line is passed as one exact filename to the loose-VDX opener:

```text
v32tng.exe TEST.VDX
```

There is no general flag parser or second hidden switch on this path, and
unlike DOS `V.EXE` it does not append `.vdx`. The file must begin with
little-endian magic `9267h`. At stream EOF the decoder finalizes the media
stream, but the ordinary Windows message loop remains alive until the window
is closed.

`Zaphod Beeblebrox` is unrelated to this native command-line dispatch. It is
the case-sensitive 17-key `KEYACTION` state machine in `SCRIPT.GRV`'s main
menu loop; the final `x` writes 240 to `v[107h]`, plays `groovie.vdx` at rate
15, and installs four hidden rectangles leading to the whole-house map.

## Known PE provenance

| Property | Value |
|---|---|
| PE type | 32-bit Intel GUI executable |
| Linker | Microsoft linker 5.00 |
| Timestamp | 19 March 1997, 22:17:13 |
| Image base | `00400000h` |
| Entry RVA/VA | `0000DBF0h` / `0040DBF0h` |
| Sections | `.text`, `.rdata`, `.data`, `.idata`, `.rsrc`, `.reloc` |
| CodeView | NB10 |
| Embedded PDB path | `C:\Program Files\DevStudio\MyProjects\v32tng\v32tng.pdb` |

The original PDB is not present. The embedded path is valuable provenance but
does not restore original private symbols.

## Verified Visual C++ resources

The `.rsrc` directory has now been parsed and labeled semantically in the
lossless source. It contains one version record, one 32x32 4-bpp icon image,
one group-icon selector, and two English (language 1033) string-table blocks.
The group record proves that application icon ID 101 selects `RT_ICON/1`;
this is not a signature-based identification.

The reconstructed historical icon and a reproducible PE-resource extractor
are in [`resources/`](resources/README.md). The extracted ICO has SHA-256
`28364f76490e22fc1fca5c3c88b79c7870cd11d172cbf1ced06516be864b28cd`
and is unrelated to the repository-root v64tng icon.

## Source organization

| Path | Purpose |
|---|---|
| `src/main.asm` | Canonical flat-PE assembly root and exact raw-file emission order |
| `src/functions/grv/*.asm` | Verified GRV interpreter, readers, and runtime helpers |
| `src/functions/vdx/*.asm` | Verified VDX stream, frame, and LZSS routines |
| `src/functions/audio/*.asm` | Verified music/audio routines |
| `src/functions/input/*.asm` | Verified input routines |
| `src/functions/resource_io/*.asm` | Verified archive and resource-selection routines |
| `src/functions/runtime/*.asm` | Verified application startup, dispatch, state, support, and shutdown routines |
| `src/functions/puzzle/*.asm` | Verified microscope board, move generation, scoring, and recursive search routines |
| `src/functions/cursor/*.asm` | Verified animated cursor rendering and background/palette helpers |
| `src/functions/platform/*.asm` | Verified display callbacks, Windows input/platform queries, and import thunks |
| `src/data/data_*.asm`, `src/data/unresolved_*.asm` | Explicit ranges whose individual semantics remain unresolved; existing named string includes retain their ownership |
| Named `src/data/*.asm` files | Address-free semantic names for extracted GRV globals, PE imports/resources/relocations, padding, and other verified ranges |
| `resources/` | Verified PE resource inventory and reconstructed historical icon |
| `tools/extract_icon.py` | Hash-checked PE resource parser and ICO reconstructor |
| `tools/Enable-V32TngLegacyMedia.ps1` | Reproduce GETCD and separately report an open CD-device proxy versus actual Red Book track 2 |

The semantic directories express verified subsystem ownership. They are not
claims about the original Visual C++ object modules.

Verified data ranges are not left as comments inside generic chunks. Each is
emitted from a dedicated semantic file; `data_*.asm` remains only for ranges
that have not yet earned a precise identity. The long-term completion
criterion is to reduce those generic files to zero through evidence-backed
splitting and naming.

NASM emits mnemonic source only when it reproduces the historical encoding
exactly. If NASM's preferred encoding differs, the generated source retains
the exact opcode bytes with the decoded virtual address and mnemonic in its
comment. Those lines are decoded instructions, not opaque regions.

This is the permanent source tree, not a reverse-engineering workspace. It
contains no generator, analyzer export, disassembler automation, or private
reference executable. Historical addresses, analyzer symbols, ownership
ranges, confidence, and source paths remain preserved in the function map
below. `build.sh` is the sole required entry point.

The September 26 pass identifies `00408D24` as
`initialize_selected_vdx_stream`, through its resource/logo/credit callers,
cache or mmio header read, magic validation, stream configuration and decoder
callback installation. The independent loose-file path corroborates that
sequence. See [the evidence record](../../docs/SEMANTIC_CAPTURE_ADVANCE.md).

The continued pass adds nine roles in cursor decompression, VDX lifetime,
GDI indexed-display/palette handling and runtime cleanup. It corrects the
already named `0040C180` to `allocate_saved_background_buffer`: its 200 KiB
allocation and snapshot/delta consumers establish background ownership, not
archive-table ownership. Native helper tests check imported GDI calls and
pixel/palette effects with modeled operating-system services. See
[the continued report](../../docs/GROOVIEV1_DEEP_DIVE.md).

## Verified semantic footholds

Verified roles include:

- the central GRV VM and its byte, word, and dword operand readers;
- keyboard-buffer dequeue and the complete local Miles MIDI lifecycle around
  sequence creation, replacement, volume ramps, device opening/reacquisition,
  Redbook stop, timer pacing, active-playback teardown, and Miles shutdown;
- exact-name loose VDX opening and the little-endian `9267h` magic check;
- empty command line versus loose-VDX game dispatch;
- `SETUPEXEC` handling and the WinMain message loop;
- named-semaphore single-instance enforcement;
- archive, resource, subsystem, and game-state initialization;
- `script.grv` loading;
- VDX stream configuration and playback;
- parameterized VDX LZSS decompression;
- `20h` still-frame and `25h` palette/tile-delta decoding;
- the GETCD archive-path search and PLAYCD/Miles Red Book audio chain;
- Red Book-dependent VDX pacing and embedded-audio buffer servicing;
- global player shutdown;
- the PE entry point and recognized `strcmp` runtime.

The cross-version `SCRIPT.GRV` startup/save/audio correlation is recorded in
[`../../docs/MAIN_MENU_BOOT_TRACE.md`](../../docs/MAIN_MENU_BOOT_TRACE.md).
The verified theatre-mask replay, Win32 save transaction, foyer/hall easter
eggs, and Escape-to-`WM_CLOSE` path are recorded in
[`../../docs/FOYER_SAVE_EASTER_EGGS_TRACE.md`](../../docs/FOYER_SAVE_EASTER_EGGS_TRACE.md).

## Verified legacy-media behavior

Traces `20260809-170739` and `20260809-180432` plus the exact native call
chain distinguish two independent mechanisms that were previously both
described as a “CD check”:

1. GRV `GETCD` (`SCRIPT.GRV` PC `0367h`) calls
   `detect_t7g_archive_set` at `00402172`. It tries `C:\T7G\B.GJD` through
   `Z:\T7G\B.GJD`; if none opens, it repeats the search for `AT.GJD`. It
   returns `1`, `2`, or `FFh`. There is no volume-label, disc-signature, hash,
   registry, or persistent one-time authorization check in this path. The
   capture returned `1`, proving that this predicate already passed.
2. Start New reaches GRV `PLAYCD 02` at PC `0401h`. Its first execution opens
   and synchronously plays the optional loose `vielogo.vdx`, rewinds the GRV
   PC by two bytes, and returns. Its second execution ends active MIDI and
   calls the Miles Sound System Red Book API for selection/track 2.

The successful data-only-ISO trace resolves the second mechanism. Startup's
`_AIL_redbook_open(0)` returned nonzero handle `0086C4A0h`, while
`_AIL_redbook_track_info(handle, 2)` returned bounds `0..0` and
`_AIL_redbook_play(handle, 0, 0)` returned immediately. The VM nevertheless
continued through the complete intro. Therefore an audio track is **not** the
entry requirement. With the mounted image, an open CD-device handle was
sufficient to keep the unguarded Miles call path valid. The earlier no-medium
run ended in this path, but predates the import-level open probe, so its exact
Miles return value—and thus the failed half of that differential—is not
recorded.

The absent track also explains the fast early video without speculation.
`configure_vdx_stream` snapshots `_AIL_redbook_track`; the pacing code uses a
100 ms deadline step when that snapshot is nonzero and 40 ms when it is zero.
`title.vdx`, `o1pa.vdx`, and `o1tu.vdx` have no embedded `80h` audio chunks,
so the zero-track run paces them at 40% of their Red Book-timed duration. The
later `o3pa.vdx` is the first narrative clip with embedded VDX audio (237
captured `80h` chunks), after which Miles sample-buffer availability supplies
the observed normal pacing. The full event/resource correlation is in
[`../../research/20260809-180432/ANALYSIS.md`](../../research/20260809-180432/ANALYSIS.md).

To reproduce the archive predicate and inspect the separate CD-device/audio
states on Windows:

```powershell
. .\tools\Enable-V32TngLegacyMedia.ps1
Enable-V32TngLegacyMedia -GameRoot C:\T7G
```

The function uses `SUBST` only when no existing `C:`–`Z:` path already
satisfies GETCD. If it creates one, the returned object includes the exact
`subst X: /d` undo command. It never replaces an occupied drive letter.
`Ready` means the archive predicate and the open-CD-device proxy both pass;
`RedBookAudioReady` separately reports whether track 2 is actual audio.

Library trace `20260825-223925` resolves the historical `COPY_RECT_TO_BG`
mnemonic semantically. At `LI.GRV:0645` through `0820`, every accepted
telescope letter first snapshots the displayed band into the saved background with opcode `22h`,
plays the selected-letter overlays, and then opcode `37h` copies only that
letter's saved-background rectangle into the displayed foreground. The
`0040A7AA` helper confirms source `[004212D0]`, destination `[0042133C]`, a
right-exclusive width, and an inclusive bottom row. The twentieth accepted
letter alone reaches `LI.GRV:082C` and changes `v[0F5h]` to `49`.

## Future Mods

These are documented patch directions only; the canonical disassembly still
rebuilds the untouched 1.02b1 executable.

1. **Remove legacy CD dependence.** In a separate patched build, bypass the
   GETCD archive-media failure branch, remove the requirement for a nonzero
   Miles Red Book device handle, and guard or skip `track_info`, `play`,
   `track`, and `stop` when no legacy backend is open. Installed GOG and Steam
   assets should be authoritative without a retail disc or mounted image. Give
   no-track videos an explicit pacing source instead of inheriting the current
   40 ms fallback. Keep the canonical lossless target unchanged.
2. **Use installed Ogg Vorbis music.** Add an alternate backend that maps the
   GRV `PLAYCD` selections currently handled by `play_redbook_selection` to
   the Ogg Vorbis music files supplied by GOG and Steam. Preserve the original
   selection timing/stop semantics and expose an explicit pacing state for
   Red Book-timed VDX files, with Red Book playback retained as an optional
   compatibility backend. v64tng now implements the reference mapping:
   selection 2 opens `track1.ogg`, selection 3 opens `track2.ogg`, and an
   active Ogg stream supplies the same 100 ms VDX pacing state.
3. **Investigate and fix the reported kitchen soup-can crash.** The beta is externally
   reported to terminate during the `SHY GYPSY SLYLY SPRYLY TWYST ON MY
   CRYPT` can puzzle after selecting one particular can; the displayed or
   generated VDX filename reportedly becomes jumbled before the error. Do not
   patch or assign a native cause from that report alone. The next dedicated
   kitchen trace and exact popup text must correlate the reached child-script
   PC, `VIDEO_NAME` interpolation bytes, resolved filename, resource lookup,
   and failing native boundary. Apply the eventual fix only in a separate
   patched build and keep this canonical 1.02b1 reconstruction byte-identical.
   Trace `20260809-223655` completed the normal-entry puzzle without a crash:
   all 253 generated-name hits resolved validly and no popup occurred. That is
   positive evidence against a universally bad can/filename, but it does not
   close the historical report; a failing trace is still required before a
   native cause or patch can be claimed.

## Naming and evidence policy

Recovered labels are semantic working names, not claims about exact original
PDB identifiers. Record whether a proposed name comes from:

- **static** control flow, constants, imports, globals, and data references;
- **cross-version** correspondence with DOS, demo, or other Win32 code;
- **runtime** inputs, outputs, calls, side effects, and reached game state;
- **external** documentation or an original artifact.

Keep uncertain interpretations as notes or `candidate_...` names. Promote a
role when it is specific and repeatable, ideally supported by two independent
evidence types. Every source or ownership change must retain a green
`./build.sh` result.

Systematic evidence can recover accurate behavioral names for reachable
functions. Exact original private symbol spelling, comments, filenames, and
object-module boundaries require the missing PDB, map, source, or an equivalent
original artifact.

## Runtime evidence workflow

ProcMon, API traces, and debugger captures can test the inferred
contracts while the exact PE rebuild remains the regression oracle.

For every observation, preserve:

1. executable SHA-256 and complete command line;
2. Windows version or compatibility environment and relevant media
   configuration;
3. game state, script/room, user input, and visible or audible result;
4. instruction address, caller/return address, registers, stack, and flags;
5. relevant pointed-to buffers and modified globals;
6. file, registry, multimedia, DirectDraw, window, and message activity;
7. whether the behavior reproduced on another run.

Search the function address map below for the normalized repository address,
or search source comments for its eight-digit hexadecimal form.

## Lossless source coverage

This inventory describes **mechanical source coverage**, not complete semantic
understanding.

| Measure | Count |
|---|---:|
| PE file bytes represented in source | 144,896 / 144,896 |
| `incbin` directives | 0 |
| Provisional Ghidra function entries | 336 |
| Function-body bytes | 81,159 |
| Function-body instructions decoded | 25,181 |
| Instructions requiring exact `db` encoding fallback | 1,992 |
| Bytes in encoding fallbacks | 4,159 |
| Verified semantic function roles | 336 |
| Entries without descriptive roles | 0 |
| Non-function PE file bytes | 63,737 |

All headers, section padding, code gaps, `.rdata`, `.data`, imports, resources,
relocations, and the raw debug tail are explicit NASM data. Every decoded
instruction retains its PE virtual address and original opcode bytes.

A `db` line inside a function means the instruction is decoded but NASM's
preferred spelling emits different bytes. Its mnemonic remains in the comment.
Analyzer ownership is provisional: explicit data may later prove to be code,
jump tables, inline constants, or alignment.

## Function address map

This is the permanent research and reversibility map. Entry values are PE
virtual addresses, not CPU or GRV opcodes. Verified filenames are semantic and
address-free.
Owned ranges are inclusive PE virtual-address ranges.

| PE virtual entry | Status | Working name | Analyzer symbol | Owned ranges | Source |
|---:|---|---|---|---|---|
| `00401000` | verified-role | `load_rl_indexes_and_initialize_resource_flags` | `FUN_00401000` | `00401000–00401160` | [`src/functions/resource_io/load_rl_indexes_and_initialize_resource_flags.asm`](src/functions/resource_io/load_rl_indexes_and_initialize_resource_flags.asm) |
| `00401161` | verified-role | `free_rl_index_buffers` | `FUN_00401161` | `00401161–004011A2` | [`src/functions/resource_io/free_rl_index_buffers.asm`](src/functions/resource_io/free_rl_index_buffers.asm) |
| `004011A3` | verified-role | `load_grv_script_file` | `FUN_004011a3` | `004011A3–00401201` | [`src/functions/grv/load_grv_script_file.asm`](src/functions/grv/load_grv_script_file.asm) |
| `00401202` | verified-role | `initialize_grv_runtime_and_load_script` | `FUN_00401202` | `00401202–0040136D` | [`src/functions/grv/initialize_grv_runtime_and_load_script.asm`](src/functions/grv/initialize_grv_runtime_and_load_script.asm) |
| `0040136E` | verified-role | `release_grv_buffers_and_archive_handles` | `FUN_0040136e` | `0040136E–00401448` | [`src/functions/grv/release_grv_buffers_and_archive_handles.asm`](src/functions/grv/release_grv_buffers_and_archive_handles.asm) |
| `00401449` | verified-role | `grv_read_u8` | `FUN_00401449` | `00401449–00401472` | [`src/functions/grv/grv_read_u8.asm`](src/functions/grv/grv_read_u8.asm) |
| `00401473` | verified-role | `grv_read_u16_le` | `FUN_00401473` | `00401473–004014CA` | [`src/functions/grv/grv_read_u16_le.asm`](src/functions/grv/grv_read_u16_le.asm) |
| `004014CB` | verified-role | `grv_read_u32_le` | `FUN_004014cb` | `004014CB–00401571` | [`src/functions/grv/grv_read_u32_le.asm`](src/functions/grv/grv_read_u32_le.asm) |
| `00401572` | verified-role | `grv_random_below_limit` | `FUN_00401572` | `00401572–004015BE` | [`src/functions/grv/grv_random_below_limit.asm`](src/functions/grv/grv_random_below_limit.asm) |
| `004015BF` | verified-role | `sleep_until_multimedia_deadline` | `FUN_004015bf` | `004015BF–004015E5` | [`src/functions/runtime/sleep_until_multimedia_deadline.asm`](src/functions/runtime/sleep_until_multimedia_deadline.asm) |
| `004015E6` | verified-role | `grv_decode_sequence_element` | `FUN_004015e6` | `004015E6–0040179A` | [`src/functions/grv/grv_decode_sequence_element.asm`](src/functions/grv/grv_decode_sequence_element.asm) |
| `0040179B` | verified-role | `grv_read_variable_value` | `FUN_0040179b` | `0040179B–004017ED` | [`src/functions/grv/grv_read_variable_value.asm`](src/functions/grv/grv_read_variable_value.asm) |
| `004017EE` | verified-role | `grv_read_variable_operand` | `FUN_004017ee` | `004017EE–00401832` | [`src/functions/grv/grv_read_variable_operand.asm`](src/functions/grv/grv_read_variable_operand.asm) |
| `00401833` | verified-role | `resolve_interpolated_grv_video_resource` | `FUN_00401833` | `00401833–00401BB2` | [`src/functions/grv/resolve_interpolated_grv_video_resource.asm`](src/functions/grv/resolve_interpolated_grv_video_resource.asm) |
| `00401BB3` | verified-role | `open_first_drive_letter_path` | `FUN_00401bb3` | `00401BB3–00401BFC` | [`src/functions/resource_io/open_first_drive_letter_path.asm`](src/functions/resource_io/open_first_drive_letter_path.asm) |
| `00401BFD` | verified-role | `play_drive_scanned_loose_vdx` | `FUN_00401bfd` | `00401BFD–00401C54` | [`src/functions/vdx/play_drive_scanned_loose_vdx.asm`](src/functions/vdx/play_drive_scanned_loose_vdx.asm) |
| `00401C55` | verified-role | `play_optional_vielogo_video` | `FUN_00401c55` | `00401C55–00401C98` | [`src/functions/vdx/play_optional_vielogo_video.asm`](src/functions/vdx/play_optional_vielogo_video.asm) |
| `00401C99` | verified-role | `play_optional_trilogo_video` | `FUN_00401c99` | `00401C99–00401CDC` | [`src/functions/vdx/play_optional_trilogo_video.asm`](src/functions/vdx/play_optional_trilogo_video.asm) |
| `00401CDD` | verified-role | `play_optional_numbered_credit_video` | `FUN_00401cdd` | `00401CDD–00401D39` | [`src/functions/vdx/play_optional_numbered_credit_video.asm`](src/functions/vdx/play_optional_numbered_credit_video.asm) |
| `00401D3A` | verified-role | `select_grv_video_resource` | `FUN_00401d3a` | `00401D3A–00401F5E` | [`src/functions/resource_io/select_grv_video_resource.asm`](src/functions/resource_io/select_grv_video_resource.asm) |
| `00401F5F` | verified-role | `select_grv_song_resource` | `FUN_00401f5f` | `00401F5F–00402066` | [`src/functions/resource_io/select_grv_song_resource.asm`](src/functions/resource_io/select_grv_song_resource.asm) |
| `00402067` | verified-role | `grv_save_game_00402067` | `FUN_00402067` | `00402067–004020E6` | [`src/functions/savegame/grv_save_game_00402067.asm`](src/functions/savegame/grv_save_game_00402067.asm) |
| `004020E7` | verified-role | `grv_load_game_004020e7` | `FUN_004020e7` | `004020E7–00402171` | [`src/functions/savegame/grv_load_game_004020e7.asm`](src/functions/savegame/grv_load_game_004020e7.asm) |
| `00402172` | verified-role | `detect_t7g_archive_set` | `FUN_00402172` | `00402172–004021D0` | [`src/functions/resource_io/detect_t7g_archive_set.asm`](src/functions/resource_io/detect_t7g_archive_set.asm) |
| `004021D1` | verified-role | `run_grv_vm` | `FUN_004021d1` | `004021D1–004041DF` | [`src/functions/grv/run_grv_vm.asm`](src/functions/grv/run_grv_vm.asm) |
| `00404350` | verified-role | `init_game_subsystems` | `FUN_00404350` | `00404350–0040441C` | [`src/functions/runtime/init_game_subsystems.asm`](src/functions/runtime/init_game_subsystems.asm) |
| `0040441D` | verified-role | `free_cursor_runtime_buffers` | `FUN_0040441d` | `0040441D–00404468` | [`src/functions/cursor/free_cursor_runtime_buffers.asm`](src/functions/cursor/free_cursor_runtime_buffers.asm) |
| `00404469` | verified-role | `draw_animated_software_cursor` | `FUN_00404469` | `00404469–00404982` | [`src/functions/cursor/draw_animated_software_cursor.asm`](src/functions/cursor/draw_animated_software_cursor.asm) |
| `00404983` | verified-role | `prepare_cursor_palette_translation` | `FUN_00404983` | `00404983–00404CA1` | [`src/functions/cursor/prepare_cursor_palette_translation.asm`](src/functions/cursor/prepare_cursor_palette_translation.asm) |
| `00404CA2` | verified-role | `erase_cursor_and_restore_palette` | `FUN_00404ca2` | `00404CA2–00404E77` | [`src/functions/cursor/erase_cursor_and_restore_palette.asm`](src/functions/cursor/erase_cursor_and_restore_palette.asm) |
| `00404E80` | verified-role | `cell_copy_board_to_scratch` | `FUN_00404e80` | `00404E80–00404EBA` | [`src/functions/puzzle/cell_copy_board_to_scratch.asm`](src/functions/puzzle/cell_copy_board_to_scratch.asm) |
| `00404EBB` | verified-role | `cell_copy_scratch_to_board` | `FUN_00404ebb` | `00404EBB–00404EF5` | [`src/functions/puzzle/cell_copy_scratch_to_board.asm`](src/functions/puzzle/cell_copy_scratch_to_board.asm) |
| `00404EF6` | verified-role | `cell_request_search_abort` | `FUN_00404ef6` | `00404EF6–00404F01` | [`src/functions/puzzle/cell_request_search_abort.asm`](src/functions/puzzle/cell_request_search_abort.asm) |
| `00404F02` | verified-role | `cell_convert_adjacent_pieces` | `FUN_00404f02` | `00404F02–00404F8F` | [`src/functions/puzzle/cell_convert_adjacent_pieces.asm`](src/functions/puzzle/cell_convert_adjacent_pieces.asm) |
| `00404F90` | verified-role | `cell_count_board_pieces` | `FUN_00404f90` | `00404F90–00405044` | [`src/functions/puzzle/cell_count_board_pieces.asm`](src/functions/puzzle/cell_count_board_pieces.asm) |
| `00405045` | verified-role | `cell_begin_forward_move_iteration` | `FUN_00405045` | `00405045–00405094` | [`src/functions/puzzle/cell_begin_forward_move_iteration.asm`](src/functions/puzzle/cell_begin_forward_move_iteration.asm) |
| `00405095` | verified-role | `cell_begin_reverse_move_iteration` | `FUN_00405095` | `00405095–004050AE` | [`src/functions/puzzle/cell_begin_reverse_move_iteration.asm`](src/functions/puzzle/cell_begin_reverse_move_iteration.asm) |
| `004050AF` | verified-role | `cell_next_forward_move` | `FUN_004050af` | `004050AF–00405290` | [`src/functions/puzzle/cell_next_forward_move.asm`](src/functions/puzzle/cell_next_forward_move.asm) |
| `00405291` | verified-role | `cell_next_forward_move_with_jump_deduplication` | `FUN_00405291` | `00405291–004054B3` | [`src/functions/puzzle/cell_next_forward_move_with_jump_deduplication.asm`](src/functions/puzzle/cell_next_forward_move_with_jump_deduplication.asm) |
| `004054B4` | verified-role | `cell_next_reverse_move` | `FUN_004054b4` | `004054B4–0040563B` | [`src/functions/puzzle/cell_next_reverse_move.asm`](src/functions/puzzle/cell_next_reverse_move.asm) |
| `0040563C` | verified-role | `cell_apply_move_to_scratch_board` | `FUN_0040563c` | `0040563C–004056B1` | [`src/functions/puzzle/cell_apply_move_to_scratch_board.asm`](src/functions/puzzle/cell_apply_move_to_scratch_board.asm) |
| `004056B2` | verified-role | `cell_score_candidate_move` | `FUN_004056b2` | `004056B2–004058AE` | [`src/functions/puzzle/cell_score_candidate_move.asm`](src/functions/puzzle/cell_score_candidate_move.asm) |
| `004058AF` | verified-role | `cell_count_adjacent_clone_opportunities` | `FUN_004058af` | `004058AF–004059A6` | [`src/functions/puzzle/cell_count_adjacent_clone_opportunities.asm`](src/functions/puzzle/cell_count_adjacent_clone_opportunities.asm) |
| `004059A7` | verified-role | `cell_reset_best_move_list` | `FUN_004059a7` | `004059A7–004059D6` | [`src/functions/puzzle/cell_reset_best_move_list.asm`](src/functions/puzzle/cell_reset_best_move_list.asm) |
| `004059D7` | verified-role | `cell_append_tied_best_move` | `FUN_004059d7` | `004059D7–00405A23` | [`src/functions/puzzle/cell_append_tied_best_move.asm`](src/functions/puzzle/cell_append_tied_best_move.asm) |
| `00405A24` | verified-role | `cell_choose_best_move` | `FUN_00405a24` | `00405A24–00405B6E` | [`src/functions/puzzle/cell_choose_best_move.asm`](src/functions/puzzle/cell_choose_best_move.asm) |
| `00405B6F` | verified-role | `cell_push_board_search_snapshot` | `FUN_00405b6f` | `00405B6F–00405BC1` | [`src/functions/puzzle/cell_push_board_search_snapshot.asm`](src/functions/puzzle/cell_push_board_search_snapshot.asm) |
| `00405BC2` | verified-role | `cell_pop_board_search_snapshot` | `FUN_00405bc2` | `00405BC2–00405C14` | [`src/functions/puzzle/cell_pop_board_search_snapshot.asm`](src/functions/puzzle/cell_pop_board_search_snapshot.asm) |
| `00405C15` | verified-role | `cell_push_iterator_search_snapshot` | `FUN_00405c15` | `00405C15–00405C67` | [`src/functions/puzzle/cell_push_iterator_search_snapshot.asm`](src/functions/puzzle/cell_push_iterator_search_snapshot.asm) |
| `00405C68` | verified-role | `cell_pop_iterator_search_snapshot` | `FUN_00405c68` | `00405C68–00405CBA` | [`src/functions/puzzle/cell_pop_iterator_search_snapshot.asm`](src/functions/puzzle/cell_pop_iterator_search_snapshot.asm) |
| `00405CBB` | verified-role | `cell_search_recursive` | `FUN_00405cbb` | `00405CBB–0040604B` | [`src/functions/puzzle/cell_search_recursive.asm`](src/functions/puzzle/cell_search_recursive.asm) |
| `0040604C` | verified-role | `cell_search_best_move` | `FUN_0040604c` | `0040604C–004062FC` | [`src/functions/puzzle/cell_search_best_move.asm`](src/functions/puzzle/cell_search_best_move.asm) |
| `004062FD` | verified-role | `cell_reset_ranked_move_list` | `FUN_004062fd` | `004062FD–00406323` | [`src/functions/puzzle/cell_reset_ranked_move_list.asm`](src/functions/puzzle/cell_reset_ranked_move_list.asm) |
| `00406324` | verified-role | `cell_insert_ranked_move` | `FUN_00406324` | `00406324–00406426` | [`src/functions/puzzle/cell_insert_ranked_move.asm`](src/functions/puzzle/cell_insert_ranked_move.asm) |
| `00406427` | verified-role | `cell_build_ranked_move_list` | `FUN_00406427` | `00406427–004066A8` | [`src/functions/puzzle/cell_build_ranked_move_list.asm`](src/functions/puzzle/cell_build_ranked_move_list.asm) |
| `004066A9` | verified-role | `cell_search_ranked_moves` | `FUN_004066a9` | `004066A9–00406808` | [`src/functions/puzzle/cell_search_ranked_moves.asm`](src/functions/puzzle/cell_search_ranked_moves.asm) |
| `00406809` | verified-role | `cell_run_grv_puzzle_search` | `FUN_00406809` | `00406809–004068AF` | [`src/functions/puzzle/cell_run_grv_puzzle_search.asm`](src/functions/puzzle/cell_run_grv_puzzle_search.asm) |
| `004068B0` | verified-role | `cell_dispatch_search_strategy` | `FUN_004068b0` | `004068B0–00406992` | [`src/functions/puzzle/cell_dispatch_search_strategy.asm`](src/functions/puzzle/cell_dispatch_search_strategy.asm) |
| `004069A0` | verified-role | `clear_key_input_queue` | `FUN_004069a0` | `004069A0–004069C6` | [`src/functions/input/clear_key_input_queue.asm`](src/functions/input/clear_key_input_queue.asm) |
| `004069C7` | verified-role | `has_queued_key_input` | `FUN_004069c7` | `004069C7–004069E4` | [`src/functions/input/has_queued_key_input.asm`](src/functions/input/has_queued_key_input.asm) |
| `004069E5` | verified-role | `dequeue_key_input` | `FUN_004069e5` | `004069E5–00406A47` | [`src/functions/input/dequeue_key_input.asm`](src/functions/input/dequeue_key_input.asm) |
| `00406A48` | verified-role | `enqueue_key_input` | `FUN_00406a48` | `00406A48–00406AAE` | [`src/functions/input/enqueue_key_input.asm`](src/functions/input/enqueue_key_input.asm) |
| `00406AB0` | verified-role | `seed_grv_random_state` | `FUN_00406ab0` | `00406AB0–00406AE8` | [`src/functions/grv/seed_grv_random_state.asm`](src/functions/grv/seed_grv_random_state.asm) |
| `00406AE9` | verified-role | `read_grv_random_state` | `FUN_00406ae9` | `00406AE9–00406B13` | [`src/functions/grv/read_grv_random_state.asm`](src/functions/grv/read_grv_random_state.asm) |
| `00406B14` | verified-role | `advance_grv_random_state` | `FUN_00406b14` | `00406B14–00406D15` | [`src/functions/grv/advance_grv_random_state.asm`](src/functions/grv/advance_grv_random_state.asm) |
| `00406D16` | verified-role | `combine_two_grv_random_words` | `FUN_00406d16` | `00406D16–00406D39` | [`src/functions/grv/combine_two_grv_random_words.asm`](src/functions/grv/combine_two_grv_random_words.asm) |
| `00406D40` | verified-role | `initialize_vdx_pacing_deadline` | `FUN_00406d40` | `00406D40–00406D8D` | [`src/functions/vdx/initialize_vdx_pacing_deadline.asm`](src/functions/vdx/initialize_vdx_pacing_deadline.asm) |
| `00406D8E` | verified-role | `append_vdx_pcm_to_ring_buffer` | `FUN_00406d8e` | `00406D8E–00406E27` | [`src/functions/audio/append_vdx_pcm_to_ring_buffer.asm`](src/functions/audio/append_vdx_pcm_to_ring_buffer.asm) |
| `00406E28` | verified-role | `service_vdx_audio_and_wait_for_pacing` | `FUN_00406e28` | `00406E28–00406FAD` | [`src/functions/vdx/service_vdx_audio_and_wait_for_pacing.asm`](src/functions/vdx/service_vdx_audio_and_wait_for_pacing.asm) |
| `00406FAE` | verified-role | `wait_sample_buffer_boundary_and_reset` | `FUN_00406fae` | `00406FAE–00407048` | [`src/functions/audio/wait_sample_buffer_boundary_and_reset.asm`](src/functions/audio/wait_sample_buffer_boundary_and_reset.asm) |
| `00407049` | verified-role | `play_selected_midi_sequence` | `FUN_00407049` | `00407049–0040709E` | [`src/functions/audio/play_selected_midi_sequence.asm`](src/functions/audio/play_selected_midi_sequence.asm) |
| `0040709F` | verified-role | `create_midi_sequence_from_resource` | `FUN_0040709f` | `0040709F–0040712B` | [`src/functions/audio/create_midi_sequence_from_resource.asm`](src/functions/audio/create_midi_sequence_from_resource.asm) |
| `0040712C` | verified-role | `end_active_midi_sequence` | `FUN_0040712c` | `0040712C–00407145` | [`src/functions/audio/end_active_midi_sequence.asm`](src/functions/audio/end_active_midi_sequence.asm) |
| `00407146` | verified-role | `is_midi_sequence_playing` | `FUN_00407146` | `00407146–0040716D` | [`src/functions/audio/is_midi_sequence_playing.asm`](src/functions/audio/is_midi_sequence_playing.asm) |
| `0040716E` | verified-role | `set_active_midi_sequence_volume_ramp` | `FUN_0040716e` | `0040716E–00407187` | [`src/functions/audio/set_active_midi_sequence_volume_ramp.asm`](src/functions/audio/set_active_midi_sequence_volume_ramp.asm) |
| `00407188` | verified-role | `reacquire_miles_audio_devices` | `FUN_00407188` | `00407188–004071D3` | [`src/functions/audio/reacquire_miles_audio_devices.asm`](src/functions/audio/reacquire_miles_audio_devices.asm) |
| `004071D4` | verified-role | `get_active_redbook_track` | `FUN_004071d4` | `004071D4–004071F1` | [`src/functions/audio/get_active_redbook_track.asm`](src/functions/audio/get_active_redbook_track.asm) |
| `004071F2` | verified-role | `play_redbook_selection` | `FUN_004071f2` | `004071F2–0040728F` | [`src/functions/audio/play_redbook_selection.asm`](src/functions/audio/play_redbook_selection.asm) |
| `00407290` | verified-role | `stop_redbook_playback` | `FUN_00407290` | `00407290–004072A0` | [`src/functions/audio/stop_redbook_playback.asm`](src/functions/audio/stop_redbook_playback.asm) |
| `004072A1` | verified-role | `miles_audio_timer_callback` | `FUN_004072a1` | `004072A1–00407301` | [`src/functions/audio/miles_audio_timer_callback.asm`](src/functions/audio/miles_audio_timer_callback.asm) |
| `00407302` | verified-role | `initialize_miles_audio_system` | `FUN_00407302` | `00407302–004074C0` | [`src/functions/audio/initialize_miles_audio_system.asm`](src/functions/audio/initialize_miles_audio_system.asm) |
| `004074C1` | verified-role | `open_miles_midi_driver` | `FUN_004074c1` | `004074C1–00407506` | [`src/functions/audio/open_miles_midi_driver.asm`](src/functions/audio/open_miles_midi_driver.asm) |
| `00407507` | verified-role | `open_miles_wave_output` | `FUN_00407507` | `00407507–004075AC` | [`src/functions/audio/open_miles_wave_output.asm`](src/functions/audio/open_miles_wave_output.asm) |
| `004075AD` | verified-role | `shutdown_miles_audio_system` | `FUN_004075ad` | `004075AD–00407637` | [`src/functions/audio/shutdown_miles_audio_system.asm`](src/functions/audio/shutdown_miles_audio_system.asm) |
| `00407638` | verified-role | `end_active_sample_and_midi` | `FUN_00407638` | `00407638–0040766C` | [`src/functions/audio/end_active_sample_and_midi.asm`](src/functions/audio/end_active_sample_and_midi.asm) |
| `00407670` | verified-role | `ddraw_wait_for_vertical_blank` | `FUN_00407670` | `00407670–0040768B` | [`src/functions/platform/ddraw_wait_for_vertical_blank.asm`](src/functions/platform/ddraw_wait_for_vertical_blank.asm) |
| `0040768C` | verified-role | `ddraw_draw_formatted_text` | `FUN_0040768c` | `0040768C–00407747` | [`src/functions/platform/ddraw_draw_formatted_text.asm`](src/functions/platform/ddraw_draw_formatted_text.asm) |
| `00407748` | verified-role | `ddraw_release_objects` | `FUN_00407748` | `00407748–004077E4` | [`src/functions/platform/ddraw_release_objects.asm`](src/functions/platform/ddraw_release_objects.asm) |
| `004077E5` | verified-role | `install_display_backend_callbacks` | `FUN_004077e5` | `004077E5–00407841` | [`src/functions/platform/install_display_backend_callbacks.asm`](src/functions/platform/install_display_backend_callbacks.asm) |
| `00407842` | verified-role | `ddraw_apply_bounds_and_palette` | `FUN_00407842` | `00407842–004078B2` | [`src/functions/platform/ddraw_apply_bounds_and_palette.asm`](src/functions/platform/ddraw_apply_bounds_and_palette.asm) |
| `004078B3` | verified-role | `ddraw_initialize_indexed_display` | `FUN_004078b3` | `004078B3–00407930` | [`src/functions/platform/ddraw_initialize_indexed_display.asm`](src/functions/platform/ddraw_initialize_indexed_display.asm) |
| `00407931` | verified-role | `ddraw_blit_dirty_rectangle` | `FUN_00407931` | `00407931–00407A75` | [`src/functions/platform/ddraw_blit_dirty_rectangle.asm`](src/functions/platform/ddraw_blit_dirty_rectangle.asm) |
| `00407A76` | verified-role | `ddraw_flip_with_restore` | `FUN_00407a76` | `00407A76–00407AE6` | [`src/functions/platform/ddraw_flip_with_restore.asm`](src/functions/platform/ddraw_flip_with_restore.asm) |
| `00407AE7` | verified-role | `ddraw_unlock_surface` | `FUN_00407ae7` | `00407AE7–00407B0C` | [`src/functions/platform/ddraw_unlock_surface.asm`](src/functions/platform/ddraw_unlock_surface.asm) |
| `00407B0D` | verified-role | `ddraw_lock_surface` | `FUN_00407b0d` | `00407B0D–00407B5D` | [`src/functions/platform/ddraw_lock_surface.asm`](src/functions/platform/ddraw_lock_surface.asm) |
| `00407B5E` | verified-role | `fatal_debug_assertion` | `FUN_00407b5e` | `00407B5E–00407BC1` | [`src/functions/runtime/fatal_debug_assertion.asm`](src/functions/runtime/fatal_debug_assertion.asm) |
| `00407BC2` | verified-role | `fatal_debug_assertion_with_message` | `FUN_00407bc2` | `00407BC2–00407C28` | [`src/functions/runtime/fatal_debug_assertion_with_message.asm`](src/functions/runtime/fatal_debug_assertion_with_message.asm) |
| `00407C29` | verified-role | `ddraw_create_display_resources` | `FUN_00407c29` | `00407C29–00407F2C` | [`src/functions/platform/ddraw_create_display_resources.asm`](src/functions/platform/ddraw_create_display_resources.asm) |
| `00407F2D` | verified-role | `ddraw_upload_rgb_palette` | `FUN_00407f2d` | `00407F2D–0040800C` | [`src/functions/platform/ddraw_upload_rgb_palette.asm`](src/functions/platform/ddraw_upload_rgb_palette.asm) |
| `0040800D` | verified-role | `ddraw_fill_surface_black` | `FUN_0040800d` | `0040800D–0040804A` | [`src/functions/platform/ddraw_fill_surface_black.asm`](src/functions/platform/ddraw_fill_surface_black.asm) |
| `00408050` | verified-role | `install_gdi_display_callbacks` | `FUN_00408050` | `00408050–004080AC` | [`src/functions/platform/install_gdi_display_callbacks.asm`](src/functions/platform/install_gdi_display_callbacks.asm) |
| `004080AD` | verified-role | `initialize_gdi_window_and_dib` | `FUN_004080ad` | `004080AD–004087FA` | [`src/functions/platform/initialize_gdi_window_and_dib.asm`](src/functions/platform/initialize_gdi_window_and_dib.asm) |
| `004087FB` | verified-role | `clear_gdi_indexed_framebuffer` | `FUN_004087fb` | `004087FB–0040881D` | [`src/functions/platform/clear_gdi_indexed_framebuffer.asm`](src/functions/platform/clear_gdi_indexed_framebuffer.asm) |
| `0040881E` | verified-role | `destroy_gdi_framebuffer_resources` | `FUN_0040881e` | `0040881E–00408845` | [`src/functions/platform/destroy_gdi_framebuffer_resources.asm`](src/functions/platform/destroy_gdi_framebuffer_resources.asm) |
| `00408846` | verified-role | `blit_gdi_dirty_rectangle` | `FUN_00408846` | `00408846–0040891F` | [`src/functions/platform/blit_gdi_dirty_rectangle.asm`](src/functions/platform/blit_gdi_dirty_rectangle.asm) |
| `00408920` | verified-role | `upload_gdi_palette_and_reset_dirty_rectangle` | `FUN_00408920` | `00408920–00408A7D` | [`src/functions/platform/upload_gdi_palette_and_reset_dirty_rectangle.asm`](src/functions/platform/upload_gdi_palette_and_reset_dirty_rectangle.asm) |
| `00408A80` | verified-role | `decompress_vdx_lzss` | `FUN_00408a80` | `00408A80–00408BB3` | [`src/functions/vdx/decompress_vdx_lzss.asm`](src/functions/vdx/decompress_vdx_lzss.asm) |
| `00408BB4` | verified-role | `decompress_cursor_lzss_12bit` | `FUN_00408bb4` | `00408BB4–00408CF4` | [`src/functions/cursor/decompress_cursor_lzss_12bit.asm`](src/functions/cursor/decompress_cursor_lzss_12bit.asm) |
| `00408D00` | verified-role | `retain_active_vdx_stream` | `FUN_00408d00` | `00408D00–00408D11` | [`src/functions/vdx/retain_active_vdx_stream.asm`](src/functions/vdx/retain_active_vdx_stream.asm) |
| `00408D12` | verified-role | `release_active_vdx_stream` | `FUN_00408d12` | `00408D12–00408D23` | [`src/functions/vdx/release_active_vdx_stream.asm`](src/functions/vdx/release_active_vdx_stream.asm) |
| `00408D24` | verified-role | `initialize_selected_vdx_stream` | `FUN_00408d24` | `00408D24–00408DF5` | [`src/functions/vdx/initialize_selected_vdx_stream.asm`](src/functions/vdx/initialize_selected_vdx_stream.asm) |
| `00408DF6` | verified-role | `open_loose_vdx` | `FUN_00408df6` | `00408DF6–00408E74` | [`src/functions/vdx/open_loose_vdx.asm`](src/functions/vdx/open_loose_vdx.asm) |
| `00408E75` | verified-role | `dispatch_game_or_loose_vdx` | `FUN_00408e75` | `00408E75–00408EB6` | [`src/functions/runtime/dispatch_game_or_loose_vdx.asm`](src/functions/runtime/dispatch_game_or_loose_vdx.asm) |
| `00408EB7` | verified-role | `pump_media_and_game` | `FUN_00408eb7` | `00408EB7–00408F0F` | [`src/functions/runtime/pump_media_and_game.asm`](src/functions/runtime/pump_media_and_game.asm) |
| `00408F10` | verified-role | `release_player_runtime_resources` | `FUN_00408f10` | `00408F10–00408F2D` | [`src/functions/runtime/release_player_runtime_resources.asm`](src/functions/runtime/release_player_runtime_resources.asm) |
| `00408F30` | verified-role | `v32_window_procedure` | `FUN_00408f30` | `00408F30–0040927A` | [`src/functions/runtime/v32_window_procedure.asm`](src/functions/runtime/v32_window_procedure.asm) |
| `00409396` | verified-role | `poll_mouse_position_and_button_edges` | `FUN_00409396` | `00409396–00409502` | [`src/functions/platform/poll_mouse_position_and_button_edges.asm`](src/functions/platform/poll_mouse_position_and_button_edges.asm) |
| `00409503` | verified-role | `clear_mouse_release_edges` | `FUN_00409503` | `00409503–00409511` | [`src/functions/platform/clear_mouse_release_edges.asm`](src/functions/platform/clear_mouse_release_edges.asm) |
| `00409512` | verified-role | `probe_write_access_or_launch_setup` | `FUN_00409512` | `00409512–004095D6` | [`src/functions/runtime/probe_write_access_or_launch_setup.asm`](src/functions/runtime/probe_write_access_or_launch_setup.asm) |
| `004095D7` | verified-role | `enforce_single_instance` | `FUN_004095d7` | `004095D7–0040965A` | [`src/functions/runtime/enforce_single_instance.asm`](src/functions/runtime/enforce_single_instance.asm) |
| `0040965B` | verified-role | `is_legacy_windows_platform` | `FUN_0040965b` | `0040965B–00409690` | [`src/functions/platform/is_legacy_windows_platform.asm`](src/functions/platform/is_legacy_windows_platform.asm) |
| `00409691` | verified-role | `fatal_media_error` | `FUN_00409691` | `00409691–004096EF` | [`src/functions/runtime/fatal_media_error.asm`](src/functions/runtime/fatal_media_error.asm) |
| `004096F0` | verified-role | `shutdown_player` | `FUN_004096f0` | `004096F0–0040975F` | [`src/functions/runtime/shutdown_player.asm`](src/functions/runtime/shutdown_player.asm) |
| `00409760` | verified-role | `show_error_and_exit` | `FUN_00409760` | `00409760–0040977A` | [`src/functions/runtime/show_error_and_exit.asm`](src/functions/runtime/show_error_and_exit.asm) |
| `0040977B` | verified-role | `winmain` | `FUN_0040977b` | `0040977B–0040984F` | [`src/functions/runtime/winmain.asm`](src/functions/runtime/winmain.asm) |
| `00409850` | verified-role | `setup_window_and_runtime` | `FUN_00409850` | `00409850–00409A88` | [`src/functions/runtime/setup_window_and_runtime.asm`](src/functions/runtime/setup_window_and_runtime.asm) |
| `00409A90` | verified-role | `allocate_vdx_ring_and_spill` | `FUN_00409a90` | `00409A90–00409AB5` | [`src/functions/resource_io/allocate_vdx_ring_and_spill.asm`](src/functions/resource_io/allocate_vdx_ring_and_spill.asm) |
| `00409AB6` | verified-role | `free_resource_cache_and_stream_ring` | `FUN_00409ab6` | `00409AB6–00409B1C` | [`src/functions/resource_io/free_resource_cache_and_stream_ring.asm`](src/functions/resource_io/free_resource_cache_and_stream_ring.asm) |
| `00409B1D` | verified-role | `initialize_vdx_buffered_reader` | `FUN_00409b1d` | `00409B1D–00409C7A`<br>`00409C98–00409D1D` | [`src/functions/resource_io/initialize_vdx_buffered_reader.asm`](src/functions/resource_io/initialize_vdx_buffered_reader.asm) |
| `00409D1E` | verified-role | `resume_deferred_vdx_read` | `FUN_00409d1e` | `00409D1E–00409D54` | [`src/functions/resource_io/resume_deferred_vdx_read.asm`](src/functions/resource_io/resume_deferred_vdx_read.asm) |
| `00409D55` | verified-role | `disable_vdx_read_refills` | `FUN_00409d55` | `00409D55–00409D63` | [`src/functions/resource_io/disable_vdx_read_refills.asm`](src/functions/resource_io/disable_vdx_read_refills.asm) |
| `00409D64` | verified-role | `service_vdx_read_ring` | `FUN_00409d64` | `00409D64–00409E16`<br>`00409E34–00409E84` | [`src/functions/resource_io/service_vdx_read_ring.asm`](src/functions/resource_io/service_vdx_read_ring.asm) |
| `00409E85` | verified-role | `consume_vdx_ring_span` | `FUN_00409e85` | `00409E85–00409F09` | [`src/functions/resource_io/consume_vdx_ring_span.asm`](src/functions/resource_io/consume_vdx_ring_span.asm) |
| `00409F0A` | verified-role | `clear_resource_cache_flag` | `FUN_00409f0a` | `00409F0A–00409F19` | [`src/functions/resource_io/clear_resource_cache_flag.asm`](src/functions/resource_io/clear_resource_cache_flag.asm) |
| `00409F1A` | verified-role | `cache_resource_prefix` | `FUN_00409f1a` | `00409F1A–0040A231`<br>`0040A24F–0040A29E` | [`src/functions/resource_io/cache_resource_prefix.asm`](src/functions/resource_io/cache_resource_prefix.asm) |
| `0040A29F` | verified-role | `evict_least_used_resource_blocks` | `FUN_0040a29f` | `0040A29F–0040A39E` | [`src/functions/resource_io/evict_least_used_resource_blocks.asm`](src/functions/resource_io/evict_least_used_resource_blocks.asm) |
| `0040A39F` | verified-role | `get_cached_resource_block_and_increment_uses` | `FUN_0040a39f` | `0040A39F–0040A3ED` | [`src/functions/resource_io/get_cached_resource_block_and_increment_uses.asm`](src/functions/resource_io/get_cached_resource_block_and_increment_uses.asm) |
| `0040A3EE` | verified-role | `seek_to_cached_resource_offset` | `FUN_0040a3ee` | `0040A3EE–0040A420` | [`src/functions/resource_io/seek_to_cached_resource_offset.asm`](src/functions/resource_io/seek_to_cached_resource_offset.asm) |
| `0040A430` | verified-role | `draw_centered_grv_string_0040a430` | `FUN_0040a430` | `0040A430–0040A739` | [`src/functions/grv/draw_centered_grv_string_0040a430.asm`](src/functions/grv/draw_centered_grv_string_0040a430.asm) |
| `0040A73A` | verified-role | `clear_grv_top_bar` | `FUN_0040a73a` | `0040A73A–0040A785` | [`src/functions/grv/clear_grv_top_bar.asm`](src/functions/grv/clear_grv_top_bar.asm) |
| `0040A786` | verified-role | `snapshot_display_band_to_saved_background` | `FUN_0040a786` | `0040A786–0040A7A9` | [`src/functions/vdx/snapshot_display_band_to_saved_background.asm`](src/functions/vdx/snapshot_display_band_to_saved_background.asm) |
| `0040A7AA` | verified-role | `copy_background_rectangle_to_foreground_0040a7aa` | `FUN_0040a7aa` | `0040A7AA–0040A84A` | [`src/functions/vdx/copy_background_rectangle_to_foreground_0040a7aa.asm`](src/functions/vdx/copy_background_rectangle_to_foreground_0040a7aa.asm) |
| `0040A84B` | verified-role | `fade_out_vdx_palette_rgb_and_clear` | `FUN_0040a84b` | `0040A84B–0040AA44` | [`src/functions/vdx/fade_out_vdx_palette_rgb_and_clear.asm`](src/functions/vdx/fade_out_vdx_palette_rgb_and_clear.asm) |
| `0040AA45` | verified-role | `fade_in_vdx_palette_rgb` | `FUN_0040aa45` | `0040AA45–0040AB83` | [`src/functions/vdx/fade_in_vdx_palette_rgb.asm`](src/functions/vdx/fade_in_vdx_palette_rgb.asm) |
| `0040AB84` | verified-role | `decode_vdx_bitmap_still` | `FUN_0040ab84` | `0040AB84–0040B197` | [`src/functions/vdx/decode_vdx_bitmap_still.asm`](src/functions/vdx/decode_vdx_bitmap_still.asm) |
| `0040B198` | verified-role | `decode_vdx_delta_frame` | `FUN_0040b198` | `0040B198–0040BFF3` | [`src/functions/vdx/decode_vdx_delta_frame.asm`](src/functions/vdx/decode_vdx_delta_frame.asm) |
| `0040BFF4` | verified-role | `initialize_ccc_color_and_mask_tables` | `FUN_0040bff4` | `0040BFF4–0040C0BA` | [`src/functions/vdx/initialize_ccc_color_and_mask_tables.asm`](src/functions/vdx/initialize_ccc_color_and_mask_tables.asm) |
| `0040C0BB` | verified-role | `decompress_vdx_chunk` | `FUN_0040c0bb` | `0040C0BB–0040C0E6` | [`src/functions/vdx/decompress_vdx_chunk.asm`](src/functions/vdx/decompress_vdx_chunk.asm) |
| `0040C0E7` | verified-role | `allocate_grv_runtime_buffers` | `FUN_0040c0e7` | `0040C0E7–0040C128` | [`src/functions/grv/allocate_grv_runtime_buffers.asm`](src/functions/grv/allocate_grv_runtime_buffers.asm) |
| `0040C129` | verified-role | `free_grv_decode_runtime_buffers` | `FUN_0040c129` | `0040C129–0040C172` | [`src/functions/grv/free_grv_decode_runtime_buffers.asm`](src/functions/grv/free_grv_decode_runtime_buffers.asm) |
| `0040C180` | verified-role | `allocate_saved_background_buffer` | `FUN_0040c180` | `0040C180–0040C196` | [`src/functions/vdx/allocate_saved_background_buffer.asm`](src/functions/vdx/allocate_saved_background_buffer.asm) |
| `0040C197` | verified-role | `free_saved_background_buffer` | `FUN_0040c197` | `0040C197–0040C1BC` | [`src/functions/vdx/free_saved_background_buffer.asm`](src/functions/vdx/free_saved_background_buffer.asm) |
| `0040C1BD` | verified-role | `configure_vdx_stream` | `FUN_0040c1bd` | `0040C1BD–0040C260` | [`src/functions/vdx/configure_vdx_stream.asm`](src/functions/vdx/configure_vdx_stream.asm) |
| `0040C261` | verified-role | `decode_vdx_stream` | `FUN_0040c261` | `0040C261–0040C60F` | [`src/functions/vdx/decode_vdx_stream.asm`](src/functions/vdx/decode_vdx_stream.asm) |
| `0040C6A5` | verified-role | `finalize_vdx_stream_playback` | `FUN_0040c6a5` | `0040C6A5–0040C773` | [`src/functions/vdx/finalize_vdx_stream_playback.asm`](src/functions/vdx/finalize_vdx_stream_playback.asm) |
| `0040C780` | verified-role | `query_async_key_activity` | `FUN_0040c780` | `0040C780–0040C79B` | [`src/functions/platform/query_async_key_activity.asm`](src/functions/platform/query_async_key_activity.asm) |
| `0040C79C` | verified-role | `is_primary_mouse_button_down` | `FUN_0040c79c` | `0040C79C–0040C7C2` | [`src/functions/platform/is_primary_mouse_button_down.asm`](src/functions/platform/is_primary_mouse_button_down.asm) |
| `0040C7C3` | verified-role | `is_secondary_mouse_button_down` | `FUN_0040c7c3` | `0040C7C3–0040C7EB` | [`src/functions/platform/is_secondary_mouse_button_down.asm`](src/functions/platform/is_secondary_mouse_button_down.asm) |
| `0040C996` | verified-role | `direct_draw_create_import_thunk` | `DirectDrawCreate` | `0040C996–0040C99B` | [`src/functions/platform/direct_draw_create_import_thunk.asm`](src/functions/platform/direct_draw_create_import_thunk.asm) |
| `0040C9A0` | verified-role | `crt_free` | `FUN_0040c9a0` | `0040C9A0–0040CA07` | [`src/functions/runtime/crt_free.asm`](src/functions/runtime/crt_free.asm) |
| `0040CA10` | verified-role | `copy_memory_overlap_safe` | `FUN_0040ca10` | `0040CA10–0040CA6A`<br>`0040CA6C–0040CA72`<br>`0040CA80–0040CAA8`<br>`0040CAAC–0040CACE`<br>`0040CAD0–0040CAE8`<br>`0040CB0C–0040CB55`<br>`0040CB68–0040CB6E`<br>`0040CB70–0040CB7A`<br>`0040CB7C–0040CB8C`<br>`0040CB90–0040CBA6`<br>`0040CBA8–0040CBCD`<br>`0040CBD0–0040CBD8`<br>`0040CBDC–0040CBFA`<br>`0040CC08–0040CC24`<br>`0040CC28–0040CC4E`<br>`0040CC50–0040CC80`<br>`0040CCA4–0040CCED`<br>`0040CD00–0040CD06`<br>`0040CD08–0040CD14`<br>`0040CD18–0040CD2A`<br>`0040CD2C–0040CD44` | [`src/functions/runtime/copy_memory_overlap_safe.asm`](src/functions/runtime/copy_memory_overlap_safe.asm) |
| `0040CD50` | verified-role | `crt_sprintf` | `FUN_0040cd50` | `0040CD50–0040CDB7` | [`src/functions/runtime/crt_sprintf.asm`](src/functions/runtime/crt_sprintf.asm) |
| `0040CDC0` | verified-role | `crt_malloc` | `FUN_0040cdc0` | `0040CDC0–0040CDD3` | [`src/functions/runtime/crt_malloc.asm`](src/functions/runtime/crt_malloc.asm) |
| `0040CDE0` | verified-role | `crt_allocate_with_new_handler` | `FUN_0040cde0` | `0040CDE0–0040CE23` | [`src/functions/runtime/crt_allocate_with_new_handler.asm`](src/functions/runtime/crt_allocate_with_new_handler.asm) |
| `0040CE30` | verified-role | `crt_allocate_heap_block` | `FUN_0040ce30` | `0040CE30–0040CE84` | [`src/functions/runtime/crt_allocate_heap_block.asm`](src/functions/runtime/crt_allocate_heap_block.asm) |
| `0040CE90` | verified-role | `compare_strings_bounded` | `_strncmp` | `0040CE90–0040CEC7` | [`src/functions/runtime/compare_strings_bounded.asm`](src/functions/runtime/compare_strings_bounded.asm) |
| `0040CED0` | verified-role | `crt_fclose` | `FUN_0040ced0` | `0040CED0–0040CF0C` | [`src/functions/runtime/crt_fclose.asm`](src/functions/runtime/crt_fclose.asm) |
| `0040CF10` | verified-role | `crt_fclose_unlocked` | `FUN_0040cf10` | `0040CF10–0040CF74` | [`src/functions/runtime/crt_fclose_unlocked.asm`](src/functions/runtime/crt_fclose_unlocked.asm) |
| `0040CF80` | verified-role | `crt_fwrite` | `FUN_0040cf80` | `0040CF80–0040CFB6` | [`src/functions/runtime/crt_fwrite.asm`](src/functions/runtime/crt_fwrite.asm) |
| `0040CFC0` | verified-role | `crt_fwrite_unlocked` | `FUN_0040cfc0` | `0040CFC0–0040D105` | [`src/functions/runtime/crt_fwrite_unlocked.asm`](src/functions/runtime/crt_fwrite_unlocked.asm) |
| `0040D110` | verified-role | `crt_fsopen` | `FUN_0040d110` | `0040D110–0040D146` | [`src/functions/runtime/crt_fsopen.asm`](src/functions/runtime/crt_fsopen.asm) |
| `0040D150` | verified-role | `crt_fopen` | `FUN_0040d150` | `0040D150–0040D164` | [`src/functions/runtime/crt_fopen.asm`](src/functions/runtime/crt_fopen.asm) |
| `0040D170` | verified-role | `crt_fread` | `FUN_0040d170` | `0040D170–0040D1A6` | [`src/functions/runtime/crt_fread.asm`](src/functions/runtime/crt_fread.asm) |
| `0040D1B0` | verified-role | `crt_fread_unlocked` | `FUN_0040d1b0` | `0040D1B0–0040D2EB` | [`src/functions/runtime/crt_fread_unlocked.asm`](src/functions/runtime/crt_fread_unlocked.asm) |
| `0040D2F0` | verified-role | `crt_stricmp` | `FUN_0040d2f0` | `0040D2F0–0040D3BF` | [`src/functions/runtime/crt_stricmp.asm`](src/functions/runtime/crt_stricmp.asm) |
| `0040D3C0` | verified-role | `crt_file_length` | `FUN_0040d3c0` | `0040D3C0–0040D463` | [`src/functions/runtime/crt_file_length.asm`](src/functions/runtime/crt_file_length.asm) |
| `0040D470` | verified-role | `fill_memory_bytes` | `_memset` | `0040D470–0040D4C7` | [`src/functions/runtime/fill_memory_bytes.asm`](src/functions/runtime/fill_memory_bytes.asm) |
| `0040D4D0` | verified-role | `string_length` | `_strlen` | `0040D4D0–0040D54A` | [`src/functions/runtime/string_length.asm`](src/functions/runtime/string_length.asm) |
| `0040D550` | verified-role | `crt_vsprintf` | `FUN_0040d550` | `0040D550–0040D5B7` | [`src/functions/runtime/crt_vsprintf.asm`](src/functions/runtime/crt_vsprintf.asm) |
| `0040D5C0` | verified-role | `crt_run_initializers` | `FUN_0040d5c0` | `0040D5C0–0040D5EF` | [`src/functions/runtime/crt_run_initializers.asm`](src/functions/runtime/crt_run_initializers.asm) |
| `0040D5F0` | verified-role | `crt_exit` | `FUN_0040d5f0` | `0040D5F0–0040D601` | [`src/functions/runtime/crt_exit.asm`](src/functions/runtime/crt_exit.asm) |
| `0040D610` | verified-role | `crt_quick_exit` | `__exit` | `0040D610–0040D621` | [`src/functions/runtime/crt_quick_exit.asm`](src/functions/runtime/crt_quick_exit.asm) |
| `0040D650` | verified-role | `crt_exit_common` | `FUN_0040d650` | `0040D650–0040D6FD` | [`src/functions/runtime/crt_exit_common.asm`](src/functions/runtime/crt_exit_common.asm) |
| `0040D710` | verified-role | `crt_lock_exit` | `FUN_0040d710` | `0040D710–0040D71A` | [`src/functions/runtime/crt_lock_exit.asm`](src/functions/runtime/crt_lock_exit.asm) |
| `0040D720` | verified-role | `crt_unlock_exit` | `FUN_0040d720` | `0040D720–0040D72A` | [`src/functions/runtime/crt_unlock_exit.asm`](src/functions/runtime/crt_unlock_exit.asm) |
| `0040D730` | verified-role | `crt_call_function_pointer_range` | `FUN_0040d730` | `0040D730–0040D74F` | [`src/functions/runtime/crt_call_function_pointer_range.asm`](src/functions/runtime/crt_call_function_pointer_range.asm) |
| `0040D750` | verified-role | `crt_unlink` | `FUN_0040d750` | `0040D750–0040D77C` | [`src/functions/runtime/crt_unlink.asm`](src/functions/runtime/crt_unlink.asm) |
| `0040D780` | verified-role | `crt_remove` | `FUN_0040d780` | `0040D780–0040D78D` | [`src/functions/runtime/crt_remove.asm`](src/functions/runtime/crt_remove.asm) |
| `0040D790` | verified-role | `crt_spawnl` | `FUN_0040d790` | `0040D790–0040D7A9` | [`src/functions/runtime/crt_spawnl.asm`](src/functions/runtime/crt_spawnl.asm) |
| `0040D7B0` | verified-role | `crt_strcpy` | `FUN_0040d7b0` | `0040D7B0–0040D7B6` | [`src/functions/runtime/crt_strcpy.asm`](src/functions/runtime/crt_strcpy.asm) |
| `0040D7C0` | verified-role | `crt_strcat` | `FUN_0040d7c0` | `0040D7C0–0040D89F` | [`src/functions/runtime/crt_strcat.asm`](src/functions/runtime/crt_strcat.asm) |
| `0040D8A0` | verified-role | `strcmp_runtime` | `_strcmp` | `0040D8A0–0040D8E2`<br>`0040D8E4–0040D8E9`<br>`0040D8EC–0040D923` | [`src/functions/runtime/strcmp_runtime.asm`](src/functions/runtime/strcmp_runtime.asm) |
| `0040D930` | verified-role | `crt_set_file_creation_mask` | `FUN_0040d930` | `0040D930–0040D945` | [`src/functions/runtime/crt_set_file_creation_mask.asm`](src/functions/runtime/crt_set_file_creation_mask.asm) |
| `0040D950` | verified-role | `crt_chdir` | `FUN_0040d950` | `0040D950–0040D9E8` | [`src/functions/runtime/crt_chdir.asm`](src/functions/runtime/crt_chdir.asm) |
| `0040D9F0` | verified-role | `crt_strrchr` | `_strrchr` | `0040D9F0–0040DA16` | [`src/functions/runtime/crt_strrchr.asm`](src/functions/runtime/crt_strrchr.asm) |
| `0040DA18` | verified-role | `crt_global_unwind` | `__global_unwind2` | `0040DA18–0040DA37` | [`src/functions/runtime/crt_global_unwind.asm`](src/functions/runtime/crt_global_unwind.asm) |
| `0040DA5A` | verified-role | `crt_local_unwind` | `__local_unwind2` | `0040DA5A–0040DAC1` | [`src/functions/runtime/crt_local_unwind.asm`](src/functions/runtime/crt_local_unwind.asm) |
| `0040DAEE` | verified-role | `crt_record_unwind_context` | `FUN_0040daee` | `0040DAEE–0040DB05` | [`src/functions/runtime/crt_record_unwind_context.asm`](src/functions/runtime/crt_record_unwind_context.asm) |
| `0040DBCD` | verified-role | `crt_resume_local_unwind` | `FUN_0040dbcd` | `0040DBCD–0040DBE7` | [`src/functions/runtime/crt_resume_local_unwind.asm`](src/functions/runtime/crt_resume_local_unwind.asm) |
| `0040DBF0` | verified-role | `pe_entry` | `entry` | `0040DBF0–0040DD4C`<br>`0040DD6E–0040DD97` | [`src/functions/runtime/pe_entry.asm`](src/functions/runtime/pe_entry.asm) |
| `0040DDA0` | verified-role | `crt_fatal_runtime_error` | `__amsg_exit` | `0040DDA0–0040DDC5` | [`src/functions/runtime/crt_fatal_runtime_error.asm`](src/functions/runtime/crt_fatal_runtime_error.asm) |
| `0040DDD0` | verified-role | `crt_initialize_heap` | `FUN_0040ddd0` | `0040DDD0–0040DE06` | [`src/functions/runtime/crt_initialize_heap.asm`](src/functions/runtime/crt_initialize_heap.asm) |
| `0040DE50` | verified-role | `crt_initialize_builtin_locks` | `FUN_0040de50` | `0040DE50–0040DE7A` | [`src/functions/runtime/crt_initialize_builtin_locks.asm`](src/functions/runtime/crt_initialize_builtin_locks.asm) |
| `0040DF00` | verified-role | `crt_lock_index` | `FUN_0040df00` | `0040DF00–0040DF75` | [`src/functions/runtime/crt_lock_index.asm`](src/functions/runtime/crt_lock_index.asm) |
| `0040DF80` | verified-role | `crt_unlock_index` | `FUN_0040df80` | `0040DF80–0040DF95` | [`src/functions/runtime/crt_unlock_index.asm`](src/functions/runtime/crt_unlock_index.asm) |
| `0040DFA0` | verified-role | `crt_lock_file_stream` | `FUN_0040dfa0` | `0040DFA0–0040DFD5` | [`src/functions/runtime/crt_lock_file_stream.asm`](src/functions/runtime/crt_lock_file_stream.asm) |
| `0040DFE0` | verified-role | `crt_lock_file_stream_by_index` | `FUN_0040dfe0` | `0040DFE0–0040E007` | [`src/functions/runtime/crt_lock_file_stream_by_index.asm`](src/functions/runtime/crt_lock_file_stream_by_index.asm) |
| `0040E010` | verified-role | `crt_unlock_file_stream` | `FUN_0040e010` | `0040E010–0040E045` | [`src/functions/runtime/crt_unlock_file_stream.asm`](src/functions/runtime/crt_unlock_file_stream.asm) |
| `0040E050` | verified-role | `crt_unlock_file_stream_by_index` | `FUN_0040e050` | `0040E050–0040E077` | [`src/functions/runtime/crt_unlock_file_stream_by_index.asm`](src/functions/runtime/crt_unlock_file_stream_by_index.asm) |
| `0040E0D0` | verified-role | `crt_create_small_block_region` | `FUN_0040e0d0` | `0040E0D0–0040E231` | [`src/functions/runtime/crt_create_small_block_region.asm`](src/functions/runtime/crt_create_small_block_region.asm) |
| `0040E240` | verified-role | `crt_release_small_block_region` | `FUN_0040e240` | `0040E240–0040E29A` | [`src/functions/runtime/crt_release_small_block_region.asm`](src/functions/runtime/crt_release_small_block_region.asm) |
| `0040E2A0` | verified-role | `crt_decommit_free_heap_pages` | `FUN_0040e2a0` | `0040E2A0–0040E36C` | [`src/functions/runtime/crt_decommit_free_heap_pages.asm`](src/functions/runtime/crt_decommit_free_heap_pages.asm) |
| `0040E370` | verified-role | `crt_find_small_block` | `FUN_0040e370` | `0040E370–0040E3C8` | [`src/functions/runtime/crt_find_small_block.asm`](src/functions/runtime/crt_find_small_block.asm) |
| `0040E3D0` | verified-role | `crt_free_small_block` | `FUN_0040e3d0` | `0040E3D0–0040E422` | [`src/functions/runtime/crt_free_small_block.asm`](src/functions/runtime/crt_free_small_block.asm) |
| `0040E430` | verified-role | `crt_allocate_small_block` | `FUN_0040e430` | `0040E430–0040E662` | [`src/functions/runtime/crt_allocate_small_block.asm`](src/functions/runtime/crt_allocate_small_block.asm) |
| `0040E670` | verified-role | `crt_allocate_from_heap_page` | `FUN_0040e670` | `0040E670–0040E7E1` | [`src/functions/runtime/crt_allocate_from_heap_page.asm`](src/functions/runtime/crt_allocate_from_heap_page.asm) |
| `0040E7F0` | verified-role | `crt_resize_small_block_in_place` | `FUN_0040e7f0` | `0040E7F0–0040E8B3` | [`src/functions/runtime/crt_resize_small_block_in_place.asm`](src/functions/runtime/crt_resize_small_block_in_place.asm) |
| `0040EA90` | verified-role | `crt_flush_and_put_byte` | `FUN_0040ea90` | `0040EA90–0040EBBF` | [`src/functions/runtime/crt_flush_and_put_byte.asm`](src/functions/runtime/crt_flush_and_put_byte.asm) |
| `0040EBC0` | verified-role | `crt_format_stream_output` | `FUN_0040ebc0` | `0040EBC0–0040F43B` | [`src/functions/runtime/crt_format_stream_output.asm`](src/functions/runtime/crt_format_stream_output.asm) |
| `0040F550` | verified-role | `crt_emit_formatted_byte` | `FUN_0040f550` | `0040F550–0040F591` | [`src/functions/runtime/crt_emit_formatted_byte.asm`](src/functions/runtime/crt_emit_formatted_byte.asm) |
| `0040F5A0` | verified-role | `crt_emit_format_padding` | `FUN_0040f5a0` | `0040F5A0–0040F5D8` | [`src/functions/runtime/crt_emit_format_padding.asm`](src/functions/runtime/crt_emit_format_padding.asm) |
| `0040F5E0` | verified-role | `crt_emit_format_bytes` | `FUN_0040f5e0` | `0040F5E0–0040F61C` | [`src/functions/runtime/crt_emit_format_bytes.asm`](src/functions/runtime/crt_emit_format_bytes.asm) |
| `0040F620` | verified-role | `crt_read_vararg_dword` | `FUN_0040f620` | `0040F620–0040F630` | [`src/functions/runtime/crt_read_vararg_dword.asm`](src/functions/runtime/crt_read_vararg_dword.asm) |
| `0040F640` | verified-role | `crt_read_vararg_qword` | `FUN_0040f640` | `0040F640–0040F651` | [`src/functions/runtime/crt_read_vararg_qword.asm`](src/functions/runtime/crt_read_vararg_qword.asm) |
| `0040F660` | verified-role | `crt_read_vararg_word` | `FUN_0040f660` | `0040F660–0040F671` | [`src/functions/runtime/crt_read_vararg_word.asm`](src/functions/runtime/crt_read_vararg_word.asm) |
| `0040F6C0` | verified-role | `crt_invoke_new_handler` | `FUN_0040f6c0` | `0040F6C0–0040F6DF` | [`src/functions/runtime/crt_invoke_new_handler.asm`](src/functions/runtime/crt_invoke_new_handler.asm) |
| `0040F6E0` | verified-role | `crt_close_descriptor` | `FUN_0040f6e0` | `0040F6E0–0040F747` | [`src/functions/runtime/crt_close_descriptor.asm`](src/functions/runtime/crt_close_descriptor.asm) |
| `0040F750` | verified-role | `crt_close_descriptor_unlocked` | `FUN_0040f750` | `0040F750–0040F7DF` | [`src/functions/runtime/crt_close_descriptor_unlocked.asm`](src/functions/runtime/crt_close_descriptor_unlocked.asm) |
| `0040F7E0` | verified-role | `crt_free_stream_buffer` | `FUN_0040f7e0` | `0040F7E0–0040F812` | [`src/functions/runtime/crt_free_stream_buffer.asm`](src/functions/runtime/crt_free_stream_buffer.asm) |
| `0040F8A0` | verified-role | `crt_flush_stream_buffer` | `FUN_0040f8a0` | `0040F8A0–0040F90D` | [`src/functions/runtime/crt_flush_stream_buffer.asm`](src/functions/runtime/crt_flush_stream_buffer.asm) |
| `0040F9E0` | verified-role | `crt_write_descriptor` | `FUN_0040f9e0` | `0040F9E0–0040FA51` | [`src/functions/runtime/crt_write_descriptor.asm`](src/functions/runtime/crt_write_descriptor.asm) |
| `0040FA60` | verified-role | `crt_write_descriptor_unlocked` | `FUN_0040fa60` | `0040FA60–0040FC68` | [`src/functions/runtime/crt_write_descriptor_unlocked.asm`](src/functions/runtime/crt_write_descriptor_unlocked.asm) |
| `0040FC70` | verified-role | `crt_open_stream_with_mode` | `FUN_0040fc70` | `0040FC70–0040FDCA` | [`src/functions/runtime/crt_open_stream_with_mode.asm`](src/functions/runtime/crt_open_stream_with_mode.asm) |
| `0040FE40` | verified-role | `crt_acquire_free_stream` | `FUN_0040fe40` | `0040FE40–0040FF18` | [`src/functions/runtime/crt_acquire_free_stream.asm`](src/functions/runtime/crt_acquire_free_stream.asm) |
| `0040FF20` | verified-role | `crt_refill_and_get_byte` | `FUN_0040ff20` | `0040FF20–0041000E` | [`src/functions/runtime/crt_refill_and_get_byte.asm`](src/functions/runtime/crt_refill_and_get_byte.asm) |
| `00410010` | verified-role | `crt_read_descriptor` | `FUN_00410010` | `00410010–00410081` | [`src/functions/runtime/crt_read_descriptor.asm`](src/functions/runtime/crt_read_descriptor.asm) |
| `00410090` | verified-role | `crt_read_descriptor_unlocked` | `FUN_00410090` | `00410090–004102B4` | [`src/functions/runtime/crt_read_descriptor_unlocked.asm`](src/functions/runtime/crt_read_descriptor_unlocked.asm) |
| `00410C90` | verified-role | `crt_tolower` | `FUN_00410c90` | `00410C90–00410D8B` | [`src/functions/runtime/crt_tolower.asm`](src/functions/runtime/crt_tolower.asm) |
| `00410D90` | verified-role | `crt_map_os_error` | `FUN_00410d90` | `00410D90–00410E02` | [`src/functions/runtime/crt_map_os_error.asm`](src/functions/runtime/crt_map_os_error.asm) |
| `00410E10` | verified-role | `crt_errno_address` | `FUN_00410e10` | `00410E10–00410E18` | [`src/functions/runtime/crt_errno_address.asm`](src/functions/runtime/crt_errno_address.asm) |
| `00410E20` | verified-role | `crt_doserrno_address` | `FUN_00410e20` | `00410E20–00410E28` | [`src/functions/runtime/crt_doserrno_address.asm`](src/functions/runtime/crt_doserrno_address.asm) |
| `00410E30` | verified-role | `crt_allocate_descriptor` | `FUN_00410e30` | `00410E30–00410F97` | [`src/functions/runtime/crt_allocate_descriptor.asm`](src/functions/runtime/crt_allocate_descriptor.asm) |
| `00410FA0` | verified-role | `crt_set_os_handle` | `FUN_00410fa0` | `00410FA0–00411040` | [`src/functions/runtime/crt_set_os_handle.asm`](src/functions/runtime/crt_set_os_handle.asm) |
| `00411050` | verified-role | `crt_clear_os_handle` | `FUN_00411050` | `00411050–004110E2` | [`src/functions/runtime/crt_clear_os_handle.asm`](src/functions/runtime/crt_clear_os_handle.asm) |
| `004110F0` | verified-role | `crt_get_os_handle` | `FUN_004110f0` | `004110F0–00411138` | [`src/functions/runtime/crt_get_os_handle.asm`](src/functions/runtime/crt_get_os_handle.asm) |
| `004111F0` | verified-role | `crt_lock_file_descriptor` | `FUN_004111f0` | `004111F0–00411254` | [`src/functions/runtime/crt_lock_file_descriptor.asm`](src/functions/runtime/crt_lock_file_descriptor.asm) |
| `00411260` | verified-role | `crt_unlock_file_descriptor` | `FUN_00411260` | `00411260–00411281` | [`src/functions/runtime/crt_unlock_file_descriptor.asm`](src/functions/runtime/crt_unlock_file_descriptor.asm) |
| `00411290` | verified-role | `crt_seek_descriptor` | `FUN_00411290` | `00411290–00411301` | [`src/functions/runtime/crt_seek_descriptor.asm`](src/functions/runtime/crt_seek_descriptor.asm) |
| `00411310` | verified-role | `crt_seek_descriptor_unlocked` | `FUN_00411310` | `00411310–0041138F` | [`src/functions/runtime/crt_seek_descriptor_unlocked.asm`](src/functions/runtime/crt_seek_descriptor_unlocked.asm) |
| `00411390` | verified-role | `crt_initialize_descriptors` | `FUN_00411390` | `00411390–0041159B` | [`src/functions/runtime/crt_initialize_descriptors.asm`](src/functions/runtime/crt_initialize_descriptors.asm) |
| `00411600` | verified-role | `crt_spawnve` | `FUN_00411600` | `00411600–004117F4` | [`src/functions/runtime/crt_spawnve.asm`](src/functions/runtime/crt_spawnve.asm) |
| `00411800` | verified-role | `crt_prepare_process_launch` | `FUN_00411800` | `00411800–00411862` | [`src/functions/runtime/crt_prepare_process_launch.asm`](src/functions/runtime/crt_prepare_process_launch.asm) |
| `00411870` | verified-role | `crt_multibyte_toupper` | `FUN_00411870` | `00411870–004118FD` | [`src/functions/runtime/crt_multibyte_toupper.asm`](src/functions/runtime/crt_multibyte_toupper.asm) |
| `00411C50` | verified-role | `crt_is_multibyte_lead_byte` | `FUN_00411c50` | `00411C50–00411C61` | [`src/functions/runtime/crt_is_multibyte_lead_byte.asm`](src/functions/runtime/crt_is_multibyte_lead_byte.asm) |
| `00411CC0` | verified-role | `crt_test_multibyte_flags` | `FUN_00411cc0` | `00411CC0–00411CF9` | [`src/functions/runtime/crt_test_multibyte_flags.asm`](src/functions/runtime/crt_test_multibyte_flags.asm) |
| `00411D00` | verified-role | `crt_initialize_environment_vector` | `FUN_00411d00` | `00411D00–00411DED` | [`src/functions/runtime/crt_initialize_environment_vector.asm`](src/functions/runtime/crt_initialize_environment_vector.asm) |
| `00411DF0` | verified-role | `crt_initialize_arguments` | `FUN_00411df0` | `00411DF0–00411E8D` | [`src/functions/runtime/crt_initialize_arguments.asm`](src/functions/runtime/crt_initialize_arguments.asm) |
| `00411E90` | verified-role | `crt_parse_command_line` | `FUN_00411e90` | `00411E90–0041209E` | [`src/functions/runtime/crt_parse_command_line.asm`](src/functions/runtime/crt_parse_command_line.asm) |
| `004122A0` | verified-role | `crt_get_environment_block` | `FUN_004122a0` | `004122A0–004123F5` | [`src/functions/runtime/crt_get_environment_block.asm`](src/functions/runtime/crt_get_environment_block.asm) |
| `00412400` | verified-role | `crt_set_multibyte_code_page` | `FUN_00412400` | `00412400–0041261A` | [`src/functions/runtime/crt_set_multibyte_code_page.asm`](src/functions/runtime/crt_set_multibyte_code_page.asm) |
| `00412620` | verified-role | `crt_resolve_code_page` | `FUN_00412620` | `00412620–0041266C` | [`src/functions/runtime/crt_resolve_code_page.asm`](src/functions/runtime/crt_resolve_code_page.asm) |
| `00412670` | verified-role | `crt_code_page_to_locale` | `FUN_00412670` | `00412670–004126A7` | [`src/functions/runtime/crt_code_page_to_locale.asm`](src/functions/runtime/crt_code_page_to_locale.asm) |
| `004126D0` | verified-role | `crt_reset_multibyte_tables` | `FUN_004126d0` | `004126D0–004126FC` | [`src/functions/runtime/crt_reset_multibyte_tables.asm`](src/functions/runtime/crt_reset_multibyte_tables.asm) |
| `00412710` | verified-role | `crt_initialize_multibyte_code_page` | `FUN_00412710` | `00412710–0041271A` | [`src/functions/runtime/crt_initialize_multibyte_code_page.asm`](src/functions/runtime/crt_initialize_multibyte_code_page.asm) |
| `00412720` | verified-role | `crt_initialize_thread_storage` | `FUN_00412720` | `00412720–0041277B` | [`src/functions/runtime/crt_initialize_thread_storage.asm`](src/functions/runtime/crt_initialize_thread_storage.asm) |
| `004127B0` | verified-role | `crt_initialize_thread_defaults` | `FUN_004127b0` | `004127B0–004127C2` | [`src/functions/runtime/crt_initialize_thread_defaults.asm`](src/functions/runtime/crt_initialize_thread_defaults.asm) |
| `004127D0` | verified-role | `crt_get_thread_data` | `FUN_004127d0` | `004127D0–00412849` | [`src/functions/runtime/crt_get_thread_data.asm`](src/functions/runtime/crt_get_thread_data.asm) |
| `00412910` | verified-role | `crt_emit_runtime_error_banner` | `FUN_00412910` | `00412910–0041294C` | [`src/functions/runtime/crt_emit_runtime_error_banner.asm`](src/functions/runtime/crt_emit_runtime_error_banner.asm) |
| `00412950` | verified-role | `crt_report_runtime_error` | `FUN_00412950` | `00412950–00412B25` | [`src/functions/runtime/crt_report_runtime_error.asm`](src/functions/runtime/crt_report_runtime_error.asm) |
| `00412C40` | verified-role | `crt_allocate_stream_buffer` | `FUN_00412c40` | `00412C40–00412C9C` | [`src/functions/runtime/crt_allocate_stream_buffer.asm`](src/functions/runtime/crt_allocate_stream_buffer.asm) |
| `00412CA0` | verified-role | `crt_isatty` | `FUN_00412ca0` | `00412CA0–00412CCA` | [`src/functions/runtime/crt_isatty.asm`](src/functions/runtime/crt_isatty.asm) |
| `00412CD0` | verified-role | `crt_wctomb` | `FUN_00412cd0` | `00412CD0–00412D3B` | [`src/functions/runtime/crt_wctomb.asm`](src/functions/runtime/crt_wctomb.asm) |
| `00412D40` | verified-role | `crt_wctomb_unlocked` | `FUN_00412d40` | `00412D40–00412DB1` | [`src/functions/runtime/crt_wctomb_unlocked.asm`](src/functions/runtime/crt_wctomb_unlocked.asm) |
| `00412DC0` | verified-role | `crt_unsigned_divide_64` | `__aulldiv` | `00412DC0–00412E27` | [`src/functions/runtime/crt_unsigned_divide_64.asm`](src/functions/runtime/crt_unsigned_divide_64.asm) |
| `00412E30` | verified-role | `crt_unsigned_remainder_64` | `__aullrem` | `00412E30–00412EA4` | [`src/functions/runtime/crt_unsigned_remainder_64.asm`](src/functions/runtime/crt_unsigned_remainder_64.asm) |
| `00412F70` | verified-role | `crt_open_shared_descriptor` | `FUN_00412f70` | `00412F70–004132C0` | [`src/functions/runtime/crt_open_shared_descriptor.asm`](src/functions/runtime/crt_open_shared_descriptor.asm) |
| `004133C0` | verified-role | `crt_load_time_locale` | `FUN_004133c0` | `004133C0–00413730` | [`src/functions/runtime/crt_load_time_locale.asm`](src/functions/runtime/crt_load_time_locale.asm) |
| `00413740` | verified-role | `crt_free_time_locale_strings` | `FUN_00413740` | `00413740–00413972` | [`src/functions/runtime/crt_free_time_locale_strings.asm`](src/functions/runtime/crt_free_time_locale_strings.asm) |
| `00413980` | verified-role | `crt_build_time_format` | `FUN_00413980` | `00413980–00413A75` | [`src/functions/runtime/crt_build_time_format.asm`](src/functions/runtime/crt_build_time_format.asm) |
| `00413C80` | verified-role | `crt_decode_grouping_digits` | `FUN_00413c80` | `00413C80–00413CB2` | [`src/functions/runtime/crt_decode_grouping_digits.asm`](src/functions/runtime/crt_decode_grouping_digits.asm) |
| `00413DB0` | verified-role | `crt_load_monetary_locale` | `FUN_00413db0` | `00413DB0–00413EFA` | [`src/functions/runtime/crt_load_monetary_locale.asm`](src/functions/runtime/crt_load_monetary_locale.asm) |
| `00413F00` | verified-role | `crt_decode_monetary_grouping` | `FUN_00413f00` | `00413F00–00413F32` | [`src/functions/runtime/crt_decode_monetary_grouping.asm`](src/functions/runtime/crt_decode_monetary_grouping.asm) |
| `00413F40` | verified-role | `crt_free_monetary_strings` | `FUN_00413f40` | `00413F40–00413FA5` | [`src/functions/runtime/crt_free_monetary_strings.asm`](src/functions/runtime/crt_free_monetary_strings.asm) |
| `00414280` | verified-role | `crt_strncpy` | `_strncpy` | `00414280–0041437D` | [`src/functions/runtime/crt_strncpy.asm`](src/functions/runtime/crt_strncpy.asm) |
| `00414380` | verified-role | `crt_strspn` | `_strcspn` | `00414380–004143BD` | [`src/functions/runtime/crt_strspn.asm`](src/functions/runtime/crt_strspn.asm) |
| `004143C0` | verified-role | `crt_strpbrk` | `_strpbrk` | `004143C0–004143F9` | [`src/functions/runtime/crt_strpbrk.asm`](src/functions/runtime/crt_strpbrk.asm) |
| `00414900` | verified-role | `crt_map_wide_string` | `FUN_00414900` | `00414900–00414B06` | [`src/functions/runtime/crt_map_wide_string.asm`](src/functions/runtime/crt_map_wide_string.asm) |
| `00414B10` | verified-role | `crt_bounded_wide_length` | `FUN_00414b10` | `00414B10–00414B44` | [`src/functions/runtime/crt_bounded_wide_length.asm`](src/functions/runtime/crt_bounded_wide_length.asm) |
| `00414B50` | verified-role | `crt_map_ansi_string` | `FUN_00414b50` | `00414B50–00414D6B` | [`src/functions/runtime/crt_map_ansi_string.asm`](src/functions/runtime/crt_map_ansi_string.asm) |
| `00414D70` | verified-role | `crt_bounded_mapping_length` | `FUN_00414d70` | `00414D70–00414D9E` | [`src/functions/runtime/crt_bounded_mapping_length.asm`](src/functions/runtime/crt_bounded_mapping_length.asm) |
| `00414DA0` | verified-role | `crt_isctype` | `FUN_00414da0` | `00414DA0–00414E32` | [`src/functions/runtime/crt_isctype.asm`](src/functions/runtime/crt_isctype.asm) |
| `00414E40` | verified-role | `crt_access` | `FUN_00414e40` | `00414E40–00414E8A` | [`src/functions/runtime/crt_access.asm`](src/functions/runtime/crt_access.asm) |
| `00414E90` | verified-role | `crt_multibyte_strchr` | `FUN_00414e90` | `00414E90–00414F51` | [`src/functions/runtime/crt_multibyte_strchr.asm`](src/functions/runtime/crt_multibyte_strchr.asm) |
| `00414F60` | verified-role | `crt_multibyte_strrchr` | `FUN_00414f60` | `00414F60–00414FEF` | [`src/functions/runtime/crt_multibyte_strrchr.asm`](src/functions/runtime/crt_multibyte_strrchr.asm) |
| `00414FF0` | verified-role | `crt_spawn_process` | `FUN_00414ff0` | `00414FF0–004151AC`<br>`004151C3–00415260` | [`src/functions/runtime/crt_spawn_process.asm`](src/functions/runtime/crt_spawn_process.asm) |
| `00415280` | verified-role | `crt_build_process_strings` | `FUN_00415280` | `00415280–00415526` | [`src/functions/runtime/crt_build_process_strings.asm`](src/functions/runtime/crt_build_process_strings.asm) |
| `00415530` | verified-role | `wide_string_length` | `FUN_00415530` | `00415530–0041554D` | [`src/functions/runtime/wide_string_length.asm`](src/functions/runtime/wide_string_length.asm) |
| `00415550` | verified-role | `crt_calloc` | `FUN_00415550` | `00415550–004155FA` | [`src/functions/runtime/crt_calloc.asm`](src/functions/runtime/crt_calloc.asm) |
| `00415600` | verified-role | `crt_show_runtime_message_box` | `FUN_00415600` | `00415600–0041568E` | [`src/functions/runtime/crt_show_runtime_message_box.asm`](src/functions/runtime/crt_show_runtime_message_box.asm) |
| `00415730` | verified-role | `crt_report_runtime_error_two` | `FUN_00415730` | `00415730–0041573A` | [`src/functions/runtime/crt_report_runtime_error_two.asm`](src/functions/runtime/crt_report_runtime_error_two.asm) |
| `004157B0` | verified-role | `crt_resize_file_unlocked` | `FUN_004157b0` | `004157B0–004158FD` | [`src/functions/runtime/crt_resize_file_unlocked.asm`](src/functions/runtime/crt_resize_file_unlocked.asm) |
| `00415FC0` | verified-role | `crt_expand_time_directive` | `FUN_00415fc0` | `00415FC0–004164A5` | [`src/functions/runtime/crt_expand_time_directive.asm`](src/functions/runtime/crt_expand_time_directive.asm) |
| `00416560` | verified-role | `crt_append_time_string` | `FUN_00416560` | `00416560–0041658C` | [`src/functions/runtime/crt_append_time_string.asm`](src/functions/runtime/crt_append_time_string.asm) |
| `00416590` | verified-role | `crt_append_time_number` | `FUN_00416590` | `00416590–00416622` | [`src/functions/runtime/crt_append_time_number.asm`](src/functions/runtime/crt_append_time_number.asm) |
| `00416630` | verified-role | `crt_append_decimal_digits` | `FUN_00416630` | `00416630–00416694` | [`src/functions/runtime/crt_append_decimal_digits.asm`](src/functions/runtime/crt_append_decimal_digits.asm) |
| `004166A0` | verified-role | `crt_expand_locale_time_pattern` | `FUN_004166a0` | `004166A0–0041694A` | [`src/functions/runtime/crt_expand_locale_time_pattern.asm`](src/functions/runtime/crt_expand_locale_time_pattern.asm) |
| `004169F0` | verified-role | `crt_query_locale_field` | `FUN_004169f0` | `004169F0–00416B9B` | [`src/functions/runtime/crt_query_locale_field.asm`](src/functions/runtime/crt_query_locale_field.asm) |
| `00416BB0` | verified-role | `crt_classify_wide_string` | `FUN_00416bb0` | `00416BB0–00416D33` | [`src/functions/runtime/crt_classify_wide_string.asm`](src/functions/runtime/crt_classify_wide_string.asm) |
| `00416D40` | verified-role | `crt_classify_ansi_string` | `FUN_00416d40` | `00416D40–00416E6C` | [`src/functions/runtime/crt_classify_ansi_string.asm`](src/functions/runtime/crt_classify_ansi_string.asm) |
| `00417090` | verified-role | `crt_get_wide_locale_info` | `FUN_00417090` | `00417090–004171BF` | [`src/functions/runtime/crt_get_wide_locale_info.asm`](src/functions/runtime/crt_get_wide_locale_info.asm) |
| `004171C0` | verified-role | `crt_get_ansi_locale_info` | `FUN_004171c0` | `004171C0–004172FE` | [`src/functions/runtime/crt_get_ansi_locale_info.asm`](src/functions/runtime/crt_get_ansi_locale_info.asm) |
| `00417320` | verified-role | `crt_parse_wide_integer` | `FUN_00417320` | `00417320–004174FF` | [`src/functions/runtime/crt_parse_wide_integer.asm`](src/functions/runtime/crt_parse_wide_integer.asm) |
| `00417520` | verified-role | `crt_atoi` | `FUN_00417520` | `00417520–004175B8` | [`src/functions/runtime/crt_atoi.asm`](src/functions/runtime/crt_atoi.asm) |
| `004176B0` | verified-role | `crt_strchr` | `_strchr` | `004176A0–004176A4`<br>`004176B0–0041776B` | [`src/functions/runtime/crt_strchr.asm`](src/functions/runtime/crt_strchr.asm) |
| `004177E0` | verified-role | `crt_set_descriptor_mode` | `FUN_004177e0` | `004177E0–00417843` | [`src/functions/runtime/crt_set_descriptor_mode.asm`](src/functions/runtime/crt_set_descriptor_mode.asm) |
| `00417850` | verified-role | `crt_probe_and_allocate_stack` | `FUN_00417850` | `00417850–0041787E` | [`src/functions/runtime/crt_probe_and_allocate_stack.asm`](src/functions/runtime/crt_probe_and_allocate_stack.asm) |
| `00417880` | verified-role | `crt_initialize_timezone_once` | `FUN_00417880` | `00417880–004178B1` | [`src/functions/runtime/crt_initialize_timezone_once.asm`](src/functions/runtime/crt_initialize_timezone_once.asm) |
| `004178E0` | verified-role | `crt_load_timezone` | `FUN_004178e0` | `004178E0–00417BB7` | [`src/functions/runtime/crt_load_timezone.asm`](src/functions/runtime/crt_load_timezone.asm) |
| `00418000` | verified-role | `crt_copy_memory_bytes` | `FUN_00418000` | `00418000–0041805A`<br>`0041805C–00418062`<br>`00418070–00418098`<br>`0041809C–004180BE`<br>`004180C0–004180D8`<br>`004180FC–00418145`<br>`00418158–0041815E`<br>`00418160–0041816A`<br>`0041816C–0041817C`<br>`00418180–00418196`<br>`00418198–004181BD`<br>`004181C0–004181C8`<br>`004181CC–004181EA`<br>`004181F8–00418214`<br>`00418218–0041823E`<br>`00418240–00418270`<br>`00418294–004182DD`<br>`004182F0–004182F6`<br>`004182F8–00418304`<br>`00418308–0041831A`<br>`0041831C–00418334` | [`src/functions/runtime/crt_copy_memory_bytes.asm`](src/functions/runtime/crt_copy_memory_bytes.asm) |
| `00418340` | verified-role | `crt_towupper` | `FUN_00418340` | `00418340–004183C7` | [`src/functions/runtime/crt_towupper.asm`](src/functions/runtime/crt_towupper.asm) |
| `004183D0` | verified-role | `crt_towupper_unlocked` | `FUN_004183d0` | `004183D0–0041844C` | [`src/functions/runtime/crt_towupper_unlocked.asm`](src/functions/runtime/crt_towupper_unlocked.asm) |
| `00418450` | verified-role | `crt_iswctype` | `FUN_00418450` | `00418450–004184B3` | [`src/functions/runtime/crt_iswctype.asm`](src/functions/runtime/crt_iswctype.asm) |
| `00418520` | verified-role | `crt_wcstombs` | `FUN_00418520` | `00418520–00418590` | [`src/functions/runtime/crt_wcstombs.asm`](src/functions/runtime/crt_wcstombs.asm) |
| `004185A0` | verified-role | `crt_wcstombs_unlocked` | `FUN_004185a0` | `004185A0–00418789` | [`src/functions/runtime/crt_wcstombs_unlocked.asm`](src/functions/runtime/crt_wcstombs_unlocked.asm) |
| `00418790` | verified-role | `crt_bounded_wide_conversion_count` | `FUN_00418790` | `00418790–004187C1` | [`src/functions/runtime/crt_bounded_wide_conversion_count.asm`](src/functions/runtime/crt_bounded_wide_conversion_count.asm) |
| `00418800` | verified-role | `crt_getenv_unlocked` | `FUN_00418800` | `00418800–0041888D` | [`src/functions/runtime/crt_getenv_unlocked.asm`](src/functions/runtime/crt_getenv_unlocked.asm) |
| `00418890` | verified-role | `crt_compare_environment_names` | `FUN_00418890` | `00418890–004188CA` | [`src/functions/runtime/crt_compare_environment_names.asm`](src/functions/runtime/crt_compare_environment_names.asm) |
| `004188D0` | verified-role | `crt_convert_wide_environment` | `FUN_004188d0` | `004188D0–00418949` | [`src/functions/runtime/crt_convert_wide_environment.asm`](src/functions/runtime/crt_convert_wide_environment.asm) |
| `00418BA0` | verified-role | `crt_compare_ansi_strings` | `FUN_00418ba0` | `00418BA0–00418E64` | [`src/functions/runtime/crt_compare_ansi_strings.asm`](src/functions/runtime/crt_compare_ansi_strings.asm) |
| `00418E70` | verified-role | `crt_bounded_comparison_length` | `FUN_00418e70` | `00418E70–00418E9E` | [`src/functions/runtime/crt_bounded_comparison_length.asm`](src/functions/runtime/crt_bounded_comparison_length.asm) |
| `00418EA0` | verified-role | `crt_update_environment_entry` | `FUN_00418ea0` | `00418EA0–004190A2` | [`src/functions/runtime/crt_update_environment_entry.asm`](src/functions/runtime/crt_update_environment_entry.asm) |
| `004190B0` | verified-role | `crt_find_environment_index` | `FUN_004190b0` | `004190B0–00419123` | [`src/functions/runtime/crt_find_environment_index.asm`](src/functions/runtime/crt_find_environment_index.asm) |
| `00419130` | verified-role | `crt_duplicate_string_vector` | `FUN_00419130` | `00419130–0041919E` | [`src/functions/runtime/crt_duplicate_string_vector.asm`](src/functions/runtime/crt_duplicate_string_vector.asm) |
| `004191A0` | verified-role | `crt_realloc` | `FUN_004191a0` | `004191A0–0041934F` | [`src/functions/runtime/crt_realloc.asm`](src/functions/runtime/crt_realloc.asm) |
| `00419350` | verified-role | `crt_strdup` | `FUN_00419350` | `00419350–0041939F` | [`src/functions/runtime/crt_strdup.asm`](src/functions/runtime/crt_strdup.asm) |
| `004194A2` | verified-role | `rtl_unwind_import_thunk` | `RtlUnwind` | `004194A2–004194A7` | [`src/functions/runtime/rtl_unwind_import_thunk.asm`](src/functions/runtime/rtl_unwind_import_thunk.asm) |

## Connected semantic recovery pass

This pass identifies 70 additional roles from static instruction behavior and connected callers. These are descriptive names, not recovered original symbols; analyzer boundaries and historical behavior remain intact. No gameplay or regression tests were run. A successful canonical build establishes byte identity, not semantic completeness.

The microscope solver operates on a 7 by 7 board with codes 1 through 4, four piece counters, adjacent clone moves, and distance-two jumps. Its move iterators, conversion, scoring, recursive snapshots, ranked candidates, and strategy dispatch have matching implementations in the two players. The recursive owner cycle supports four codes; a generic two-player minimax label would hide that behavior.

DOS chooses tied moves using the GRV random generator; Win32 retains the first surviving candidate. Strategy dispatch thresholds also differ (DOS 2, Win32 20). DOS passes through board characters other than the two translated piece characters; Win32 normalizes them to zero. These differences remain in source.

The machine-readable [semantic role evidence](../semantic_roles.json) records stable artifact/address identifiers, contracts, direct callers, cross-version counterparts, source paths, and static confidence. The complete function map remains the inventory of all provisional entries. It does not imply that unidentified gaps or indirect targets have been resolved.

| Entry | Role | Contract |
|---|---|---|
| `00406809` | `cell_run_grv_puzzle_search` | Convert the GRV 49-cell input board into native piece codes and dispatch the microscope puzzle search. |
| `00404F02` | `cell_convert_adjacent_pieces` | Visit the destination cell adjacency list; convert occupied neighbors to the moving piece and update per-piece counters. |
| `00404F90` | `cell_count_board_pieces` | Count piece codes 1 through 4 in the 49-cell board and store four trailing counters. |
| `00405045` | `cell_begin_forward_move_iteration` | Reset forward iterator state and copy the board for destination deduplication. |
| `00405095` | `cell_begin_reverse_move_iteration` | Reset destination-first move iteration state. |
| `004050AF` | `cell_next_forward_move` | Enumerate adjacent clone moves followed by distance-two jump moves; deduplicate clone destinations. |
| `00405291` | `cell_next_forward_move_with_jump_deduplication` | Enumerate clones and jumps while marking yielded destinations in the iterator board. |
| `004054B4` | `cell_next_reverse_move` | Enumerate empty destinations and then neighboring friendly source cells for clone and jump moves. |
| `0040563C` | `cell_apply_move_to_scratch_board` | Copy 49 cells and four counters to scratch; apply clone or jump and convert adjacent occupied cells. |
| `004056B2` | `cell_score_candidate_move` | Evaluate candidate piece-count changes, adjacent conversions, and the clone score bias without committing the move. |
| `004058AF` | `cell_count_adjacent_clone_opportunities` | Count friendly-source to empty-neighbor incidences; this is not a count of unique destinations. |
| `004059A7` | `cell_reset_best_move_list` | Store the current source, destination, and move-kind triple as the sole best candidate. |
| `004059D7` | `cell_append_tied_best_move` | Append the current source, destination, and move-kind triple to tied candidates. |
| `00405A24` | `cell_choose_best_move` | Resolve tied candidate moves, optionally comparing subsequent clone opportunities; DOS uses randomness, Win32 selects the first surviving candidate. |
| `00405CBB` | `cell_search_recursive` | Snapshot board and iterator state, cycle through piece owners, recurse or score leaves, prune bounded branches, and restore state. |
| `0040604C` | `cell_search_best_move` | Enumerate legal moves, evaluate recursive or leaf scores, accumulate ties, and select a resulting move. |
| `004062FD` | `cell_reset_ranked_move_list` | Clear ranking state and initialize the linked-list head to FFFF. |
| `00406324` | `cell_insert_ranked_move` | Store a move triple and score and insert its index into a descending-score linked list. |
| `00406427` | `cell_build_ranked_move_list` | Enumerate and evaluate moves to build the score-ranked linked list; the implementation overrides the supplied depth. |
| `004066A9` | `cell_search_ranked_moves` | Reevaluate ranked candidates with recursive search and select among the resulting tied best moves. |
| `004068B0` | `cell_dispatch_search_strategy` | Reset abort state and dispatch direct or ranked search according to mode and strategy state; thresholds differ between versions. |
| `00404E80` | `cell_copy_board_to_scratch` | Copy the 49-cell board and four piece counters to scratch storage. |
| `00404EBB` | `cell_copy_scratch_to_board` | Copy 49 cells and four counters from scratch back to the main board. |
| `00404EF6` | `cell_request_search_abort` | Set the byte polled by recursive puzzle search to request an abort. |
| `00405B6F` | `cell_push_board_search_snapshot` | Push 57 bytes of board and search state into the software search stack. |
| `00405BC2` | `cell_pop_board_search_snapshot` | Pop and restore the 57-byte board and search-state snapshot. |
| `00405C15` | `cell_push_iterator_search_snapshot` | Push 57 bytes of iterator state into the software search stack. |
| `00405C68` | `cell_pop_iterator_search_snapshot` | Pop and restore the 57-byte iterator-state snapshot. |
| `0040441D` | `free_cursor_runtime_buffers` | Release the cursor pixel, saved-background, and resource buffers through the runtime heap allocator. |
| `00404469` | `draw_animated_software_cursor` | Decode and draw an animated indexed cursor, preserve underlying pixels, update dirty rectangles, and advance timed frames. |
| `00404983` | `prepare_cursor_palette_translation` | Save the original palette, find available indices, and prepare translated cursor colors with the literal nearest-color fallback. |
| `00404CA2` | `erase_cursor_and_restore_palette` | Restore saved cursor background and palette, clear cursor state, and request a display refresh. |
| `004077E5` | `install_display_backend_callbacks` | Install the display backend callback addresses and set its active flag. |
| `00409396` | `poll_mouse_position_and_button_edges` | Translate desktop cursor coordinates into clamped game coordinates and update left-button press and release edge masks. |
| `00409503` | `clear_mouse_release_edges` | Clear the mouse release-edge mask. |
| `0040965B` | `is_legacy_windows_platform` | Query OSVERSIONINFOA and return whether the platform identifier equals 1. |
| `0040C780` | `query_async_key_activity` | Return whether GetAsyncKeyState is nonzero; this includes the recent-press low bit as well as the held-state high bit. |
| `0040C79C` | `is_primary_mouse_button_down` | Use the swapped-button metric to select the primary physical button and test its held-state sign bit. |
| `0040C7C3` | `is_secondary_mouse_button_down` | Use the swapped-button metric to select the secondary physical button and test its held-state sign bit. |
| `0040C996` | `direct_draw_create_import_thunk` | Tail-jump to the DirectDrawCreate import. |
| `00408F10` | `release_player_runtime_resources` | Call the player resource-release helpers, including the cursor buffer release helper. |
| `00409760` | `show_error_and_exit` | Display the error through the existing message helper and terminate through runtime exit with status 1. |
| `0040C9A0` | `crt_free` | Ignore NULL; release a pointer through the small-block heap or HeapFree while holding the heap lock. |
| `0040CDC0` | `crt_malloc` | Request allocation using the configured new-handler policy. |
| `0040CDE0` | `crt_allocate_with_new_handler` | Normalize zero size, enforce the allocation limit, and optionally retry after invoking the new handler. |
| `0040CE30` | `crt_allocate_heap_block` | Round allocation size, try the small-block allocator under its lock, then fall back to HeapAlloc. |
| `0040CD50` | `crt_sprintf` | Initialize a string-output FILE structure, invoke the shared formatter with stack varargs, and append NUL. |
| `0040D550` | `crt_vsprintf` | Initialize string output, invoke the shared formatter with the supplied argument-list pointer, and append NUL. |
| `0040CE90` | `compare_strings_bounded` | Compare bounded byte strings and return a negative, zero, or positive ordering result. |
| `0040D4D0` | `string_length` | Find the byte-string NUL terminator and return the length. |
| `0040D5C0` | `crt_run_initializers` | Invoke the optional initialization callback and the two native initializer pointer ranges. |
| `0040D730` | `crt_call_function_pointer_range` | Walk a start/end pointer range and call each non-NULL function entry. |
| `0040D5F0` | `crt_exit` | Invoke the common runtime exit path with ordinary cleanup and process termination. |
| `0040D610` | `crt_quick_exit` | Invoke the common runtime exit path with ordinary cleanup skipped and process termination requested. |
| `0040D650` | `crt_exit_common` | Dispatch reverse on-exit callbacks and terminator ranges as configured, then return or terminate the process. |
| `0040D930` | `crt_set_file_creation_mask` | Replace the file creation permission mask with the supplied value masked by 180h and return its previous value. |
| `0040DDD0` | `crt_initialize_heap` | Create the process-private heap and initialize the small-block allocator, destroying the heap on initialization failure. |
| `0040DE50` | `crt_initialize_builtin_locks` | Initialize the four statically supplied critical sections. |
| `0040DF00` | `crt_lock_index` | Lazily allocate a missing indexed critical section under the creation lock, then enter it. |
| `0040DF80` | `crt_unlock_index` | Leave the indexed critical section. |
| `0040DFA0` | `crt_lock_file_stream` | Lock a built-in stream by its table index or an extended stream by its embedded critical section. |
| `0040DFE0` | `crt_lock_file_stream_by_index` | Lock the supplied stream index through built-in or extended stream lock storage. |
| `0040E010` | `crt_unlock_file_stream` | Unlock a built-in stream by its table index or an extended stream by its embedded critical section. |
| `0040E050` | `crt_unlock_file_stream_by_index` | Unlock the supplied stream index through built-in or extended stream lock storage. |
| `0040F620` | `crt_read_vararg_dword` | Read a 32-bit vararg and advance the argument-list pointer by four bytes. |
| `0040F640` | `crt_read_vararg_qword` | Read a 64-bit vararg into EDX:EAX and advance the argument-list pointer by eight bytes. |
| `0040F660` | `crt_read_vararg_word` | Read a 16-bit vararg value from a four-byte argument slot and advance the pointer by four. |
| `00411260` | `crt_unlock_file_descriptor` | Locate the file-descriptor slab entry and leave its embedded critical section. |
| `00415530` | `wide_string_length` | Find a 16-bit string terminator and return the number of code units. |
| `004194A2` | `rtl_unwind_import_thunk` | Tail-jump to the RtlUnwind import. |

The cursor palette fallback reads the green component for both its green and blue source terms; the historical instruction sequence is preserved. Button activity and held-state helpers have different contracts: see Microsoft's [GetAsyncKeyState](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getasynckeystate) and [GetSystemMetrics](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-getsystemmetrics) documentation.

The named cell neighbor data files cover VA `0041B250–0041B497` (adjacent lists), `0041B498–0041B76F` (distance-two lists), `0041B770–0041B837` (49 absolute dword pointers plus four alignment bytes), and `0041B838–0041B8FB` (49 distance-two pointers). All 49 lists in each table decode to the expected on-board neighbor geometry; Win32 pads the lists whereas DOS packs them. Surrounding initialized bytes remain unidentified.

The evidence manifest includes decoded address/opcode/instruction sequences for each promoted role. Its caller lists contain direct numeric near-call edges only; missing far, symbolic, or indirect callers do not imply that a routine is unused. Full calling conventions and original function boundaries still require the persistent analysis project.

## Current cross-platform recovery status

All 336 tracked entries have descriptive roles. The final 161 identifications
come from static analysis. Each linked source file in this pass includes a
short evidence note. The curated JSON covers earlier passes only.

- The callback table at `004213A0` connects the DirectDraw and GDI backends.
  The locked surface descriptor at `00407B0D` supplies the pixel pointer and
  pitch. The palette uploader at `00407F2D` expands 256 RGB triples.
- The two assertion dialogs at `00407B5E` and `00407BC2` differ by the extra
  message placeholder in the second format string.
- The startup probe at `00409512` appends `\x.x`, opens it with `w+b`, and
  closes and deletes it on success. Failure leads to a `setup.exe` launch
  attempt. The probe can truncate an existing file of that name.
- The 144 entries from `0040CED0` onward added in this pass are runtime
  helpers. Familiar CRT names describe behavior inferred from call patterns,
  constants and imports. For example, `crt_strcpy` jumps to `0040D821`
  inside the range assigned to `crt_strcat`. Both use the same copy loop.
  The inferred roles preserve that shared implementation.

Earlier Windows identifications include `initialize_ccc_color_and_mask_tables` at `0040BFF4`,
`clear_key_input_queue` at `004069A0`, `has_queued_key_input` at `004069C7`,
and `combine_two_grv_random_words` at `00406D16`.

The CCC builder's complete 80400h-byte output was checked against the
original Mac `InitCCCTable`; mask rows differ by an eight-byte half swap.
The 4096 valid keyboard-index pairs and original random-generator state
transitions were checked. Existing PCM, CD-selection and timer routines
were also cross-checked against DOS, preserving platform differences.
DOS has roles for all 283 tracked entries. The Windows-specific CRT and
platform code needs its own evidence.

The canonical PE still rebuilds byte for byte. Across the current DOS,
Windows and Mac suites, 10,630 isolated machine-code cases pass, with
explicit external-service fixtures and no claimed gameplay capture.

The identified microscope tables now live in `src/data/puzzle/`. Coverage totals are unchanged. The project’s `build.sh` retains the canonical byte-identity gate; auxiliary engine/toolkit tests have been retired at the maintainer’s request.
