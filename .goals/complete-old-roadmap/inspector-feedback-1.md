# Inspector Feedback — Iteration 1

## Verdict: FAIL

## Acceptance Criteria Check

- [x] Criterion 1 — verified: `README.md` replaces the former five-item roadmap with a numbered Roadmap completion section and links to `docs/roadmap-evidence.md`; that evidence file maps all five former items to implementation and test locations.
- [x] Criterion 2 — verified: `src/platform/main_pocketbook.cpp` captures `IvPointer.timems` where present, reports app-side submission timing separately, and reports whether hardware timestamps were present. `docs/pen-down-verification.md` gives a reproducible 500–1000 fps camera procedure and explicitly prohibits treating app timing as panel latency.
- [x] Criterion 3 — verified: `src/input/pointer.hpp` preserves pressure, tilt, tool bits, hardware time and receive time; monotonic normalization and extra-digitizer partitioning are implemented, and ink points retain pressure, tilt and timestamp fields. `src/tests/test_core.cpp` covers pressure, tilt, tool classification and timestamp ordering, while `src/tests/mock_inkview.cpp` exercises stylus/finger separation and batched InkView sections under ARM/QEMU.
- [x] Criterion 4 — verified: `src/notes/rasterizer.hpp` clamps variable-width rasterization to 4096 input points and 4096 segments. The host test applies 12,000-point pencil and highlighter strokes and asserts the bounded budgets. `make bench` passed and covered the 1,800-stroke page, a 12,000-point pencil stroke and a 12,000-point highlighter stroke.
- [x] Criterion 5 — verified: `src/notes/document.hpp`, `src/notes/canvas.hpp`, and `src/notes/storage.hpp` implement pages, notebooks, layers, `.inkc`/`.indb` round trips, undo/redo, supported image/note/document/PDF attachment imports, and bounded PDF-page export. Host tests cover pages/layers, undo/redo, `.indb` storage, PDF export, corrupt input and the supported-format probe.
- [ ] Criterion 6 — FAILED: the README-linked `docs/images/hero-banner.svg` still visibly says “Offline notes,” and `README.md:26` restates an unsupported “about 0.1 ms on a PB1030” result. The hero also says “Fast pen response,” a promotional performance claim without the camera result required by the goal.
- [x] Criterion 7 — verified: the README preview was rendered and captured at 1440 px desktop and 390 px mobile widths. Exact layout measurements showed no document-level horizontal overflow (`documentElement.scrollWidth == 390` at 390 px) and no direct content outside the viewport. Desktop and mobile captures showed no overlapping or broken top-level content; tables and code blocks remain internally scrollable on mobile.
- [x] Criterion 8 — verified: `./scripts/build_pb1030.sh`, `make bench`, `python3 src/tests/test_launcher.py`, and `make check-icons` all passed. The PB1030 build produced an ARMv7 hard-float ELF, host tests passed, the mock InkView ARM/QEMU test passed, and launcher/icon checks passed.

## Quality Gate
- Command: `./scripts/build_pb1030.sh`
- Result: PASS
- Details: Host tests passed, ARMv7 PB1030 binary and mock InkView loaded under QEMU, QEMU stylus/palm test passed, and launcher/icon checks passed.
- Command: `make bench`
- Result: PASS
- Details: Bench completed. Pencil and highlighter 20-page runs reported 4001 considered points and 4000 emitted segments after the fixed budget.
- Command: `python3 src/tests/test_launcher.py`
- Result: PASS
- Details: 1 launcher test passed; temporary installation and home-screen verification succeeded.
- Command: `make check-icons`
- Result: PASS
- Details: Both desktop BMP assets were recognized as valid PocketBook Windows 3.x 106x128 8-bit bitmaps.

## Issues Found

1. **Blocker — prohibited offline wording remains in the README visual.** `docs/images/hero-banner.svg:32` contains `<text>Offline notes</text>`. Because `README.md` embeds that SVG in the centered header, desktop and mobile screenshots visibly preserve the claim that acceptance criterion 6 explicitly requires removed.
2. **Blocker — unsupported PB1030 latency and fast-response claims remain in the README.** `README.md:26` says the app's first contact “takes about 0.1 ms on a PB1030,” while `README.md:91-101` says app-side timing is not panel-visible and only a camera run can make a PB1030 result meaningful. `docs/images/hero-banner.svg:23` also calls this “Fast pen response” without a real camera result.

## What Must Be Fixed (FAIL only)

- Remove “Offline notes” from the README-linked SVG and ensure no README or README-visual wording advertises offline operation.
- Remove or reword the `0.1 ms on a PB1030` and “Fast pen response” claims until they are backed by the documented real-device camera result.
