# Notebook performance audit

On the 32-page host workload, reusing unchanged page data cut median snapshot capture from 8.949 ms to 0.282 ms. The writer still commits the whole notebook. End-to-end save time in the same test fell from 29.449 ms to 20.558 ms. These measurements cover the host, not the physical reader.

The [reader experience audit](experience.md) covers editing, navigation, recovery and display behavior. Run `make audit-workflows` to replay the interaction checks on disposable notebooks.

## Scope

| Area | Applied changes | Limits |
|---|---|---|
| Save and recovery | [Immutable page snapshots](../../src/notes/storage.hpp) (`src/notes/storage/{atomic_io,format,svg_export,async_saver}.hpp`), 40 MiB ink cache, streamed fingerprints, 10 s save deadline, retry and rescue copy | The writer still commits a whole notebook. The 32 MiB journal limit applies to the edited page. Recovery stops at the last successful save or checkpoint. |
| Memory | Streamed reads, compact inactive pages, move-based stroke undo, bounded inactive history | Validation still reads all pages at open. Large pages, the most recent action and jobs in flight need additional RAM. |
| Input and display | Dense index queries, layer ranks, narrower lasso redraw and latency histograms | Final grayscale repair remains enabled. Firmware timing and visible ink require separate measurements. |
| Navigation | [Home](../images/notes.png), folder search scope, [page previews](../images/pages.png), [layer list](../images/layers.png), [pen presets](../images/presets.png) | Search folds ASCII and Latin-1 capitals. On-device text shaping and accessibility still need review. |
| Files | [Reversible note deletion](../../src/notes/trash.hpp), collision-safe restore, [worker for exports and image import](../../src/notes/export.hpp), editable copies and PDF ranges | Trash moves several files and attempts rollback on failure. Power loss during a group move can split metadata across directories. PDF is uncompressed grayscale, about 1.39 MB per page. |

## Host measurements

The [probe](../../benchmarks/storage_probe.cpp) compares a full rebuild and a warm cache in the same binary. It edits one page per pair and reverses the order each time. Median of three runs of ten pairs on local ext4 NVMe storage, pinned to CPU 8. All 30 pairs produced identical notebook bytes. The 39,592,141-byte workload now also passes checkpoint recovery and compact-page round trips.

| 32-page notebook | Full rebuild | Cached | Time saved |
|---|---:|---:|---:|
| Snapshot capture | 8.949 ms | 0.282 ms | 96.8% |
| Capture through atomic commit | 29.449 ms | 20.558 ms | 30.2% |

The probe reopens and validates the notebook before timing. Allocator and filesystem cache state affect results.

Nine alternating runs of the pre-optimization and updated host binaries gave these medians. CPU idle averaged 89.4% across the paired drawing and save runs. CPU 9, the sibling of CPU 8, stayed idle. Pan, pinch and photo hashes matched. Differences of a few microseconds can be noise.

| Fixed replay | Original | Updated |
|---|---:|---:|
| Pen drag, 300 samples | 46 µs | 46 µs |
| Stroke eraser drag | 457 µs | 357 µs |
| Brush eraser drag | 2,382 µs | 2,256 µs |
| Dense pan preview | 16 µs | 16 µs |
| Dense pinch preview | 132 µs | 118 µs |
| Lasso move on lift | 5.451 ms | 5.384 ms |
| Lasso scale on lift | 6.893 ms | 6.732 ms |
| Home, 1,000 default titles | 2.041 ms | 2.015 ms |

An isolated 10,000-query replay with 1,800 strokes took 313.2 ms with sort and deduplication and 33.0 ms with the bounded bitmap. Both returned 18 million IDs. The [index](../../src/notes/spatial_index.hpp) keeps the original path for sparse IDs and small queries. The speedup applies to lookup alone.

## Reproduce the checks

Run `make bench audit` from the repository root. The [drawing benchmark](../../benchmarks/bench_input.cpp) checks preview counts and hashes. The [save probe](../../benchmarks/storage_probe.cpp) creates synthetic notebooks, compares full and cached bytes, reopens compact pages and verifies checkpoint recovery. It removes its temporary files on exit.

For a timing comparison, use the same host, build flags, CPU core and storage for both runs. Check sibling-core load and available memory. Timing comparisons in CI are sensitive to other jobs, so CI checks correctness without a wall-clock threshold.

```sh
# Substitute an available core and a directory on the filesystem under test.
taskset -c 8 build/bench_input
TMPDIR="$HOME" taskset -c 8 build/audit --compare
```

A paired run writes about 0.8 GB. Repeat runs before comparing medians. A change in background load and CPU placement alone moved the same baseline capture from 44.51 ms to 15.74 ms during this audit.

## Menu transitions

The unified headless PB1030 emulator (`emulator/headless.cpp`) holds the display busy through Home, notebook and toolbar changes. It checks the entire shared framebuffer during the busy interval and after release. Intermediate menus must never replace a frame still in use. `DisplayPresenter` (`src/platform/display_presenter.hpp`) defers settled UI updates for up to 250 ms while busy, coalesces consecutive `Partial` requests, and drains in-flight updates across mode changes before writing. Once the controller is available, the final screen should appear in one grayscale update and stay unchanged through the idle timer.

## Physical reader checks

- Switch quickly between notebooks, settings and brushes, and return from sleep, orientation changes, and OS overlays. Look for fragments from a previous view or another app during the transition and again after the 4-pass idle `/dev/ebc` scrub finishes. Verify that dismissing a panel does not trigger a clearing flash.

- Record firmware, build, power state and notebook size. Check pen latency and missing ink on the panel after rapid strokes, distant edits and idle refresh.
- Try finger navigation with a resting palm and pen strokes at each edge. Check both toolbar positions and orientations.
- Compare live ink with the settled page, erasure, undo, redo, reopening and exports. Include legacy notes and hidden layers.
- Use disposable notebooks for storage-full and interrupted-save tests. Check recovery after long writing sessions and large imports. Verify the original data before and after restoring from trash.

See the [engineering notes](../engineering.md) for save deadlines and memory limits.
