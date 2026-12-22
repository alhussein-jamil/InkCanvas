# InkCanvas reader experience audit

Reviewed 21 December 2026. Source links refer to the audited revision, `68d32bb`.

## Implementation status

The six failures below describe the baseline. InkCanvas now scopes Clear to the active editable layer, uses page-local folder actions, reads and writes folder registries up to 1 MiB, preserves edit undo on layer selection, allocates unique default page names and hides ineffective highlighter controls. The replay now includes a third, editable stroke so confirmation still exercises an actual removal. Both protected strokes survive reopening and undo restores the third.

Page turns reuse overlapping thumbnails. Browsing records a per-notebook resume position separately. The test suite checks that the notebook header stays unchanged through a read-only turn, that edits survive navigation, and that recovery locates the correct page. It also covers interrupted trash moves in both directions, large folders, geometry alignment on both sides of the screen and image scaling just over the size boundary.

The remaining sections include proposed work and hardware validation criteria. The changes do not establish a device-wide memory ceiling or eliminate the need for physical panel and power-loss tests.

## What broke

The [replay](../../benchmarks/workflow_audit.cpp) uses disposable data. It drives actual targets for clear, folders, brush settings and timed navigation. It calls the model directly for history, page names and folder storage. These observations describe the audited revision. Each proposed test should assert the intended behavior after repair.

