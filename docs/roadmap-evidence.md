# Roadmap evidence

This checklist maps the former README roadmap to implementation and test evidence.

## 1. Pen-down timing

- App-side submission timing: `src/platform/main_pocketbook.cpp`
- Hardware timestamp fields: `src/platform/inkview_bridge.hpp`
- Reproducible camera procedure: [pen-down verification](pen-down-verification.md)
- No camera result is copied here unless a real clip and frame table are attached.

## 2. Digitizer data

- Pressure, tilt, tool and timestamp types: `src/input/pointer.hpp`
- Monotonic normalization and extra-digitizer partition: `src/input/pointer.hpp`
- InkView MT section and extra-section handling: `src/platform/main_pocketbook.cpp`
- Storage-preserved tilt and monotonic event time:
  `src/notes/note_types.hpp`, `src/notes/storage.hpp`
- Host/QEMU coverage: `src/tests/test_core.cpp`, `src/tests/mock_inkview.cpp`

## 3. Variable-width rendering

- Fountain, pencil, marker and highlighter radius logic:
  `src/notes/rasterizer.hpp`
- Fixed maximum 4096 input samples and 4096 emitted segments:
  `RasterizationLimits` and `rasterizeStrokeBounded`
- Dense/highlighter benchmark: `src/tests/bench_input.cpp`

## 4. Pages, notebooks, layers and import

- Notebook/page model and undo/redo: `src/notes/document.hpp`
- Layer metadata and undo/redo: `src/notes/canvas.hpp`
- Versioned notebook document storage and corrupt-input rejection:
  `src/notes/storage.hpp`
- PDF annotation attachment and bounded multipage export:
  `src/notes/storage.hpp`
- Supported imports: PNG, JPG, BMP, `.inkc`, `.indb`, and PDF attachment
- Host coverage: `src/tests/test_core.cpp`

PDF import does not claim to parse page layout or arbitrary encrypted/damaged PDFs.
The in-app source is a linked annotation target, while annotation strokes remain in
the existing InkCanvas document model.

## 5. Cross-model compatibility

- Startup capability report: `src/platform/inkview_bridge.hpp`,
  `src/platform/main_pocketbook.cpp`
- Required real-device matrix/runbook: [real-device verification](real-device-verification.md)
- Host and ARM separation: `Makefile`, `scripts/build_pb1030.sh`

## Quality gates

The repository acceptance run is:

```sh
./scripts/build_pb1030.sh
make bench
python3 src/tests/test_launcher.py
make check-icons
```