| Priority | Reproduction and result | Change and regression test |
|---|---|---|
| P0 | Draw on two layers. Lock one, hide the other, add an empty layer, then confirm Clear in Eraser. After save and reload **0 of 2 strokes survived**. Immediate undo in the original session recovered both. [Clear handler](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L2477) calls [clearAll](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/canvas.hpp#L227). | Make the default action **Clear layer**. Disable it for empty, hidden or locked layers. Offer **Clear visible layers** separately with an affected count. Use the same eligibility check for strokes and objects. Verify undo, redo, restart and export with a locked image and hidden ink. |
| P1 | In a 701-folder library, folder 500 opens correctly. Tapping 501 exits Home. Tapping 701 opens the first note, verified by its unique stroke. [Card indices](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_ui.hpp#L1153) cross the [picker and note boundaries](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L2090). | Pass action type and item identity separately. Resolve against the displayed list and reject stale identities. Test adjacent indices around 500 and 700, picker rows around 200, selection, filtering and reordering between press and release. |
| P1 | [Folder storage](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L178) accepts 1,400 unique 48-byte names, then loads **0 of 1,400**. The writer emits 68,600 bytes. The reader caps input at 65,536. Per-note files can reconstruct some populated folders. Empty folders have no such fallback. | Share one byte limit and validate before replacing the old file. Provide a bounded recovery reader for existing oversized files. Distinguish an unreadable registry from an empty one. Test 65,535, 65,536 and 65,537 bytes including UTF-8 names. |
| P1 | Draw on layer 2, select layer 1, undo. The stroke remains and layer 2 becomes active. [Layer selection](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/canvas.hpp#L147) enters edit history. | Keep selection in view state. Undo the last content edit on that page and indicate the affected layer. Test redo after selection, lock changes, switching pages and reopening. |
| P2 | Delete the middle of three pages and append. The last two titles both read “Page 3”. [Naming](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/document.hpp#L70) uses page count. | Allocate an unused default title, preserve custom names, show position independently. Cover delete, restore, rename and append. |
| P2 | Highlighter accepts shades 0 and 210. Both strokes store 195. [Preview](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_ui.hpp#L531) and [input](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L2762) force the same value. | Hide shade selection for fixed-tone highlighter and retain the pen shade. If adjustable highlighting is added, test old notes, presets, settled pixels and SVG together. |

## Paired performance check

I alternated the baseline and updated host binaries three times on CPU 6 at the same scheduling priority, using the dense fixture described below. Each value is the median of three run medians. Repeating the pair under similar load matters because other jobs on this machine can change wall time by several times.

| Interaction | Baseline (ms) | Updated (ms) |
|---|---:|---:|
| Open first notebook | 12.261 | 12.040 |
| Show page strip | 13.764 | 13.680 |
| Next page | 13.616 | 4.718 |
| Previous page | 12.938 | 4.047 |
| Home after browsing | 8.074 | 0.442 |

The Home case turns forward and back without editing. Leaving after drawing still requires a durable save. Initial opening and the first strip render show little change. These measurements exclude the reader display.

## Where time went on the baseline

At 1404 × 1872, the same five taps took about **76 ms** in aggregate using the dense medians below, before any physical display update. Even going straight back to the preceding page was expensive. Start with the page strip and unnecessary writes.

| Interaction | Empty median (ms) | Dense median (ms) | Dense maximum (ms) |
|---|---:|---:|---:|
| Open first notebook | 0.352 | 15.368 | 15.495 |
| Show page strip | 0.682 | 17.457 | 17.733 |
| Next page | 0.608 | 17.174 | 17.801 |
| Previous page | 0.606 | 16.248 | 16.436 |
| Home | 0.761 | 9.519 | 9.839 |

Each notebook has eight pages. The empty file is 596 bytes. The dense file is 9,898,196 bytes, with 1,200 strokes of 42 points per page. One warm-up preceded ten new workspace sessions per fixture. Each interval includes target lookup, pointer down and up, synchronous work and draining refresh requests. The synthetic input clock advances without idle ticks. Peak process RSS was 32,520 KiB. Host load, warm filesystem caches and temporary storage affect these figures. Ten samples cannot establish tail latency on a reader.

### Performance work in order

1. **Reuse page previews.** [withDocument](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L986) clears the strip. [overlay](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L1082) can decode inactive pages and redraw the active tile even on a control change. Moving from page 1 to 2 can keep all three previews. Cache fitted pixels by notebook, page generation, content revision and render size. Page IDs can be reused after deletion. Start with the visible three tiles and a byte cap. Verify zero rerenders on unchanged reopen, one new tile when the strip shifts one slot, and exact pixels after edit, undo, delete and restore.
2. **Make browsing read-only for notebook content.** [switchTo](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/document.hpp#L54) records navigation and marks the document dirty. [forceSave](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L354) can wait on a full write even after next → back. Store resume position separately, keyed to valid page identity, and tolerate stale metadata. Count bytes written during 100 page turns. Require zero notebook rewrites without edits. A real edit must still survive Home and immediate reopen.
3. **Separate durable work from decoration.** The [save worker](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L1105) and callers share flush boundaries. Time queue wait, snapshot, checkpoint, primary rename, thumbnail and index independently. Acknowledge a save only for the durable revision. Defer replaceable thumbnails, discard stale completions, and keep navigation responsive while the primary write finishes. Test delayed storage, rapid switching and two consecutive saves of the same note.
4. **Reduce opening cost safely.** [Document loading](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L616) validates inactive content, and preview or activation can parse it again. Count parses and allocations first. Reuse an already validated active page. Delay optional neighbor previews until first paint. Keep corruption checks and prevent overwriting unreadable pages. Consider an indexed format only if measurements still justify a migration.
5. **Bound total memory.** Visited pages expand, removed pages can retain whole canvases in [document history](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/document.hpp#L108), and the [40 MiB snapshot cache](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L434) covers only part of the working set. Count shared image buffers once across jobs, history and pages. Evict clean previews first, then compact clean inactive pages. Protect unsaved edits. Cycle through 512 pages twice on ARM, including images and deletions. Require a plateau within a measured device budget and identical reopened content.
6. **Profile erasing and selection before changing raster math.** The host drag replay took 75 µs for pen and 3,396 µs for brush erase across each complete drag. Lasso move settled in 7.672 ms and scale in 10.138 ms. Count spatial candidates, split fragments, index updates and redraw area. Batch repeated candidate work per input frame while preserving sample order. Compare final pixels, stroke IDs, overlaps, undo and saved data against the existing implementation.
7. **Measure screen traffic separately.** Dense pan and pinch previews averaged 26 and 204 µs per host frame. The pan replay requested 160,325,568 pixels across 61 updates. Circle requested 20,189,710 pixels. These totals precede device filtering. Record requested, changed, submitted and visibly settled areas before tuning rectangle merging or preview cadence. Preserve first contact and the final accurate redraw.

The [storage benchmark](README.md) also ran under shared load. For 32 pages and 39,592,141 bytes, full capture took 20.947 ms and reuse took 0.672 ms. Totals through commit were 44.865 and 25.143 ms. The writer still handles the entire file. Listing 1,000 notes took 6.89 ms with default titles and 14.11 ms with custom titles in that probe. Cache title lookups with explicit invalidation on rename, external changes and restore only if reader traces show the cost matters.

## Interface and navigation

I reviewed 23 generated screens, including first launch, both Home themes, folder selection, sparse libraries, page counts from one to three, brush controls, layers and export. The geometry recommendations come from the layout code. These are design proposals to validate with a pen and fingers.

| Surface | Friction | Proposed behavior and check |
|---|---|---|
| First launch and resume | A returning writer needs to find the last note. Empty Home already has a clear plus target. | Keep one-tap New and Resume. Offer optional reopen-last with a safe fallback to Home after failed load, deletion or a repeated startup failure. Test interrupted first launch. |
| [Home](../images/notes.png) | Sparse cards change alignment when folders appear. [Folder arrows](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_ui.hpp#L1109) use 52 × 44 layout units alongside 88 × 88 controls. | Anchor the header and first grid column across search, folders and selection. Center glyphs in a common 88 × 88 hit area, retaining smaller artwork. Test every edge for overlaps. Keep the current note visible after sort. |
| Large libraries | Six notes per screen mean 2,001 screens at 12,001 notes. [Home layout](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_ui.hpp#L833) caps usable width in landscape. | Offer compact rows with title, folder and last edit. Keep cards as default. Fit more columns in landscape. Restore query, scope, page and selection when backing out. Check 0, 1, 2, 6, 7 and 1,000 entries. |
| Search and rename | Folder duplication checks and library matching use different case handling. Truncated labels make near-identical names hard to tell apart. | Use one normalization policy for search and duplicate detection while preserving original names. Show full name and path on hold. Test composed accents, Arabic, mixed scripts and long names on the native keyboard. Never merge existing names silently. |
| [Pen and presets](../images/presets.png) | A tap selects a tool and a second opens options. A/B recall on the rail and store in the panel. An accidental store overwrites a preset. | Give configurable tools a small options mark. Keep one tap to draw. Give Store a distinct save glyph plus A/B and an undo action. Preserve pen settings through erase, highlight and shape use. |
| [Geometry](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_ui.hpp#L1446) and zoom | The six shape centers already have equal spacing. The missing safeguard is coverage of every shape and rail position. | Retain the single centered row. Align icon optical centers, selected fills and hit bounds with Insert and Zoom. Add snapshots for each selected shape, both hands, portrait and landscape. Verify the panel stays inside the viewport and clears fully on dismissal. |
| [Pages](../images/pages.png) and [layers](../images/layers.png) | Navigation can bury Restore because [canRestorePage](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/document.hpp#L100) only examines the latest edit. The page jump control shares a footer with layer operations. | Separate navigation from structural history. Keep page restore available across navigation. Give layer mode its own relevant actions. Show position briefly after a turn. Require delete → navigate → restore to recover content and order. |
| Writing on a protected layer | A rejected stroke can feel like lost input. | Show a lock or hidden-eye indicator immediately. Offer a single tap to choose an editable layer. Never unlock automatically. Check drawing, erasing, lasso, text and image insertion. |
| Background tasks | [Completion messages](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L1659) expire relative to the last input. A slow job can consume its own message lifetime. | Start the timer at completion. Show destination on success. Keep failures visible with Retry and Cancel. Simulate a 10-second job without input and return from sleep mid-job. |

Use icons for frequent actions. Keep explicit words where the user needs to understand scope, destination or irreversible consequences. Generate drawing, hit bounds, active state and hold help from the same control description. For every panel test taps on the center, inside edges, adjacent gaps and old bounds after closing. Check low-contrast disabled states on actual e-ink.

## Save, failure and recovery

These risks come from code review. The replay above does not simulate power loss.

| Priority | Risk | Required verification |
|---|---|---|
| P0 | [Storage limits](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L81) include 1,000,000 points per stroke and 1 GiB per file. A model edit that exceeds serialization limits can defeat both save and rescue. | Check projected size before committing imports, duplicates and edits. Split long strokes while retaining one undo action and continuous pressure. Test below, at and over each limit using injectable small limits. Never accept an edit that leaves the notebook impossible to save. |
| P0 | [Atomic replacement](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L129) tolerates some sync errors including EROFS and ignores the directory sync result. [Suspend](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L792) does not act on the return value of forceSave. A rescue copy on the same full volume can fail too. | Distinguish unsupported sync from I/O failure. Track the last durable revision and show pending failure on resume. Inject short write, no space, read-only media, rename failure and interruption before and after each sync. Keep at least one independently readable revision. Never report a failed write as saved. |
| P1 | The [save scheduler](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L460) uses quiet time and safe stroke boundaries. The 10-second deadline cannot guarantee durable data during continuous contact or a stalled writer. [Checkpoints](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L523) have a 32 MiB cap. | Measure age of oldest unsaved edit and checkpoint eligibility. Preflight size before allocating the payload. Test a long stroke, repeated short strokes, stalled writes, oversized pages and stale checkpoints. Recover only against the matching base revision. |
| P1 | [Keep notes](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L1904) ignores individual folder metadata removal errors. [Trash](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/trash.hpp) moves related files separately. A crash can split an operation. | Record the intended file set before a multi-file change. Resume or roll back idempotently at startup. Fail every move in turn, including name collisions on restore. Check note, title, thumbnail, folder and checkpoint identities. Report any partial success accurately. |
| P1 | Large decoded images, raster exports, snapshots and history compete for RAM. The file size limit exceeds a sensible working-memory budget on the reader. | Validate dimensions and products before allocation. Reserve memory per job and bound concurrent work. Test malformed images, long narrow images, mixed-page exports, cancellation during encode and low free space. Retain the original on failure and clean abandoned temporary files safely. |

### Export fidelity

[SVG generation](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/storage.hpp#L802) uses simplified strokes. Pressure, tilt, pencil texture and paper can differ from the canvas. Label SVG as editable vectors and identify the visible region for PNG. Show page range and crop explicitly for PDF. Compare live ink after settling, redraw, undo, reopened notebook and [raster output](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/export.hpp) at the same scale. Include retraced pencil, translucent overlaps, hidden layers, cut eraser paths, images, negative coordinates and Unicode text. Verify every page of a mixed PDF, including blank pages and the last page. For editable copies, reopen independently and edit the copy without altering the source.

## Physical reader checks

The intermittent flash of old menus and foreign-app patches remains **unverified on hardware**. At revision `68d32bb`, [ScreenUpdates](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/platform/main_pocketbook.cpp#L302) queued settled views for up to 250 ms while busy, and active ink and forced refreshes followed different paths. Current source replaces that logic with `DisplayPresenter` (`src/platform/display_presenter.hpp`), adding waveform-mode barriers, single-flight `Partial` updates, disjoint `Handwrite` waits, and 4-pass `/dev/ebc` pool scrubbing; see [Display synchronization](../engineering.md#display-synchronization-rockchip-ebc). An accurate memory buffer alone cannot establish what the panel displayed.

1. On a PB1030 with disposable notes, alternate a dark Home screen, white canvas, Shapes, Layers, Settings and Home. Repeat with fast dismissals, immediate writing, sleep and resume. Record high-frame-rate video. Include a stationary pause after each sequence to see whether a stale patch persists.
2. In a bounded diagnostic buffer record a monotonic timestamp, view generation, input source, requested rectangle, changed bounds, busy state, submitted mode and completion. Compare the intended image, framebuffer and video at the same transition. Keep note contents out of logs.
3. Draw on the left, then on the far right. Retrace pencil, interrupt idle settling, pan diagonally and pinch asymmetrically. Test pen first, palm first, a finger immediately after pen lift and just beyond the [220 ms cooldown](https://github.com/alhussein-jamil/InkCanvas/blob/68d32bbb8e7f0205dc282b798b689f98f0c2af2f/src/notes/notes_workspace.hpp#L603). Check finger-only system gestures at both edges and verify pen strokes never launch them.
4. Require no old menu fragment after dismissal, no missing earlier ink, no extra flash during ordinary drawing, no accidental palm action and no lost first dot. Run at least 100 transitions per suspect path. Preserve manual refresh. Avoid blanket full refreshes that hide the failing sequence.

## Implementation and release order

1. **Protect existing work.** Put the six reproductions into focused regression tests as fixes land. Address Clear first, then folder routing and persistence. Add failure injection for durable saves, suspend and trash. Start physical display tracing in parallel with these fixes.
2. **Remove repeat work.** Separate navigation, history and content revisions. Add preview reuse, then measure again before changing parsing or storage. Compare identical fixtures on the same reader and firmware. Track p50, p95 and worst pen-to-visible-ink, page-to-readable, Home, save age, peak RSS and bytes written. Collect at least 100 samples per action. Keep noisy timing thresholds out of shared-host CI.
3. **Polish the controls.** Validate alignment, reach, left-handed use, focus return and destructive wording in both orientations. Capture geometry and error screens alongside the existing screenshots. Add randomized edit → undo → save → reload sequences and sanitizer runs for parsers and history.
4. **Add features selectively.** Start with duplicate page, page reordering and pinned notes after stable identity and recovery tests pass. Benchmark thumbnail invalidation and undo for each. Defer heavier indexing and extra tool panels until common writing tasks stay fast.

## Reproduce

From the repository root, use a temporary build directory and one build job on a shared machine.

```sh
work=$(mktemp -d)
INK_DASHBOARD_PREVIEWS="$work/ui" nice -n 12 make -j1 BUILD_DIR="$work" test bench audit
nice -n 12 make -j1 BUILD_DIR="$work" audit-workflows
```

The baseline audit passed 42 host checks. Six ARM emulator checks passed under QEMU using the existing local ARM binary. The updated host suite passed 43 checks. A fresh ARM build passed all seven QEMU checks, including the final saved-file check. For a fresh cross-build with the reader toolchain installed, run `make -j1 qemu-test`. The workflow probe checks all six regressions and exits with an error on failure. Timings are informational.
